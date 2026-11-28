#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Jaleco JF-11/14
class Mapper140 final : public BasicMapper
{
private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (addr < 0x6000) {
            return;
        }

        set_prg_bank_index(0, (val >> 4) & 0x03);
        set_chr_bank_index(0, val & 0x0F);
    }
};

} // namespace mite
