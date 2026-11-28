#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>

namespace mite {

// A counter of CPU cycles that raises an IRQ at its end and stops (Irem H3001, Sunsoft-3), part of the mappers' saved
// state. It isn't stepped: it's brought up to date when its registers are written and at the mapper's deadline.
struct CycleIrq final
{
    MITE_NEVER_INLINE void catch_up()
    {
        u32 now = emu_device_time();
        u32 cycles = now - time;
        time = now;
        if (!enabled) {
            return;
        }

        if (cycles_left <= cycles) {
            cycles_left = 0;
            enabled = false;
            emu_add_irq_source(IRQ_SOURCE_EXTERNAL);
        } else {
            cycles_left -= cycles;
        }
    }

    // sets the deadline to the end, needs the counter up to date
    MITE_NEVER_INLINE void schedule() const
    {
        if (enabled) {
            emu_set_mapper_deadline(time + cycles_left);
        } else {
            emu_set_mapper_deadline(std::nullopt);
        }
    }

    u32 time; // when cycles_left was last brought up to date
    u32 cycles_left;
    bool enabled;
    u8 padding_[3]; // saved
};

} // namespace mite
