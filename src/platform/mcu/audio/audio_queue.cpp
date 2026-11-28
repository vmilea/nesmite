#include <platform/mcu/audio/audio_queue.hpp>
#include <base/min_max.hpp>

namespace mite {

AudioQueue audio_queue;

void audio_queue_push(Span<const s16> samples)
{
    auto& q = audio_queue;
    u32 written = q.written.load(std::memory_order_relaxed);
    u32 space = AUDIO_QUEUE_SIZE - (written - q.read.load(std::memory_order_acquire));
    u32 count = min((u32)samples.size(), space);
    u32 start = written % AUDIO_QUEUE_SIZE;
    u32 first = min(count, AUDIO_QUEUE_SIZE - start); // up to the wrap
    // a loop, not memcpy: the variable-length copies would call into the bootrom on the M0+
    const s16* src = samples.begin();
    s16* dst = q.samples + start;
    for (u32 i = 0; i < first; i++) {
        *dst++ = *src++;
    }
    dst = q.samples;
    for (u32 i = first; i < count; i++) {
        *dst++ = *src++;
    }
    q.written.store(written + count, std::memory_order_release);
}

MITE_COLD void audio_queue_fade_out()
{
    static constexpr u32 SAMPLES = 512; // past the level the output starts playing at
    auto& q = audio_queue;
    u32 written = q.written.load(std::memory_order_relaxed);
    u32 end = written + min(SAMPLES, AUDIO_QUEUE_SIZE - (written - q.read.load(std::memory_order_acquire)));
    s32 last = q.samples[(written - 1) % AUDIO_QUEUE_SIZE];
    for (s32 i = 255; i >= 0 && written != end; i--) {
        q.samples[written++ % AUDIO_QUEUE_SIZE] = (s16)(last * i / 256);
    }
    for (; written != end; written++) {
        q.samples[written % AUDIO_QUEUE_SIZE] = 0;
    }
    q.written.store(end, std::memory_order_release);
}

u32 audio_queue_level()
{
    auto& q = audio_queue;
    return q.written.load(std::memory_order_relaxed) - q.read.load(std::memory_order_relaxed);
}

u32 audio_queue_rate()
{
    // a NES frame (29780.5 CPU cycles) per output frame
    static_assert(OUTPUT_AUDIO_RATE == (u32)((59561ull << 16) / (2 * SAMPLES_PER_FRAME)));
    s32 distance = clamp<s32>((s32)audio_queue_level() - audio_target(), -AUDIO_RANGE, AUDIO_RANGE);
    return (u32)((s32)OUTPUT_AUDIO_RATE + (s32)OUTPUT_AUDIO_RATE / 400 * distance / AUDIO_RANGE);
}

} // namespace mite
