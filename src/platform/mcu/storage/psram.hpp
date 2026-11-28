#pragma once

#include <base/common.hpp>
#include <base/span.hpp>

namespace mite {

// A PSRAM chip on the flash's bus, if the board has one: mapped into memory after the flash and read
// through the same cache (XIP), but written around it. The cache then never holds data that the chip
// lacks, which flash_erase() and flash_program() would lose, as they empty it.

// The PSRAM, for reading: empty without a chip
Span<const byte> psram();

// Writes data at offset into the PSRAM.
void psram_write(u32 offset, Span<const byte> data);

} // namespace mite
