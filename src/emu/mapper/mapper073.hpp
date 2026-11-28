#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// Konami VRC3. Its IRQ counter counts CPU cycles up, in 16 or 8 bits, and reloads when it overflows. It isn't
// stepped: it's brought up to date when its registers are written and at the mapper's deadline.
class Mapper73 final : public Mapper
{
public:
    static constexpr MapperFamily FAMILY = MAPPER_FAMILY_VRC;

private:
    static constexpr u8 ENABLED_AFTER_ACK = 0x01;
    static constexpr u8 ENABLED = 0x02;
    static constexpr u8 EIGHT_BIT = 0x04;

    MITE_COLD void hard_reset() override
    {
        state_ = {};
        state_.time = emu_device_time();
        set_prg_bank_index(1, cart.prg_rom_bank_count - 1);
    }

    void mem_write(u16 addr, u8 val) override
    {
        switch (addr & 0xF000) {
        case 0x8000:
        case 0x9000:
        case 0xA000:
        case 0xB000: {
            u8 shift = ((addr >> 12) & 0x03) * 4;
            state_.latch = (u16)((state_.latch & ~(0x0F << shift)) | ((val & 0x0F) << shift));
            break;
        }
        case 0xC000:
            catch_up();
            state_.control = val & 0x07;
            if (state_.control & ENABLED) {
                state_.counter = state_.latch;
            }
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            schedule();
            break;
        case 0xD000:
            catch_up();
            state_.control = (state_.control & ~ENABLED) | ((state_.control & ENABLED_AFTER_ACK) << 1);
            emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
            schedule();
            break;
        case 0xF000:
            set_prg_bank_index(0, val & 0x07);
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

    u32 counter_mask()
    {
        return (state_.control & EIGHT_BIT) ? 0x00FF : 0xFFFF;
    }

    MITE_NEVER_INLINE void catch_up()
    {
        u32 now = emu_device_time();
        u32 cycles = now - state_.time;
        state_.time = now;
        if (!(state_.control & ENABLED)) {
            return;
        }

        u32 mask = counter_mask();
        u32 count = (state_.counter & mask) + cycles;
        if (mask < count) {
            u32 reload = state_.latch & mask;
            count = reload + (count - (mask + 1)) % (mask + 1 - reload);
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
        state_.counter = (u16)((state_.counter & ~mask) | count);
    }

    // sets the deadline to the next overflow, needs the counter up to date
    MITE_NEVER_INLINE void schedule()
    {
        if (state_.control & ENABLED) {
            u32 mask = counter_mask();
            emu_set_mapper_deadline(state_.time + (mask + 1 - (state_.counter & mask)));
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    // saved as a whole
    struct State final
    {
        u32 time; // when counter was last brought up to date
        u16 latch;
        u16 counter;
        u8 control;
        u8 padding_[3]; // saved
    };

    State state_ = {};
};

} // namespace mite
