#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/memory.hpp>

namespace mite {

// The bank registers of Taito's TC0190 and TC0690, at $8000-$BFFF. Unlike on the MMC3, the 2 KiB
// banks count in 2 KiB.
MITE_ALWAYS_INLINE void write_taito_bank_register(u16 addr, u8 val)
{
    u8 index = addr & 0x03;
    if (addr & 0x2000) {
        set_chr_bank_index(4 + index, val);
    } else if (index < 2) {
        set_prg_bank_index(index, val & 0x3F);
    } else {
        set_chr_bank_index((index - 2) * 2, (u16)(val * 2), (u16)(val * 2 + 1));
    }
}

// Taito TC0190
class Mapper33 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
        set_prg_bank_index(2, cart.prg_rom_bank_count - 2, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        write_taito_bank_register(addr, val);
        if ((addr & 0xA003) == 0x8000) {
            emu_set_nametable_layout((val & 0x40) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
        }
    }
};

} // namespace mite
