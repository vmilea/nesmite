#include <platform/mcu/chip.hpp>
#include <platform/mcu/video/output_common.hpp>
#include <cstring>
#include <new>

namespace mite {

// How far core 0 may write ahead of the output, in scanline ids: OUTPUT_NEAR_LEAD, or a frame (each
// line once the output has shown it in the frame before)
static constexpr u32 FRAME_LEAD = 256;
// Extra lines per line of margin. They run between two frames' pictures, and the time banked by
// running ahead through the picture keeps the first scanline in time, on the slowest core too.
static constexpr u32 EXTRA_LINES_PER_MARGIN = 5;
Screen MITE_OUTPUT_BSS screen;
#if MITE_FEATURE_HDMI_720P
MITE_COLD_BSS Resolution output_resolution;
#endif
MITE_HOT_BSS std::atomic<u32> extra_margin;
static MITE_HOT_BSS u32 unfinished_lines;

// core 0's side of the screen: the id of y = 0 in the frame being written, its last scanline begun,
// and its sets of colors in use and next
static MITE_HOT_DATA u32 frame_base = -FRAME_LEAD;
static MITE_HOT_BSS u8 current_y;
static MITE_HOT_BSS u8 current_colors;
static MITE_HOT_DATA u8 next_colors = 1;

// The id of y = 0 in the frame core 1 shows next: unless it's between frames, it's too late for the
// one it shows.
static u32 next_frame_base()
{
    u32 next = screen.next.load(std::memory_order_acquire);
    return (next & 0xFF) == 0 ? next : (next | 0xFF) + 1;
}

// The output's row, counted from row 0 of frame_base's picture
static s32 output_row()
{
    const OutputTiming& t = output_timing();
    u32 next = screen.next.load(std::memory_order_acquire);
    s32 row = (s32)output_row_at(output_line_count());
    // Core 1 is about to take scanline next & 0xFF (0 for the next frame's first), around the row
    // that shows it: a row well past that is still in the frame before, at its end.
    s32 frame = (s32)(next - frame_base) >> 8;
    frame -= row - (s32)(next & 0xFF) * (s32)t.rows_per_line > (s32)t.frame_lines / 2 ? 1 : 0;
    return frame * (s32)t.frame_lines + row;
}

u32 output_row_at(u32 lines)
{
    // Read after lines, the frame's start can be a frame later, or a frame earlier between the IRQ's
    // two stores: counting lines wraps at no multiple of the frame's.
    s32 frame_lines = (s32)output_timing().frame_lines;
    s32 row = (s32)(lines - output_frame_line_count());
    return (u32)(row < 0 ? row + frame_lines : row >= frame_lines ? row - frame_lines
                                                                  : row);
}

MITE_COLD void output_init_screen()
{
    new (&screen) Screen();
    memset(screen.colors[0].colors, 0x0F, sizeof(screen.colors[0].colors)); // black
    screen.odd_frames_skip_dot.store(true, std::memory_order_relaxed);
}

MITE_NEVER_INLINE Scanline& output_begin_scanline(u8 y, OutputPacing pacing)
{
    if (y == 0) {
        // After the last frame written. At half speed, the output's frame in progress or next only
        // repeats the last one: a frame begun late in it shows after it, its lines catching up with
        // their rows.
        bool half = pacing == OUTPUT_PACING_HALF;
        u32 base = half ? (screen.next.load(std::memory_order_acquire) & ~(FRAME_LEAD - 1)) + FRAME_LEAD : next_frame_base();
        u32 after = frame_base + (half ? 2 : 1) * FRAME_LEAD;
        frame_base = (s32)(base - after) > 0 ? base : after;
        // the other half of the colors, starting with the current ones
        u8 first = current_colors < FRAME_COLORS ? FRAME_COLORS : 0;
        screen.colors[first] = screen.colors[current_colors];
        current_colors = first;
        next_colors = first + 1;
    }
    u32 next = screen.next.load(std::memory_order_acquire);
    u32 id = frame_base + y;
    u32 lead = pacing == OUTPUT_PACING_AHEAD ? FRAME_LEAD : OUTPUT_NEAR_LEAD;
    if (pacing == OUTPUT_PACING_NEAR && y != 0) {
        lead += extra_margin.load(std::memory_order_relaxed);
        // core 1 already took the previous line
        unfinished_lines += (s32)(next - id) >= 0 ? 1 : 0;
    }
    if (pacing == OUTPUT_PACING_HALF) {
        // once the output has taken this row of the two frames' pictures: from a few lines after the
        // frame before shows line y, to a few lines before this one does
        u32 row = OUTPUT_NEAR_LEAD + y + y * 15 / 16;
        id = row < NES_HEIGHT ? frame_base - FRAME_LEAD + row : frame_base + row - NES_HEIGHT;
        lead = 0;
    }
    while ((s32)(id - next) >= (s32)lead) {
        wait_for_event();
        next = screen.next.load(std::memory_order_acquire);
    }
    current_y = y;
    screen.line_colors[y] = current_colors;
    return screen.lines[y];
}

u32 output_unfinished_lines()
{
    return unfinished_lines;
}

void output_wait_near_line(u16 y, u32 lead)
{
    // as output_row() counts: lines 240-261 follow frame_base's picture, spread over its blank, as
    // does line 0 until begun
    static constexpr s32 NES_BLANK_LINES = 262 - NES_HEIGHT;
    const OutputTiming& t = output_timing();
    s32 rows_per_line = (s32)t.rows_per_line, picture_lines = (s32)t.picture_lines();
    s32 row = y < NES_HEIGHT ? (s32)y * rows_per_line : picture_lines + ((s32)y - (s32)NES_HEIGHT) * ((s32)t.frame_lines - picture_lines) / NES_BLANK_LINES;
    s32 target = row - (s32)lead * rows_per_line + (y < current_y ? (s32)t.frame_lines : 0);
    while (output_row() < target) {
        wait_for_event();
    }
}

void output_set_extra_lines(u32 lines)
{
    extra_margin.store(lines / EXTRA_LINES_PER_MARGIN, std::memory_order_relaxed);
}

void output_set_colors(const ScanlineColors& colors)
{
    if (next_colors % FRAME_COLORS == 0) {
        // Out of sets: the last one is reused once the output has taken the lines before (which show
        // the new colors if shown again before the next frame replaces them).
        u32 id = frame_base + current_y;
        while ((s32)(id - screen.next.load(std::memory_order_acquire)) > 0) {
            wait_for_event();
        }
        next_colors--;
    }
    screen.colors[next_colors] = colors;
    current_colors = next_colors++;
    screen.line_colors[current_y] = current_colors;
}

bool output_next_frame_free()
{
    return (s32)(next_frame_base() - frame_base) >= (s32)FRAME_LEAD;
}

MITE_COLD void output_wait_for_blank()
{
    // once it sends the blank's first line, core 1 being done with the picture (it takes the next
    // one's overlay and palette near the blank's end)
    u32 lines = output_line_count();
    u32 blank = lines - output_row_at(lines) + output_timing().picture_lines();
    blank += (s32)(blank - lines) <= 0 ? output_timing().frame_lines : 0;
    while ((s32)(output_line_count() - blank) < 0) {
        wait_for_event();
    }
}

MITE_COLD void output_wait_outside_lines(u32 first, u32 end)
{
    // core 1 reads line y's cells while next is y: the margin covers the changes, a few microseconds
    static constexpr u32 MARGIN = 2;
    while (true) {
        u32 y = screen.next.load(std::memory_order_acquire) % FRAME_LEAD;
        if (y + MARGIN < first || y >= end) {
            return;
        }
        wait_for_event();
    }
}

MITE_COLD void output_palette_changed()
{
    screen.palette_version.fetch_add(1, std::memory_order_release);
}

void output_set_odd_frames_skip_dot(bool skip)
{
    screen.odd_frames_skip_dot.store(skip, std::memory_order_relaxed);
}

MITE_COLD void output_set_picture(ScalingMode scaling, CropMode crop, ScanlineMode scanlines)
{
    screen.scaling.store(scaling, std::memory_order_relaxed);
    screen.crop.store(crop, std::memory_order_relaxed);
    screen.scanlines.store(scanlines, std::memory_order_relaxed);
}

} // namespace mite
