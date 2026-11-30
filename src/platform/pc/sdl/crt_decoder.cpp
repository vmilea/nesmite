#include <platform/pc/sdl/crt_decoder.hpp>
#include <emu/palette.hpp>
#include <platform/common/video/ppu_wave.hpp>
#include <ui/settings.hpp>
#include <algorithm>
#include <cstring>

namespace mite {

static constexpr double SAMPLE_HZ = crt::SUBCARRIER_HZ * PPU_HALF_CLOCKS;
// a line of 341 dots, and the delay's 2 samples more
static constexpr u32 COMB_EXTRA = (u32)(crt::COMB_CYCLES * PPU_HALF_CLOCKS) - 341 * 8;

// Lines side by side, unaligned to read them straight from a block's rows
using Float [[gnu::vector_size(CRT_LANES * sizeof(float)), gnu::aligned(4)]] = float;
using Int [[gnu::vector_size(CRT_LANES * sizeof(int)), gnu::aligned(4)]] = int;

MITE_ALWAYS_INLINE static Float all(float value)
{
    return value - Float{};
}

MITE_ALWAYS_INLINE static Float load(const float* from)
{
    Float value;
    memcpy(&value, from, sizeof(value));
    return value;
}

// Below what a screen can show: filters left alone decay into denormals over flat colors, which CPUs
// crawl through. A touch of subcarrier keeps them awake, which a comb's lines add up rather than cancel.
static constexpr double RIPPLE_VOLTS = 1e-6;

void CrtDecoder::set_tv(const crt::Tv& tv)
{
    tv_ = tv;
    auto ripple = [](u32 phase) {
        return RIPPLE_VOLTS * std::cos(crt::TAU * phase / PPU_HALF_CLOCKS);
    };
    for (u32 emphasis = 0; emphasis < 8; emphasis++) {
        for (u32 color = 0; color < 64; color++) {
            double late = (color >> 4) * PPU_ROW_TURN;
            for (u32 phase = 0; phase < WAVE_PHASES; phase++) {
                double on_time = ppu_volts(color, emphasis, phase % PPU_HALF_CLOCKS), before = ppu_volts(color, emphasis, (phase + PPU_HALF_CLOCKS - 1) % PPU_HALF_CLOCKS);
                waves_[emphasis][color][phase] = (float)((1 - late) * on_time + late * before - BLANK_VOLTS + ripple(phase));
            }
        }
    }
    double heard_re = 0, heard_im = 0;
    for (u32 phase = 0; phase < PPU_HALF_CLOCKS; phase++) {
        double angle = crt::TAU * (phase + 0.5) / PPU_HALF_CLOCKS;
        cosines_[phase] = (float)(2 * std::cos(angle));
        sines_[phase] = (float)(-2 * std::sin(angle));
        const double burst = ppu_burst_volts(phase) - BLANK_VOLTS;
        heard_re += burst * cosines_[phase] / PPU_HALF_CLOCKS;
        heard_im += burst * sines_[phase] / PPU_HALF_CLOCKS;
    }
    // Colors are relative to a burst of 20 IRE at -U
    double size = heard_re * heard_re + heard_im * heard_im;
    gain_re_ = (float)(-0.2 * tv.color * heard_re / size);
    gain_im_ = (float)(0.2 * tv.color * heard_im / size);

    auto biquad = [](const crt::Coefficients& c) {
        return Biquad{(float)c.b0, (float)c.b1, (float)c.b2, (float)c.a1, (float)c.a2};
    };
    trap_ = biquad(crt::notch_filter(SAMPLE_HZ));
    chroma_ = biquad(crt::chroma_filter(SAMPLE_HZ));
    demodulator_ = biquad(crt::demodulator_filter(SAMPLE_HZ));
    amp_rate_ = (float)crt::amp_rate(SAMPLE_HZ);
    const crt::ColorAxes axes = crt::color_axes(tv.matrix);
    r_u_ = (float)axes.r_u;
    r_v_ = (float)axes.r_v;
    g_u_ = (float)axes.g_u;
    g_v_ = (float)axes.g_v;
    b_u_ = (float)axes.b_u;

    double luma_samples = (crt::luma_lag(tv, SAMPLE_HZ) + crt::amp_lag(SAMPLE_HZ)) * SAMPLE_HZ;
    double chroma_samples = (crt::chroma_lag(SAMPLE_HZ) + crt::amp_lag(SAMPLE_HZ)) * SAMPLE_HZ;
    luma_whole_ = (u32)luma_samples;
    chroma_whole_ = (u32)chroma_samples;
    chroma_share_ = (float)(chroma_samples - chroma_whole_);
    // brightness has sharp edges, so between two samples it's read from four
    auto t = (float)(luma_samples - luma_whole_);
    luma_taps_[0] = 0.5f * t * (-1 + t * (2 - t));
    luma_taps_[1] = 0.5f * (2 + t * t * (-5 + 3 * t));
    luma_taps_[2] = 0.5f * t * (1 + t * (4 - 3 * t));
    luma_taps_[3] = 0.5f * t * t * (t - 1);
    peaking_tap_ = (u32)std::lround(SAMPLE_HZ / (2 * crt::PEAKING_HZ));
}

// Fills a wave for an RGB color, as the board's color_signal() makes it, and returns it. Full scale
// is a NES $20, and color what the burst and knob of this TV read back as this color through a
// standard matrix, so that a red push shifts it as it does a game's.
const float* CrtDecoder::rgb_wave(u32 rgb, float* wave) const
{
    const float r = (float)((rgb >> 16) & 0xFF) / 255, g = (float)((rgb >> 8) & 0xFF) / 255, b = (float)(rgb & 0xFF) / 255;
    const float y = 0.299f * r + 0.587f * g + 0.114f * b;
    const auto full_scale = (float)crt::TUBE_WHITE;
    const float u = 0.492f * (b - y) * full_scale, v = 0.877f * (r - y) * full_scale;
    // undoes write_points()'s turn of what demodulating against cosines_ and sines_ reads
    const float size = gain_re_ * gain_re_ + gain_im_ * gain_im_;
    const float along_cosine = (gain_re_ * u + gain_im_ * v) / size + (float)RIPPLE_VOLTS;
    const float along_sine = (gain_im_ * u - gain_re_ * v) / size;
    const float level = y * (float)crt::WHITE_VOLTS * full_scale;
    for (u32 phase = 0; phase < WAVE_PHASES; phase++) {
        const u32 k = phase % PPU_HALF_CLOCKS;
        wave[phase] = level + 0.5f * (along_cosine * cosines_[k] - along_sine * sines_[k]);
    }
    return wave;
}

void CrtDecoder::fill_block(const FrameBuffer& frame, const Overlay& overlay, u32 block, u32 frame_phase)
{
    const float* waves[LANES][LINE_COLORS];
    u32 offsets[LANES];
    for (u32 lane = 0; lane < LANES; lane++) {
        const u32 y = block * LANES + lane;
        const ScanlineColors& colors = frame.line_colors((u8)y);
        float (*own)[WAVE_PHASES] = line_waves_[lane];
        // of what's above blanking, as a menu's dimming on the board
        const float share = overlay.shown ? (float)overlay.brightness[y / CELL_HEIGHT] / BRIGHTNESS_FULL : 1;
        for (u32 i = 0; i < 32; i++) {
            const u32 color = colors.colors[i];
            const float* wave = color >= NES_COLORS ? rgb_wave(ui_palette[color - NES_COLORS], own[i]) : waves_[colors.emphasis & 7][color];
            if (share != 1) {
                for (u32 phase = 0; phase < WAVE_PHASES; phase++) {
                    own[i][phase] = wave[phase] * share;
                }
                wave = own[i];
            }
            waves[lane][i] = wave;
        }
        const Scanline& line = frame.line((u8)y);
        for (u32 x = 0; x < 256; x++) {
            pixels_[lane][x] = line.pixel(x);
        }
        if (overlay.shown) {
            for (u32 ramp = 0; ramp < OVERLAY_RAMPS; ramp++) {
                waves[lane][SLOT_TEXT + ramp] = rgb_wave(overlay_color((Ramp)ramp, LEVEL_TEXT, y % CELL_HEIGHT), own[SLOT_TEXT + ramp]);
            }
            waves[lane][SLOT_SHADOW] = rgb_wave(SHADOW_COLOR, own[SLOT_SHADOW]);
            overlay_line(overlay, y, [&](u32 x, GlyphLevel level, Ramp ramp) {
                pixels_[lane][x] = (u8)(level == LEVEL_TEXT ? SLOT_TEXT + ramp : SLOT_SHADOW);
            });
        }
        offsets[lane] = 4 * (y + frame_phase) % PPU_HALF_CLOCKS;
    }
    // Dot by dot, in memory order, which is far faster than line by line. The line before the block's first
    // is still here, as the last block's last.
    float (*row)[LANES + 1] = lines_;
    auto put_dot = [&](auto&& wave_of) {
        const float* from[LANES];
        for (u32 lane = 0; lane < LANES; lane++) {
            from[lane] = wave_of(lane) + offsets[lane];
            offsets[lane] = offsets[lane] >= 4 ? offsets[lane] - 4 : offsets[lane] + 8;
        }
        for (u32 i = 0; i < 8; i++, row++) {
            (*row)[0] = block == 0 ? 0 : (*row)[LANES];
            for (u32 lane = 0; lane < LANES; lane++) {
                (*row)[lane + 1] = from[lane][i];
            }
        }
    };
    auto borders = [&](u32 dots) {
        for (u32 x = 0; x < dots; x++) {
            put_dot([&](u32 lane) { return waves[lane][0]; });
        }
    };
    borders(FIRST_DOT / 8);
    for (u32 x = 0; x < 256; x++) {
        put_dot([&](u32 lane) { return waves[lane][pixels_[lane][x]]; });
    }
    borders((SAMPLES - FIRST_DOT) / 8 - 256);
}

template <bool COMB>
void CrtDecoder::filter_lines(const float (*cosines)[LANES], const float (*sines)[LANES])
{
    const Float t0 = all(trap_.b0), t1 = all(trap_.b1), t2 = all(trap_.b2), ta1 = all(trap_.a1), ta2 = all(trap_.a2);
    const Float c0 = all(chroma_.b0), c2 = all(chroma_.b2), ca1 = all(chroma_.a1), ca2 = all(chroma_.a2);
    const Float d0 = all(demodulator_.b0), d1 = all(demodulator_.b1), d2 = all(demodulator_.b2), da1 = all(demodulator_.a1), da2 = all(demodulator_.a2);
    const Float amp = all(amp_rate_);
    Float trap1 = {}, trap2 = {}, band1 = {}, band2 = {}, u1 = {}, u2 = {}, v1 = {}, v2 = {}, luma_out = {}, u_out = {}, v_out = {};
    const float (*lines)[LANES + 1] = lines_;
    for (u32 n = 0, k = 0; n < SAMPLES; n++, k = k == PPU_HALF_CLOCKS - 1 ? 0 : k + 1) {
        Float signal = load(&lines[n][1]), level, carrier = signal;
        if constexpr (COMB) {
            Float above = n >= COMB_EXTRA ? load(&lines[n - COMB_EXTRA][0]) : Float{};
            carrier = (signal - above) * 0.5f;
        } else {
            level = t0 * signal + trap1;
            trap1 = t1 * signal - ta1 * level + trap2;
            trap2 = t2 * signal - ta2 * level;
        }
        Float band = c0 * carrier + band1;
        band1 = band2 - ca1 * band;
        band2 = c2 * carrier - ca2 * band;
        if constexpr (COMB) {
            // Not the lines' sum, which would blur all of brightness into the line above: only color's
            // band comes from the comb, as in a TV
            level = signal - band;
        }
        Float to_u = band * load(cosines[k]), to_v = band * load(sines[k]);
        Float u = d0 * to_u + u1;
        u1 = d1 * to_u - da1 * u + u2;
        u2 = d2 * to_u - da2 * u;
        Float v = d0 * to_v + v1;
        v1 = d1 * to_v - da1 * v + v2;
        v2 = d2 * to_v - da2 * v;
        // the cathode amplifiers' pole, here on the mix's parts rather than on red, green and blue
        luma_out += (level - luma_out) * amp;
        u_out += (u - u_out) * amp;
        v_out += (v - v_out) * amp;
        memcpy(luma_[n], &luma_out, sizeof(luma_out));
        memcpy(u_[n], &u_out, sizeof(u_out));
        memcpy(v_[n], &v_out, sizeof(v_out));
    }
    if (tv_.peaking != 0) {
        // on the taps of the luma delay line, so without a lag of its own
        const auto strength = (float)tv_.peaking;
        for (u32 n = peaking_tap_; n + peaking_tap_ < SAMPLES; n++) {
            Float here = load(luma_[n]);
            Float peaked = here + (here - 0.5f * (load(luma_[n - peaking_tap_]) + load(luma_[n + peaking_tap_]))) * strength;
            memcpy(peaked_[n], &peaked, sizeof(peaked));
        }
    }
}

void CrtDecoder::write_points(u32 block, CropMode crop, u32* points)
{
    auto drive = [&](Float value) {
        Float clipped = value < 0.0f ? all(0.0f) : value;
        clipped = clipped > 1.0f ? all(1.0f) : clipped;
        return __builtin_convertvector(clipped * 1023.0f + 0.5f, Int);
    };
    const float to_drive = 1 / (float)crt::TUBE_WHITE, luma_scale = to_drive / (float)crt::WHITE_VOLTS;
    const Float tap0 = all(luma_taps_[0] * luma_scale), tap1 = all(luma_taps_[1] * luma_scale), tap2 = all(luma_taps_[2] * luma_scale), tap3 = all(luma_taps_[3] * luma_scale);
    const float near_share = (1 - chroma_share_) * to_drive, far_share = chroma_share_ * to_drive;
    const Float u_re = all(gain_re_), u_im = all(gain_im_), r_u = all(r_u_), r_v = all(r_v_), g_u = all(g_u_), g_v = all(g_v_), b_u = all(b_u_);
    const float (*luma)[LANES] = tv_.peaking != 0 ? peaked_ : luma_;
    u32* const first = points + block * LANES * POINTS;
    for (u32 x = 0; x < POINTS; x++) {
        const u32 n = FIRST_DOT + x;
        const u32 at_luma = n + luma_whole_, at_chroma = n + chroma_whole_;
        Float bright = load(luma[at_luma - 1]) * tap0 + load(luma[at_luma]) * tap1 + load(luma[at_luma + 1]) * tap2 + load(luma[at_luma + 2]) * tap3;
        Float color_u = load(u_[at_chroma]) * near_share + load(u_[at_chroma + 1]) * far_share;
        Float color_v = load(v_[at_chroma]) * near_share + load(v_[at_chroma + 1]) * far_share;
        Float u = color_u * u_re - color_v * u_im, v = color_u * u_im + color_v * u_re;
        Int packed = drive(bright + r_u * u + r_v * v) | drive(bright + g_u * u + g_v * v) << 10 | drive(bright + b_u * u) << 20;
        packed |= (int)(3u << 30);
        for (u32 lane = 0; lane < LANES; lane++) {
            first[lane * POINTS + x] = (u32)packed[lane];
        }
    }
    if (crop != CROP_OFF) {
        for (u32 lane = 0; lane < LANES; lane++) {
            u32 y = block * LANES + lane;
            u32* line = points + y * POINTS;
            if (y < OVERSCAN || y >= LINES - OVERSCAN) {
                std::fill_n(line, POINTS, 0);
            } else if (crop == CROP_ALL_SIDES) {
                std::fill_n(line, OVERSCAN * POINTS_PER_DOT, 0);
                std::fill_n(line + POINTS - OVERSCAN * POINTS_PER_DOT, OVERSCAN * POINTS_PER_DOT, 0);
            }
        }
    }
}

void CrtDecoder::decode(const FrameBuffer& frame, const Overlay& overlay, u32 frame_phase, CropMode crop, u32* points)
{
    for (u32 block = 0; block < BLOCKS; block++) {
        fill_block(frame, overlay, block, frame_phase);
        // each line's subcarrier, in a block where lines start at their own phases
        alignas(32) float cosines[PPU_HALF_CLOCKS][LANES], sines[PPU_HALF_CLOCKS][LANES];
        for (u32 lane = 0; lane < LANES; lane++) {
            u32 phase = 4 * (block * LANES + lane + frame_phase) % PPU_HALF_CLOCKS;
            for (u32 k = 0; k < PPU_HALF_CLOCKS; k++) {
                cosines[k][lane] = cosines_[(phase + k) % PPU_HALF_CLOCKS];
                sines[k][lane] = sines_[(phase + k) % PPU_HALF_CLOCKS];
            }
        }
        if (tv_.comb) {
            filter_lines<true>(cosines, sines);
        } else {
            filter_lines<false>(cosines, sines);
        }
        write_points(block, crop, points);
    }
}

} // namespace mite
