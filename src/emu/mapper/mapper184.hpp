#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// Sunsoft-1
class Mapper184 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            set_chr_bank_index(0, val & 0x07);
            set_chr_bank_index(1, 0x04 | ((val >> 4) & 0x03)); // the chip always sets the top bit
        }
    }
};

} // namespace mite
