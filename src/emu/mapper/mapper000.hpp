#pragma once

#include <emu/common.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// NROM
class Mapper0 final : public BasicMapper
{
private:
    void mem_write(u16 addr, u8 val) override
    {
    }
};

} // namespace mite
