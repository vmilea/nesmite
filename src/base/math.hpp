#pragma once

#include <base/assert.hpp>
#include <base/common.hpp>
#include <bit>

namespace mite {

constexpr bool has_alignment(size_t value, size_t alignment)
{
    MITE_ASSERT(std::has_single_bit(alignment)); // power of two

    return (value & (alignment - 1)) == 0;
}

constexpr size_t align_down(size_t value, size_t alignment)
{
    MITE_ASSERT(std::has_single_bit(alignment)); // power of two

    return value & ~(alignment - 1);
}

constexpr size_t align_up(size_t value, size_t alignment)
{
    MITE_ASSERT(std::has_single_bit(alignment)); // power of two

    return (value + (alignment - 1)) & ~(alignment - 1);
}

constexpr size_t round_down(size_t value, size_t granularity)
{
    MITE_ASSERT(0 < granularity);

    return value / granularity * granularity;
}

constexpr size_t round_up(size_t value, size_t granularity)
{
    MITE_ASSERT(0 < granularity);

    return (value + (granularity - 1)) / granularity * granularity;
}

constexpr size_t divide_rounding_up(size_t value, size_t divider)
{
    MITE_ASSERT(0 < divider);

    return (value + (divider - 1)) / divider;
}

inline u8 log2u(u32 value)
{
    MITE_ASSERT(std::has_single_bit(value)); // power of two

    return (u8)std::countr_zero(value); // position of the single set bit
}

} // namespace mite
