#pragma once

#include <base/common.hpp>
#include <platform/common/video/ppu_wave.hpp>

namespace mite {

// The levels of an NTSC composite signal and how colors become them, apart from the hardware, so
// that they can be checked on a PC. Samples run at 6 times the subcarrier (the NES's master clock):
// a color is one subcarrier cycle of 6 samples, each a DAC code, repeated. As a NES pixel is 4
// samples, one DMA word, it starts at sample 0, 4 or 2 of the cycle: its 3 slots. Sample k spans half
// clocks 2k and 2k + 1 of the PPU's color generator, whose burst rises on a pixel's edge.

inline constexpr u32 DAC_BITS = 5;
inline constexpr u32 DAC_CODES = 1 << DAC_BITS;
inline constexpr u32 CYCLE_SAMPLES = 6;
inline constexpr u32 SLOTS = 3;

// Levels are in volts at the display's input, times this
inline constexpr s32 LEVELS_PER_VOLT = 4096;

// Blanking and sync sit on the nearest codes: both are then flat, as is black, rather than dithered
// between two codes on the porches that displays measure.
inline constexpr double WHITE_VOLTS = 100.0 / 140.0; // above blanking, of RGB colors

// Each coarse step holds at most one midpoint, for a lookup with one comparison
inline constexpr u32 DAC_COARSE_SHIFT = 6;
inline constexpr u32 DAC_COARSE_SIZE = 80;

struct DacTable final
{
    s16 levels[DAC_CODES];
    s16 midpoints[DAC_CODES + 1]; // below each code's level, and past the last
    u8 coarse[DAC_COARSE_SIZE]; // the nearest code at multiples of 1 << DAC_COARSE_SHIFT
    u8 blank;
    u8 sync;
};

// Each bit is a resistor, in ohms from the least significant, from its pin into the display's 75 ohm
// load. Pins that are low pull down through theirs, so the bits don't add up exactly, and each pin
// adds about 35 ohms at a 12 mA drive.
constexpr DacTable dac_table(const u32 (&resistors)[DAC_BITS])
{
    constexpr double SUPPLY_VOLTS = 3.3;
    constexpr double PIN_OHMS = 35;
    constexpr double LOAD_OHMS = 75;
    DacTable dac = {};
    double conductances[DAC_BITS] = {};
    double total = 1 / LOAD_OHMS;
    for (u32 bit = 0; bit < DAC_BITS; bit++) {
        conductances[bit] = 1 / (resistors[bit] + PIN_OHMS);
        total += conductances[bit];
    }
    double volts[DAC_CODES] = {};
    for (u32 code = 0; code < DAC_CODES; code++) {
        double set = 0;
        for (u32 bit = 0; bit < DAC_BITS; bit++) {
            set += ((code >> bit) & 1) != 0 ? conductances[bit] : 0;
        }
        volts[code] = SUPPLY_VOLTS * set / total;
        dac.levels[code] = (s16)(volts[code] * LEVELS_PER_VOLT + 0.5);
        dac.midpoints[code] = code == 0 ? dac.levels[0] : (s16)((dac.levels[code - 1] + dac.levels[code]) / 2);
    }
    dac.midpoints[DAC_CODES] = 0x7FFF;
    for (u32 i = 0; i < DAC_COARSE_SIZE; i++) {
        u32 code = 0;
        while ((s32)dac.midpoints[code + 1] <= (s32)(i << DAC_COARSE_SHIFT)) {
            code++;
        }
        dac.coarse[i] = (u8)code;
    }
    auto distance = [](double x) {
        return x < 0 ? -x : x;
    };
    for (u32 code = 0; code < DAC_CODES; code++) {
        dac.blank = distance(volts[code] - BLANK_VOLTS) < distance(volts[dac.blank] - BLANK_VOLTS) ? (u8)code : dac.blank;
    }
    for (u32 code = 0; code < DAC_CODES; code++) {
        dac.sync = distance(volts[code] - SYNC_VOLTS) < distance(volts[dac.sync] - SYNC_VOLTS) ? (u8)code : dac.sync;
    }
    return dac;
}

// The code nearest to a level
MITE_ALWAYS_INLINE constexpr u32 nearest_code(const DacTable& dac, s32 level)
{
    level = level < 0 ? 0 : level;
    level = level > dac.levels[DAC_CODES - 1] ? dac.levels[DAC_CODES - 1] : level;
    u32 code = dac.coarse[level >> DAC_COARSE_SHIFT];
    return code + (level >= dac.midpoints[code + 1] ? 1 : 0);
}

// A color's samples as a pixel's word, by slot
struct SlotWords final
{
    u32 words[SLOTS];
};

// Samples of a cycle, as codes, by slot
MITE_ALWAYS_INLINE constexpr SlotWords slot_words(const u32 (&codes)[CYCLE_SAMPLES])
{
    u32 first = codes[0] | (codes[1] << 8);
    u32 middle = codes[2] | (codes[3] << 8);
    u32 last = codes[4] | (codes[5] << 8);
    return {{first | (middle << 16), last | (first << 16), middle | (last << 16)}};
}

// A color as the signal holds it, in levels above blanking times 256
struct ColorSignal final
{
    s32 y;
    s32 half_u; // U / 2
    s32 v_cos30; // V cos(30)
};

// The samples of Y + U sin(60k + 90) + V cos(60k + 90) as words. The errors of rounding to the nearest
// code carry into the next sample, twice around the cycle, so that they repeat with it. Grays differ:
// see below.
MITE_ALWAYS_INLINE constexpr SlotWords cycle_words(const DacTable& dac, const ColorSignal& color)
{
    auto [y, half_u, v_cos30] = color;
    const s32 samples[CYCLE_SAMPLES] = {y + 2 * half_u, y + half_u - v_cos30, y - half_u - v_cos30, y - 2 * half_u, y - half_u + v_cos30, y + half_u + v_cos30};
    u32 codes[CYCLE_SAMPLES] = {};
    s32 error = 0;
    bool gray = half_u == 0 && v_cos30 == 0;
    if (gray) {
        // Carried errors could repeat with the cycle and show as a tint: only patterns that repeat
        // faster, of the two codes around the level, which displays can't read as color
        // packed, as a table would be data in core 0's banks: 6 bits each, and their counts of 3 bits
        constexpr u32 PATTERNS = 0b111111'011011'010101'001001'000000;
        constexpr u32 PATTERN_BITS = 0b110'100'011'010'000;
        s32 level = dac.levels[dac.blank] + (y >> 8);
        u32 low = nearest_code(dac, level);
        low -= low != 0 && dac.levels[low] > level ? 1 : 0;
        u32 high = low + 1 < DAC_CODES ? low + 1 : low;
        s32 gap = dac.levels[high] - dac.levels[low];
        s32 wanted = (level - dac.levels[low]) * CYCLE_SAMPLES;
        u32 best = 0;
        for (u32 i = 0; i < 5; i++) {
            auto distance = [&](u32 pattern) {
                s32 d = (s32)((PATTERN_BITS >> (3 * pattern)) & 7) * gap - wanted;
                return d < 0 ? -d : d;
            };
            best = distance(i) < distance(best) ? i : best;
        }
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            codes[k] = ((PATTERNS >> (6 * best + k)) & 1) != 0 ? high : low;
        }
    }
    for (u32 lap = 0; lap < (gray ? 0u : 2u); lap++) {
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            s32 level = dac.levels[dac.blank] + (samples[k] >> 8) + error;
            codes[k] = nearest_code(dac, level);
            error = level - dac.levels[codes[k]];
        }
    }
    return slot_words(codes);
}

