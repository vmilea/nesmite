#pragma once

#include <base/common.hpp>
#include <emu/frontend_emu.hpp>
#include <ui/settings.hpp>

namespace mite {

struct Overlay;
struct Settings;
class Home;

// The frame as the emulator draws it, palette indices and each scanline's colors, as on the board: it
// can be shown again, with the overlay (e.g. a menu over the paused game).
class FrameBuffer final
{
public:
    // frontend_get_scanline()
    Scanline& begin_scanline(u8 y)
    {
        if (y == 0) {
            sets_[0] = sets_[current_];
            current_ = 0;
        }
        y_ = y;
        line_sets_[y] = current_;
        return lines_[y];
    }

    // frontend_set_colors()
    void set_colors(const ScanlineColors& colors)
    {
        current_ = y_ + 1;
        sets_[current_] = colors;
        line_sets_[y_] = current_;
    }

    const Scanline& line(u8 y) const
    {
        return lines_[y];
    }

    // the same object for lines of the same set
    const ScanlineColors& line_colors(u8 y) const
    {
        return sets_[line_sets_[y]];
    }

    // Home's picture, drawn as the emulator draws a frame
    void draw_home(const Home& home, const Settings& settings);

    // To ARGB8888 pixels (256x240, 32-byte aligned), with the borders black if cropped (OVERSCAN), and
    // the overlay over them if shown
    void decode(u32* dst, const Overlay& overlay, CropMode crop) const;

private:
    Scanline lines_[240];
    // The frame's sets of colors: those passed while drawing line y at y + 1, and before at 0
    ScanlineColors sets_[241] = {};
    u8 line_sets_[240] = {};
    u8 current_ = 0; // the set in use
    u8 y_ = 0; // begun last
};

} // namespace mite
