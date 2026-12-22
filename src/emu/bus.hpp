#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

#ifndef MITE_MCU
u8 dma_open_bus_read(u16 addr);
#endif

// What the CPU last read stays on the bus: usually an instruction's last byte, the high byte
// of the address.
MITE_ALWAYS_INLINE u8 open_bus_read(u16 addr)
{
#ifndef MITE_MCU
    return dma_open_bus_read(addr);
#else
    return (u8)(addr >> 8);
#endif
}

// Reads RAM, PRG RAM or ROM without side effects (I/O registers read as 0)
MITE_MAPPER_API u8 mem_peek(u16 addr);

u8 mem_read(u16 addr);

void mem_write(u16 addr, u8 val);

} // namespace mite
