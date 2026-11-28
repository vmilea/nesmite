#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Jaleco JF-16 and Irem's Holy Diver board (submapper 3), which differ in the nametable layouts
class Mapper78 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val & 0x07);
        set_chr_bank_index(0, val >> 4);
        if (cart.submapper == 3) {
            emu_set_nametable_layout((val & 0x08) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
        } else {
            emu_set_nametable_layout((val & 0x08) ? NAMETABLE_LAYOUT_BANK1 : NAMETABLE_LAYOUT_BANK0);
        }
    }
};

} // namespace mite
