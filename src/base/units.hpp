#pragma once

#include <base/common.hpp>

namespace mite {

constexpr u32 operator""_KiB(unsigned long long int value)
{
    return (u32)(1024 * value);
}

constexpr u32 operator""_MiB(unsigned long long int value)
{
    return (u32)(1024 * 1024 * value);
}

} // namespace mite
