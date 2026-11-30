#pragma once

#include <emu/bus.hpp>
#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/basic_mapper.hpp>

namespace mite {

// The TXC protection chip and the Sachen JV001: a register that games set and read back at
// $4100-$4103, whose value reaches the banks on a write to $8000-$FFFF. The boards wire it to
// different data lines and banks.
class Mapper132 final : public BasicMapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_SACHEN;

private:
    MITE_NEVER_INLINE static bool is_jv001()
    {
        return cart.mapper_id == 136 || cart.mapper_id == 147 || cart.mapper_id == 172;
    }

    // mapper 172's lines are in reverse order
    static u8 reverse_6_bits(u8 val)
    {
        return (u8)(((val & 0x01) << 5) | ((val & 0x02) << 3) | ((val & 0x04) << 1) | ((val & 0x08) >> 1) | ((val & 0x10) >> 3) | ((val & 0x20) >> 5));
    }

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.invert = is_jv001();
    }

    u8 mem_read_low_range(u16 addr) override
    {
        u8 open_bus = open_bus_read(addr);
        u8 val = open_bus;
        if ((addr & 0x103) == 0x100 || ((addr & 0x100) && (cart.mapper_id == 132 || cart.mapper_id == 173))) {
            u8 mask = is_jv001() ? 0x0F : 0x07;
            u8 chip = (state_.accumulator & mask) | ((state_.inverter ^ (state_.invert ? 0xFF : 0)) & ~mask);
            update_y(chip);
            switch (cart.mapper_id) {
            case 36:
                val = (open_bus & 0xCF) | ((chip << 4) & 0x30);
                break;
            case 136:
                val = (open_bus & 0xC0) | (chip & 0x3F);
                break;
            case 147:
                val = (u8)(((chip & 0x3F) << 2) | ((chip & 0xC0) >> 6));
                break;
            case 172:
                val = (open_bus & 0xC0) | reverse_6_bits(chip);
                break;
            default:
                val = (open_bus & 0xF0) | (chip & 0x0F);
                break;
            }
            apply_banks();
        }
        return val;
    }

    MITE_NEVER_INLINE u8 chip_input(u8 val) const
    {
        switch (cart.mapper_id) {
        case 36:
            return (val >> 4) & 0x03;
        case 136:
            return val & 0x3F;
        case 147:
            return (u8)((val >> 2) | (val << 6));
        case 172:
            return reverse_6_bits(val);
        default:
            return val & 0x0F;
        }
    }

    MITE_NEVER_INLINE void update_y(u8 val)
    {
        state_.y = !state_.invert || (val & 0x10);
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (0x6000 <= addr) {
            return;
        }
        if (cart.mapper_id == 36 && (addr & 0xE200) == 0x4200) {
            state_.chr_bank = val;
        }

        u8 input = chip_input(val);
        u8 mask = is_jv001() ? 0x0F : 0x07;
        switch (addr & 0xE103) {
        case 0x4100:
            if (state_.increase) {
                state_.accumulator++;
            } else {
                state_.accumulator = (u8)(((state_.accumulator & ~mask) | (state_.staging & mask)) ^ (state_.invert ? 0xFF : 0));
            }
            break;
        case 0x4101:
            state_.invert = input & 0x01;
            break;
        case 0x4102:
            state_.staging = input & mask;
            state_.inverter = input & ~mask;
            break;
        case 0x4103:
            state_.increase = input & 0x01;
            break;
        default:
            break;
        }
        update_y(input);
        apply_banks();
    }

    void mem_write(u16 addr, u8 val) override
    {
        state_.output = (state_.accumulator & 0x0F) | (is_jv001() ? (state_.inverter & 0xF0) : ((state_.inverter & 0x08) << 1));
        update_y(chip_input(val));
        apply_banks();
    }

    MITE_NEVER_INLINE void apply_banks() const
    {
        u8 out = state_.output;
        switch (cart.mapper_id) {
        case 36:
            set_prg_bank_index(0, out & 0x03);
            set_chr_bank_index(0, state_.chr_bank);
            break;
        case 132:
            set_prg_bank_index(0, (out >> 2) & 0x01);
            set_chr_bank_index(0, out & 0x03);
            break;
        case 136:
            set_prg_bank_index(0, (out >> 4) & 0x01);
            set_chr_bank_index(0, out & 0x07);
            break;
        case 147:
            set_prg_bank_index(0, ((out & 0x20) >> 4) | (out & 0x01));
            set_chr_bank_index(0, (out & 0x1E) >> 1);
            break;
        case 172:
            set_chr_bank_index(0, out);
            emu_set_nametable_layout(state_.invert ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
            break;
        default: // 173
            if (cart.chr_rom_bank_count > 1) {
                set_chr_bank_index(0, (out & 0x01) | (state_.y ? 0x02 : 0) | ((out & 0x02) << 1));
            } else {
                set_chr_bank_kind(0, state_.y ? BANK_BINDING_ROM : BANK_BINDING_DISCONNECTED);
            }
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
        u8 accumulator;
        u8 inverter;
        u8 staging;
        u8 output;
        u8 chr_bank; // mapper 36
        bool invert;
        bool increase;
        bool y;
    };

    State state_ = {};
};

} // namespace mite
