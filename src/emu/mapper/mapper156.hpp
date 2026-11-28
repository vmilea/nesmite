#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// DAOU DIS23C01: the last PRG bank is fixed, and the registers are at exact addresses, each CHR bank's number split
// across two. The nametables start as one screen (see cart.cpp).
class Mapper156 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
        set_prg_bank_index(1, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xC000) {
            return;
        }
        if (addr <= 0xC00F) {
            u8 slot = (addr & 0x03) | ((addr >> 1) & 0x04);
            u16 index = mem_banks.chr[slot].index;
            set_chr_bank_index(slot, (addr & 0x04) ? (u16)((index & 0x00FF) | ((val & 0x01) << 8)) : (u16)((index & 0x0100) | val));
        } else if (addr == 0xC010) {
            set_prg_bank_index(0, val);
        } else if (addr == 0xC014) {
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
        }
    }
};

} // namespace mite
