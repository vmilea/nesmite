#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <utility>

namespace mite {

// Taito X1-017. Its IRQ counter isn't emulated, as no game uses it. Mapper 552 is the same board,
// with the ROM in the chip's order: the PRG registers' bits are in reverse.
class Mapper82 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (addr < 0x7400) {
            // a write enable each for $6000-$67FF, $6800-$6FFF and $7000-$73FF
            if (0x6000 <= addr && ((state_.ram_unlocked >> ((addr >> 11) & 0x03)) & 1)) {
                Mapper::mem_write_low_range(addr, val);
            }
            return;
        }

        switch (addr) {
        case 0x7EF0:
        case 0x7EF1:
            set_chr_bank_index((state_.chr_swapped ? 4 : 0) + (addr & 1) * 2, val & 0xFE, val | 0x01);
            break;
        case 0x7EF2:
        case 0x7EF3:
        case 0x7EF4:
        case 0x7EF5:
            set_chr_bank_index(addr - 0x7EF2 + (state_.chr_swapped ? 0 : 4), val);
            break;
        case 0x7EF6: {
            emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
            bool swapped = (val & 0x02) != 0;
            if (state_.chr_swapped != swapped) {
                state_.chr_swapped = swapped;
                for (u8 i = 0; i < 4; i++) {
                    std::swap(mem_banks.chr[i], mem_banks.chr[i + 4]);
                }
                update_chr_bank_pointers();
            }
            break;
        }
        case 0x7EF7:
        case 0x7EF8:
        case 0x7EF9: {
            static constexpr u8 RAM_KEYS[3] = {0xCA, 0x69, 0x84};
            u8 region = addr - 0x7EF7;
            u8 bit = 1 << region;
            state_.ram_unlocked = (val == RAM_KEYS[region]) ? (state_.ram_unlocked | bit) : (state_.ram_unlocked & ~bit);
            break;
        }
        case 0x7EFA:
        case 0x7EFB:
        case 0x7EFC:
            if (cart.mapper_id == 552) {
                val = ((val & 0x01) << 7) | ((val & 0x02) << 5) | ((val & 0x04) << 3) | ((val & 0x08) << 1) | ((val & 0x10) >> 1) | ((val & 0x20) >> 3);
            }
            set_prg_bank_index(addr - 0x7EFA, val >> 2);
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
        u8 ram_unlocked;
        bool chr_swapped;
    };

    State state_ = {};
};

} // namespace mite
