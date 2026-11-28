#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Irem TAM-S1: the last bank is fixed at $8000, not $C000
class Mapper97 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
        set_prg_bank_index(0, cart.prg_rom_bank_count - 1, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xC000) {
            set_prg_bank_index(1, val & 0x1F);
            emu_set_nametable_layout((val & 0x80) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
        }
    }
};

} // namespace mite
