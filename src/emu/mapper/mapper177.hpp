#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Hengge's BxROM without bus conflicts, with larger ROMs, mirroring control and PRG RAM banks.
// The CHR RAM mode of submapper 1 and the speech chip of some educational carts aren't emulated.
class Mapper177 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
    }

    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val & 0x1F);
        set_prg_r_bank_index(val >> 6);
        emu_set_nametable_layout((val & 0x20) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
    }
};

} // namespace mite
