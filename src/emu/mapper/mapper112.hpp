#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// NTDEC
class Mapper112 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_SELECT;

private:
    MITE_COLD void hard_reset() override
    {
        state_.selected_bank = 0;
        set_prg_bank_index(2, cart.prg_rom_bank_count - 2, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xE001) {
        case 0x8000:
            state_.selected_bank = val & 0x07;
            break;
        case 0xA000: {
            u8 bank = state_.selected_bank;
            if (bank < 2) {
                set_prg_bank_index(bank, val);
            } else if (bank < 4) {
                set_chr_bank_index((bank - 2) * 2, val & 0xFE, val | 0x01);
            } else {
                set_chr_bank_index(bank, (mem_banks.chr[bank].index & 0x100) | val);
            }
            break;
        }
        case 0xC000: // bit 4-7: the top bit of the 1 KiB CHR banks 4-7
            for (u8 slot = 4; slot < 8; slot++) {
                set_chr_bank_index(slot, (mem_banks.chr[slot].index & 0xFF) | (((val >> slot) & 1) << 8));
            }
            break;
        case 0xE000:
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            break;
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // saved as a whole
    struct State final
    {
        u8 selected_bank;
    };

    State state_ = {};
};

} // namespace mite
