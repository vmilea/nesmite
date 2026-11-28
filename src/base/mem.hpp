#pragma once

#include <base/assert.hpp>
#include <base/common.hpp>
#include <cstring>
#include <memory>

namespace mite {

// Knowing the alignment, GCC copies small blocks inline (on RISC-V, the library memcpy copies them
// a byte at a time).
template <typename T>
MITE_ALWAYS_INLINE void mem_copy_aligned4(T& dst, const T& src)
{
    MITE_ASSERT(reinterpret_cast<uintptr_t>(&dst) % 4 == 0 && reinterpret_cast<uintptr_t>(&src) % 4 == 0);
    memcpy(std::assume_aligned<4>(&dst), std::assume_aligned<4>(&src), sizeof(T));
}

// Unlike memset, fills small blocks with inline word stores on both cores (on RISC-V, the library
// memset fills those under 32 bytes a byte at a time; on ARM, it costs a call).
template <typename T>
MITE_ALWAYS_INLINE void mem_fill_aligned4(T& dst, u8 value)
{
    static_assert(sizeof(T) % 4 == 0 && sizeof(T) <= 32);

    MITE_ASSERT(reinterpret_cast<uintptr_t>(&dst) % 4 == 0);
    auto p_dst = reinterpret_cast<u8*>(std::assume_aligned<4>(&dst));
    u32 word = value * 0x01010101u;
#pragma GCC unroll 8
    for (size_t i = 0; i < sizeof(T); i += 4) {
        memcpy(p_dst + i, &word, 4);
    }
}

// Zeroes a 4-byte-aligned array in 32-byte chunks. The M0+ can't inline a fill this large in one go
// (GCC lowers it to the bootrom's byte-at-a-time memset, and the 4-byte memcpy trick of
// mem_fill_aligned4 only holds under 32 bytes), while the chunks stay inline on every core.
template <typename T, size_t N>
MITE_ALWAYS_INLINE void mem_zero_aligned4(T (&dst)[N])
{
    static_assert(sizeof(T) * N % 32 == 0);
    MITE_ASSERT(reinterpret_cast<uintptr_t>(dst) % 4 == 0);
    u8* p = reinterpret_cast<u8*>(std::assume_aligned<4>(dst));
    for (size_t i = 0; i < sizeof(T) * N; i += 32) {
        auto& chunk = *reinterpret_cast<u32(*)[8]>(p + i);
        mem_fill_aligned4(chunk, 0);
    }
}

// Loads three words into named locals: on the M0+, the names let the allocator schedule the tile
// loop two instructions shorter than indexing the array.
MITE_ALWAYS_INLINE void mem_load3_words(const u32* src, u32& a, u32& b, u32& c)
{
    a = src[0];
    b = src[1];
    c = src[2];
}

} // namespace mite
