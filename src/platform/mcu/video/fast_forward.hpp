#pragma once

#include <base/common.hpp>

namespace mite {

// Fast-forwarding, NES frames take evenly spaced turns as the output runs, the speed coming first:
// every speed-th frame is shown, for even motion, unless the emulator is running late, when it skips
// pictures to save their drawing (down to about every other output frame). A frame to show waits for
// the rows where it neither catches up with the output (still showing the last one) nor falls behind
// it (once it starts showing this one), and the turns follow it, so that any start settles on the
// same rhythm.
class FastForwardTurns final
{
public:
    u32 uneven_frames = 0; // shown after other than speed frames

    // Waits for the next frame's turn. Returns whether to show it, given how long the last one took,
    // its lead to its first scanline, and whether it was hidden.
    bool show_frame(u32 last_cycles, u32 lead_cycles, bool last_hidden, u32 speed);

    // After a change of speed or a pause: the first frame hidden, starting at once, as the audio queue
    // wouldn't outlast its turn
    void restart(u32 line_count, u32 speed);

private:
    u32 next_turn_ = 0; // output_line_count() from which the next frame may start
    u32 frames_since_shown_ = 0; // including the one that was
    s32 shown_lines_ = 0; // how long the last frame shown took
};

} // namespace mite
