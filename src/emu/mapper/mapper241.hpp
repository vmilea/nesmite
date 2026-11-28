#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// BxROM without bus conflicts, and often with PRG RAM: many of its games are hacks made for other
// mappers. The speech chip of some educational carts isn't emulated: open bus reads as ready.
class Mapper241 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
    }

    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val);
    }
};

} // namespace mite
