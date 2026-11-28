#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/cycle_irq.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Sunsoft-3
class Mapper67 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_CYCLE_IRQ;

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.irq.time = emu_device_time();
        state_.irq.cycles_left = 1;
        set_prg_bank_index(1, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xF800) {
        case 0x8800:
        case 0x9800:
        case 0xA800:
        case 0xB800:
            set_chr_bank_index((addr >> 12) - 8, val);
            break;
        case 0xC800: { // high byte, then low byte
            state_.irq.catch_up();
            u16 count = (u16)(state_.irq.cycles_left - 1);
            count = state_.irq_low_byte_next ? ((count & 0xFF00) | val) : (u16)((count & 0x00FF) | (val << 8));
            state_.irq.cycles_left = count + 1u;
            state_.irq_low_byte_next = !state_.irq_low_byte_next;
            state_.irq.schedule();
            break;
        }
        case 0xD800:
            state_.irq.catch_up();
            state_.irq.enabled = (val & 0x10) != 0;
            state_.irq_low_byte_next = false;
            state_.irq.schedule();
            break;
        case 0xE800:
            emu_set_nametable_layout(NAMETABLE_LAYOUTS[(val & 0x03) ^ 0x02]);
            break;
        case 0xF800:
            set_prg_bank_index(0, val & 0x0F);
            break;
        default:
            if (!(addr & 0x0800)) {
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            }
            break;
        }
    }

    void on_deadline() override
    {
        state_.irq.catch_up();
    }

    void pause(u32 cycles) override
    {
        state_.irq.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    // saved as a whole
    struct State final
    {
        CycleIrq irq;
        bool irq_low_byte_next;
        u8 padding_[3]; // saved
    };

    State state_ = {};
};

} // namespace mite
