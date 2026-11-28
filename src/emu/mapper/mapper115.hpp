#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// Kasheng SFC-02B and others: an MMC3 with an outer CHR bank and a PRG override at $6000-$7FFF,
// where RAM would be
class Mapper115 : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper115()
        : Mapper115(MMC3_BOARD_115)
    {
    }

protected:
    explicit Mapper115(Mmc3Board board)
        : Mmc3Mapper(board)
    {
    }

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        // Super Lion King (v1.1, mapper 114) writes the PRG override at $6010-$6080
        if (0x6000 <= addr) {
            state_.board_regs[addr & 0x01] = val;
            if (addr & 0x01) {
                apply_chr_banks();
            } else {
                apply_prg_banks();
            }
        }
    }
};

} // namespace mite
