#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/mapper/vrc_irq.hpp>

namespace mite {

// Konami VRC2 and VRC4 (mappers 21, 22, 23 and 25). The boards differ in the address lines that
// select a register; without a submapper, both of a mapper's wirings are decoded and the chip is
// taken for a VRC4. VRC2's microwire latch at $6000 is served by PRG RAM (see CartConfig::parse()).
class Mapper21 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_VRC;

    Mapper21()
    {
        // address bits read as A0 and A1, by mapper and submapper
        struct Wiring final
        {
            u8 a0_mask;
            u8 a1_mask;
        };
        static constexpr Wiring WIRINGS[4][4] = {
            {{0x42, 0x84}, {0x02, 0x04}, {0x40, 0x80}, {0x42, 0x84}}, // 21: VRC4a, VRC4c
            {{0x02, 0x01}, {0x02, 0x01}, {0x02, 0x01}, {0x02, 0x01}}, // 22: VRC2a
            {{0x05, 0x0A}, {0x01, 0x02}, {0x04, 0x08}, {0x01, 0x02}}, // 23: VRC4f, VRC4e, VRC2b
            {{0x0A, 0x05}, {0x02, 0x01}, {0x08, 0x04}, {0x02, 0x01}}, // 25: VRC4b, VRC4d, VRC2c
        };
        u8 row = (cart.mapper_id == 25) ? 3 : (cart.mapper_id - 21);
        u8 submapper = (cart.submapper < 4) ? cart.submapper : 0;
        a0_mask_ = WIRINGS[row][submapper].a0_mask;
        a1_mask_ = WIRINGS[row][submapper].a1_mask;
        is_vrc2_ = (cart.mapper_id == 22) || (cart.mapper_id != 21 && submapper == 3);
    }

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        apply_prg_banks(); // the others are bank 0
    }

    void mem_write(u16 addr, u8 val) override
    {
        u8 reg = ((addr & a0_mask_) != 0) | (((addr & a1_mask_) != 0) << 1);
        switch (addr >> 12) {
        case 0x8:
            state_.prg_bank = val & 0x1F;
            apply_prg_banks();
            break;
        case 0x9:
            if (is_vrc2_) {
                emu_set_nametable_layout((val & 0x01) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            } else if (reg < 2) {
                emu_set_nametable_layout(NAMETABLE_LAYOUTS[(val & 0x03) ^ 0x02]);
            } else if (reg == 2) {
                state_.prg_swap = val & 0x02;
                apply_prg_banks();
            }
            break;
        case 0xA:
            set_prg_bank_index(1, val & 0x1F);
            break;
        case 0xF:
            if (!is_vrc2_) {
                switch (reg) {
                case 0:
                    state_.irq.latch = (state_.irq.latch & 0xF0) | (val & 0x0F);
                    break;
                case 1:
                    state_.irq.latch = (state_.irq.latch & 0x0F) | (val << 4);
                    break;
                case 2:
                    state_.irq.write_control(val);
                    break;
                default:
                    state_.irq.acknowledge();
                    break;
                }
            }
            break;
        default: { // $B000-$EFFF: each 1 KiB CHR bank from two registers, low 4 bits and high 5 bits
            u8 slot = (((addr >> 12) - 0xB) << 1) | (reg >> 1);
            u16 bank = state_.chr_banks[slot];
            bank = (reg & 0x01) ? ((bank & 0x0F) | ((val & 0x1F) << 4)) : ((bank & 0x1F0) | (val & 0x0F));
            state_.chr_banks[slot] = bank;
            set_chr_bank_index(slot, (cart.mapper_id == 22) ? (bank >> 1) : bank); // VRC2a ignores the low bit
            break;
        }
        }
    }

    void on_deadline() override
    {
        state_.irq.on_deadline();
    }

    void pause(u32 cycles) override
    {
        state_.irq.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    void apply_prg_banks()
    {
        u8 second_last = cart.prg_rom_bank_count - 2;
        mem_banks.prg[0].index = state_.prg_swap ? second_last : state_.prg_bank;
        mem_banks.prg[2].index = state_.prg_swap ? state_.prg_bank : second_last;
        mem_banks.prg[3].index = cart.prg_rom_bank_count - 1;
        update_prg_bank_pointers();
    }

    // saved as a whole
    struct State final
    {
        u16 chr_banks[8]; // the register values
        u8 prg_bank; // at $8000, or $C000 when swapped
        u8 prg_swap; // VRC4
        u8 padding_[2]; // saved
        VrcIrq<FAMILY> irq;
    };

    State state_ = {};
    u8 a0_mask_ = 0;
    u8 a1_mask_ = 0;
    bool is_vrc2_ = false;
};

using Mapper22 = Mapper21;
using Mapper23 = Mapper21;
using Mapper25 = Mapper21;

} // namespace mite
