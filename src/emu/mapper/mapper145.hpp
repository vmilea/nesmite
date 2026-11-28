#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Sachen SA-72007
class Mapper145 final : public BasicMapper
{
private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr & 0xE100) == 0x4100) {
            set_chr_bank_index(0, val >> 7);
        }
    }
};

} // namespace mite
