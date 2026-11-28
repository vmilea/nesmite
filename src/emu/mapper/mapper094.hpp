#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// UN1ROM
class Mapper94 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, (val >> 2) & 0x07);
    }
};

} // namespace mite
