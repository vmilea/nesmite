#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Tengen 800008
class Mapper148 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, (val >> 3) & 0x01);
        set_chr_bank_index(0, val & 0x07);
    }
};

} // namespace mite
