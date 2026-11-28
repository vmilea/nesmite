#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

// the 1 KiB page of nametable RAM that each nametable ($2000, $2400, $2800, $2C00) maps to, 2 bits each from the lowest
using NametableLayout = u8;

inline constexpr NametableLayout NAMETABLE_LAYOUT_BANK0 = 0x00;
inline constexpr NametableLayout NAMETABLE_LAYOUT_BANK1 = 0x55;
inline constexpr NametableLayout NAMETABLE_LAYOUT_V_MIRRORING = 0x44;
inline constexpr NametableLayout NAMETABLE_LAYOUT_H_MIRRORING = 0x50;
inline constexpr NametableLayout NAMETABLE_LAYOUT_FOUR_SCREEN = 0xE4;

// by the usual 2-bit mirroring control (MMC1): one-screen bank 0, bank 1, vertical, horizontal
inline constexpr NametableLayout NAMETABLE_LAYOUTS[4] = {NAMETABLE_LAYOUT_BANK0, NAMETABLE_LAYOUT_BANK1, NAMETABLE_LAYOUT_V_MIRRORING, NAMETABLE_LAYOUT_H_MIRRORING};

} // namespace mite
