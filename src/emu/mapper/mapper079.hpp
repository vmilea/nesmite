#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// AVE NINA-03/06, and Sachen 3015 (mapper 146)
class Mapper79 final : public BasicMapper
{
private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr & 0xE100) == 0x4100) {
            set_prg_bank_index(0, (val >> 3) & 0x01);
            set_chr_bank_index(0, val & 0x07);
        }
    }
};

} // namespace mite
