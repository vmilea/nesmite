#pragma once

#include <base/min_max.hpp>
#include <emu/apu_emu.hpp>
#include <emu/bus_emu.hpp>
#include <emu/cpu.hpp>
#include <emu/ppu_emu.hpp>

namespace mite {

extern u32 next_event_time;

MITE_NEVER_INLINE void handle_dma(bool cpu_is_reading, u16 addr);

MITE_NEVER_INLINE void handle_events();

namespace emu_detail {

using MemReadOp = u8 (*)(u16 addr);

enum TickFlags
{
    TICK_SKIP_NOTHING = 0x00,
    TICK_SKIP_DEVICES = 0x01, // no PPU ticks before the access, no events
};

// RAM, reading has no side effects
inline constexpr u16 SIDE_EFFECT_FREE_ADDR = 0x0000;

// A DMA started inside a batch would stretch it past the deadline, so don't skip when one is pending.
MITE_ALWAYS_INLINE bool can_skip_devices(u16 final_dot, u16 cycles)
{
    return final_dot < first_relevant_dot_for_tick && (s32)(emu.cpu_time + cycles - next_event_time) < 0 && !dma.pending;
}

MITE_ALWAYS_INLINE void run_due_events()
{
    // >= (rather than ==) so that a missed deadline fires late instead of never
    if ((s32)(emu.cpu_time - next_event_time) >= 0) [[unlikely]] {
        handle_events();
    }
}

template <TickFlags Flags>
MITE_ALWAYS_INLINE void dma_cycle_first_phase()
{
    emu.cpu_time++;

    if constexpr (!(Flags & TICK_SKIP_DEVICES)) {
        ppu_tick();
        ppu_tick();
    }
}

template <TickFlags Flags>
MITE_ALWAYS_INLINE void dma_cycle_second_phase()
{
    run_due_events(); // DMA cycles are not covered by the batch test
    if constexpr (!(Flags & TICK_SKIP_DEVICES)) {
        ppu_tick();
    }
}

template <TickFlags Flags>
MITE_ALWAYS_INLINE void cpu_cycle_first_phase(bool cpu_is_reading, u16 addr)
{
    // A skipping batch starts without a pending DMA, and only its access can request one.
    if constexpr (!(Flags & TICK_SKIP_DEVICES)) {
        if (dma.pending) [[unlikely]] {
            handle_dma(cpu_is_reading, addr);
        }
    }

    emu.cpu_time++;

    if constexpr (!(Flags & TICK_SKIP_DEVICES)) {
        ppu_tick();
        ppu_tick();
    } else {
        emu.dot += 2; // nothing is due before the access
    }
    if constexpr (!(Flags & TICK_SKIP_DEVICES)) {
        run_due_events();
    }
}

// ticks even after a skipped access, which may have made this dot relevant
MITE_ALWAYS_INLINE void cpu_cycle_second_phase()
{
    ppu_tick();
    cpu_begin_cycle(emu.interrupt_flags); // clears NMI_RAISED flag
}

// after anything that may have changed what the budget depends on
MITE_ALWAYS_INLINE void refresh_budget()
{
    s32 budget = 0;
    if (cpu_latches_no_interrupt(emu.interrupt_flags) && cpu.interrupt_flag_history == 0 && !dma.pending) {
        // stop short of the next PPU dot that matters and of the next event
        // dots / 3 without a division (a library call on the M0+), exact up to 65535
        s32 dots = max(first_relevant_dot_for_tick - emu.dot - 1, 0);
        s32 cycles = (s32)(next_event_time - emu.cpu_time) - 1;
        budget = max(min((s32)((u32)dots * 0xAAAB >> 17), cycles), (s32)0);
    }
    cpu.budget = budget;
    cpu.budget_granted = budget;
}

// runs the skipped cycles past the budget one by one, as a device or an interrupt may act on them
MITE_NEVER_INLINE inline void run_overrun()
{
    MITE_ASSERT(cpu.budget < 0);

    s32 overrun = -cpu.budget;
    cpu.budget = 0;
    cpu.budget_granted = 0;
    do {
        cpu_cycle_first_phase<TICK_SKIP_NOTHING>(/*cpu_is_reading=*/true, SIDE_EFFECT_FREE_ADDR);
        cpu_cycle_second_phase();
    } while (--overrun != 0);
}

// brings emu.cpu_time up to date with the skipped cycles
MITE_ALWAYS_INLINE void catch_up()
{
    // nothing happens on those within the budget
    s32 quiet = cpu.budget_granted - max(cpu.budget, (s32)0);
    emu.dot += quiet * 3;
    emu.cpu_time += quiet;

    if (cpu.budget < 0) [[unlikely]] {
        run_overrun();
    } else {
        cpu.budget_granted = cpu.budget;
    }
}

MITE_NEVER_INLINE inline void catch_up_not_inlined()
{
    catch_up();
    refresh_budget();
}

// Catches up, then runs an access with side effects. It skips the PPU and the events if they have
// nothing to do before the access ends.
template <u16 AccessCycles, typename Access>
MITE_ALWAYS_INLINE void access_with_catch_up(Access&& access)
{
    u16 cycles = cpu.budget_granted - cpu.budget + AccessCycles;
    u16 final_dot = emu.dot + cycles * 3;
    bool skip_devices = can_skip_devices(final_dot, cycles);
    catch_up();
    if (skip_devices) [[likely]] {
        access.template operator()<TICK_SKIP_DEVICES>();
    } else {
        access.template operator()<TICK_SKIP_NOTHING>();
    }
    refresh_budget();
}

// Each slow path is a full copy of the catch-up, so only frequent accesses get their own: zero-page
// writes and dummy reads share the general ones, whose address decoding costs little next to the
// catch-up. A read-modify-write catches up once for both of its cycles.
template <MemReadOp MemOp>
MITE_NEVER_INLINE u8 begin_read_cycle(u16 addr)
{
    u8 result;
    access_with_catch_up<1>([&]<TickFlags Flags>() MITE_LAMBDA_ALWAYS_INLINE {
        cpu_cycle_first_phase<Flags>(/*cpu_is_reading=*/true, addr);
        result = MemOp(addr);
        cpu_cycle_second_phase();
    });
    return result;
}

MITE_NEVER_INLINE inline void begin_write_cycle(u16 addr, u8 val)
{
    access_with_catch_up<1>([&]<TickFlags Flags>() MITE_LAMBDA_ALWAYS_INLINE {
        cpu_cycle_first_phase<Flags>(/*cpu_is_reading=*/false, addr);
        mem_write_inlined(addr, val);
        cpu_cycle_second_phase();
    });
}

MITE_NEVER_INLINE inline void begin_two_stage_write_cycle(u16 addr, u8 dummy_val, u8 val)
{
    access_with_catch_up<2>([&]<TickFlags Flags>() MITE_LAMBDA_ALWAYS_INLINE {
        cpu_cycle_first_phase<Flags>(/*cpu_is_reading=*/false, addr);
        mem_write_inlined(addr, dummy_val);
        cpu_cycle_second_phase();
        // the dummy write may have made this cycle's dots relevant
        cpu_cycle_first_phase<TICK_SKIP_NOTHING>(/*cpu_is_reading=*/false, addr);
        mem_write_inlined(addr, val);
        cpu_cycle_second_phase();
    });
}

} // namespace emu_detail

//
// DMA interface
//

MITE_ALWAYS_INLINE void dma_advance()
{
    // phases are flipped because DMA starts with a halt cycle
    // events are checked on every DMA cycle, so only the PPU can be skipped
    u16 final_dot = emu.dot + 3;
    bool skip_ppu = (final_dot < first_relevant_dot_for_tick);
    if (skip_ppu) {
        emu.dot = final_dot;
        emu_detail::dma_cycle_second_phase<emu_detail::TICK_SKIP_DEVICES>();
        emu_detail::dma_cycle_first_phase<emu_detail::TICK_SKIP_DEVICES>();
    } else {
        emu_detail::dma_cycle_second_phase<emu_detail::TICK_SKIP_NOTHING>();
        emu_detail::dma_cycle_first_phase<emu_detail::TICK_SKIP_NOTHING>();
    }
}

//
// CPU interface
//
// The CPU loop keeps the budget in a local. The accesses take it by reference and pass it through
// cpu.budget only to catch up.
//

MITE_ALWAYS_INLINE void cpu_sync(s32& budget)
{
    if (budget != cpu.budget_granted) [[likely]] {
        cpu.budget = budget;
        emu_detail::catch_up_not_inlined();
        budget = cpu.budget;
    }
}

MITE_ALWAYS_INLINE void cpu_sync()
{
    cpu_sync(cpu.budget);
}

// Call after clearing the I flag. If an IRQ is active, the cycles from now on must poll it, so the
// budget ends here. The skipped ones ran with the flag still set.
MITE_ALWAYS_INLINE void cpu_revoke_budget_if_latching(s32& budget)
{
    if (budget > 0 && !cpu_latches_no_interrupt(emu.interrupt_flags)) {
        cpu.budget_granted -= budget;
        budget = 0;
    }
}

// clang-format off
MITE_ALWAYS_INLINE u8 cpu_read_i_ram(s32& budget, u16 addr)
{
    budget--;
    return mem_read_i_ram_inlined(addr);
}

MITE_ALWAYS_INLINE u16 cpu_read_zp_u16(s32& budget, u16 addr)
{
    budget -= 2;
    u8 lo = mem_read_i_ram_inlined(addr);
    u8 hi = mem_read_i_ram_inlined((addr + 1) & 0xFF);
    return pack_u16(lo, hi);
}

MITE_ALWAYS_INLINE u8 cpu_read(s32& budget, u16 addr)
{
    if (0x8000 <= addr) [[likely]] {
        // $8000-$FFFF PRG ROM
        budget--;
        return prg_data[addr >> 13][addr];
    }
    if (addr < 0x2000) [[likely]] {
        // $0000-$1FFF RAM
        budget--;
        return ram_data[addr & 0x07FF];
    }
    if (0x6000 <= addr) [[unlikely]] {
        // $6000-$7FFF PRG RAM
        budget--;
        return prg_r_data[addr & cart.prg_ram_bits_mask];
    }
    cpu.budget = budget;
    u8 val = emu_detail::begin_read_cycle<mem_read_inlined>(addr);
    budget = cpu.budget;
    return val;
}

MITE_ALWAYS_INLINE u16 cpu_pure_read_u16(s32& budget, u16 addr)
{
    MITE_ASSERT(addr <= (0x2000 - 2) || 0x4020 <= addr); // reading must have no side-effects

    budget -= 2;
    bool adjacent = !((addr ^ (addr + 1)) >> 11);
    if (0x8000 <= addr) [[likely]] {
        // $8000-$FFFF PRG ROM
        auto p = &prg_data[addr >> 13][addr];
        if (adjacent) [[likely]] {
            return pack_u16(p[0], p[1]);
        }
        return pack_u16(*p, mem_pure_read_inlined(addr + 1)); // may wrap to $0000
    }
    if (addr < 0x2000) [[likely]] {
        // $0000-$1FFF RAM
        auto p = &ram_data[addr & 0x07FF];
        if (adjacent) [[likely]] {
            return pack_u16(p[0], p[1]);
        }
        u8 hi = ram_data[(addr + 1) & 0x07FF];
        return pack_u16(*p, hi);
    }
    if (0x6000 <= addr) [[unlikely]] {
        // $6000-$7FFF PRG RAM
        auto p = &prg_r_data[addr & cart.prg_ram_bits_mask];
        if (adjacent) [[likely]] {
            return pack_u16(p[0], p[1]);
        }
        return pack_u16(*p, mem_pure_read_inlined(addr + 1)); // may cross into ROM
    }
    return 0;
}

MITE_ALWAYS_INLINE void cpu_dummy_read(s32& budget, u16 addr)
{
    if (0x6000 <= addr || addr < 0x2000) [[likely]] {
        budget--;
    } else {
        cpu.budget = budget;
        emu_detail::begin_read_cycle<mem_read_inlined>(addr); // the devices see it, as on the bus
        budget = cpu.budget;
    }
}

MITE_ALWAYS_INLINE void cpu_ignorable_read(s32& budget, u16 addr)
{
    budget--;
}

MITE_ALWAYS_INLINE u8 cpu_sync_read(s32& budget, u16 addr)
{
    cpu.budget = budget;
    u8 val = emu_detail::begin_read_cycle<mem_pure_read_inlined>(addr);
    budget = cpu.budget;
    return val;
}

MITE_ALWAYS_INLINE void cpu_write_i_ram(s32& budget, u16 addr, u8 val)
{
    if (budget >= 1) [[likely]] {
        budget--;
        mem_write_i_ram_inlined(addr, val);
    } else {
        cpu.budget = budget;
        emu_detail::begin_write_cycle(addr, val);
        budget = cpu.budget;
    }
}

MITE_ALWAYS_INLINE void cpu_two_stage_write_i_ram(s32& budget, u16 addr, u8 val)
{
    if (budget >= 2) [[likely]] {
        budget -= 2;
        mem_write_i_ram_inlined(addr, val);
    } else {
        cpu.budget = budget;
        emu_detail::begin_two_stage_write_cycle(addr, val, val);
        budget = cpu.budget;
    }
}

MITE_ALWAYS_INLINE void cpu_write(s32& budget, u16 addr, u8 val)
{
    if (addr < 0x2000 && budget >= 1) [[likely]] {
        // $0000-$1FFF RAM
        budget--;
        ram_data[addr & 0x07FF] = val;
    } else {
        cpu.budget = budget;
        emu_detail::begin_write_cycle(addr, val);
        budget = cpu.budget;
    }
}

MITE_ALWAYS_INLINE void cpu_two_stage_write(s32& budget, u16 addr, u8 dummy_val, u8 val)
{
    if (addr < 0x2000 && budget >= 2) [[likely]] {
        // $0000-$1FFF RAM, the dummy write is overwritten
        budget -= 2;
        ram_data[addr & 0x07FF] = val;
    } else {
        cpu.budget = budget;
        emu_detail::begin_two_stage_write_cycle(addr, dummy_val, val);
        budget = cpu.budget;
    }
}
// clang-format on

} // namespace mite
