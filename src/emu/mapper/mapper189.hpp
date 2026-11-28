#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// TXC's and Yoko Soft's boards, and pirate copies: an MMC3 whose PRG banks give way to a 32 KiB bank
class Mapper189 : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper189()
        : Mapper189(MMC3_BOARD_189)
    {
    }

protected:
    explicit Mapper189(Mmc3Board board)
        : Mmc3Mapper(board)
    {
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        // The boards decode parts of $4100-$7FFF, and take the bank from bits 4-6 or from A0-A1, where
        // the games write it too: Master Fighter III writes 3 to $6103.
        state_.board_regs[0] = (val | (val >> 4)) & 0x07;
        apply_prg_banks();
    }
};

} // namespace mite
