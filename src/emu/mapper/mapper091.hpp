#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/cycle_irq.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/ppu_mapper.hpp>

namespace mite {

// J.Y. Company JY830623C (submapper 0) and EJ-006-1 (submapper 1): registers at $6000-$7FFF, and an IRQ after 64 rises
// of PPU A12 (0) or a count of CPU cycles (1). Their games restart it each time.
class Mapper91 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_CYCLE_IRQ;

private:
    // as on the J.Y. Company ASIC (Mapper90)
    static constexpr u16 IRQ_COUNTER_DOT = 261;
    static constexpr u8 IRQ_A12_RISES = 64;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.cycle_irq.time = emu_device_time();
        apply_outer_bank();
    }

    void mem_write_low_range(u16 addr, u8 val) override
    {
        if (addr < 0x6000) {
            return;
        }

        switch (addr & ((cart.submapper == 1) ? 0x7007 : 0x7003)) {
        case 0x6000:
        case 0x6001:
        case 0x6002:
        case 0x6003:
            set_chr_bank_index(addr & 0x03, val | ((state_.outer_bank & 0x01) << 8));
            break;
        case 0x6004:
        case 0x6005:
            emu_set_nametable_layout((addr & 0x01) ? NAMETABLE_LAYOUT_V_MIRRORING : NAMETABLE_LAYOUT_H_MIRRORING);
            break;
        case 0x6006:
            state_.irq_cycles = (state_.irq_cycles & 0xFF00) | val;
            break;
        case 0x6007:
            state_.irq_cycles = (u16)((state_.irq_cycles & 0x00FF) | (val << 8));
            break;
        case 0x7000:
        case 0x7001:
            set_prg_bank_index(addr & 0x01, (val & 0x0F) | outer_prg_bits());
            break;
        case 0x7002: // submapper 0
        case 0x7006:
            set_irq_enabled(false);
            break;
        case 0x7003: // submapper 0
        case 0x7007:
            set_irq_enabled(true);
            break;
        default:
            break;
        }
    }

    void mem_write(u16 addr, u8 val) override
    {
        if (addr < 0xA000 && cart.submapper != 1) {
            state_.outer_bank = val;
            apply_outer_bank();
        }
    }

    void update_scanline_counter() override
    {
        // As on the ASIC, A12 rises with each pattern fetch from $1000 after a nametable fetch: the sprites' 8 (8x16
        // sprites are taken as fetched from there, as empty slots are) and the background's 34.
        u8 ctrl = ppu_ctrl_reg();
        count_a12_rises(((ctrl & 0x28) ? 8 : 0) + ((ctrl & 0x10) ? 34 : 0));
    }

    void on_ppu_a12_rise() override
    {
        count_a12_rises(1);
    }

    void on_deadline() override
    {
        state_.cycle_irq.catch_up();
    }

    void pause(u32 cycles) override
    {
        state_.cycle_irq.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    u8 outer_prg_bits() const
    {
        return (state_.outer_bank & 0x06) << 3;
    }

    // keeps the inner registers, which are the banks' lower bits
    MITE_COLD void apply_outer_bank() const
    {
        u8 outer = outer_prg_bits();
        set_prg_bank_index((mem_banks.prg[0].index & 0x0F) | outer, (mem_banks.prg[1].index & 0x0F) | outer, outer | 0x0E,
            outer | 0x0F);
        for (u8 slot = 0; slot < 4; slot++) {
            mem_banks.chr[slot].index = (mem_banks.chr[slot].index & 0xFF) | ((state_.outer_bank & 0x01) << 8);
        }
        update_chr_bank_pointers();
    }

    // also restarts the count, and acknowledges the IRQ
    MITE_NEVER_INLINE void set_irq_enabled(bool enabled)
    {
        emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
        if (cart.submapper == 1) {
            // counts down by 5 every 4 cycles
            CycleIrq& irq = state_.cycle_irq;
            irq.catch_up();
            irq.enabled = enabled;
            irq.cycles_left = state_.irq_cycles * 4u / 5;
            irq.schedule();
        } else {
            state_.a12_rises = 0;
            state_.a12_irq_enabled = enabled;
            ppu_set_scanline_counter_dot(enabled ? IRQ_COUNTER_DOT : UINT16_MAX);
        }
    }

    MITE_NEVER_INLINE void count_a12_rises(u8 rises)
    {
        if (!state_.a12_irq_enabled) {
            return;
        }
        state_.a12_rises += rises;
        if (state_.a12_rises >= IRQ_A12_RISES) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
            state_.a12_irq_enabled = false;
            ppu_set_scanline_counter_dot(UINT16_MAX);
        }
    }

    // saved as a whole
    struct State final
    {
        CycleIrq cycle_irq; // submapper 1
        u16 irq_cycles; // submapper 1, in fifths of 4 cycles
        u8 outer_bank; // $8000-$9FFF, submapper 0
        u8 a12_rises; // submapper 0
        bool a12_irq_enabled; // submapper 0
        u8 padding_[3]; // saved
    };

    State state_ = {};
};

} // namespace mite
