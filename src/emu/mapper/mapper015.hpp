#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// K-1029 / K-1030P. The board has no PRG RAM and write-protects CHR RAM in the NROM modes (Urban Champion
// writes to it). The mapper hacks given its number need PRG RAM and writable CHR RAM: carts with PRG RAM
// get them.
class Mapper15 final : public Mapper
{
public:
    Mapper15()
    {
        protects_chr_ram_ = (cart.prg_ram_bank_count == 0 && cart.chr_rom == nullptr);
    }

private:
    MITE_COLD void hard_reset() override
    {
        mem_write(0x8000, 0x00);
    }

    MITE_COLD void soft_reset() override
    {
        mem_write(0x8000, 0x00); // back to the menu
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 mode = addr & 0x03;
        u8 low = (u8)((val & 0x3F) << 1); // 8 KiB bank at $8000
        u8 high = low; // at $C000
        u8 a13 = 0x01; // the CPU's, except in NROM-64
        switch (mode) {
        case 0: // NROM-256
            low &= ~0x02;
            high = low | 0x02;
            break;
        case 1: // UNROM, $C000 fixed to the last 16 KiB of the 128 KiB block
            high |= 0x0E;
            break;
        case 2: // NROM-64
            low |= val >> 7;
            high = low;
            a13 = 0x00;
            break;
        default: // NROM-128
            break;
        }
        set_prg_bank_index(low, low | a13, high, high | a13);
        emu_set_nametable_layout((val & 0x40) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);

        if (protects_chr_ram_) {
            set_chr_bank_kind(0, (mode == 0 || mode == 3) ? BANK_BINDING_READ_ONLY_RAM : BANK_BINDING_RAM);
        }
    }

    bool protects_chr_ram_ = false;
};

} // namespace mite
