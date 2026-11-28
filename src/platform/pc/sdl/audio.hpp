#pragma once

#include <base/common.hpp>

namespace mite {

// The PC's sound: the timer (or VRR) paces the frames, and the audio follows, its rate nudged to keep
// the device's queue near a target.

// Without a sound device, runs silently.
void sdl_audio_open();
void sdl_audio_close();

// Takes the emulator's samples, each frame. frame_speed is that of the next frame, and without
// playing, the samples go nowhere.
void sdl_audio_drain(double frame_speed, bool playing);

// Times 65536 (volume_gain())
void sdl_audio_set_gain(u32 gain);

} // namespace mite
