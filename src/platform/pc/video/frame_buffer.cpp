#include <platform/pc/video/frame_buffer.hpp>
#include <base/assert.hpp>
#include <emu/palette.hpp>
#include <ui/home.hpp>
#include <ui/overlay.hpp>
#include <ui/settings.hpp>
#include <algorithm>
#include <memory>

#ifdef MITE_USE_SIMD
#include <immintrin.h>
#endif

namespace mite {

// the scanline colors as ARGB
static u32 cached_argb_palette[32];
#ifdef MITE_USE_SIMD
// byte k of each cached color, with the upper 16 entries XORed with the lower ones
alignas(16) static u8 cached_argb_planes[4][32];
#endif

static void set_decoder_colors(const ScanlineColors& colors, u32 brightness)
{
    for (u8 i = 0; i < 32; i++) {
        cached_argb_palette[i] = 0xFF000000 | dim_color(nes_color(colors.emphasis, colors.colors[i]), brightness);
    }
#ifdef MITE_USE_SIMD
    for (u8 k = 0; k < 4; k++) {
        for (u8 i = 0; i < 32; i++) {
            cached_argb_planes[k][i] = (u8)(cached_argb_palette[i] >> (8 * k));
        }
        for (u8 i = 0; i < 16; i++) {
            cached_argb_planes[k][16 + i] ^= cached_argb_planes[k][i];
        }
    }
#endif
}

static void decode_scanline(const Scanline& scanline, u32* p_dst)
{
    MITE_ASSERT(reinterpret_cast<uintptr_t>(p_dst) % 32 == 0);
    const u8* __restrict src = scanline.pixels;
    u32* __restrict dst = std::assume_aligned<32>(p_dst);

#ifdef MITE_USE_SIMD
    // Each color byte is looked up separately with vpshufb, which takes 16 entries per lane: the
    // lower half with the index as-is, the upper half with the index minus 16 (negative indices
    // yield zero), and the results XORed. The bytes are then interleaved into colors.
    auto load_plane = [](u8 k, u8 half) {
        return _mm256_broadcastsi128_si256(_mm_load_si128(reinterpret_cast<const __m128i*>(&cached_argb_planes[k][half])));
    };
    __m256i lo0 = load_plane(0, 0), lo1 = load_plane(1, 0), lo2 = load_plane(2, 0), lo3 = load_plane(3, 0);
    __m256i hi0 = load_plane(0, 16), hi1 = load_plane(1, 16), hi2 = load_plane(2, 16), hi3 = load_plane(3, 16);

    // lanes hold pixels 0-3 8-11 16-19 24-27 | 4-7 12-15 20-23 28-31, so the unpacks yield runs of 8
    __m256i order = _mm256_setr_epi32(0, 2, 4, 6, 1, 3, 5, 7);
    __m256i v16 = _mm256_set1_epi8(16);

#ifdef __clang__
#pragma nounroll
#else
#pragma GCC unroll 0
#endif
    for (size_t i = 0; i < 256; i += 32) {
        __m256i idx = _mm256_permutevar8x32_epi32(_mm256_loadu_si256(reinterpret_cast<const __m256i*>(src + i)), order);
        __m256i hi_idx = _mm256_sub_epi8(idx, v16);
        __m256i b0 = _mm256_xor_si256(_mm256_shuffle_epi8(lo0, idx), _mm256_shuffle_epi8(hi0, hi_idx));
        __m256i b1 = _mm256_xor_si256(_mm256_shuffle_epi8(lo1, idx), _mm256_shuffle_epi8(hi1, hi_idx));
        __m256i b2 = _mm256_xor_si256(_mm256_shuffle_epi8(lo2, idx), _mm256_shuffle_epi8(hi2, hi_idx));
        __m256i b3 = _mm256_xor_si256(_mm256_shuffle_epi8(lo3, idx), _mm256_shuffle_epi8(hi3, hi_idx));

        __m256i lo01 = _mm256_unpacklo_epi8(b0, b1);
        __m256i hi01 = _mm256_unpackhi_epi8(b0, b1);
        __m256i lo23 = _mm256_unpacklo_epi8(b2, b3);
        __m256i hi23 = _mm256_unpackhi_epi8(b2, b3);
        _mm256_store_si256(reinterpret_cast<__m256i*>(dst + i), _mm256_unpacklo_epi16(lo01, lo23));
        _mm256_store_si256(reinterpret_cast<__m256i*>(dst + (i + 8)), _mm256_unpackhi_epi16(lo01, lo23));
        _mm256_store_si256(reinterpret_cast<__m256i*>(dst + (i + 16)), _mm256_unpacklo_epi16(hi01, hi23));
        _mm256_store_si256(reinterpret_cast<__m256i*>(dst + (i + 24)), _mm256_unpackhi_epi16(hi01, hi23));
    }
#else
    // Kept in a register, the table is read with indexed loads instead of an add per pixel. The
    // loads are grouped by hand, as GCC doesn't interleave unrolled iterations.
    const u32* palette = cached_argb_palette;
    asm("" : "+r"(palette));
#ifdef __clang__
#pragma clang loop unroll_count(8)
#else
#pragma GCC unroll 8
#endif
    for (size_t i = 0; i < 256; i += 4) {
        u32 c0 = palette[src[i]];
        u32 c1 = palette[src[i + 1]];
        u32 c2 = palette[src[i + 2]];
        u32 c3 = palette[src[i + 3]];
        dst[i] = c0;
        dst[i + 1] = c1;
        dst[i + 2] = c2;
        dst[i + 3] = c3;
    }
#endif
}

void FrameBuffer::draw_home(const Home& home, const Settings& settings)
{
    for (u32 y = 0; y < 240; y++) {
        Scanline& line = begin_scanline((u8)y);
        if (y % HOME_BAND_HEIGHT == 0) {
            set_colors(home_colors(y));
        }
        home.draw_line(y, line.pixels, settings);
    }
}

// the overlay's cells over row y
static void draw_overlay(const Overlay& overlay, u32 y, u32* row)
{
    u32 glyph_y = y % CELL_HEIGHT;
    u32 colors[OVERLAY_RAMPS][4];
    for (u32 ramp = 0; ramp < OVERLAY_RAMPS; ramp++) {
        for (u32 level = LEVEL_SPARE; level <= LEVEL_TEXT; level++) {
            colors[ramp][level] = 0xFF000000 | overlay_color((Ramp)ramp, (GlyphLevel)level, glyph_y);
        }
    }
    overlay_line(overlay, y, [&](u32 x, GlyphLevel level, Ramp ramp) {
        row[x] = colors[ramp][level];
    });
}

void FrameBuffer::decode(u32* dst, const Overlay& overlay, CropMode crop) const
{
    static constexpr u32 BLACK = 0xFF000000;
    const ScanlineColors* colors = nullptr;
    u32 brightness = 0;
    for (u32 y = 0; y < 240; y++, dst += 256) {
        u32 row_brightness = overlay.shown ? overlay.brightness[y / CELL_HEIGHT] : BRIGHTNESS_FULL;
        if (colors != &line_colors((u8)y) || brightness != row_brightness) {
            colors = &line_colors((u8)y);
            brightness = row_brightness;
            set_decoder_colors(*colors, brightness);
        }
        if (crop != CROP_OFF && (y < OVERSCAN || y >= 240 - OVERSCAN)) {
            std::fill_n(dst, 256, BLACK);
        } else {
            decode_scanline(lines_[y], dst);
            if (crop == CROP_ALL_SIDES) {
                std::fill_n(dst, OVERSCAN, BLACK);
                std::fill_n(dst + 256 - OVERSCAN, OVERSCAN, BLACK);
            }
        }
        if (overlay.shown) {
            draw_overlay(overlay, y, dst);
        }
    }
}

} // namespace mite
