#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Namco 175 (submapper 1) and 340 (submapper 2), which lack the Namco 163's IRQ, sound and nametable
// banks. Some games still write the 163's registers, which do nothing here. Without a submapper, a
// battery means the 175, which holds for all the commercial games.
class Mapper210 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_NAMCO;

private:
    MITE_COLD void hard_reset() override
    {
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
        set_prg_r_bank_kind(BANK_BINDING_DISCONNECTED);
    }

    bool is_namco_175() const
    {
        return cart.submapper == 1 || (cart.submapper == 0 && cart.prg_nvram_size != 0);
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 slot = (addr >> 11) & 0x03;
        switch (addr >> 13) {
        case 0x4: // $8000-$9FFF
            set_chr_bank_index(slot, val);
            break;
        case 0x5: // $A000-$BFFF
            set_chr_bank_index(4 + slot, val);
            break;
        case 0x6: // $C000-$DFFF
            if (slot == 0 && is_namco_175()) {
                set_prg_r_bank_kind((val & 0x01) ? BANK_BINDING_RAM : BANK_BINDING_DISCONNECTED);
            }
            break;
        default: // $E000-$FFFF
            if (slot == 3) {
                break;
            }
            set_prg_bank_index(slot, val & 0x3F);
            if (slot == 0 && !is_namco_175()) {
                // one-screen A, vertical, one-screen B, horizontal
                static constexpr NametableLayout LAYOUTS[4] = {NAMETABLE_LAYOUT_BANK0, NAMETABLE_LAYOUT_V_MIRRORING, NAMETABLE_LAYOUT_BANK1, NAMETABLE_LAYOUT_H_MIRRORING};
                emu_set_nametable_layout(LAYOUTS[val >> 6]);
            }
            break;
        }
    }
};

} // namespace mite
