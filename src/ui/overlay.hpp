#pragma once

#include <base/common.hpp>
#include <base/min_max.hpp>
#include <ui/font_glyphs.hpp>
#include <iterator>
#include <string_view>

namespace mite {

// The in-game menus' layer, which the output composites over the frame buffer without touching it: a
// grid of 6x10 cells over the picture, each a glyph in a color ramp or empty, and a brightness for the
// game's colors in each row of cells.
inline constexpr u32 OVERLAY_COLUMNS = 42;
inline constexpr u32 OVERLAY_ROWS = 24;
inline constexpr u32 CELL_WIDTH = 6;
inline constexpr u32 CELL_HEIGHT = 10;
// pixels left of the first column
inline constexpr u32 OVERLAY_LEFT = (256 - OVERLAY_COLUMNS * CELL_WIDTH) / 2;

// A glyph pixel's level, from the font (FONT)
enum GlyphLevel : u8
{
    LEVEL_CLEAR, // see-through
    LEVEL_SPARE, // unused, drawn as the shadow
    LEVEL_SHADOW,
    LEVEL_TEXT, // shaded by the ramp
};

enum Ramp : u8
{
    RAMP_TEXT, // gray
    RAMP_ACCENT, // amber, for the selection
    RAMP_DIM, // dim gray, for tips and empty slots
    OVERLAY_RAMPS, // the overlay's
    RAMP_ERROR = OVERLAY_RAMPS, // red, for Home's errors and warnings
    RAMPS,
};

struct OverlayCell final
{
    u8 glyph; // in FONT, 0 for an empty cell
    Ramp ramp;
};
static_assert(sizeof(OverlayCell) == 2 && FONT_GLYPHS <= 256);

// The game's brightness, in 128ths
inline constexpr u8 BRIGHTNESS_FULL = 128;
inline constexpr u8 BRIGHTNESS_BEHIND_MENU = 96;
inline constexpr u8 BRIGHTNESS_BAND = 26;

struct Overlay final
{
    OverlayCell cells[OVERLAY_ROWS][OVERLAY_COLUMNS];
    u8 brightness[OVERLAY_ROWS]; // by row of cells
    bool shown; // else the output shows the picture as it is
};

extern Overlay overlay;

// The text's colors (0xRRGGBB) by ramp and glyph row, from the top of the glyph (cell row 2) down
inline constexpr u32 RAMP_COLORS[RAMPS][5] = {
    {0xF4F4F8, 0xE2E2E8, 0xCCCCD4, 0xB4B4BE, 0x9C9CA8},
    {0xFFE498, 0xFFCC64, 0xF2B040, 0xDA942C, 0xBC781C},
    {0x9C9CA6, 0x90909A, 0x82828C, 0x747480, 0x66666F},
    {0xFF8A70, 0xFF7658, 0xFA6444, 0xEE5238, 0xDC4630},
};
inline constexpr u32 SHADOW_COLOR = 0x06060A;

// A character's glyph, in capitals: 0 (empty) for the space, and a block for the characters the font
// lacks
MITE_ALWAYS_INLINE u8 font_glyph(char character)
{
    u32 c = (u8)character;
    c -= ('a' <= c && c <= 'z') ? 'a' - 'A' : 0;
    return (' ' <= c && c <= '_') ? FONT_CHARACTERS[c - ' '] : GLYPH_UNKNOWN;
}

// The icon that a text character stands for (TEXT_ICON_*), or null
MITE_ALWAYS_INLINE constexpr const FontIcon* font_icon(char character)
{
    u32 c = (u8)character;
    return 1 <= c && c <= std::size(FONT_ICONS) ? &FONT_ICONS[c - 1] : nullptr;
}

// The cells that a text character spans: an icon's, else one
MITE_ALWAYS_INLINE constexpr u32 character_cells(char character)
{
    const FontIcon* icon = font_icon(character);
    return icon != nullptr ? icon->cells : 1;
}

// The glyph in a cell of a text character
MITE_ALWAYS_INLINE u8 character_glyph(char character, u32 cell)
{
    const FontIcon* icon = font_icon(character);
    return icon != nullptr ? icon->glyphs[cell] : font_glyph(character);
}

// The cells that a text spans, with its icons
constexpr u32 text_cells(std::string_view text)
{
    u32 cells = 0;
    for (char character : text) {
        cells += character_cells(character);
    }
    return cells;
}

// The index in RAMP_COLORS of row y of a glyph
MITE_ALWAYS_INLINE u32 ramp_shade(u32 y)
{
    return clamp(y, (u32)2, (u32)6) - 2;
}

// The color of a pixel's level, not clear, in row y of a glyph
MITE_ALWAYS_INLINE u32 overlay_color(Ramp ramp, GlyphLevel level, u32 y)
{
    return level == LEVEL_TEXT ? RAMP_COLORS[ramp][ramp_shade(y)] : SHADOW_COLOR;
}

// Calls draw(x, level, ramp) for each pixel of line y that the overlay's glyphs draw
template <typename Draw>
MITE_ALWAYS_INLINE void overlay_line(const Overlay& overlay, u32 y, Draw&& draw)
{
    u32 glyph_y = y % CELL_HEIGHT;
    u32 left = OVERLAY_LEFT;
    for (const OverlayCell& cell : overlay.cells[y / CELL_HEIGHT]) {
        for (u32 x = 0, levels = FONT[cell.glyph][glyph_y]; levels != 0; x++, levels >>= 2) {
            if ((levels & 3) != LEVEL_CLEAR) {
                draw(left + x, (GlyphLevel)(levels & 3), cell.ramp);
            }
        }
        left += CELL_WIDTH;
    }
}

// A color (0xRRGGBB) at a brightness
MITE_ALWAYS_INLINE u32 dim_color(u32 rgb, u32 brightness)
{
    u32 r = (rgb >> 16) & 0xFF, g = (rgb >> 8) & 0xFF, b = rgb & 0xFF;
    return (((r * brightness) >> 7) << 16) | (((g * brightness) >> 7) << 8) | ((b * brightness) >> 7);
}

// Empties every cell, at full brightness.
void overlay_clear();

// Text from a cell rightwards, in capitals, with icons (TEXT_ICON_*, which span several cells)
void overlay_text(u32 column, u32 row, const char* text, Ramp ramp);

// A hint: text in the dim ramp, with its icons brighter
void overlay_hint(u32 column, u32 row, const char* text);

} // namespace mite
