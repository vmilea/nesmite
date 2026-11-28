#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Jaleco JF-13. $7000-$7FFF controls its voice samples, not emulated.
class Mapper86 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if ((addr & 0xF000) == 0x6000) {
            set_prg_bank_index(0, (val >> 4) & 0x03);
            set_chr_bank_index(0, (val & 0x03) | ((val >> 4) & 0x04));
        }
    }
};

} // namespace mite
