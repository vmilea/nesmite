#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Magic Kid GooGoo: the first PRG bank is fixed at $C000, and which range is written gives a PRG bank's top bit
class Mapper190 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xE000) {
        case 0x8000:
            set_prg_bank_index(0, val & 0x07);
            break;
        case 0xA000:
            set_chr_bank_index(addr & 0x03, val);
            break;
        case 0xC000:
            set_prg_bank_index(0, (val & 0x07) | 0x08);
            break;
        }
    }
};

} // namespace mite
