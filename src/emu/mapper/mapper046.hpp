#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Rumble Station: $6000-$7FFF selects the game, and $8000-$FFFF its banks, like Color Dreams' own board
class Mapper46 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
    }

    MITE_COLD void soft_reset() override
    {
        set_prg_bank_index(0, 0);
        set_chr_bank_index(0, 0);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            set_prg_bank_index(0, (mem_banks.prg[0].index & 0x01) | ((val & 0x0F) << 1));
            set_chr_bank_index(0, (u16)((mem_banks.chr[0].index & 0x07) | ((val & 0xF0) >> 1)));
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, (mem_banks.prg[0].index & 0x1E) | (val & 0x01));
        set_chr_bank_index(0, (u16)((mem_banks.chr[0].index & 0x78) | ((val >> 4) & 0x07)));
    }
};

} // namespace mite
