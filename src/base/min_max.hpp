#pragma once

#include <base/assert.hpp>

namespace mite {

template <typename T>
constexpr T min(T a, T b)
{
    return a < b ? a : b;
}

template <typename T>
constexpr T max(T a, T b)
{
    return a < b ? b : a;
}

template <typename T>
constexpr T clamp(T value, T min, T max)
{
    MITE_ASSERT(!(max < min));

    return value < min ? min : (max < value ? max : value);
}

} // namespace mite
