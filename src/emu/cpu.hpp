#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

// CPU interrupt flags
inline constexpr u8 CPU_FLAG_NMI_RAISED = 1 << 0;
inline constexpr u8 CPU_FLAG_IRQ_ACTIVE = 1 << 1;

// CPU status flags
inline constexpr u8 CPU_C = 1 << 0; // carry
inline constexpr u8 CPU_Z = 1 << 1; // zero
inline constexpr u8 CPU_I = 1 << 2; // IRQ inhibition
inline constexpr u8 CPU_D = 1 << 3; // decimal mode
inline constexpr u8 CPU_B = 1 << 4; // break
inline constexpr u8 CPU_U = 1 << 5; // unused
inline constexpr u8 CPU_V = 1 << 6; // overflow
inline constexpr u8 CPU_N = 1 << 7; // negative

// in Cpu::interrupt_flag_history, the interrupts latched in the newest cycle (older ones shift left)
inline constexpr u32 CPU_HISTORY_IRQ = 0x00001000;
inline constexpr u32 CPU_HISTORY_NMI = 0x00002000;

struct CpuRegisters final
{
    u16 pc;
    u8 a;
    u8 x;
    u8 y;
    u8 s;
    u8 p;
};

// While cpu_steps() runs, pc, a, x, y, nz and budget live in its locals, and the copies here are stale
// (the budget is passed through here to catch up).
struct Cpu final
{
    // saved
    u16 pc;
    u32 a;
    u32 x;
    u32 y;
    u32 s;
    u32 p; // without N and Z
    u32 nz; // N and Z of the last result: Z if the low byte is 0, N from bit 15
    u32 interrupt_flag_history;

    // Not saved, reset after loading.
    //
    // How many more cycles the CPU can run on its own before the PPU, the APU, a mapper, a DMA or an
    // interrupt needs attention. RAM and ROM accesses only decrement it and leave emu.cpu_time behind.
    // Any other access first updates emu.cpu_time with the cycles skipped (budget_granted - budget).
    // The budget can go negative within an instruction: the cycles before it reached zero are then
    // skipped at once, and the ones after are run cycle by cycle, as something may happen during them.
    s32 budget;
    s32 budget_granted; // budget at the last update of emu.cpu_time
    bool stop_requested; // see cpu_stop(), false outside cpu_steps()
};

extern Cpu cpu;

void cpu_hard_reset();

void cpu_soft_reset();

// Runs until stopped, see cpu_stop().
void cpu_steps();

// Makes cpu_steps() return at the next instruction past the budget, within the scanline.
MITE_ALWAYS_INLINE void cpu_stop()
{
    cpu.stop_requested = true;
}

CpuRegisters cpu_registers();

// S, current even while cpu_steps() runs (mappers can't see cpu on the board)
MITE_MAPPER_API u8 cpu_stack_pointer();

MITE_ALWAYS_INLINE void cpu_begin_cycle(u8& interrupt_flags)
{
    // Two bits per cycle, newest at bits 12-13. That leaves room for an NMI latched in the last cycle of
    // an instruction to survive an 8-cycle one, and for the right shifts of taken branches.
    cpu.interrupt_flag_history <<= 2;
    if (interrupt_flags) [[unlikely]] {
        // IRQ test is level triggered
        if ((interrupt_flags & CPU_FLAG_IRQ_ACTIVE) && !(cpu.p & CPU_I)) {
            cpu.interrupt_flag_history |= CPU_HISTORY_IRQ;
        }
        // NMI is edge-triggered
        if (interrupt_flags & CPU_FLAG_NMI_RAISED) {
            cpu.interrupt_flag_history |= CPU_HISTORY_NMI;
            interrupt_flags &= ~CPU_FLAG_NMI_RAISED;
        }
    }
}

// whether cpu_begin_cycle() would latch nothing
MITE_ALWAYS_INLINE bool cpu_latches_no_interrupt(u8 interrupt_flags)
{
    return interrupt_flags == 0 || (interrupt_flags == CPU_FLAG_IRQ_ACTIVE && (cpu.p & CPU_I));
}

//
// serialization
//

template <typename Serializer>
void cpu_serialize(Serializer& s);

} // namespace mite
