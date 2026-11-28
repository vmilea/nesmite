#pragma once

#include <base/common.hpp>

namespace mite {

// The NES's video signal, from NESdev's NTSC video page: levels into 75 ohms, and the wave the PPU makes
// of a color, a level per half clock of its color generator. One counter of 12 runs through the pixels
// and the burst, 8 half clocks per pixel.

inline constexpr double BLANK_VOLTS = 0.312;
inline constexpr double SYNC_VOLTS = 0.048;
inline constexpr double BURST_LOW_VOLTS = 0.148;
inline constexpr double BURST_HIGH_VOLTS = 0.524;
inline constexpr u32 PPU_HALF_CLOCKS = 12;

// The burst at a phase of the counter
constexpr double ppu_burst_volts(u32 phase)
{
    return (8 + phase) % PPU_HALF_CLOCKS < 6 ? BURST_HIGH_VOLTS : BURST_LOW_VOLTS;
}

// A half clock of the PPU's wave for a color
constexpr double ppu_volts(u32 color, u32 emphasis, u32 phase)
{
    constexpr double LOW[4] = {0.228, 0.312, 0.552, 0.880};
    constexpr double HIGH[4] = {0.616, 0.840, 1.100, 1.100};
    constexpr double LOW_ATTENUATED[4] = {0.192, 0.256, 0.448, 0.712};
    constexpr double HIGH_ATTENUATED[4] = {0.500, 0.676, 0.896, 0.896};
    auto in_phase = [&](u32 wave) {
        return (wave + phase) % PPU_HALF_CLOCKS < 6;
    };
    u32 hue = color & 0x0F, row = color >> 4;
    if (hue >= 14) {
        return 0.312;
    }
    bool high = hue == 0 || (hue < 13 && in_phase(hue));
    bool attenuated = ((emphasis & 1) != 0 && in_phase(12)) || ((emphasis & 2) != 0 && in_phase(4)) || ((emphasis & 4) != 0 && in_phase(8));
    return attenuated ? (high ? HIGH_ATTENUATED : LOW_ATTENUATED)[row] : (high ? HIGH : LOW)[row];
}

// How much later each palette row's chroma comes, in half clocks: between the 2C02E's and the 2C02G's
inline constexpr double PPU_ROW_TURN = 0.125;

} // namespace mite
