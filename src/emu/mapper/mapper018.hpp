#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>
#include <emu/memory.hpp>

namespace mite {

// Jaleco SS88006, without its voice chip. It sees four data bits, so each bank number takes two writes. Its IRQ counter
// counts CPU cycles down, in 16, 12, 8 or 4 bits. It isn't stepped: it's brought up to date when its registers are
// written and at the mapper's deadline.
class Mapper18 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_BANK_REGS;

private:
    static constexpr u8 ENABLED = 0x01;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.time = emu_device_time();
        set_prg_bank_index(3, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        val &= 0x0F;
        auto with_nibble = [&](u16 bank) {
            return (u8)((addr & 0x01) ? ((bank & 0x0F) | (val << 4)) : ((bank & 0xF0) | val));
        };
        u8 pair = (addr >> 1) & 0x01;
        switch (addr >> 12) {
        case 0x8:
        case 0x9: {
            u8 slot = (u8)(((addr >> 12) & 0x01) * 2 + pair);
            if (slot < 3) { // what would be the last is PRG RAM's protection, which games don't need
                set_prg_bank_index(slot, with_nibble(mem_banks.prg[slot].index));
            }
            break;
        }
        case 0xA:
        case 0xB:
        case 0xC:
        case 0xD: {
            u8 slot = (u8)(((addr >> 12) - 0xA) * 2 + pair);
            set_chr_bank_index(slot, with_nibble(mem_banks.chr[slot].index));
            break;
        }
        case 0xE: {
            u8 shift = (addr & 0x03) * 4;
            state_.reload = (u16)((state_.reload & ~(0x0F << shift)) | (val << shift));
            break;
        }
        case 0xF:
            switch (addr & 0x03) {
            case 0:
                catch_up();
                state_.counter = state_.reload;
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
                schedule();
                break;
            case 1:
                catch_up();
                state_.control = val;
                emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
                schedule();
                break;
            case 2: {
                static constexpr NametableLayout LAYOUTS[4] = {NAMETABLE_LAYOUT_H_MIRRORING, NAMETABLE_LAYOUT_V_MIRRORING, NAMETABLE_LAYOUT_BANK0, NAMETABLE_LAYOUT_BANK1};
                emu_set_nametable_layout(LAYOUTS[val & 0x03]);
                break;
            }
            }
            break;
        }
    }

    void on_deadline() override
    {
        catch_up();
        schedule();
    }

    void pause(u32 cycles) override
    {
        state_.time += cycles;
    }

    Span<byte> state() override
    {
        return state_bytes(state_);
    }

    MITE_ALWAYS_INLINE u32 counter_mask() const
    {
        if (state_.control & 0x08) {
            return 0x000F;
        }
        if (state_.control & 0x04) {
            return 0x00FF;
        }
        return (state_.control & 0x02) ? 0x0FFF : 0xFFFF;
    }

    // Bits above the counter's size keep their value. The IRQ comes when it wraps.
    MITE_NEVER_INLINE void catch_up()
    {
        u32 now = emu_device_time();
        u32 cycles = now - state_.time;
        state_.time = now;
        if (!(state_.control & ENABLED)) {
            return;
        }

        u32 mask = counter_mask();
        u32 count = state_.counter & mask;
        if (count < cycles) {
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
        state_.counter = (u16)((state_.counter & ~mask) | ((count - cycles) & mask));
    }

    // sets the deadline to the next wrap, needs the counter up to date
    MITE_NEVER_INLINE void schedule() const
    {
        if (state_.control & ENABLED) {
            emu_set_mapper_deadline(state_.time + (state_.counter & counter_mask()) + 1);
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    // saved as a whole
    struct State final
    {
        u32 time; // when counter was last brought up to date
        u16 reload;
        u16 counter;
        u8 control;
        u8 padding_[3]; // saved
    };

    State state_ = {};
};

} // namespace mite
