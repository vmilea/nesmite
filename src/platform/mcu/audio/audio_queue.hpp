#pragma once

#include <base/common.hpp>
#include <base/span.hpp>
#include <atomic>

namespace mite {

// The samples on their way from the emulator (core 0) to the audio output (core 1), and how full the
// queue is kept.

// Audio samples in an output frame
inline constexpr u32 SAMPLES_PER_FRAME = 800;
// a piece of fast-forwarded audio (512 samples, see TimeStretch) on top of the queue's low point
inline constexpr u32 AUDIO_QUEUE_SIZE = 1024;
static_assert((AUDIO_QUEUE_SIZE & (AUDIO_QUEUE_SIZE - 1)) == 0); // for the wrapping counts
// Queued samples, kept by nudging the emulator's audio rate, from which the output restarts after
// running dry. They cover the emulator's batches (up to 200 samples, see emu_mixed_audio_samples()) and
// how far ahead of the output it runs.
inline constexpr s32 AUDIO_TARGET = 264;
inline constexpr s32 AUDIO_TARGET_PER_MARGIN = 3; // samples output per NES line
inline constexpr s32 AUDIO_RANGE = 48; // from the target, for the largest nudge (0.25%)

// Samples from core 0 to core 1, counted since the start
struct AudioQueue final
{
    std::atomic<u32> written;
    std::atomic<u32> read;
    s16 samples[AUDIO_QUEUE_SIZE];
};

extern AudioQueue audio_queue;
extern std::atomic<u32> extra_margin; // lines of lead for the scanlines after the first, and of audio (read by core 1)

// The queue runs low over the extra lines, which make no sound, and while the emulator waits out its
// lead between pictures.
MITE_ALWAYS_INLINE s32 audio_target()
{
    return AUDIO_TARGET + (s32)extra_margin.load(std::memory_order_relaxed) * AUDIO_TARGET_PER_MARGIN;
}

// Queues samples for the output, dropping those that don't fit.
void audio_queue_push(Span<const s16> samples);

// Before the sound stops for a while (the menu, and Home after it): a short fade from the last sample queued to
// silence, then silence up to the target, which restarts the output if it ran dry. The outputs repeat
// their last sample while dry, from which a later jump to silence would click, and PWM would whine a
// fraction of a count off its middle. Silence also lets an I2S DAC mute itself.
void audio_queue_fade_out();

// Samples queued, not yet output
u32 audio_queue_level();

// The emulator's audio rate (emu_set_audio_rate()) of a NES frame per output frame (800 samples)
inline constexpr u32 OUTPUT_AUDIO_RATE = (u32)((59561ull << 16) / 1600);
// OUTPUT_AUDIO_RATE nudged to keep the queue at its target, from its level now. Call at the same point
// of each frame, with the samples up to it queued.
u32 audio_queue_rate();

// Times the audio ran dry while playing, since the output started
u32 audio_underruns();

// The output's gain, times 65536 (volume_gain())
void audio_output_set_gain(u32 gain);

} // namespace mite
