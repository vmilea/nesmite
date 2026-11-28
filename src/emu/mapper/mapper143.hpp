#pragma once

#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// NROM with a protection check: reads give back the address, inverted
class Mapper143 final : public BasicMapper
{
private:
    u8 mem_read_low_range(u16 addr) override
    {
        u8 val = open_bus_read(addr);
        if ((addr & 0xE100) == 0x4100) {
            val = (val & 0xC0) | (~addr & 0x3F);
        }
        return val;
    }

    void mem_write(u16 addr, u8 val) override
    {
    }
};

} // namespace mite
