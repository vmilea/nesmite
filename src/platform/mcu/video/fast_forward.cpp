#include <platform/mcu/video/fast_forward.hpp>
#include <base/min_max.hpp>
#include <platform/mcu/audio/audio_stream.hpp>
#include <platform/mcu/chip.hpp>
#include <platform/mcu/video/output.hpp>

namespace mite {

bool FastForwardTurns::show_frame(u32 last_cycles, u32 lead_cycles, bool last_hidden, u32 speed)
{
    const OutputTiming& t = output_timing();
    // How late (in output lines) a frame may start and still be shown: further behind, frames stay
    // hidden until the emulator has caught up. And how far behind it can fall, so that it doesn't race
    // after a long frame.
    s32 late_shown = (s32)t.frame_lines / 4;
    s32 max_late = (s32)t.frame_lines;
    if (!last_hidden) {
        shown_lines_ = (s32)(last_cycles / t.line_cycles);
    }
    // The first scanline's lead padded by a quarter, along with the two lines core 1 encodes ahead
    s32 close = (s32)(t.frame_lines - lead_cycles * 5 / (4 * t.line_cycles) - 2);
    s32 open = min((s32)t.picture_lines() - shown_lines_, close);
    bool show = false;
    for (;; wait_for_event()) {
        audio_stream_refill();
        u32 lines = output_line_count();
        s32 late = (s32)(lines - next_turn_);
        if (late < 0) {
            continue;
        }
        s32 row = (s32)output_row_at(lines);
        bool due = frames_since_shown_ >= speed && (late <= late_shown || frames_since_shown_ >= 2u * speed);
        bool free = output_next_frame_free();
        // Not before the audio is stretched: until then, only the frames feed the queue.
        if (due && free && row < open && audio_stream_ready()) {
            next_turn_ = lines; // waiting by choice isn't running late
            continue;
        }
        show = due && free && open <= row && row <= close;
        if (late > max_late) {
            next_turn_ = lines - max_late;
        }
        break;
    }
    uneven_frames += show && frames_since_shown_ != speed ? 1 : 0;
    frames_since_shown_ = show ? 1 : frames_since_shown_ + 1;
    next_turn_ += t.frame_lines / speed;
    return show;
}

void FastForwardTurns::restart(u32 line_count, u32 speed)
{
    next_turn_ = line_count;
    frames_since_shown_ = speed - 1u;
}

} // namespace mite
