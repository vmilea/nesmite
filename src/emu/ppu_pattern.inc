#pragma once

#include <emu/common.hpp>
#include <cstdint>
#if defined(__ARM_ARCH_8M_MAIN__)
#include <arm_acle.h>
#endif

namespace mite {

// Reverses the bits of both bytes of (pattern_lo | pattern_hi << 8). Without an instruction for it,
// out of line, as sprites rarely flip.
#if defined(__ARM_ARCH_8M_MAIN__)
MITE_ALWAYS_INLINE static u32 reverse_patterns(u32 patterns)
{
    return __rev(__rbit(patterns));
}
#elif defined(__riscv)
MITE_ALWAYS_INLINE static u32 reverse_patterns(u32 patterns)
{
    return __builtin_riscv_brev8_32(patterns);
}
#else
MITE_NEVER_INLINE static u32 reverse_patterns(u32 patterns)
{
    patterns = ((patterns & 0xF0F0) >> 4) | ((patterns & 0x0F0F) << 4);
    patterns = ((patterns & 0xCCCC) >> 2) | ((patterns & 0x3333) << 2);
    patterns = ((patterns & 0xAAAA) >> 1) | ((patterns & 0x5555) << 1);
    return patterns;
}
#endif

MITE_ALWAYS_INLINE static u8 pixel_pattern(u8 pattern_lo, u8 pattern_hi, u8 shift)
{
    u8 lo = (pattern_lo >> shift) & 0x01;
    u8 hi = (pattern_hi >> shift) & 0x01;
    return (hi << 1) | lo;
}

} // namespace mite
