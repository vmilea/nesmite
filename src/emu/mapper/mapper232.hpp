#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Camerica Quattro (BF9096)
class Mapper232 final : public Mapper
{
private:
    MITE_COLD void hard_reset() override
    {
        MITE_ASSERT(cart.prg_rom_bank_count == 8 || cart.prg_rom_bank_count == 16);

        // $C000-$FFFF is "fixed" to the last bank in the superbank
        set_prg_bank_index(1, (u8)(cart.prg_rom_bank_count / 4 - 1));
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xC000) {
            u8 superbank_index = ((val >> 1) & 0x0C);
            u8 index0 = (mem_banks.prg[0].index & ~0x0C) | superbank_index;
            u8 index1 = (mem_banks.prg[1].index & ~0x0C) | superbank_index;
            set_prg_bank_index(0, index0, index1);
        } else {
            set_prg_bank_index(0, (mem_banks.prg[0].index & ~0x03) | (val & 0x03));
        }
    }
};

} // namespace mite
