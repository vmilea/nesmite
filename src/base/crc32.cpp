#include <base/crc32.hpp>
#include <array>

namespace mite {

// The CRC of each nibble, for two steps per byte instead of eight, at the cost of a small table
static constexpr auto CRC32_NIBBLES = [] {
    std::array<u32, 16> table = {};
    for (u32 i = 0; i < 16; i++) {
        u32 crc = i;
        for (int bit = 0; bit < 4; bit++) {
            crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1)));
        }
        table[i] = crc;
    }
    return table;
}();

MITE_COLD u32 crc32(const byte* data, u32 size, u32 crc)
{
    crc = ~crc;
    for (u32 i = 0; i < size; i++) {
        crc ^= (u8)data[i];
        crc = (crc >> 4) ^ CRC32_NIBBLES[crc & 15];
        crc = (crc >> 4) ^ CRC32_NIBBLES[crc & 15];
    }
    return ~crc;
}

} // namespace mite
