#pragma once

#include <platform/mcu/storage/psram.hpp>

namespace mite {

// The RP2350's PSRAM, on the flash's QSPI bus with its own chip select (the board's
// MITE_PSRAM_CS_GPIO). flash.cpp calls these, from SRAM: memory-mapped reads stall meanwhile.

// Looks for a chip, from flash_start(): resets it, sets its modes, then measures it.
void psram_start(u32 sys_khz);

// Sets the modes for the system clock again, which the bootrom's flash functions reset
void psram_enter_xip(u32 sys_khz);

} // namespace mite
