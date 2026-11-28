#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

struct PpuCtrl final
{
    u8 raw;
    u8 vram_address_increment;
    u8 sprite8x8_pattern_table_selection;
    u8 background_pattern_table_selection;
    u8 sprite_height;
    bool nmi_on_v_blank;

    MITE_ALWAYS_INLINE void set(u8 value)
    {
        raw = value;
        vram_address_increment = (raw & 0x04) ? 32 : 1;
        sprite8x8_pattern_table_selection = (raw >> 3) & 0x01;
        background_pattern_table_selection = (raw >> 4) & 0x01;
        sprite_height = (raw & 0x20) ? 16 : 8;
        nmi_on_v_blank = !!(raw & 0x80);
    }
};

struct PpuMask final
{
    u8 raw;
    bool grayscale;
    u16 background_clip;
    u16 sprite_clip;
    bool render_background;
    bool render_sprites;

    MITE_ALWAYS_INLINE void set(u8 value)
    {
        raw = value;
        grayscale = !!(raw & 0x01);
        render_background = !!(raw & 0x08);
        render_sprites = !!(raw & 0x10);
        background_clip = render_background ? ((raw & 0x02) ? 0 : 8) : 256;
        sprite_clip = render_sprites ? ((raw & 0x04) ? 0 : 8) : 256;
    }
};

} // namespace mite
