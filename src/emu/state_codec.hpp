#pragma once

#include <base/common.hpp>
#include <emu/common.hpp>
#include <emu/emu.hpp>

namespace mite {

// Tests that save and load constantly skip the compression. What they save can only be read back
// the same way.
#ifdef MITE_MCU
inline constexpr bool state_codec_raw = false;
#else
inline bool state_codec_raw = false;
#endif

// Save state compression: LZ77 with a 32-byte window, whose literals, match offsets and lengths are
// coded by an adaptive binary range coder (as in LZMA). Both directions stream, and the encoder
// needs no lookahead: a match grows while any offset in the window still matches. The encoder and
// the decoder share a static model (~850 bytes), so only one may be in use at a time.
class StateEncoder final
{
public:
    MITE_COLD explicit StateEncoder(Writer& writer);

    MITE_COLD void write(Span<const byte> data);

    // ends the last match and flushes the range coder; call once after the final write
    MITE_COLD void finish();

private:
    // low and range, copied while coding a literal or match so that they stay in registers
    struct Coder final
    {
        u32 low;
        u32 range;
    };

    MITE_COLD void push(u8 value);
    MITE_COLD void end_match();
    MITE_COLD void encode_literal(u8 value);
    MITE_COLD void encode_match(u32 offset, u32 length);
    template <u32 BITS>
    void encode_tree(Coder& c, u16* probs, u32 value);
    void encode_bit(Coder& c, u16& prob, u32 bit);
    void encode_direct_bit(Coder& c, u32 bit);
    void normalize(Coder& c);
    MITE_COLD u32 shift_low(u32 low);
    MITE_COLD void flush();

    Writer& writer_;
    u32 low_ = 0;
    u32 range_ = 0xFFFFFFFF;
    u32 cache_size_ = 1;
    u8 cache_ = 0;
    bool carry_ = false; // low's 33rd bit
    u8 output_size_ = 0;
    u8 match_first_ = 0;
    u32 match_mask_ = 0; // bit o - 1: offset o matches the whole match so far
    u32 match_length_ = 0;
    u32 pos_ = 0;
    bool finished_ = false;

    MITE_NOT_COPYABLE(StateEncoder);
};

class StateDecoder final
{
public:
    // decodes size bytes of compressed input
    MITE_COLD StateDecoder(Reader& reader, u32 size);

    MITE_COLD void read(Span<byte> out);

    // the compressed input was well formed and consumed exactly
    bool succeeded() const
    {
        return !failed_ && remaining_ == 0 && input_pos_ == input_size_ && match_remaining_ == 0;
    }

private:
    // code and range, copied while decoding so that they stay in registers
    struct Coder final
    {
        u32 code;
        u32 range;
    };

    template <u32 BITS>
    u32 decode_tree(Coder& c, u16* probs);
    u32 decode_bit(Coder& c, u16& prob);
    u32 decode_direct_bit(Coder& c);
    void normalize(Coder& c);
    MITE_COLD u8 next_byte();

    Reader& reader_;
    u32 remaining_; // not yet read into the buffer
    u32 code_ = 0;
    u32 range_ = 0xFFFFFFFF;
    u8 input_pos_ = 0;
    u8 input_size_ = 0;
    u32 match_offset_ = 0;
    u32 match_remaining_ = 0;
    u32 pos_ = 0;
    bool failed_ = false;

    MITE_NOT_COPYABLE(StateDecoder);
};

} // namespace mite
