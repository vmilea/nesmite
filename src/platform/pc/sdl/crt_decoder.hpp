#pragma once

#include <platform/pc/sdl/crt_figures.hpp>
#include <platform/pc/video/frame_buffer.hpp>
#include <ui/overlay.hpp>

namespace mite {

#ifdef __AVX2__
inline constexpr u32 CRT_LANES = 8;
#else
inline constexpr u32 CRT_LANES = 4;
#endif

// A TV's decoder, live: the signal a NES would send for a frame, straight from its colors, through the
// reference model filters (see crt_figures.hpp) at a sample per half clock, which fits the PPU wave
// exactly. The filters run over a few lines at a time, as they're causal and so can't vectorize along a
// line. Timings are the console's, known here, so there's no need to find them in the signal.
class CrtDecoder final
{
public:
    // Every sample: any fewer would miss the fast edges of the PPU's square wave, and alias them
    static constexpr u32 POINTS_PER_DOT = 8;
    static constexpr u32 POINTS = 256 * POINTS_PER_DOT; // per line
    static constexpr u32 LINES = 240;

    void set_tv(const crt::Tv& tv);

    // What the cathodes get at each point of the picture, as ABGR2101010 (1 is TUBE_WHITE, clipped), with
    // the overlay in the signal if shown, and the borders black if cropped (OVERSCAN). Frames alternate
    // between phases 0 and 1, or cycle through 0-2 where odd frames don't skip a dot, by which the color
    // pattern moves on a line.
    void decode(const FrameBuffer& frame, const Overlay& overlay, u32 frame_phase, CropMode crop, u32* points);

private:
    static constexpr u32 LANES = CRT_LANES;
    // A line in samples: a border that lets the filters settle, the dots, and a border for their lags. The
    // burst isn't sent, as its size and phase are known.
    static constexpr u32 FIRST_DOT = 15 * 8;
    static constexpr u32 SAMPLES = FIRST_DOT + 256 * 8 + 11 * 8;
    static_assert(LINES % LANES == 0);
    static constexpr u32 BLOCKS = LINES / LANES;
    static constexpr u32 WAVE_PHASES = 24; // on from a phase past 12, to read a dot's samples in one go
    // A line's colors: its own, then the overlay text in each ramp, and its shadow
    static constexpr u32 SLOT_TEXT = 32;
    static constexpr u32 SLOT_SHADOW = SLOT_TEXT + OVERLAY_RAMPS;
    static constexpr u32 LINE_COLORS = SLOT_SHADOW + 1;

    struct Biquad final
    {
        float b0, b1, b2, a1, a2;
    };

    template <bool COMB>
    void filter_lines(const float (*cosines)[LANES], const float (*sines)[LANES]);
    const float* rgb_wave(u32 rgb, float* wave) const;
    void fill_block(const FrameBuffer& frame, const Overlay& overlay, u32 block, u32 frame_phase);
    void write_points(u32 block, CropMode crop, u32* points);

    crt::Tv tv_;
    float waves_[8][64][WAVE_PHASES]; // by emphasis, color and phase, above blanking
    float cosines_[12], sines_[12];
    Biquad trap_, chroma_, demodulator_;
    float amp_rate_;
    float gain_re_, gain_im_; // of color: relative to the burst, as a TV's color control
    float r_u_, r_v_, g_u_, g_v_, b_u_;
    u32 luma_whole_, chroma_whole_; // how far on a point's samples are, past their lags
    float luma_taps_[4], chroma_share_;
    u32 peaking_tap_;

    // A block's lines as dots with the overlay over them, and the waves of the colors that aren't
    // in waves_: the UI colors, the overlay colors, and those dimmed behind it
    u8 pixels_[LANES][256];
    float line_waves_[LANES][LINE_COLORS][WAVE_PHASES];
    // A block's lines by sample, the line before its first ahead of them, for the comb
    alignas(32) float lines_[SAMPLES][LANES + 1];
    alignas(32) float luma_[SAMPLES][LANES], peaked_[SAMPLES][LANES], u_[SAMPLES][LANES], v_[SAMPLES][LANES];
};

} // namespace mite
