#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/cycle_irq.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Irem H3001
class Mapper65 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_CYCLE_IRQ;

private:
    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.irq.time = emu_device_time();
        set_prg_bank_index(0, 1, cart.prg_rom_bank_count - 2, cart.prg_rom_bank_count - 1); // games rely on this
    }

    void mem_write(u16 addr, u8 val) override
    {
        if ((addr & 0xF000) == 0xB000) {
            set_chr_bank_index(addr & 0x07, val);
            return;
        }

        switch (addr & 0xF007) {
        case 0x8000:
            set_prg_bank_index(state_.prg_swapped ? 2 : 0, val);
            break;
        case 0xA000:
            set_prg_bank_index(1, val);
            break;
        case 0x9000: {
            bool swapped = (val & 0x80) != 0;
            if (state_.prg_swapped != swapped) { // the switchable bank trades places with the fixed one at $C000
                state_.prg_swapped = swapped;
                const auto& prg = mem_banks.prg;
                set_prg_bank_index((u8)prg[2].index, (u8)prg[1].index, (u8)prg[0].index, (u8)prg[3].index);
            }
            break;
        }
        case 0x9001:
            if (val & 0x40) {
                emu_set_nametable_layout(NAMETABLE_LAYOUT_BANK0);
            } else {
                emu_set_nametable_layout((val & 0x80) ? NAMETABLE_LAYOUT_H_MIRRORING : NAMETABLE_LAYOUT_V_MIRRORING);
            }
            break;
        case 0x9003:
            state_.irq.catch_up();
            state_.irq.enabled = (val & 0x80) != 0;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            state_.irq.schedule();
            break;
        case 0x9004:
            state_.irq.catch_up();
            state_.irq.cycles_left = state_.irq_reload;
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            state_.irq.schedule();
            break;
        case 0x9005:
            state_.irq_reload = (u16)((state_.irq_reload & 0x00FF) | (val << 8));
            break;
        case 0x9006:
            state_.irq_reload = (state_.irq_reload & 0xFF00) | val;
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
        u16 irq_reload;
        bool prg_swapped;
        u8 padding_; // saved
    };

    State state_ = {};
};

} // namespace mite
