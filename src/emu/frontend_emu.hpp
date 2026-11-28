#pragma once

#include <base/span.hpp>
#include <emu/common.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// The colors of drawn scanlines, as palette RAM is laid out. The RGB value of a color is
// nes_color(emphasis, color) (emu/palette.hpp).
struct alignas(4) ScanlineColors final
{
    u8 colors[32]; // NES colors (0-63), or the UI's
    u32 emphasis; // red, green and blue as bits 0-2: PPUMASK bits 5-7, with red and green swapped on a Dendy
};

// A drawn scanline: each pixel is an index into its colors (0-31).
struct alignas(4) Scanline final
{
#ifdef MITE_MCU
    // Packed to 5 bits, as the frame buffer holds a whole frame. Each 32 pixels take 5 words: in word
    // n < 4, byte i holds pixel 8n + i in its low nibble and pixel 8n + 4 + i in its high one. In word
    // 4, bit k of byte i holds bit 4 of pixel 4k + i.
    u32 pixels[256 / 32 * 5];
#else
    u8 pixels[256];
#endif

    u8 pixel(u32 x) const
    {
#ifdef MITE_MCU
        const u32* group = pixels + (x >> 5) * 5;
        u32 n = (x >> 3) & 3, i = x & 3, high = (x >> 2) & 1;
        u32 low = (group[n] >> (8 * i + 4 * high)) & 0x0F;
        return (u8)(low | (((group[4] >> (8 * i + 2 * n + high)) & 1) << 4));
#else
        return pixels[x];
#endif
    }
};

// Fills a scanline from 256 indices, a byte each (4-byte aligned), high if any may be 16 or more
void pack_scanline(const u8* src, Scanline& dst, bool high);

Span<const byte> frontend_get_rom_data();

// The Famicom Disk System's BIOS (FDS_BIOS_SIZE bytes) for an FDS game, or empty if missing; valid
// until emu_deinitialize()
Span<const byte> frontend_get_fds_bios();

// Makes the code of the cart's mapper runnable, before it's created.
MITE_MAPPER_API void frontend_load_mapper_code(MapperFamily family);

// The buttons of controller 1 in the low byte, those of controller 2 in the high one, asked for when
// the game latches them.
u16 frontend_get_controller_states();

// The light gun on controller port 2, while plugged in (emu_set_light_gun_connected()), asked for
// on each read of the port: games time the light within a frame.
struct LightGunState final
{
    bool light; // its sensor sees a bright spot
    bool trigger; // pulled
};
LightGunState frontend_get_light_gun_state();

// Destination for scanline y, asked for before drawing it, or nullptr to skip drawing it (whole
// frames).
Scanline* frontend_get_scanline(u8 y);

// The colors of the scanline being drawn and of the ones after it, passed while drawing the first
// scanline whose colors differ from the last ones passed.
void frontend_set_colors(const ScanlineColors& colors);

void frontend_end_frame();

} // namespace mite
