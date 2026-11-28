#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// HES NTD-8: mapper 79's register, with more bank bits and the mirroring
class Mapper113 final : public BasicMapper
{
private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr & 0xE100) == 0x4100) {
            set_prg_bank_index(0, (val >> 3) & 0x07);
            set_chr_bank_index(0, (val & 0x07) | ((val >> 3) & 0x08));
            emu_set_nametable_layout((val & 0x80) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
        }
    }
};

} // namespace mite
