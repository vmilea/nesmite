#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>
#include <emu/mapper/mapper.hpp>

namespace mite {

// The IRQ counter of Konami's VRC4, VRC6 and VRC7, part of their saved state. It counts CPU cycles,
// or scanlines with a prescaler. It isn't stepped: it's brought up to date when its registers are
// written and when it overflows, at the mapper's deadline. There's a copy per MapperFamily using
// it, as one family's code can't call into another.
template <MapperFamily FAMILY>
struct VrcIrq final
{
    MITE_NEVER_INLINE void write_control(u8 val)
    {
        catch_up();
        control = val & 0x07;
        if (control & ENABLED) {
            counter = latch;
            prescaler = PRESCALER_PERIOD;
        }
        emu_remove_irq_source(IRQ_SOURCE_EXTERNAL); // IRQ acknowledged
        schedule();
    }

    MITE_NEVER_INLINE void acknowledge()
    {
        catch_up();
        control = (control & ~ENABLED) | ((control & ENABLED_AFTER_ACK) << 1);
        emu_remove_irq_source(IRQ_SOURCE_EXTERNAL);
        schedule();
    }

    MITE_NEVER_INLINE void on_deadline()
    {
        MITE_ASSERT(control & ENABLED);

        catch_up();
        schedule();
    }

    u32 time; // when counter and prescaler were last brought up to date
    s16 prescaler;
    u8 latch;
    u8 control;
    u8 counter;
    u8 padding_[3]; // saved

private:
    static constexpr s16 PRESCALER_PERIOD = 341; // in thirds of a CPU cycle: a scanline
    static constexpr u8 ENABLED_AFTER_ACK = 0x01;
    static constexpr u8 ENABLED = 0x02;
    static constexpr u8 CYCLE_MODE = 0x04;

    MITE_NEVER_INLINE void catch_up()
    {
        u32 now = emu_device_time();
        u32 cycles = now - time;
        time = now;
        if (!(control & ENABLED)) {
            return;
        }

        u32 clocks = cycles;
        if (!(control & CYCLE_MODE)) {
            // 3 off the prescaler per cycle, a clock and 341 back on when it reaches 0 or below
            s32 left = prescaler - (s32)(cycles * 3);
            clocks = (left <= 0) ? ((u32)-left / PRESCALER_PERIOD + 1) : 0;
            prescaler = (s16)(left + (s32)(clocks * PRESCALER_PERIOD));
        }

        // $FF reloads from the latch and raises the IRQ, any other value increments
        u32 count = counter + clocks;
        if (0xFF < count) {
            u32 reload = latch;
            count = reload + (count - 0x100) % (0x100 - reload);
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        }
        counter = (u8)count;
    }

    // sets the deadline to the next overflow, needs the counter up to date
    MITE_NEVER_INLINE void schedule() const
    {
        if (!(control & ENABLED)) {
            emu_set_mapper_deadline(std::nullopt);
            return;
        }

        u32 clocks = 0x100 - counter;
        u32 cycles = clocks;
        if (!(control & CYCLE_MODE)) {
            cycles = (prescaler + (clocks - 1) * PRESCALER_PERIOD + 2) / 3;
        }
        emu_set_mapper_deadline(time + cycles);
    }
};

} // namespace mite