// The fundamental of the burst's square wave, as its 6 samples give it, in volts
inline constexpr double BURST_VOLTS = (BURST_HIGH_VOLTS - BURST_LOW_VOLTS) * 2 / 3;
// RGB colors are relative to a burst of 20 IRE: chroma grows with the NES's, as displays go by it
inline constexpr double COMPOSITE_CHROMA_GAIN = BURST_VOLTS / (0.2 * WHITE_VOLTS);

// From 8-bit RGB to levels above blanking, times 256: its full scale, and the weights of Y
inline constexpr s32 COMPOSITE_RGB_SCALE = (s32)(WHITE_VOLTS * LEVELS_PER_VOLT * 256 / 255 + 0.5);
inline constexpr s32 COMPOSITE_R_WEIGHT = (s32)(0.299 * COMPOSITE_RGB_SCALE + 0.5);
inline constexpr s32 COMPOSITE_G_WEIGHT = (s32)(0.587 * COMPOSITE_RGB_SCALE + 0.5);
inline constexpr s32 COMPOSITE_B_WEIGHT = COMPOSITE_RGB_SCALE - COMPOSITE_R_WEIGHT - COMPOSITE_G_WEIGHT;
inline constexpr s32 COMPOSITE_HALF_U = (s32)(COMPOSITE_CHROMA_GAIN * 0.492 / 2 * 256 + 0.5); // of B - Y, times 256
inline constexpr s32 COMPOSITE_V_COS30 = (s32)(COMPOSITE_CHROMA_GAIN * 0.877 * 0.8660254 * 256 + 0.5); // of R - Y, times 256

// A color, from its RGB
MITE_ALWAYS_INLINE constexpr ColorSignal color_signal(u32 rgb)
{
    s32 r = (s32)((rgb >> 16) & 0xFF);
    s32 g = (s32)((rgb >> 8) & 0xFF);
    s32 b = (s32)(rgb & 0xFF);
    s32 y = COMPOSITE_R_WEIGHT * r + COMPOSITE_G_WEIGHT * g + COMPOSITE_B_WEIGHT * b;
    s32 half_u = ((COMPOSITE_RGB_SCALE * b - y) * COMPOSITE_HALF_U) >> 8;
    s32 v_cos30 = ((COMPOSITE_RGB_SCALE * r - y) * COMPOSITE_V_COS30) >> 8;
    return {y, half_u, v_cos30};
}

