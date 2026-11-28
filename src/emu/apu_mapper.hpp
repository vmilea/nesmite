#pragma once

#include <base/span.hpp>
#include <emu/common.hpp>
#include <cstdint>

namespace mite {

// Expansion audio: the cart's sound, mixed linearly after the APU's channels. Levels are in the
// units of the APU's squares (SQUARE_WEIGHT per volume step, see apu_square.hpp), and the mix
// makes them about 1.4 times as loud as the APU's. Changes must be recorded in time order, as the
// APU's channels do: catch a channel up with its old settings before changing them.
MITE_MAPPER_API void apu_add_expansion_delta(u32 time, s32 delta);

// For a synth that makes the output's samples rather than level changes at given times: the entries
// of the samples completed by time and not given out yet, all 0, to store the changes of its level
// in, in 1/65536 of a level. It must be the cart's only sound, and catch up with the same rule.
MITE_MAPPER_API Span<s32> apu_expansion_samples(u32 time);

// The output's cycles per sample (Q16), which changes at most at a drain.
MITE_MAPPER_API u32 apu_cycles_per_sample();

} // namespace mite
