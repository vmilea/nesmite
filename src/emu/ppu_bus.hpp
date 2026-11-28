#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

u8 ppu_mem_peek(u16 addr);

u8 ppu_nametable_peek(u16 addr); // $2000-$2FFF (PPU address space)

u8 ppu_mem_read(u16 addr);

void ppu_mem_write(u16 addr, u8 val);

void ppu_oam_write(u8 val);

// Does what count ppu_oam_write() calls would, unless they glitch (rendering): then returns false.
bool ppu_oam_write_run(const u8* data, u32 count);

} // namespace mite
