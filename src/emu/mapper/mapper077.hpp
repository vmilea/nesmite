#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Irem LROG017 (Napoleon Senki): only the first 2 KiB of the pattern tables are banked CHR ROM. The rest is CHR RAM, and
// nametables have four screens of RAM.
class Mapper77 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_LATCH;

private:
    MITE_COLD void hard_reset() override
    {
        for (u8 slot = 1; slot < 4; slot++) {
            set_chr_bank_index(slot, slot - 1);
            set_chr_bank_kind(slot, BANK_BINDING_RAM);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        set_prg_bank_index(0, val & 0x0F);
        set_chr_bank_index(0, val >> 4);
    }
};

} // namespace mite
