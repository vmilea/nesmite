#include <platform/pc/sdl/audio.hpp>
#include <base/log.hpp>
#include <base/min_max.hpp>
#include <emu/emu.hpp>
#include <platform/common/audio/time_stretch.hpp>
#include <SDL3/SDL.h>
#include <vector>

namespace mite {

static constexpr int AUDIO_RATE = 48000;

struct Audio final
{
    SDL_AudioStream* stream = nullptr;
    double speed = 1; // of the samples to drain next: the frame's speed when their rate was set
    double rate_adjustment = 0;
    TimeStretch stretch; // fast-forwarded samples, to keep their pitch
    std::vector<s16> stretched;
    bool stretching = false; // stretch holds the last samples
    u32 volume = 100; // percent
};

static Audio audio;

void sdl_audio_open()
{
    SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, "256");
    static constexpr SDL_AudioSpec AUDIO_SPEC = {SDL_AUDIO_S16, 1, AUDIO_RATE};
    if (SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        audio.stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &AUDIO_SPEC, nullptr, nullptr);
    }
    if (audio.stream == nullptr || !SDL_ResumeAudioStreamDevice(audio.stream)) {
        MITE_LOGW("Audio disabled: %s", SDL_GetError());
        if (audio.stream != nullptr) {
            SDL_DestroyAudioStream(audio.stream);
            audio.stream = nullptr;
        }
    }
}

void sdl_audio_close()
{
    if (audio.stream != nullptr) {
        SDL_DestroyAudioStream(audio.stream);
    }
}

void sdl_audio_set_volume(u32 percent)
{
    if (audio.stream != nullptr && percent != audio.volume && SDL_SetAudioStreamGain(audio.stream, (float)percent / 100)) {
        audio.volume = percent;
    }
}

void sdl_audio_drain(double frame_speed, bool playing)
{
    // NTSC CPU clock: 236.25 / 11 / 12 MHz
    static constexpr u32 CYCLES_PER_SAMPLE_Q16 = (u32)((19687500ull << 16) / (11 * AUDIO_RATE));
    // a frame, a device block and a margin (25 ms, doubled for half speed's longer frames)
    static constexpr int MAX_TARGET_QUEUED = AUDIO_RATE / 20;
    // the nudge grows with the distance from the target, up to 0.25% at 10 ms
    static constexpr double MAX_RATE_ADJUSTMENT = 0.0025;
    static constexpr int MAX_ADJUSTMENT_DISTANCE = AUDIO_RATE / 100;
    static constexpr s16 SILENCE[MAX_TARGET_QUEUED] = {};

    // takes effect at this drain, for the next frame's samples: played at the speed when slowed,
    // stretched when fast-forwarded
    double rate = CYCLES_PER_SAMPLE_Q16 * min(frame_speed, 1.0) * (1 + audio.rate_adjustment);
    emu_set_audio_rate((u32)rate);
    Span<const s16> samples = emu_audio_samples();
    double speed = audio.speed;
    audio.speed = frame_speed;
    audio.rate_adjustment = 0;
    bool stretching = audio.stretching;
    audio.stretching = false;
    if (audio.stream == nullptr || !playing) {
        return;
    }
    if (speed > 1) {
        if (!stretching) {
            audio.stretch.reset();
        }
        audio.stretching = true;
        for (size_t i = 0; i < samples.size(); i += TimeStretch::MAX_PUSH) {
            audio.stretch.push(samples.sub(i, min(samples.size() - i, (size_t)TimeStretch::MAX_PUSH)));
        }
        // as the queue needs them, up to about the target
        audio.stretched.clear();
        int queued = SDL_GetAudioStreamQueued(audio.stream) / (int)sizeof(s16);
        while (audio.stretch.ready() && queued + (int)audio.stretched.size() + (int)TimeStretch::HALF / 2 < MAX_TARGET_QUEUED / 2) {
            auto piece = audio.stretch.next_piece();
            audio.stretched.insert(audio.stretched.end(), piece.begin(), piece.end());
        }
        samples = audio.stretched;
    }

    int target_queued = frame_speed < 1 ? MAX_TARGET_QUEUED : MAX_TARGET_QUEUED / 2;
    int queued = SDL_GetAudioStreamQueued(audio.stream) / (int)sizeof(s16);
    int count = (int)samples.size();
    // ran dry (also at startup and after uncapped or muted play) or too full to nudge back: restart
    // at the target
    if (queued <= 0 || queued + count > target_queued + MAX_ADJUSTMENT_DISTANCE) {
        SDL_ClearAudioStream(audio.stream);
        queued = max(target_queued - count, 0);
        SDL_PutAudioStreamData(audio.stream, SILENCE, queued * (int)sizeof(s16));
    }
    SDL_PutAudioStreamData(audio.stream, samples.begin(), count * (int)sizeof(s16));
    queued += count;
    double distance = (double)(queued - target_queued) / MAX_ADJUSTMENT_DISTANCE;
    audio.rate_adjustment = MAX_RATE_ADJUSTMENT * clamp(distance, -1.0, 1.0);
}

} // namespace mite
