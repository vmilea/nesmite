#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Taito X1-005. Its internal RAM is the cart's PRG RAM, whose 128 bytes also repeat outside $7F00-$7FFF. On
// mapper 207, bit 7 of the 2 KiB CHR banks' registers picks the page of nametables $2000, $2400 and of $2800, $2C00.
class Mapper80 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

    explicit Mapper80(bool chr_selects_nametables)
        : chr_selects_nametables_(chr_selects_nametables)
    {
    }

private:
    MITE_COLD void hard_reset() override
    {
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
        set_prg_r_bank_kind(BANK_BINDING_READ_ONLY_RAM);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x7F00 <= addr) {
            Mapper::mem_write_low_range(addr, val);
            return;
        }

        switch (addr) {
        case 0x7EF0:
        case 0x7EF1:
            set_chr_bank_index((addr & 1) * 2, val & 0xFE, val | 0x01);
            if (chr_selects_nametables_) {
                u8 lower = mem_banks.chr[0].index >> 7;
                u8 upper = mem_banks.chr[2].index >> 7;
                emu_set_nametable_layout((NametableLayout)(lower * 0x05 + upper * 0x50));
            }
            break;
        case 0x7EF2:
        case 0x7EF3:
        case 0x7EF4:
        case 0x7EF5:
            set_chr_bank_index(addr - 0x7EF2 + 4, val);
            break;
        case 0x7EF6:
            if (!chr_selects_nametables_) {
                emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
            }
            break;
        case 0x7EF8:
        case 0x7EF9:
            set_prg_r_bank_kind((val == 0xA3) ? BANK_BINDING_RAM : BANK_BINDING_READ_ONLY_RAM);
            break;
        case 0x7EFA:
        case 0x7EFB:
        case 0x7EFC:
        case 0x7EFD:
        case 0x7EFE:
        case 0x7EFF:
            set_prg_bank_index((addr - 0x7EFA) >> 1, val);
            break;
        }
    }

    bool chr_selects_nametables_;
};

} // namespace mite
