#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// MMC2, and MMC4 (mapper 10) with 16 KiB PRG banks
class Mapper9 final : public Mapper
{
private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};

        if (cart.mapper_id == 10) {
            mem_banks.prg[1].index = cart.prg_rom_bank_count - 1;
        } else {
            mem_banks.prg[1].index = cart.prg_rom_bank_count - 3;
            mem_banks.prg[2].index = cart.prg_rom_bank_count - 2;
            mem_banks.prg[3].index = cart.prg_rom_bank_count - 1;
        }
        update_prg_bank_pointers();
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr >> 12) {
        case 0xA: // PRG bank
            set_prg_bank_index(0, val & 0x0F);
            break;
        case 0xB: // CHR banks: $0000 for $FD, $0000 for $FE, $1000 for $FD, $1000 for $FE
        case 0xC:
        case 0xD:
        case 0xE:
            state_.chr_banks[(addr >> 12) - 0xB] = val & 0x1F;
            apply_chr_bank((u8)(((addr >> 12) - 0xB) >> 1));
            break;
        case 0xF: // nametable arrangement
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            break;
        default:
            break;
        }
    }

    bool has_chr_latch() const override
    {
        return true;
    }

    bool latch_chr_banks(u16 addr) override
    {
        // MMC2 latches $0000 on $0FD8 / $0FE8 only, otherwise any row of the high plane does
        u8 half = (u8)(addr >> 12);
        u8 mask = (half == 0 && cart.mapper_id == 9) ? 0x0F : 0x08;
        u8 latch = (addr & 0xF0) == 0xE0;
        if ((addr & mask) != 0x08 || state_.latches[half] == latch) {
            return false;
        }
        state_.latches[half] = latch;
        apply_chr_bank(half);
        return true;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void apply_chr_bank(u8 half) const
    {
        set_chr_bank_index(half, state_.chr_banks[half * 2 + state_.latches[half]]);
    }

    // saved as a whole
    struct State final
    {
        u8 chr_banks[4];
        u8 latches[2]; // 0: $FD, 1: $FE
    };

    State state_ = {};
};

} // namespace mite