// A level of the PPU above blanking, in levels
constexpr s16 ppu_level(double volts)
{
    double level = (volts - BLANK_VOLTS) * LEVELS_PER_VOLT;
    return (s16)(level < 0 ? level - 0.5 : level + 0.5);
}

struct PpuTable final
{
    // the NES's measured levels, by palette row, | 4 at a color's high half, | 8 when attenuated
    s16 levels[16];
    // sin(30 p + 75) of half clock p, with cos(30 p + 75) 3 entries on, times 353: half clocks' sum
    // gives U / 2 times 16, with the square wave's fundamental as a sine at 6 samples per cycle
    s16 waves[15];
    // the same sums over each hue's high half clocks, for U and V (none without a wave)
    s16 hues[14][2];
};

// The half clocks where the PPU's wave of a phase is high
MITE_ALWAYS_INLINE constexpr u32 ppu_wave(u32 phase)
{
    return (0x03F03Fu >> phase) & 0xFFF;
}

constexpr PpuTable ppu_table()
{
    PpuTable ppu = {
        {
            ppu_level(0.228),
            ppu_level(0.312),
            ppu_level(0.552),
            ppu_level(0.880),
            ppu_level(0.616),
            ppu_level(0.840),
            ppu_level(1.100),
            ppu_level(1.100),
            ppu_level(0.192),
            ppu_level(0.256),
            ppu_level(0.448),
            ppu_level(0.712),
            ppu_level(0.500),
            ppu_level(0.676),
            ppu_level(0.896),
            ppu_level(0.896),
        },
        {341, 341, 250, 91, -91, -250, -341, -341, -250, -91, 91, 250, 341, 341, 250},
        {},
    };
    for (u32 hue = 1; hue <= 12; hue++) {
        for (u32 p = 0; p < 12; p++) {
            if (((ppu_wave(hue) >> p) & 1) != 0) {
                ppu.hues[hue][0] += ppu.waves[p];
                ppu.hues[hue][1] += ppu.waves[p + 3];
            }
        }
    }
    return ppu;
}

// A NES color at a brightness (128 is full), from the mean and the fundamental of the PPU's wave over
// 12 half clocks. It switches between a row's two levels, and is attenuated in part of the cycle by
// each emphasis bit. Displays only see the fundamental, which needs no edge to fall between samples.
MITE_ALWAYS_INLINE constexpr ColorSignal nes_color_signal(const PpuTable& ppu, u32 emphasis, u32 color, u32 brightness)
{
    u32 hue = color & 0x0F;
    if (hue >= 14) {
        return {0, 0, 0};
    }
    u32 row = color >> 4;
    s32 mean = 0, u = 0, v = 0;
    if (emphasis == 0) {
        // A hue's entry replaces the sum below, too slow on the M0+ when a menu dims all of a line's
        // colors
        s32 low = ppu.levels[row];
        s32 high = ppu.levels[row | 4];
        low = hue == 0 ? high : low;
        high = hue == 13 ? low : high;
        mean = (low + high) * 6;
        u = (high - low) * ppu.hues[hue][0];
        v = (high - low) * ppu.hues[hue][1];
    } else {
        u32 high = hue == 0 ? 0xFFF : ppu_wave(hue);
        high = hue == 13 ? 0 : high;
        u32 attenuated = ((emphasis & 1) != 0 ? ppu_wave(12) : 0) | ((emphasis & 2) != 0 ? ppu_wave(4) : 0) | ((emphasis & 4) != 0 ? ppu_wave(8) : 0);
        for (u32 p = 0; p < 12; p++) {
            s32 level = ppu.levels[row | ((high >> p) & 1) << 2 | ((attenuated >> p) & 1) << 3];
            mean += level;
            u += level * ppu.waves[p];
            v += level * ppu.waves[p + 3];
        }
    }
    u >>= 4;
    v >>= 4;
    // Brighter rows' edges are slower, which delays their chroma by about 3.75 degrees per row
    s32 turn = (s32)row * 17;
    s32 half_u = u + ((v * turn) >> 8);
    s32 half_v = v - ((u * turn) >> 8);
    s32 y = (mean * 341) >> 4; // the 12 half clocks' mean, times 256
    s32 v_cos30 = (half_v * 443) >> 8; // half_v times 2 cos(30)
    return {(y * (s32)brightness) >> 7, (half_u * (s32)brightness) >> 7, (v_cos30 * (s32)brightness) >> 7};
}

// The color burst, the display's hue reference, at -U: the NES's square wave, which unlike a sine on
// these few codes has its phase exact
constexpr SlotWords burst_words(const DacTable& dac)
{
    u32 low = nearest_code(dac, (s32)(BURST_LOW_VOLTS * LEVELS_PER_VOLT + 0.5));
    u32 high = nearest_code(dac, (s32)(BURST_HIGH_VOLTS * LEVELS_PER_VOLT + 0.5));
    const u32 codes[CYCLE_SAMPLES] = {low, low, high, high, high, low};
    return slot_words(codes);
}

} // namespace mite
