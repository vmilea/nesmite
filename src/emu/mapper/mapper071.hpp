#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Camerica BF9093, and the BF9097 (Fire Hawk), which selects the nametables too
class Mapper71 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        if (0xC000 <= addr) {
            set_prg_bank_index(0, val & 0x0F);
        } else if (addr == 0x9000) { // Fire Hawk (BF9097)
            emu_set_nametable_layout((val & 0x10) ? NAMETABLE_LAYOUT_BANK1 : NAMETABLE_LAYOUT_BANK0);
        }
    }
};

} // namespace mite
