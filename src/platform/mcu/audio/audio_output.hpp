#pragma once

#include <base/common.hpp>

namespace mite {

// An audio output apart from the video output, chosen at build time (MITE_AUDIO_OUTPUT): audio_<kind>.cpp
// implements this over the audio queue (audio_queue.hpp), and the video output runs it
// on core 1. The HDMI output's own audio, in its islands, doesn't use this.

// On core 1, before the signal starts.
void audio_output_start();

// On core 1, once the signal stops, before audio_output_start() again.
void audio_output_stop();

// From the video output's line IRQ, at most about 64 us apart: takes samples from the queue. After it
// has run dry, until it's back at the target, an output should hold its level.
void audio_output_feed();

} // namespace mite
