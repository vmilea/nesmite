#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// The two bits of the CHR bank are swapped
class Mapper87 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            set_chr_bank_index(0, ((val & 0x01) << 1) | ((val & 0x02) >> 1));
        }
    }
};

} // namespace mite
