#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// AGCI 50282
class Mapper144 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        val = prg_data[addr >> 13][addr] & (val | 0x01); // the ROM always wins bus conflicts on D0
        set_prg_bank_index(0, val & 0x03);
        set_chr_bank_index(0, val >> 4);
    }
};

} // namespace mite
