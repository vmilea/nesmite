#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// UxROM
class Mapper2 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val); // more than the board's 4 bits, for larger homebrew ROMs
    }
};

} // namespace mite
