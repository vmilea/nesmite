#pragma once

#include <base/common.hpp>
#include <base/span.hpp>

namespace mite {

// Core 0's way into the audio queue, by speed: as it comes at up to 1x, stretched to keep its pitch
// when fast-forwarding. A speed is NES frames per output frame, 0 for half.

// Hands samples to the output.
void audio_stream_queue(Span<const s16> samples, u32 speed);

// Fast-forwarding, whenever the emulator comes by: a stretched piece, if the queue has run low
void audio_stream_refill();

// Whether there's enough stretched input for a piece
bool audio_stream_ready();

// Before the speed changes
void audio_stream_set_speed(u32 from, u32 to);

} // namespace mite
