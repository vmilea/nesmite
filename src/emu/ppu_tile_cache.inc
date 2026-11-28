#pragma once

#include <emu/common.hpp>
#include <array>
#include <bit>
#include <cstdint>

namespace mite {

// The M33's allocator and unaligned stores handle the unshifted 8-byte colors better than the
// pre-shifted words; every other core wins from shifting each tile once, on a miss.
#if defined(__ARM_ARCH_8M_MAIN__)
#define PRE_SHIFTED_TILE_CACHE 0
#else
#define PRE_SHIFTED_TILE_CACHE 1
#endif

// A tile's pixels, from the left. The pre-shifted cache holds them shifted by the line's byte offset
// within a word (as the cache is invalidated every line) and zero-padded, to be drawn with aligned
// word stores; otherwise they stay as bytes, drawn with an 8-byte copy.
struct alignas(16) CachedTileSliver
{
    u32 tag; // see TILE_CACHE_GENERATION_STEP
#if PRE_SHIFTED_TILE_CACHE
    u32 words[3];
#else
    u8 padding_[4];
    u8 color[8];
#endif
};

// indexed by the tile index's low bits: a line has up to 34 tiles, and few of them share a slot
static constexpr u32 TILE_CACHE_SIZE = 64;
using TileCache = CachedTileSliver[TILE_CACHE_SIZE];

// Tags hold the cache generation above the MMC5 extended attribute byte (palette_offset << 12 in bits
// 14-15, the 4 KiB CHR bank in bits 8-13) and the tile index.
static constexpr u32 TILE_CACHE_GENERATION_STEP = 0x10000;
static constexpr u32 TILE_TAG_PALETTE_MASK = 0xC000;
static constexpr u32 TILE_ATTR_SHIFT = 14;

// byte i is pixel i of a pattern nibble, from the left (bit 3 - i)
static constexpr MITE_HOT_RODATA_ALONE auto NIBBLE_PIXELS = [] {
    std::array<u32, 16> table{};
    for (u32 nibble = 0; nibble < 16; nibble++) {
        for (u32 i = 0; i < 4; i++) {
            table[nibble] |= ((nibble >> (3 - i)) & 1) << (8 * i);
        }
    }
    return table;
}();

static_assert(std::endian::native == std::endian::little);

// a tile's left and right 4 pixels; palette: the palette offset in each byte
MITE_ALWAYS_INLINE static void pattern_pixel_words(u8 pattern_lo, u8 pattern_hi, u32 palette, u32& left, u32& right)
{
    left = NIBBLE_PIXELS[pattern_lo >> 4] | (NIBBLE_PIXELS[pattern_hi >> 4] << 1) | palette;
    right = NIBBLE_PIXELS[pattern_lo & 0x0F] | (NIBBLE_PIXELS[pattern_hi & 0x0F] << 1) | palette;
}

MITE_ALWAYS_INLINE static u32 tag_palette(u32 tag)
{
    return ((tag & TILE_TAG_PALETTE_MASK) >> 12) * 0x01010101u;
}

#if PRE_SHIFTED_TILE_CACHE
// shift: 8 times the byte offset (0-3); two shifts, as a shift by 32 isn't defined
MITE_ALWAYS_INLINE static void shift_tile_words(u32 (&words)[3], u32 left, u32 right, u32 shift)
{
    words[0] = left << shift;
    words[1] = (left >> 1 >> (31 - shift)) | (right << shift);
    words[2] = right >> 1 >> (31 - shift);
}
#endif

// shift: see shift_tile_words() (pre-shifted cache)
MITE_ALWAYS_INLINE static void set(CachedTileSliver& cached_tile, u8 pattern_lo, u8 pattern_hi, u32 tag, u32 shift)
{
    u32 left, right;
    pattern_pixel_words(pattern_lo, pattern_hi, tag_palette(tag), left, right);
    cached_tile.tag = tag;
#if PRE_SHIFTED_TILE_CACHE
    shift_tile_words(cached_tile.words, left, right, shift);
#else
    memcpy(cached_tile.color, &left, 4);
    memcpy(cached_tile.color + 4, &right, 4);
#endif
}

// tag differs from the cached tile's in its palette only
MITE_ALWAYS_INLINE static void set_palette(CachedTileSliver& cached_tile, u32 tag, u32 shift)
{
    u32 palette = tag_palette(tag);
    u32 mask = ~0x0C0C0C0Cu;
    cached_tile.tag = tag;
#if PRE_SHIFTED_TILE_CACHE
    cached_tile.words[0] = (cached_tile.words[0] & mask) | (palette << shift);
    cached_tile.words[1] = (cached_tile.words[1] & mask) | palette;
    cached_tile.words[2] = (cached_tile.words[2] & mask) | (palette >> 1 >> (31 - shift));
#else
    u32 left, right;
    memcpy(&left, cached_tile.color, 4);
    memcpy(&right, cached_tile.color + 4, 4);
    left = (left & mask) | palette;
    right = (right & mask) | palette;
    memcpy(cached_tile.color, &left, 4);
    memcpy(cached_tile.color + 4, &right, 4);
#endif
}

} // namespace mite
