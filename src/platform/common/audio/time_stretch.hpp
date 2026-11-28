#pragma once

#include <base/common.hpp>
#include <base/span.hpp>
#include <cstdint>

namespace mite {

// Speeds up sound without changing its pitch, for fast-forwarding (WSOLA): pieces of 21 ms, faded
// in and out over each other by half, are taken from the latest input as the caller needs them, each
// moved by up to 5 ms to best match the natural continuation of the one before. The input between
// two pieces sets the speed.
class TimeStretch final
{
public:
    static constexpr u32 MAX_PUSH = 256; // per push()
    static constexpr u32 HALF = 512; // of a piece, the output per piece
    static constexpr u32 SHIFT = 256; // the most a piece moves either way
    static constexpr u32 REGION = 2 * SHIFT + 2 * HALF; // where a piece may come from, its input

    // Starts over: the output picks up from the next input.
    void reset();

    // Whether nothing was pushed since reset()
    bool idle() const
    {
        return count_ == 0;
    }

    // Whether there's enough input for a piece
    bool ready() const
    {
        return count_ >= REGION;
    }

    // The last piece's second half, which picks up where the output left off and the next piece would
    // fade out, for sound going on unstretched. Empty before the first piece.
    Span<const s16> tail() const
    {
        return started_ ? Span<const s16>(tail_, HALF) : Span<const s16>();
    }

    // Takes up to MAX_PUSH samples, of which the latest REGION are kept for the next piece.
    void push(Span<const s16> input);

    // A piece of output, once ready(), valid until the next call.
    Span<const s16> next_piece();

private:
    static constexpr u32 DECIMATION = 8; // of the coarse search's copies, a power of 2
    static constexpr u32 FINE = 256; // samples compared by the fine search
    static constexpr u32 CAPACITY = REGION + 2 * MAX_PUSH; // room to move the input only now and then

    // the sound before the first piece ended where the input starts
    void continue_input();

    u32 count_ = 0; // in buffer_
    bool started_ = false; // tail_ is set
    // Word-aligned for the searches, which may compare odd offsets with the templates shifted by a
    // sample (with 7 zeros after), see SHIFTED_TEMPLATES
    alignas(4) s16 buffer_[CAPACITY];
    s16 tail_[HALF] = {}; // the last piece's second half
    s16 output_[HALF];
    // next_piece()'s templates of tail_ and copy of the region, scaled
    alignas(4) s16 fine_[FINE];
    alignas(4) s16 fine_odd_[FINE + 8];
    alignas(4) s16 coarse_[HALF / DECIMATION];
    alignas(4) s16 coarse_odd_[HALF / DECIMATION + 8];
    alignas(4) s16 region_[(REGION - HALF) / DECIMATION + 8];
};

} // namespace mite
