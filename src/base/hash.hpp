#pragma once

#include <base/common.hpp>
#include <base/span.hpp>

namespace mite {

inline constexpr u32 FNV1A_BASIS = 2166136261u;

// 32-bit FNV-1a, continued from a previous hash
inline u32 fnv1a(Span<const byte> data, u32 hash = FNV1A_BASIS)
{
    for (byte b : data) {
        hash = (hash ^ (u8)b) * 16777619u;
    }
    return hash;
}

} // namespace mite
