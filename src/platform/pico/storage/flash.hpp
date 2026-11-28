#pragma once

#include <platform/mcu/storage/flash.hpp>

namespace mite {

// The RP2040's and RP2350's flash, read through XIP in its fastest mode (quad I/O), and the RP2350's
// PSRAM on the same bus. Runs from SRAM, as the functions of mcu/storage/flash.hpp.

struct FlashTiming final
{
    u32 clkdiv;
    u32 rxdelay;
};

// Sets the read mode for the boot clock, asks the flash its size, and looks for a PSRAM chip
// (psram.hpp). Starting a RAM image, the RP2350's bootrom leaves flash unreadable: called at
// startup, before the static constructors.
void flash_start();

// Sets the flash's and the PSRAM's modes for a new system clock: flash is out of spec from the clock
// change until this returns, so what runs meanwhile mustn't be cold or read constants from flash.
FlashTiming flash_set_clock(u32 sys_clock_khz);

} // namespace mite
