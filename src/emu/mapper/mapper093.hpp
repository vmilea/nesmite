#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Sunsoft-2 on a Sunsoft-3R board. The games keep the CHR RAM enabled (bit 0).
class Mapper93 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, (val >> 4) & 0x07);
    }
};

} // namespace mite
