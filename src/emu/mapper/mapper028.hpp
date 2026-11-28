#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Action 53: one register selects another among four, which together emulate the boards of the games
// it collects. $5000-$5FFF selects, $8000-$FFFF sets.
class Mapper28 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_SELECT;

private:
    enum Register : u8
    {
        REG_CHR,
        REG_INNER_BANK,
        REG_MODE,
        REG_OUTER_BANK,
    };

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        set_prg_bank_index(1, cart.prg_rom_bank_count - 1);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (addr >= 0x5000 && addr < 0x6000) {
            state_.selected = ((val >> 6) & 0x02) | (val & 0x01);
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        auto& regs = state_.regs;
        // in the one-screen modes, the CHR and inner bank registers also pick the screen
        if (state_.selected <= REG_INNER_BANK && !(regs[REG_MODE] & 0x02)) {
            regs[REG_MODE] = (regs[REG_MODE] & ~0x01) | ((val >> 4) & 0x01);
        }
        regs[state_.selected] = val;

        set_chr_bank_index(0, regs[REG_CHR] & 0x03);
        emu_set_nametable_layout(NAMETABLE_LAYOUTS[regs[REG_MODE] & 0x03]);

        // the size of the game's outer bank says how many of the inner bank's bits count
        u8 mask = (2 << ((regs[REG_MODE] >> 4) & 0x03)) - 1;
        u8 outer = regs[REG_OUTER_BANK] << 1;
        u8 inner = regs[REG_INNER_BANK] & 0x0F;
        u8 prg_mode = (regs[REG_MODE] >> 2) & 0x03;
        if (prg_mode >= 2) { // like UNROM, with the fixed half taken as from a 32 KiB outer bank
            u8 selected = (outer & ~mask) | (inner & mask);
            if (prg_mode == 2) {
                set_prg_bank_index(0, outer, selected);
            } else {
                set_prg_bank_index(0, selected, outer | 0x01);
            }
        } else {
            u8 bank = (outer & ~mask) | ((inner << 1) & mask);
            set_prg_bank_index(0, bank, bank | 0x01);
        }
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    struct
    {
        u8 selected;
        u8 regs[4];
    } state_;
};

} // namespace mite
