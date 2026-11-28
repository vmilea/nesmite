#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// AxROM
class Mapper7 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val & 0x07);
        emu_set_nametable_layout((val & 0x10) ? NAMETABLE_LAYOUT_BANK1 : NAMETABLE_LAYOUT_BANK0);
    }
};

} // namespace mite
