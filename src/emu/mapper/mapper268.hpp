#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// AA6023 ASIC (Coolboy, MindKids): an MMC3 inside outer banks, or a GNROM-like mode. Its later
// revisions (submappers 2-3, 6-11) only come with more CHR RAM than the pool holds, and what sets
// submappers 4-5 apart is only connected on larger ROMs than can load. No cart is known to use its
// "weird" modes.
class Mapper268 final : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper268()
        : Mmc3Mapper(MMC3_BOARD_AA6023)
    {
    }

private:
    MITE_COLD void soft_reset() override
    {
        // multicarts return to their menu
        for (u8& reg : state_.board_regs) {
            reg = 0;
        }
        apply_prg_banks();
        apply_chr_banks();
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        bool locked = (state_.board_regs[3] & 0x90) == 0x80; // not in the GNROM-like mode
        if ((addr >> 12) == ((cart.submapper & 1) ? 5 : 6) && !(addr & 0x04) && !locked) {
            state_.board_regs[addr & 0x03] = val;
            apply_prg_banks();
            apply_chr_banks();
        }
        // $6000-$6FFF can be both registers and RAM: games lock the former before enabling the latter
        if (state_.prg_ram_control & 0x80) {
            Mapper::mem_write_low_range(addr, val);
        }
    }
};

} // namespace mite
