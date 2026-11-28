#pragma once

#include <base/common.hpp>

#ifdef MITE_PICO
#include <hardware/sync.h>
#include <hardware/timer.h>
#else
#error "unsupported chip: add what this file needs from it"
#endif

namespace mite {

// What the code shared by the microcontrollers needs from the chip, inline, as the output waits on
// its hot paths.

// Sleeps until the other core signals an event, or an interrupt
MITE_ALWAYS_INLINE void wait_for_event()
{
    __wfe();
}

// Microseconds since boot, wrapping
MITE_ALWAYS_INLINE u32 time_us()
{
    return time_us_32();
}

// Core 1's code, where its instruction fetches never wait on core 0's accesses: scratch X, a bank
// only core 1 and the DMA use
#define MITE_CORE1_CODE __scratch_x("output")

} // namespace mite
