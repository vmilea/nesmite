#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

// What the CPU last read stays on the bus: usually an instruction's last byte, the address's
// high byte.
MITE_ALWAYS_INLINE u8 open_bus_read(u16 addr)
{
    return (u8)(addr >> 8);
}

MITE_MAPPER_API u8 mem_peek(u16 addr);

u8 mem_read(u16 addr);

void mem_write(u16 addr, u8 val);

} // namespace mite
