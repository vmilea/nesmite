#pragma once

#include <base/mem.hpp>
#include <base/min_max.hpp>
#include <emu/palette.hpp>
#include <platform/mcu/chip.hpp>
#include <platform/mcu/video/output_common.hpp>
#include <cstring>

namespace mite {

// Core 1's work before a line becomes a signal, the same for each output and inlined into it: include
// after `output`, which has colors_key and unpacked_pixels, set_line_color(i, rgb) and
// set_line_nes_color(i, emphasis, color, brightness).

// y / CELL_HEIGHT, for the same reason
static constexpr u32 cell_row(u32 y)
{
    return (y * 205) >> 11;
}
static_assert([] {
    for (u32 y = 0; y < 240; y++) {
        if (cell_row(y) != y / CELL_HEIGHT) {
            return false;
        }
    }
    return true;
}());

// Rebuilds the color tables for the colors that changed (all of them with the emphasis or the tone). Each
// is read once into the key, which then matches the tables even if core 0 writes the colors meanwhile.
static void MITE_NEVER_INLINE MITE_CORE1_CODE update_line_colors(const ScanlineColors& colors, u32 tone)
{
    auto& key = output.colors_key;
    if (key.colors.emphasis != colors.emphasis || key.tone != tone) {
        key.colors.emphasis = colors.emphasis;
        key.tone = tone;
        mem_fill_aligned4(key.colors.colors, 0xFF); // no color
    }
    for (u32 i = 0; i < 32; i++) {
        if (key.colors.colors[i] == colors.colors[i]) {
            continue;
        }
        key.colors.colors[i] = colors.colors[i];
        set_line_nes_color(i, key.colors.emphasis, key.colors.colors[i], tone & 0xFF);
    }
}

// The glyph rows with pixels in some glyph
static constexpr u32 GLYPH_ROWS = [] {
    u32 rows = 0;
    for (const auto& glyph : FONT) {
        for (u32 y = 0; y < CELL_HEIGHT; y++) {
            rows |= glyph[y] != 0 ? 1u << y : 0;
        }
    }
    return rows;
}();

// Brings the color tables up to date for line y, and finds the overlay's cells over it.
static void MITE_NEVER_INLINE MITE_CORE1_CODE set_line(u32 y, FrameOverlay& f, LineCells& cells)
{
    auto& key = output.colors_key;
    u32 row = cell_row(y);
    u32 glyph_y = y - row * CELL_HEIGHT;
    const ScanlineColors& colors = screen.colors[screen.line_colors[y]];
    u32 tone = (f.shown ? overlay.brightness[row] : BRIGHTNESS_FULL) | (f.palette << 8);
    // compared a word at a time, as memcmp would be a call into core 0's code banks
    u32 changed = key.tone ^ tone;
    for (u32 offset = 0; offset < sizeof(ScanlineColors); offset += 4) {
        u32 a, b;
        memcpy(&a, reinterpret_cast<const u8*>(&key.colors) + offset, 4);
        memcpy(&b, reinterpret_cast<const u8*>(&colors) + offset, 4);
        changed |= a ^ b;
    }
    if (changed != 0) {
        update_line_colors(colors, tone);
    }
    cells.first = cells.end = 0;
    if (!f.shown || (GLYPH_ROWS >> glyph_y & 1) == 0) {
        return;
    }

    const OverlayCell* cells_row = overlay.cells[row];
    if (f.row != row) {
        f.row = row;
        f.first = OVERLAY_COLUMNS;
        f.end = 0;
        for (u32 column = 0; column < OVERLAY_COLUMNS; column++) {
            if (cells_row[column].glyph != 0) {
                f.first = min(f.first, column);
                f.end = column + 1;
            }
        }
    }
    if (f.first >= f.end) {
        return;
    }
    u32 shade = ramp_shade(glyph_y);
    if (key.shade != shade) {
        key.shade = shade;
        for (u32 ramp = 0; ramp < OVERLAY_RAMPS; ramp++) {
            set_line_color(SLOT_TEXT + ramp, RAMP_COLORS[ramp][shade]);
        }
    }
    cells = {cells_row, f.first, f.end, glyph_y};
}

// Unpacks line y and draws the overlay's cells over it, into unpacked_pixels.
MITE_ALWAYS_INLINE static void unpack_scanline(u32 y, const FrameOverlay& f, const LineCells& cells)
{
    auto& o = output;

    // unpacked as described in Scanline, 4 pixels at a time into a byte each, black where cropped
    u32* unpacked = o.unpacked_pixels;
    if (f.crop != CROP_OFF && (y < OVERSCAN || y >= NES_HEIGHT - OVERSCAN)) {
        // in chunks, which stay inline (a memset would be a call into core 0's code banks)
#pragma GCC unroll 1
        for (u32 i = 0; i < NES_WIDTH / 4; i += 8) {
            mem_fill_aligned4(*reinterpret_cast<u32(*)[8]>(unpacked + i), SLOT_BLACK * 4);
        }
    } else {
        const u32* pixels = screen.lines[y].pixels;
#ifdef __ARM_ARCH_6M__
        // GCC runs out of low registers, and shuffles them through high ones.
        {
            const u32* group = pixels;
            const u32* end = pixels + NES_WIDTH / 32 * 5;
#define MITE_UNPACK(word) "ldr r1, [%[group], #" #word "*4]\n\t"      \
                          "lsls r0, r1, #2\n\tands r0, %[nibble]\n\t" \
                          "lsls r2, r3, #6\n\tands r2, %[high]\n\t"   \
                          "orrs r0, r2\n\t"                           \
                          "lsrs r1, r1, #2\n\tands r1, %[nibble]\n\t" \
                          "lsls r2, r3, #5\n\tands r2, %[high]\n\t"   \
                          "orrs r1, r2\n\t"                           \
                          "lsrs r3, r3, #2\n\tstmia %[out]!, {r0, r1}\n\t"
            // clang-format off
            asm volatile(".syntax unified\n\t"
                         "1:\n\t"
                         "ldr r3, [%[group], #16]\n\t"
                         MITE_UNPACK(0) MITE_UNPACK(1) MITE_UNPACK(2) MITE_UNPACK(3)
                         "adds %[group], #20\n\t"
                         "cmp %[group], %[end]\n\t"
                         "bne 1b\n\t"
                         ".syntax divided"
                : [group] "+&l"(group), [out] "+&l"(unpacked)
                : [nibble] "l"(0x3C3C3C3C), [high] "l"(0x40404040), [end] "h"(end)
                : "r0", "r1", "r2", "r3", "cc", "memory");
            // clang-format on
#undef MITE_UNPACK
        }
#else
        for (const u32* group = pixels; group != pixels + NES_WIDTH / 32 * 5; group += 5) {
#pragma GCC unroll 8
            for (u32 run = 0; run < 8; run++) {
                u32 nibbles = (run & 1) ? group[run >> 1] >> 2 : group[run >> 1] << 2;
                *unpacked++ = (nibbles & 0x3C3C3C3C) | (((group[4] >> run) << 6) & 0x40404040);
            }
        }
#endif
        if (f.crop == CROP_ALL_SIDES) {
            for (u32 i = 0; i < OVERSCAN / 4; i++) {
                o.unpacked_pixels[i] = BLACK_PIXELS;
                o.unpacked_pixels[NES_WIDTH / 4 - 1 - i] = BLACK_PIXELS;
            }
        }
    }
    if (cells.first < cells.end) {
        // the glyphs' row glyph_y, by glyph
        const u16* font_row = FONT[0] + cells.glyph_y;
        u8* out = reinterpret_cast<u8*>(o.unpacked_pixels) + OVERLAY_LEFT + cells.first * CELL_WIDTH;
        const OverlayCell* end = cells.row + cells.end;
        for (const OverlayCell* cell = cells.row + cells.first; cell != end; cell++, out += CELL_WIDTH) {
            u32 levels = font_row[cell->glyph * CELL_HEIGHT];
            if (levels == 0) {
                continue;
            }
            // a drawn pixel's offset, by level in bytes 1-3 (LEVEL_CLEAR leaves the pixel)
            static_assert(LEVEL_CLEAR == 0 && LEVEL_TEXT == 3);
            u32 level_offsets = (SLOT_SHADOW * 4 * 0x0101 << 8) | ((SLOT_TEXT + cell->ramp) * 4 << 24);
#pragma GCC unroll CELL_WIDTH
            for (u32 x = 0; x < CELL_WIDTH; x++) {
                u32 shift = (levels >> (2 * x) << 3) & 0x18;
                if (shift != 0) {
                    out[x] = (u8)(level_offsets >> shift);
                }
            }
        }
    }
}

} // namespace mite
