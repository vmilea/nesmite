#pragma once

// A consumer CRT TV's figures, shared by the live picture (crt_decoder, crt_tube) and the reference
// model (tools/composite/crt_model.hpp), so that the two can't drift apart.
//
// The decoder follows the chips' block diagrams, with their figures: a notch takes the subcarrier's
// band out of brightness, a bandpass takes color from around the subcarrier, and color is then
// demodulated against the burst. These are analog filters, so they're causal: they lag and ring as a
// TV's do, which a symmetric filter wouldn't. Figures are from the Philips TDA8360/61/62 (1994) unless
// noted. No measured response of a whole TV was found: the presets show a range, not a given set.

#include <cmath>
#include <complex>
#include <utility>

namespace crt {

inline constexpr double TAU = 6.283185307179586;
inline constexpr double SUBCARRIER_HZ = 315e6 / 88;
inline constexpr double WHITE_VOLTS = 100.0 / 140.0; // above blanking

inline constexpr double TRAP_Q = 2;
inline constexpr double TRAP_DEPTH = 0.1; // the 20 dB the chip guarantees
inline constexpr double CHROMA_Q = 3;
inline constexpr double DEMODULATOR_HZ = 1e6;
inline constexpr double PEAKING_HZ = 3.1e6; // where A(f) = 1 + K (1 - cos(180 f / this)) peaks
inline constexpr double VIDEO_AMP_HZ = 6.5e6; // cathode amplifiers, 5-7 MHz in Philips' sheets
inline constexpr double COMB_CYCLES = 227.5; // a line delay, cut for this many subcarrier cycles

enum Matrix
{
    MATRIX_STANDARD, // the NTSC standard's colors
    MATRIX_RED_PUSH, // Sony CXA2025AS, US mode: R-Y at 112 degrees times 0.83, G-Y at 252 times 0.30
};

// The CRT, with Lola Retro's figures. Spot sizes are sigmas, for dark and for white, in lines. A dot of
// the 256 per line is 1.25 of what `spot_across` scales them by. The mask's stripes: triads per NES
// dot (a dot being 1/282 of a screen 4/3 as wide as tall), and their strength around the mean.
struct Tv final
{
    const char* name;
    Matrix matrix;
    double peaking; // K above
    bool comb;
    double spot_dark, spot_white, spot_across;
    double triads_per_dot, mask_strength;
    double color; // the viewer's knob, where 1 is exactly what the burst calls for
};

// By type, each with standard colors and then a red push. Monitors don't sharpen, so theirs has none.
// Color is set where flat colors best meet a capture of a NES and a match by eye to a monitor.
inline constexpr Tv TVS[] = {
    {"philips", MATRIX_STANDARD, 0, false, 0.20, 0.44, 0.8, 1.70, 0.25, 1.2},
    {"sony", MATRIX_RED_PUSH, 0.1, false, 0.20, 0.44, 0.8, 1.70, 0.25, 1.2},
    {"comb", MATRIX_STANDARD, 0, true, 0.20, 0.44, 0.8, 1.70, 0.25, 1.2},
    {"comb_red", MATRIX_RED_PUSH, 0.1, true, 0.20, 0.44, 0.8, 1.70, 0.25, 1.2},
    {"pvm", MATRIX_STANDARD, 0, true, 0.30, 0.38, 0.56, 3.73, 0.17, 1.2},
    {"pvm_red", MATRIX_RED_PUSH, 0, true, 0.30, 0.38, 0.56, 3.73, 0.17, 1.2},
};

// What a screen shows of the tube's light, the same for all presets and screen sizes so that they look
// alike. A mask's stripes must fit under it on white, in the middle of a line, or colors wash out and
// bands show where they beat with pixels: this is what limits mask_strength above.
inline constexpr double SCREEN_LIGHT = 0.75;

inline constexpr double TUBE_GAMMA = 2.4;
inline constexpr double TUBE_WHITE = 1.1; // the drive that gives full light: a NES's $20, as NESdev suggests

// SMPTE-C phosphors, those of US sets, in sRGB's primaries, by Matrix. A red push belongs on a set with
// a bluer white, 9300K + 27 MPCD, whose red gun is turned down for it: this is that set as an eye
// adapted to its white sees it (Bradford), which keeps white neutral on a screen.
inline constexpr double PHOSPHORS_TO_SRGB[2][3][3] = {
    {
        {0.939542, 0.050181, 0.010277},
        {0.017772, 0.965793, 0.016435},
        {-0.001622, -0.004370, 1.005991},
    },
    {
        {0.740091, 0.224970, 0.034939},
        {0.006708, 0.971186, 0.022106},
        {-0.004658, -0.019043, 1.023701},
    },
};

// What each of U and V adds to brightness for red and green, and U for blue
struct ColorAxes final
{
    double r_u, r_v, g_u, g_v, b_u;
};

inline ColorAxes color_axes(Matrix matrix)
{
    if (matrix == MATRIX_STANDARD) {
        return {0, 1 / 0.877, -0.114 / 0.587 / 0.492, -0.299 / 0.587 / 0.877, 1 / 0.492};
    }
    auto axis = [](double degrees, double gain) {
        double angle = degrees * TAU / 360;
        return std::pair{std::cos(angle) * gain / 0.492, std::sin(angle) * gain / 0.492};
    };
    auto [r_u, r_v] = axis(112, 0.83);
    auto [g_u, g_v] = axis(252, 0.30);
    return {r_u, r_v, g_u, g_v, 1 / 0.492};
}

// A biquad, for a sample rate
struct Coefficients final
{
    double b0, b1, b2, a1, a2;
};

// (n2 s^2 + n1 s + n0) / (s^2 + d1 s + 1), with s in units of a frequency that this keeps exact
inline Coefficients analog_filter(double hz, double sample_hz, double n2, double n1, double n0, double d1)
{
    double k = 1 / std::tan(TAU * hz / sample_hz / 2);
    double a0 = k * k + d1 * k + 1;
    return {(n2 * k * k + n1 * k + n0) / a0, 2 * (n0 - n2 * k * k) / a0, (n2 * k * k - n1 * k + n0) / a0, 2 * (1 - k * k) / a0, (k * k - d1 * k + 1) / a0};
}

inline Coefficients notch_filter(double sample_hz)
{
    return analog_filter(SUBCARRIER_HZ, sample_hz, 1, TRAP_DEPTH / TRAP_Q, 1, 1 / TRAP_Q);
}

inline Coefficients chroma_filter(double sample_hz)
{
    return analog_filter(SUBCARRIER_HZ, sample_hz, 0, 1 / CHROMA_Q, 0, 1 / CHROMA_Q);
}

inline Coefficients demodulator_filter(double sample_hz)
{
    return analog_filter(DEMODULATOR_HZ, sample_hz, 0, 0, 1, std::sqrt(2.0));
}

// How long a biquad lags at a frequency, in seconds
inline double filter_lag(const Coefficients& c, double hz, double sample_hz)
{
    const double b[3] = {c.b0, c.b1, c.b2}, a[3] = {1, c.a1, c.a2};
    auto lag_in_samples = [&](const double* taps) {
        std::complex<double> weighted = 0, sum = 0;
        for (int n = 0; n < 3; n++) {
            double angle = -TAU * hz / sample_hz * n;
            std::complex<double> tap = taps[n] * std::complex<double>(std::cos(angle), std::sin(angle));
            weighted += (double)n * tap;
            sum += tap;
        }
        return (weighted / sum).real();
    };
    return (lag_in_samples(b) - lag_in_samples(a)) / sample_hz;
}

// How long the paths lag at a sample rate, which a TV's luma delay line makes up for. Exact for the
// filters as they run, or pictures at different rates wouldn't line up.
inline double luma_lag(const Tv& tv, double sample_hz)
{
    return tv.comb ? 0 : filter_lag(notch_filter(sample_hz), 0, sample_hz);
}

inline double chroma_lag(double sample_hz)
{
    return filter_lag(chroma_filter(sample_hz), SUBCARRIER_HZ, sample_hz) + filter_lag(demodulator_filter(sample_hz), 0, sample_hz);
}

// The cathode amplifiers, a pole each, as they drive the tube capacitance: the step per sample
// towards their input, and how long that lags
inline double amp_rate(double sample_hz)
{
    return 1 - std::exp(-TAU * VIDEO_AMP_HZ / sample_hz);
}

inline double amp_lag(double sample_hz)
{
    return (1 / amp_rate(sample_hz) - 1) / sample_hz;
}

} // namespace crt
