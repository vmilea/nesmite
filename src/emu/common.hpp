#pragma once

#include <base/common.hpp>

namespace mite {

// For hot data only carts with expansion audio use: the firmware keeps it at the end of the RAM slot
// its mappers run from, not zeroed at startup and overwritten by other carts' code.
#define MITE_EXPANSION_AUDIO_BSS __attribute__((section(".bss.expansion_audio")))

//
// misc
//

MITE_ALWAYS_INLINE u16 pack_u16(u8 lo, u8 hi)
{
    return (hi << 8) | lo;
}

} // namespace mite
