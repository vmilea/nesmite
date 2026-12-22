#pragma once

#include <emu/common.hpp>

namespace mite {

// Cycle counts of code regions on the board, printed by scripts/device.py.
// Place MITE_PROFILE_BEGIN(n) / MITE_PROFILE_END(n) around the code being studied, covering every exit, and
// remove them before committing. They compile to nothing on other platforms.

// Shifts the rest of the function by n bytes (even) on the board, to average out code placement.
#define MITE_PROFILE_SHIFT(n) asm volatile(".rept " #n "/2\n\tnop\n\t.endr")

#ifdef MITE_PICO

inline constexpr u32 PROFILE_REGIONS = 8;

// read by scripts/device.py, which mirrors the layout
struct ProfileRegion final
{
    u64 cycles;
    u32 calls;
    u32 start;
};

extern "C" {
MITE_EXPORT inline ProfileRegion profile_regions[PROFILE_REGIONS];
}

// The barriers keep the region's memory accesses between the reads. Differences are shifted right by
// PROFILE_CYCLE_SHIFT.
MITE_ALWAYS_INLINE u32 profile_cycle_count()
{
    u32 cycles;
#ifdef __riscv
    asm volatile("csrr %0, mcycle" : "=r"(cycles)::"memory");
#else
    asm volatile("" ::: "memory");
#ifdef __ARM_ARCH_6M__ // Cortex-M0+
    // SysTick (see cycle_counter.cpp), counting down 24 bits, in the top bits for differences to wrap
    cycles = ~*reinterpret_cast<volatile u32*>(0xE000E018) << 8; // SYST_CVR
#else
    cycles = *reinterpret_cast<volatile u32*>(0xE0001004); // DWT_CYCCNT
#endif
    asm volatile("" ::: "memory");
#endif
    return cycles;
}

#ifdef __ARM_ARCH_6M__
inline constexpr u32 PROFILE_CYCLE_SHIFT = 8;
#else
inline constexpr u32 PROFILE_CYCLE_SHIFT = 0;
#endif

#define MITE_PROFILE_BEGIN(n) (profile_regions[n].start = profile_cycle_count())
#define MITE_PROFILE_END(n)                                                                            \
    do {                                                                                               \
        u32 profile_end_ = profile_cycle_count();                                                      \
        profile_regions[n].cycles += (profile_end_ - profile_regions[n].start) >> PROFILE_CYCLE_SHIFT; \
        profile_regions[n].calls++;                                                                    \
    } while (0)

#else

#define MITE_PROFILE_BEGIN(n) ((void)0)
#define MITE_PROFILE_END(n)   ((void)0)

#endif

} // namespace mite
