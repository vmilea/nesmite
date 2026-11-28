#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// Sugar Softec UNL-8237: an MMC3 with outer banks, a PRG override and scrambled registers, set at
// $5000-$5007. The later UNL-8237A (submapper 1) isn't told apart, for lack of a game to test it.
class Mapper215 final : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper215()
        : Mmc3Mapper(MMC3_BOARD_215)
    {
    }

private:
    MITE_COLD void hard_reset() override
    {
        Mmc3Mapper::hard_reset();
        soft_reset();
    }

    MITE_COLD void soft_reset() override
    {
        // Multicarts return to their menu, in the last bank: the menus also set $FF, which still finds
        // it if a game set 128 KiB outer banks.
        state_.board_regs[1] = 0xFF;
        apply_prg_banks();
        apply_chr_banks();
    }

    void mem_write(u16 addr, u8 val) override
    {
        write_scrambled(addr, val, state_.board_regs[2]);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        u8* regs = state_.board_regs;
        switch (addr & 0xF007) {
        case 0x5000: {
            u8 toggled = regs[0] ^ val;
            regs[0] = val;
            apply_prg_banks();
            if (toggled & 0x40) {
                apply_chr_banks();
            }
            break;
        }
        case 0x5001:
            regs[1] = val;
            apply_prg_banks();
            apply_chr_banks();
            break;
        case 0x5007:
            regs[2] = (val & 0x07) <= 4 ? val & 0x07 : 0; // modes 5-7 don't scramble
            break;
        }
    }
};

} // namespace mite
