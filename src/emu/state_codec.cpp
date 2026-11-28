#include <emu/state_codec.hpp>
#include <base/cast.hpp>
#include <base/min_max.hpp>
#include <algorithm>
#include <bit>
#include <cstring>

namespace mite {

// probabilities that the next bit is 0, out of 1 << PROB_BITS
static constexpr u32 PROB_BITS = 12;
static constexpr u32 ADAPT_SHIFT = 4;
static constexpr u32 TOP = 1 << 24;

static constexpr u32 WINDOW = 32;
static constexpr u32 OFFSET_BITS = 5;
static constexpr u32 MIN_MATCH = 2;
// a length is coded as length - 1 in Elias gamma: unary bit count, then the bits below the top one
static constexpr u32 LENGTH_CLASSES = 16;
static constexpr u32 MAX_MATCH = 1 << LENGTH_CLASSES;

static_assert(WINDOW == 1 << OFFSET_BITS);

struct Model final
{
    u16 is_match[2]; // after a literal, after a match
    u16 literal[256]; // bit trees, from index 1
    u16 offset[WINDOW];
    u16 length_class[LENGTH_CLASSES];
    u8 window[WINDOW]; // the encoder's runs backwards
    // the encoder's window slots holding each value of a byte's high and low nibble (bit = slot)
    u32 high_slots[16];
    u32 low_slots[16];
    u8 buffer[64]; // the encoder's output not yet written, or the decoder's input not yet decoded
    bool after_match;
};

static MITE_COLD_BSS Model model;

MITE_COLD static void reset_model()
{
    std::fill(std::begin(model.is_match), std::end(model.is_match), 1 << (PROB_BITS - 1));
    std::fill(std::begin(model.literal), std::end(model.literal), 1 << (PROB_BITS - 1));
    std::fill(std::begin(model.offset), std::end(model.offset), 1 << (PROB_BITS - 1));
    std::fill(std::begin(model.length_class), std::end(model.length_class), 1 << (PROB_BITS - 1));
    memset(model.window, 0, sizeof(model.window));
    std::fill(std::begin(model.high_slots), std::end(model.high_slots), 0);
    std::fill(std::begin(model.low_slots), std::end(model.low_slots), 0);
    model.high_slots[0] = model.low_slots[0] = ~0u;
    model.after_match = false;
}

MITE_ALWAYS_INLINE static void adapt(u16& prob, u32 bit)
{
    if (bit == 0) {
        prob += ((1 << PROB_BITS) - prob) >> ADAPT_SHIFT;
    } else {
        prob -= prob >> ADAPT_SHIFT;
    }
}

//
// encoder
//

StateEncoder::StateEncoder(Writer& writer)
    : writer_(writer)
{
    reset_model();
}

void StateEncoder::write(Span<const byte> data)
{
    MITE_ASSERT(!finished_);
    if (state_codec_raw) {
        writer_.write(data);
        return;
    }
    for (byte value : data) {
        push((u8)value);
    }
}

void StateEncoder::finish()
{
    MITE_ASSERT(!finished_);
    finished_ = true;
    if (state_codec_raw) {
        return;
    }
    if (match_length_ != 0) {
        end_match();
    }
    for (u32 i = 0; i < 5; i++) {
        low_ = shift_low(low_);
    }
    flush();
}

void StateEncoder::push(u8 value)
{
    // The encoder keeps byte p at slot ~p % WINDOW, so that a rotation turns slots into offsets (bit
    // o - 1).
    auto store = [&] {
        u32 slot = ~pos_++ % WINDOW;
        u8 old = model.window[slot];
        model.window[slot] = value;
        u32 bit = 1u << slot;
        model.high_slots[old >> 4] &= ~bit;
        model.low_slots[old & 15] &= ~bit;
        model.high_slots[value >> 4] |= bit;
        model.low_slots[value & 15] |= bit;
    };
    u32 equal = std::rotl(model.high_slots[value >> 4] & model.low_slots[value & 15], (int)(pos_ % WINDOW));
    if (match_length_ != 0) {
        if ((match_mask_ & equal) != 0 && match_length_ < MAX_MATCH) {
            match_mask_ &= equal;
            match_length_++;
            store();
            return;
        }
        end_match();
    }
    if (equal != 0) {
        match_first_ = value;
        match_mask_ = equal;
        match_length_ = 1;
    } else {
        encode_literal(value);
    }
    store();
}

void StateEncoder::end_match()
{
    if (match_length_ < MIN_MATCH) {
        encode_literal(match_first_);
    } else {
        u32 offset = 1;
        for (u32 mask = match_mask_; (mask & 1) == 0; mask >>= 1) {
            offset++;
        }
        encode_match(offset, match_length_);
    }
    match_length_ = 0;
}

void StateEncoder::encode_literal(u8 value)
{
    Coder c = {low_, range_};
    encode_bit(c, model.is_match[model.after_match], 0);
    encode_tree<8>(c, model.literal, value);
    low_ = c.low;
    range_ = c.range;
    model.after_match = false;
}

void StateEncoder::encode_match(u32 offset, u32 length)
{
    Coder c = {low_, range_};
    encode_bit(c, model.is_match[model.after_match], 1);
    encode_tree<OFFSET_BITS>(c, model.offset, offset - 1);
    u32 value = length - 1;
    u32 bits = 0;
    while ((value >> (bits + 1)) != 0) {
        encode_bit(c, model.length_class[bits++], 1);
    }
    encode_bit(c, model.length_class[bits], 0);
    while (bits != 0) {
        encode_direct_bit(c, (value >> --bits) & 1);
    }
    low_ = c.low;
    range_ = c.range;
    model.after_match = true;
}

// Codes value's bits from the top, each with its node's probability: a 1, then the bits before it.
// symbol starts as that 1 and value, and shifts left: its bits above BITS are the node.
template <u32 BITS>
MITE_ALWAYS_INLINE void StateEncoder::encode_tree(Coder& c, u16* probs, u32 value)
{
    u32 symbol = value | (1u << BITS);
    do {
        encode_bit(c, probs[symbol >> BITS], (symbol >> (BITS - 1)) & 1);
        symbol <<= 1;
    } while (symbol < (1u << (2 * BITS)));
}

MITE_ALWAYS_INLINE void StateEncoder::encode_bit(Coder& c, u16& prob, u32 bit)
{
    u32 bound = (c.range >> PROB_BITS) * prob;
    if (bit == 0) {
        c.range = bound;
    } else {
        c.low += bound;
        c.range -= bound;
        if (c.low < bound) {
            carry_ = true;
        }
    }
    adapt(prob, bit);
    normalize(c);
}

MITE_ALWAYS_INLINE void StateEncoder::encode_direct_bit(Coder& c, u32 bit)
{
    c.range >>= 1;
    if (bit != 0) {
        c.low += c.range;
        if (c.low < c.range) {
            carry_ = true;
        }
    }
    normalize(c);
}

MITE_ALWAYS_INLINE void StateEncoder::normalize(Coder& c)
{
    while (c.range < TOP) {
        c.range <<= 8;
        c.low = shift_low(c.low);
    }
}

// Emits the byte above the 24 bits of low that may still change. A carry can ripple into the bytes
// emitted before, so the last one and any 0xFF bytes after it are held back until it's known.
u32 StateEncoder::shift_low(u32 low)
{
    if (low < 0xFF000000 || carry_) {
        u8 held = cache_;
        do {
            if (output_size_ == sizeof(model.buffer)) {
                flush();
            }
            model.buffer[output_size_++] = held + carry_;
            held = 0xFF;
        } while (--cache_size_ != 0);
        cache_ = (u8)(low >> 24);
        carry_ = false;
    }
    cache_size_++;
    return (low & 0x00FFFFFF) << 8;
}

void StateEncoder::flush()
{
    writer_.write({as_byte_ptr(model.buffer), output_size_});
    output_size_ = 0;
}

//
// decoder
//

StateDecoder::StateDecoder(Reader& reader, u32 size)
    : reader_(reader)
    , remaining_(size)
{
    if (state_codec_raw) {
        return;
    }
    reset_model();
    // the encoder's first byte is always 0
    for (u32 i = 0; i < 5; i++) {
        code_ = (code_ << 8) | next_byte();
    }
}

void StateDecoder::read(Span<byte> out)
{
    if (state_codec_raw) {
        reader_.read(out);
        remaining_ -= (u32)out.size();
        return;
    }
    Coder c = {code_, range_};
    for (byte& value : out) {
        if (match_remaining_ == 0) {
            if (decode_bit(c, model.is_match[model.after_match]) == 0) {
                u8 literal = (u8)decode_tree<8>(c, model.literal);
                model.window[pos_++ % WINDOW] = literal;
                model.after_match = false;
                value = (byte)literal;
                continue;
            }
            match_offset_ = decode_tree<OFFSET_BITS>(c, model.offset) + 1;
            u32 bits = 0;
            while (bits < LENGTH_CLASSES && decode_bit(c, model.length_class[bits]) != 0) {
                bits++;
            }
            failed_ |= bits == LENGTH_CLASSES;
            u32 length = 1;
            for (u32 i = 0; i < bits; i++) {
                length = (length << 1) | decode_direct_bit(c);
            }
            match_remaining_ = length + 1;
            model.after_match = true;
        }
        u8 copied = model.window[(pos_ - match_offset_) % WINDOW];
        model.window[pos_++ % WINDOW] = copied;
        match_remaining_--;
        value = (byte)copied;
    }
    code_ = c.code;
    range_ = c.range;
}

template <u32 BITS>
MITE_ALWAYS_INLINE u32 StateDecoder::decode_tree(Coder& c, u16* probs)
{
    u32 node = 1;
    do {
        node = node * 2 + decode_bit(c, probs[node]);
    } while (node < (1u << BITS));
    return node - (1u << BITS);
}

MITE_ALWAYS_INLINE u32 StateDecoder::decode_bit(Coder& c, u16& prob)
{
    u32 bound = (c.range >> PROB_BITS) * prob;
    u32 bit;
    if (c.code < bound) {
        c.range = bound;
        bit = 0;
    } else {
        c.code -= bound;
        c.range -= bound;
        bit = 1;
    }
    adapt(prob, bit);
    normalize(c);
    return bit;
}

MITE_ALWAYS_INLINE u32 StateDecoder::decode_direct_bit(Coder& c)
{
    c.range >>= 1;
    u32 bit = c.code >= c.range;
    if (bit != 0) {
        c.code -= c.range;
    }
    normalize(c);
    return bit;
}

MITE_ALWAYS_INLINE void StateDecoder::normalize(Coder& c)
{
    while (c.range < TOP) {
        c.range <<= 8;
        c.code = (c.code << 8) | next_byte();
    }
}

u8 StateDecoder::next_byte()
{
    if (input_pos_ == input_size_) {
        if (remaining_ == 0) {
            failed_ = true;
            return 0;
        }
        input_size_ = (u8)min<u32>(remaining_, sizeof(model.buffer));
        input_pos_ = 0;
        remaining_ -= input_size_;
        reader_.read({as_byte_ptr(model.buffer), input_size_});
    }
    return model.buffer[input_pos_++];
}

} // namespace mite
