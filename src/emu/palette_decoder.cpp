#include <emu/palette_decoder.hpp>
#include <base/assert.hpp>
#include <base/mem.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/frontend_emu.hpp>
#include <cstring>
#include <memory>

namespace mite {

static constexpr u16 DIRTY_KEY = 0xFFFF;

alignas(4) static MITE_HOT_BSS_ALONE u8 palette_map[32];
static MITE_HOT_BSS ScanlineColors colors; // as last passed to frontend_set_colors()
// What colors were made from: the palette mask (PPUMASK & 0xE1) of a drawn scanline, or 0x200 |
// emphasis << 6 | color of a filled one
static MITE_HOT_BSS u16 colors_key;

MITE_ALWAYS_INLINE static void set_colors(const ScanlineColors& new_colors, u16 key)
{
    colors_key = key;
    if (memcmp(&new_colors, &colors, sizeof(colors)) != 0) {
        colors = new_colors;
        frontend_set_colors(colors);
    }
}

// The PPUMASK emphasis bits as red, green, blue: a Dendy PPU swaps the first two, as a PAL one does
MITE_ALWAYS_INLINE static u32 emphasis_of(u8 ppu_mask)
{
    u32 emphasis = ppu_mask >> 5;
    return cart.dendy ? (emphasis & 4) | (emphasis & 1) << 1 | (emphasis >> 1 & 1) : emphasis;
}

MITE_NEVER_INLINE static void update_colors(u8 palette_mask)
{
    ScanlineColors new_colors;
    memcpy(new_colors.colors, palette_map, 32);
    u8 backdrop_color = palette_map[0];
    new_colors.colors[4] = backdrop_color;
    new_colors.colors[8] = backdrop_color;
    new_colors.colors[12] = backdrop_color;
    new_colors.colors[20] = backdrop_color;
    new_colors.colors[24] = backdrop_color;
    new_colors.colors[28] = backdrop_color;

    if (palette_mask & 0x01) {
        // grayscale
        for (u8 i = 0; i < 32; i++) {
            new_colors.colors[i] &= 0x30;
        }
    }
    new_colors.emphasis = emphasis_of(palette_mask);
    set_colors(new_colors, palette_mask);
}

MITE_COLD void palette_decoder_initialize()
{
    memset(&colors, 0xFF, sizeof(colors)); // none passed
    colors_key = DIRTY_KEY;
    memset(palette_map, 0, sizeof(palette_map));
}

MITE_NEVER_INLINE void palette_decoder_update_map(const u8 map[32])
{
    if (memcmp(map, palette_map, 32) == 0) {
        return;
    }

    memcpy(palette_map, map, 32);
    colors_key = DIRTY_KEY;
}

void palette_decoder_update_map(u8 index, u8 value)
{
    if (palette_map[index] == value) {
        return;
    }

    palette_map[index] = value;
    colors_key = DIRTY_KEY;
}

MITE_NEVER_INLINE void palette_decoder_fill(u8 src_index, Scanline* dst, u8 ppu_mask)
{
    // the color at src_index is drawn as-is, without normalizing the transparent entries (4 / 8 / 12 / 20 / 24 / 28)
    u8 color = palette_map[src_index] & ((ppu_mask & 0x01) ? 0x30 : 0x3F);
    u16 key = (u16)(0x200 | ((ppu_mask >> 5) << 6) | color);
    if (colors_key != key) {
        ScanlineColors new_colors;
        mem_fill_aligned4(new_colors.colors, color);
        new_colors.emphasis = emphasis_of(ppu_mask);
        set_colors(new_colors, key);
    }
    mem_zero_aligned4(dst->pixels);
}

MITE_NEVER_INLINE void palette_decoder_transform(const u8* src, Scanline* dst, u8 ppu_mask, bool sprites)
{
    u8 palette_mask = ppu_mask & 0xE1;
    if (colors_key != palette_mask) {
        update_colors(palette_mask);
    }
    pack_scanline(src, *dst, sprites);
}

MITE_NEVER_INLINE void pack_scanline(const u8* p_src, Scanline& dst, bool high)
{
    MITE_ASSERT(reinterpret_cast<uintptr_t>(p_src) % 4 == 0);
    auto src = std::assume_aligned<4>(p_src);
#ifdef MITE_MCU
    // packed as described in Scanline
    u32* out = dst.pixels;
    u32 words[8];
    if (high) {
        for (u32 group = 0; group < 8; group++, out += 5) {
            memcpy(words, src + group * 32, 32);
            u32 bit4 = 0;
            for (u32 k = 0; k < 8; k++) {
                u32 bits = words[k] & 0x10101010;
                bit4 |= (k < 4) ? bits >> (4 - k) : bits << (k - 4);
            }
            for (u32 n = 0; n < 4; n++) {
                out[n] = (words[2 * n] & 0x0F0F0F0F) | ((words[2 * n + 1] & 0x0F0F0F0F) << 4);
            }
            out[4] = bit4;
        }
    } else {
        for (u32 group = 0; group < 8; group++, out += 5) {
            memcpy(words, src + group * 32, 32);
            for (u32 n = 0; n < 4; n++) {
                out[n] = words[2 * n] | (words[2 * n + 1] << 4);
            }
            out[4] = 0;
        }
    }
#else
    memcpy(dst.pixels, src, sizeof(dst.pixels));
#endif
}

} // namespace mite
