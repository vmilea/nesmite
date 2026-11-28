#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// UNROM with the switched bank at $C000 (Crazy Climber)
class Mapper180 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(1, val & 0x07);
    }
};

} // namespace mite
