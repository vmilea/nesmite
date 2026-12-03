#pragma once

#include <platform/mcu/audio/audio_queue.hpp>
#include <ui/settings.hpp>
#include <atomic>

namespace mite {

// The output playing the audio queue (audio_queue.hpp): HDMI, in its data islands, or I2S or PWM.
// Once dry, an output holds its level until the queue is back at its target.

struct AudioOutputState final
{
    volatile s32 gain; // times 65536
    u32 underruns;
    std::atomic<AudioOutput> playing; // HDMI until selected
};

extern AudioOutputState audio_output;

// Once per frame, on core 0, with the video output running. The queue keeps its samples. Returns false
// if the output's DAC didn't answer: the output then plays on, silent, until another is selected.
// While a TLV320 codec plays, it also checks whether headphones are plugged in.
bool audio_output_select(AudioOutput output);

// From the video output's line IRQ, at most about 64 us apart: feeds I2S or PWM, if playing.
void audio_output_feed();

// On core 0 while core 1 restarts its output, repeatedly: I2S repeats its last sample, so that the DAC
// keeps its clocks and a codec its setup. The PWM DMA repeats its ring meanwhile.
void audio_output_hold();

// Once core 1 runs its output at another timing: I2S and PWM follow its rate.
void audio_output_timing_changed();

// Whether the HDMI islands carry the audio
MITE_ALWAYS_INLINE bool hdmi_audio_playing()
{
    return !(MITE_FEATURE_AUDIO_I2S || MITE_FEATURE_AUDIO_PWM) || audio_output.playing.load(std::memory_order_relaxed) == AUDIO_OUTPUT_HDMI;
}

} // namespace mite
