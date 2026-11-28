#pragma once

#include <base/common.hpp>
#include <base/span.hpp>

namespace mite {

// The flash, mapped into memory (XIP) and written by sectors and pages. These run from SRAM, as must
// everything that may run meanwhile (interrupt handlers, core 1): flash can't be read until they
// return.

inline constexpr u32 SECTOR_SIZE = 4096;
inline constexpr u32 PAGE_SIZE = 256;

// Where the flash ends (an XIP address)
u32 flash_end();

// Where the ROM cache starts (rom_cache.hpp), which goes up to flash_end()
u32 rom_cache_start();

// Erases the 4 KiB sectors from addr (an XIP address) up to addr + size.
void flash_erase(u32 addr, u32 size);

// Writes data (whole 256-byte pages) to erased flash at addr.
void flash_program(u32 addr, Span<const byte> data);

} // namespace mite
