#pragma once

#include <base/common.hpp>

namespace mite {

// CRC-32 as computed by zlib (reflected, polynomial 0x04C11DB7), to check what's in flash. Continues
// the CRC of the data before, if given.
u32 crc32(const byte* data, u32 size, u32 crc = 0);

} // namespace mite
