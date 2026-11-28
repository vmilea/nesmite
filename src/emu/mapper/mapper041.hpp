#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Caltron 6-in-1: the address written at $6000-$67FF selects the game. Writes to $8000-$FFFF pick its CHR bank, only
// while the upper half of the PRG ROM is selected, so the menu picks it for the CHR-banked games.
class Mapper41 final : public Mapper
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
        emu_set_nametable_layout(NAMETABLE_LAYOUT_V_MIRRORING);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr && addr < 0x6800) {
            set_prg_bank_index(0, addr & 0x07);
            set_chr_bank_index(0, (u16)((mem_banks.chr[0].index & 0x03) | ((addr >> 1) & 0x0C)));
            emu_set_nametable_layout((addr & 0x20) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (mem_banks.prg[0].index & 0x04) {
            set_chr_bank_index(0, (u16)((mem_banks.chr[0].index & 0x0C) | (val & 0x03)));
        }
    }
};

} // namespace mite
