#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Active Enterprises (Action 52, Cheetahmen II): a write's address holds nearly all of it. Action 52 has three PRG
// chips, numbered 0, 1 and 3, in a row in the file. The missing chip 2 should read as open bus, which $8000-$FFFF
// doesn't support, but the games don't select it.
class Mapper228 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
        mem_write(0x8000, 0);
    }

    MITE_COLD void soft_reset() override
    {
        mem_write(0x8000, 0);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 chip = (addr >> 11) & 0x03;
        u8 bank = ((addr >> 6) & 0x1F) | ((chip == 3 ? 2 : chip) << 5);
        if (addr & 0x20) {
            set_prg_bank_index(0, bank, bank);
        } else {
            set_prg_bank_index(0, bank & 0xFE, bank | 0x01);
        }
        set_chr_bank_index(0, (u16)(((addr & 0x0F) << 2) | (val & 0x03)));
        emu_set_nametable_layout((addr & 0x2000) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
    }
};

} // namespace mite
