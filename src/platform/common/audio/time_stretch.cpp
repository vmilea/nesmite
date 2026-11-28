#include <platform/common/audio/time_stretch.hpp>
#include <base/assert.hpp>
#include <base/min_max.hpp>
#include <array>
#include <bit>
#include <cstdlib>
#include <cstring>

#ifdef __ARM_FEATURE_DSP
#include <arm_acle.h>
#endif

namespace mite {

// The fade-in over half a piece (Hann), Q14: the fade-out is its complement
template <u32 N>
static constexpr auto FADE = [] {
    // cos(k * pi / N) by the Chebyshev recurrence, from a Taylor series of cos(pi / N)
    double x = 3.14159265358979323846 / N;
    double c1 = 1 - x * x / 2 + x * x * x * x / 24 - x * x * x * x * x * x / 720;
    std::array<s16, N> fade{};
    double previous = c1; // cos(-x)
    double current = 1;
    for (u32 k = 0; k < N; k++) {
        fade[k] = (s16)((0.5 - 0.5 * current) * 16384 + 0.5);
        double next = 2 * c1 * current - previous;
        previous = current;
        current = next;
    }
    return fade;
}();

// Whether the searches compare odd offsets with templates shifted by a sample, to keep word loads
// aligned (the M33 splits unaligned ones)
#ifdef __ARM_FEATURE_DSP
static constexpr bool SHIFTED_TEMPLATES = true;
#else
static constexpr bool SHIFTED_TEMPLATES = false;
#endif

// count a multiple of 8
static s32 dot(const s16* a, const s16* b, u32 count)
{
    s32 sum = 0;
    for (const s16* end = a + count; a != end; a += 8, b += 8) {
#ifdef __ARM_FEATURE_DSP
        // a pair at a time (a may be unaligned)
        auto pair = [](const s16* p) {
            int16x2_t v;
            memcpy(&v, p, 4);
            return v;
        };
        sum = __smlad(pair(a), pair(b), sum);
        sum = __smlad(pair(a + 2), pair(b + 2), sum);
        sum = __smlad(pair(a + 4), pair(b + 4), sum);
        sum = __smlad(pair(a + 6), pair(b + 6), sum);
#else
        sum += a[0] * b[0] + a[1] * b[1] + a[2] * b[2] + a[3] * b[3] + a[4] * b[4] + a[5] * b[5] + a[6] * b[6] + a[7] * b[7];
#endif
    }
    return sum;
}

void TimeStretch::reset()
{
    count_ = 0;
    started_ = false;
}

void TimeStretch::continue_input()
{
    if (!started_) {
        memcpy(tail_, buffer_, sizeof(tail_));
        started_ = true;
    }
}

void TimeStretch::push(Span<const s16> input)
{
    MITE_ASSERT(input.size() <= MAX_PUSH);

    auto size = (u32)input.size();
    if (count_ + size > CAPACITY) {
        continue_input();
        memmove(buffer_, buffer_ + count_ - REGION, REGION * sizeof(s16));
        count_ = REGION;
    }
    memcpy(buffer_ + count_, input.begin(), size * sizeof(s16));
    count_ += size;
}

Span<const s16> TimeStretch::next_piece()
{
    MITE_ASSERT(ready());

    // Templates of the last piece's second half, scaled to 7 bits (products of 23 bits at most)
    auto scale = [](const s16* src, s16* dst, u32 count) {
        s32 peak = 0;
        for (u32 i = 0; i < count; i++) {
            peak = max(peak, std::abs((s32)src[i]));
        }
        int shift = max(std::bit_width((u32)peak) - 7, 0); // bits the peak needs beyond 7
        for (u32 i = 0; i < count; i++) {
            dst[i] = (s16)(src[i] >> shift);
        }
    };
    auto decimate = [](const s16* src, s16* dst, u32 count) {
        for (u32 i = 0; i < count; i++) {
            s32 sum = 0;
            for (u32 j = 0; j < DECIMATION; j++) {
                sum += src[i * DECIMATION + j];
            }
            dst[i] = (s16)(sum >> std::countr_zero(DECIMATION)); // divides by DECIMATION, a power of two
        }
    };
    auto shift_by_one = [](const s16* src, s16* dst, u32 count) {
        dst[0] = 0;
        memcpy(dst + 1, src, count * sizeof(s16));
        memset(dst + count + 1, 0, 7 * sizeof(s16));
    };
    // the offset whose samples best match the template
    auto search = [](const s16* src, const s16* even, const s16* odd, u32 count, u32 first, u32 last) {
        u32 best = first;
        s32 best_score = INT32_MIN;
        for (u32 offset = first; offset <= last; offset++) {
            s32 score = (SHIFTED_TEMPLATES && (offset & 1)) ? dot(src + offset - 1, odd, count + 8) : dot(src + offset, even, count);
            if (score > best_score) {
                best_score = score;
                best = offset;
            }
        }
        return best;
    };
    continue_input();
    const s16* region = buffer_ + ((count_ - REGION) & ~1u); // even, for the searches' word loads
    // a coarse search on copies averaging every DECIMATION samples, then around its match
    scale(tail_, fine_, FINE);
    decimate(tail_, coarse_, HALF / DECIMATION);
    scale(coarse_, coarse_, HALF / DECIMATION);
    if (SHIFTED_TEMPLATES) {
        shift_by_one(fine_, fine_odd_, FINE);
        shift_by_one(coarse_, coarse_odd_, HALF / DECIMATION);
    }
    decimate(region, region_, (REGION - HALF) / DECIMATION);
    u32 best = search(region_, coarse_, coarse_odd_, HALF / DECIMATION, 0, 2 * SHIFT / DECIMATION) * DECIMATION;
    best = search(region, fine_, fine_odd_, FINE, best < DECIMATION ? 0 : best - DECIMATION, min(best + DECIMATION, 2 * SHIFT));
    const s16* piece = region + best;
    for (u32 i = 0; i < HALF; i++) {
        output_[i] = (s16)(tail_[i] + (((piece[i] - tail_[i]) * FADE<HALF>[i]) >> 14));
    }
    memcpy(tail_, piece + HALF, sizeof(tail_));
    return {output_, HALF};
}

} // namespace mite
