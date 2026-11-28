#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Irem G-101. On Major League (submapper 1), $9000 does nothing.
class Mapper32 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
        state_.prg_swapped = false;
        set_prg_bank_index(2, cart.prg_rom_bank_count - 2, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xF000) {
        case 0x8000:
            set_prg_bank_index(state_.prg_swapped ? 2 : 0, val & 0x1F);
            break;
        case 0x9000:
            if (cart.submapper != 1) {
                bool swapped = (val & 0x02) != 0;
                if (state_.prg_swapped != swapped) { // the switchable bank trades places with the fixed one at $C000
                    state_.prg_swapped = swapped;
                    const auto& prg = mem_banks.prg;
                    set_prg_bank_index((u8)prg[2].index, (u8)prg[1].index, (u8)prg[0].index, (u8)prg[3].index);
                }
                emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            }
            break;
        case 0xA000:
            set_prg_bank_index(1, val & 0x1F);
            break;
        case 0xB000:
            set_chr_bank_index(addr & 0x07, val);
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
        bool prg_swapped;
    };

    State state_ = {};
};

} // namespace mite
