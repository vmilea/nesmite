#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

MITE_MAPPER_API u8 ppu_ctrl_reg();

MITE_MAPPER_API bool ppu_rendering_enabled();

// The mapper's update_scanline_counter() is called at scanline_counter_dot of each rendered scanline,
// and also at prerender_counter_dot of the pre-render scanline (UINT16_MAX: never).
MITE_MAPPER_API void ppu_set_scanline_counter_dot(u16 scanline_counter_dot, u16 prerender_counter_dot = UINT16_MAX);

MITE_MAPPER_API void ppu_vram_bank_will_change();

// after the mapper's has_chr_latch() changed (J.Y. Company)
MITE_MAPPER_API void ppu_update_chr_latch();

// new_bg_data: the background's banks after the change, if known (see chr_bg_data)
void ppu_chr_banks_will_change(const u8* const* new_bg_data = nullptr);

} // namespace mite
