#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Sachen SA-0036
class Mapper149 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
        set_chr_bank_index(0, val >> 7);
    }
};

} // namespace mite
