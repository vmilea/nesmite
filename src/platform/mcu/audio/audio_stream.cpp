#include <platform/mcu/audio/audio_stream.hpp>
#include <platform/common/audio/time_stretch.hpp>
#include <platform/mcu/audio/audio_queue.hpp>

namespace mite {

// The queue's level at which it takes the next stretched piece, the output's clock thus timing them:
// high enough to outlast the longest stretch of emulation between checks, low enough to leave room
// for the piece
static constexpr u32 FAST_FORWARD_AUDIO_LOW = 320;
// The queue's level, past the wait for the first stretched piece, from which it's stretched
static constexpr u32 FAST_FORWARD_AUDIO_START = 256;

static TimeStretch stretch;

void audio_stream_refill()
{
    if (stretch.ready() && audio_queue_level() <= FAST_FORWARD_AUDIO_LOW) {
        audio_queue_push(stretch.next_piece());
    }
}

void audio_stream_queue(Span<const s16> samples, u32 speed)
{
    // unstretched for now while the queue can't cover the wait for the first piece
    if (speed > 1 && (!stretch.idle() || audio_queue_level() + (u32)samples.size() > TimeStretch::REGION / speed + FAST_FORWARD_AUDIO_START)) {
        stretch.push(samples);
        audio_stream_refill();
    } else if (!samples.is_empty()) {
        audio_queue_push(samples);
    }
}

bool audio_stream_ready()
{
    return stretch.ready();
}

void audio_stream_set_speed(u32 from, u32 to)
{
    if (from <= 1) {
        stretch.reset();
    } else if (to <= 1) {
        // what fits of it: the first frame at a lower speed may wait for the output
        audio_queue_push(stretch.tail());
    }
}

} // namespace mite
