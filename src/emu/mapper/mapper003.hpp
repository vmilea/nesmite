#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// CNROM
class Mapper3 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        if (cart.submapper == 2) {
            val &= prg_data[addr >> 13][addr]; // the ROM wins bus conflicts, which Cybernoid relies on
        }
        set_chr_bank_index(0, val); // more than the board's 2 bits, for the larger CHR ROM of Family Trainer 4
    }
};

} // namespace mite
