#pragma once

#include <emu/common.hpp>
#include <emu/mapper/mapper004.hpp>

namespace mite {

// NES-QJ: two MMC3 games, selected at $6000-$7FFF
class Mapper47 final : public Mmc3Mapper<MAPPER_FAMILY_MMC3_OUTER>
{
public:
    Mapper47()
        : Mmc3Mapper(MMC3_BOARD_QJ)
    {
    }

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr && (state_.prg_ram_control & 0xC0) == 0x80) { // PRG RAM enabled and writable
            state_.board_regs[0] = val & 0x01;
            apply_prg_banks();
            apply_chr_banks();
        }
    }
};

} // namespace mite
