#pragma once

// A consumer CRT TV in software, to judge a composite signal as a picture. It takes samples in
// volts and finds everything in them, as a TV does: the syncs, the black level, and the burst, for
// the color phase and gain. So any console's timing works, whatever its cycles per line. Slow and
// complete, it's the reference for the live picture, sharing its figures (crt_figures.hpp).

#include <platform/pc/sdl/crt_figures.hpp>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <vector>

namespace crt {

using Complex = std::complex<double>;

static constexpr int SAMPLES_PER_CYCLE = 24;
static constexpr double SAMPLE_HZ = SUBCARRIER_HZ * SAMPLES_PER_CYCLE;
static constexpr int COMB_SAMPLES = (int)(COMB_CYCLES * SAMPLES_PER_CYCLE);

// The black level is measured here, past any burst, and the burst inside its gate. Times from the
// start of the sync, in seconds.
static constexpr double CLAMP_START = 8.4e-6;
static constexpr double CLAMP_END = 9.2e-6;
static constexpr double BURST_GATE_START = 5.6e-6;
static constexpr int BURST_GATE_CYCLES = 8;
static constexpr double PLL_RATE = 1.0 / 8; // of the burst, per line: a crystal's loop is slow

// For checks against what's known of a signal, so with the color it calls for
static constexpr Tv TV_PLAIN = [] {
    Tv tv = TVS[0];
    tv.color = 1;
    return tv;
}();

static constexpr int ROWS_PER_LINE = 4;

struct Biquad final
{
    Coefficients c;
    double z1 = 0, z2 = 0;

    double run(double x)
    {
        double y = c.b0 * x + z1;
        z1 = c.b1 * x - c.a1 * y + z2;
        z2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

static int to_samples(double seconds)
{
    return (int)std::lround(seconds * SAMPLE_HZ);
}

// A signal moved back by a lag, as a TV's luma delay line matches its paths up. Exact, as a rounded
// one would shift edges by a share of a sample that depends on the sample rate.
static std::vector<float> moved_back(const std::vector<float>& in, double seconds)
{
    const double samples = seconds * SAMPLE_HZ;
    const size_t whole = (size_t)samples;
    const float t = (float)(samples - (double)whole);
    std::vector<float> out(in.size());
    for (size_t i = 1; i + whole + 2 < in.size(); i++) {
        const float* p = in.data() + i + whole;
        out[i] = p[0] + 0.5f * t * (p[1] - p[-1] + t * (2 * p[-1] - 5 * p[0] + 4 * p[1] - p[2] + t * (3 * (p[0] - p[1]) + p[2] - p[-1])));
    }
    return out;
}

struct Line final
{
    size_t start; // of its sync, in samples
    bool vertical; // a vertical sync
};

// A sync is whatever stays low for long enough, as a burst or a dark color's wave only dips for a
// fraction of a cycle.
static std::vector<Line> find_lines(const std::vector<float>& signal)
{
    static constexpr float THRESHOLD = 0.18f;
    const size_t shortest = (size_t)(2e-6 * SAMPLE_HZ);
    const size_t vertical = (size_t)(20e-6 * SAMPLE_HZ);
    std::vector<Line> lines;
    for (size_t i = 1; i < signal.size(); i++) {
        if (signal[i] < THRESHOLD && signal[i - 1] >= THRESHOLD) {
            size_t end = i;
            while (end < signal.size() && signal[end] < THRESHOLD) {
                end++;
            }
            if (end - i >= shortest) {
                lines.push_back({i, end - i >= vertical});
            }
            i = end;
        }
    }
    return lines;
}

// What the cathodes get, by sample, at the input's times: 1 is white, unclipped
struct Decoded final
{
    std::vector<Line> lines;
    std::vector<float> r, g, b;
    std::vector<size_t> frames; // the first picture line of each frame, in lines
    std::vector<Complex> bursts; // the decoder's reference on each line
};

// A set number of lines on from the start of each vertical sync
static std::vector<size_t> find_frames(const std::vector<Line>& lines, size_t lines_to_picture)
{
    std::vector<size_t> frames;
    for (size_t l = 1; l + lines_to_picture < lines.size(); l++) {
        if (lines[l].vertical && !lines[l - 1].vertical) {
            frames.push_back(l + lines_to_picture);
        }
    }
    return frames;
}

static Decoded decode(const std::vector<float>& signal, const Tv& tv, size_t lines_to_picture)
{
    Decoded out;
    out.lines = find_lines(signal);
    out.frames = find_frames(out.lines, lines_to_picture);
    out.bursts.resize(out.lines.size());
    size_t size = signal.size();
    std::vector<float> y(size), u(size), v(size);

    static const auto [cosines, sines] = [] {
        std::pair<std::vector<double>, std::vector<double>> tables;
        for (int k = 0; k < SAMPLES_PER_CYCLE; k++) {
            tables.first.push_back(std::cos(TAU * (k + 0.5) / SAMPLES_PER_CYCLE));
            tables.second.push_back(std::sin(TAU * (k + 0.5) / SAMPLES_PER_CYCLE));
        }
        return tables;
    }();
    Biquad trap = {notch_filter(SAMPLE_HZ)};
    Biquad chroma = {chroma_filter(SAMPLE_HZ)};
    Biquad demodulated_u = {demodulator_filter(SAMPLE_HZ)}, demodulated_v = demodulated_u;
    const size_t clamp_start = to_samples(CLAMP_START), clamp_end = to_samples(CLAMP_END);
    const size_t gate = to_samples(BURST_GATE_START), gate_size = BURST_GATE_CYCLES * SAMPLES_PER_CYCLE;

    Complex burst = 0;
    double black = 0;
    for (size_t l = 0; l < out.lines.size(); l++) {
        const size_t start = out.lines[l].start;
        const size_t end = l + 1 < out.lines.size() ? out.lines[l + 1].start : size;
        if (start + std::max(clamp_end, gate + gate_size) > size) {
            break;
        }
        if (!out.lines[l].vertical) {
            double sum = 0;
            for (size_t i = start + clamp_start; i < start + clamp_end; i++) {
                sum += signal[i];
            }
            black = sum / (double)(clamp_end - clamp_start);
            Complex heard = 0;
            for (size_t i = start + gate; i < start + gate + gate_size; i++) {
                size_t k = i % SAMPLES_PER_CYCLE;
                heard += (double)signal[i] * Complex(cosines[k], -sines[k]);
            }
            heard *= 2.0 / (double)gate_size;
            burst = burst == 0.0 ? heard : burst + (heard - burst) * PLL_RATE;
        }
        out.bursts[l] = burst;
        // Colors are relative to a burst of 20 IRE at -U, whatever its size: the TV's automatic color
        // control. The burst phase comes from a slow loop, so a bad line can't throw it.
        const Complex gain = -0.2 * tv.color / burst;
        for (size_t i = start; i < end; i++) {
            double level = signal[i] - black, carrier = level;
            if (tv.comb && i >= COMB_SAMPLES) {
                carrier = (level - (signal[i - COMB_SAMPLES] - black)) / 2;
            } else if (!tv.comb) {
                level = trap.run(level);
            }
            double band = chroma.run(carrier);
            if (tv.comb) {
                level -= band;
            }
            size_t k = i % SAMPLES_PER_CYCLE;
            Complex color = Complex(demodulated_u.run(2 * band * cosines[k]), demodulated_v.run(-2 * band * sines[k])) * gain;
            y[i] = (float)(level / WHITE_VOLTS);
            u[i] = (float)color.real();
            v[i] = (float)color.imag();
        }
    }
    y = moved_back(y, luma_lag(tv, SAMPLE_HZ));
    u = moved_back(u, chroma_lag(SAMPLE_HZ));
    v = moved_back(v, chroma_lag(SAMPLE_HZ));

    // peaking, on the taps of the luma delay line, so without a lag of its own
    const size_t tap = to_samples(1 / (2 * PEAKING_HZ));
    std::vector<float> peaked = y;
    for (size_t i = tap; i + tap < size; i++) {
        peaked[i] = (float)(y[i] + tv.peaking * (y[i] - 0.5 * (y[i - tap] + y[i + tap])));
    }

    const ColorAxes axes = color_axes(tv.matrix);
    out.r.resize(size);
    out.g.resize(size);
    out.b.resize(size);
    const double amp_step = amp_rate(SAMPLE_HZ);
    double amp_r = 0, amp_g = 0, amp_b = 0;
    for (size_t i = 0; i < size; i++) {
        amp_r += (peaked[i] + axes.r_u * u[i] + axes.r_v * v[i] - amp_r) * amp_step;
        amp_g += (peaked[i] + axes.g_u * u[i] + axes.g_v * v[i] - amp_g) * amp_step;
        amp_b += (peaked[i] + axes.b_u * u[i] - amp_b) * amp_step;
        out.r[i] = (float)amp_r;
        out.g[i] = (float)amp_g;
        out.b[i] = (float)amp_b;
    }
    // less half a sample: a sample holds the signal at its middle
    const double lag = amp_lag(SAMPLE_HZ) - 0.5 / SAMPLE_HZ;
    out.r = moved_back(out.r, lag);
    out.g = moved_back(out.g, lag);
    out.b = moved_back(out.b, lag);
    return out;
}

// Red, green and blue per point of a picture, of `width` by `height`
struct Picture final
{
    int width = 0, height = 0;
    std::vector<float> rgb;

    Picture(int w, int h)
        : width(w)
        , height(h)
        , rgb((size_t)w * h * 3)
    {
    }

    float* at(int x, int y)
    {
        return rgb.data() + (((size_t)y * width + x) * 3);
    }

    const float* at(int x, int y) const
    {
        return rgb.data() + (((size_t)y * width + x) * 3);
    }
};

// A frame's lines from its first, read at the centers of `width` points of `point` samples each,
// `offset` samples from each line's sync
static Picture scan(const Decoded& d, size_t first_line, int lines, double offset, double point, int width)
{
    Picture picture(width, lines);
    for (int row = 0; row < lines; row++) {
        size_t start = d.lines[first_line + row].start;
        for (int x = 0; x < width; x++) {
            size_t i = start + (size_t)std::lround(offset + (x + 0.5) * point);
            float* p = picture.at(x, row);
            p[0] = d.r[i];
            p[1] = d.g[i];
            p[2] = d.b[i];
        }
    }
    return picture;
}

// The light on the tube face, of a picture's lines at ROWS_PER_LINE rows each, in the phosphor
// colors. A spot gets wider as it gets brighter, each point spreading its own light, which is kept:
// this is what blends a bright dither and leaves a dark one sharp. `points_per_dot`: of a dot of
// 256 per line.
static Picture raster(const Picture& picture, double points_per_dot, const Tv& tv)
{
    static constexpr int WIDTHS = 16;
    struct Kernel final
    {
        int radius;
        std::vector<float> weights;
    };
    // `center`: where the middle of the spot falls from a weight's point
    auto kernels = [&](double sigma_per_spot, double total, double center) {
        std::vector<Kernel> table;
        for (int w = 0; w < WIDTHS; w++) {
            double spot = tv.spot_dark + (tv.spot_white - tv.spot_dark) * w / (WIDTHS - 1);
            double sigma = spot * sigma_per_spot;
            int radius = (int)std::ceil(3.5 * sigma);
            std::vector<float> weights(2 * radius + 1);
            double sum = 0;
            for (int i = -radius; i <= radius; i++) {
                double distance = i + center;
                weights[i + radius] = (float)std::exp(-0.5 * distance * distance / (sigma * sigma));
                sum += weights[i + radius];
            }
            for (float& weight : weights) {
                weight *= (float)(total / sum);
            }
            table.push_back({radius, std::move(weights)});
        }
        return table;
    };
    auto spot_of = [](double light) {
        return std::min((int)(std::sqrt(light) * WIDTHS), WIDTHS - 1);
    };
    const auto across = kernels(tv.spot_across * points_per_dot, 1, 0);
    // a line's middle lies between two rows
    const auto down = kernels(ROWS_PER_LINE, ROWS_PER_LINE, 0.5);

    const int width = picture.width, lines = picture.height;
    Picture smeared(width, lines);
    for (int row = 0; row < lines; row++) {
        for (int x = 0; x < width; x++) {
            for (int c = 0; c < 3; c++) {
                double drive = std::clamp(picture.at(x, row)[c] / TUBE_WHITE, 0.0, 1.0);
                double light = std::pow(drive, TUBE_GAMMA);
                const Kernel& kernel = across[spot_of(light)];
                for (int i = -kernel.radius; i <= kernel.radius; i++) {
                    // the sides of the raster dim into the blanking
                    if (x + i >= 0 && x + i < width) {
                        smeared.at(x + i, row)[c] += (float)light * kernel.weights[i + kernel.radius];
                    }
                }
            }
        }
    }
    Picture face(width, lines * ROWS_PER_LINE);
    for (int row = 0; row < lines; row++) {
        int center = row * ROWS_PER_LINE + ROWS_PER_LINE / 2;
        for (int x = 0; x < width; x++) {
            for (int c = 0; c < 3; c++) {
                float light = smeared.at(x, row)[c];
                const Kernel& kernel = down[spot_of(light)];
                for (int i = -kernel.radius; i <= kernel.radius; i++) {
                    if (center + i >= 0 && center + i < face.height) {
                        face.at(x, center + i)[c] += light * kernel.weights[i + kernel.radius];
                    }
                }
            }
        }
    }
    return face;
}

static void phosphors_to_srgb(const float* in, const Tv& tv, double out[3])
{
    const auto& to_srgb = PHOSPHORS_TO_SRGB[tv.matrix];
    for (int c = 0; c < 3; c++) {
        out[c] = to_srgb[c][0] * in[0] + to_srgb[c][1] * in[1] + to_srgb[c][2] * in[2];
    }
}

// An aperture grille over the face, for looking at: a triad of stripes per 3 points. Its light is kept
// on average, so it doesn't change what a viewer sees from a distance.
static void apply_grille(Picture& face)
{
    for (int y = 0; y < face.height; y++) {
        for (int x = 0; x < face.width; x++) {
            for (int c = 0; c < 3; c++) {
                face.at(x, y)[c] *= x % 3 == c ? 1.5f : 0.75f;
            }
        }
    }
}

static bool write_ppm(const Picture& face, const Tv& tv, const char* path)
{
    FILE* file = fopen(path, "wb");
    if (file == nullptr) {
        return false;
    }
    fprintf(file, "P6\n%d %d\n255\n", face.width, face.height);
    std::vector<unsigned char> row((size_t)face.width * 3);
    for (int y = 0; y < face.height; y++) {
        for (int x = 0; x < face.width; x++) {
            double srgb[3];
            phosphors_to_srgb(face.at(x, y), tv, srgb);
            for (int c = 0; c < 3; c++) {
                double l = std::clamp(srgb[c], 0.0, 1.0);
                l = l <= 0.0031308 ? 12.92 * l : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
                row[(size_t)x * 3 + c] = (unsigned char)std::lround(l * 255);
            }
        }
        fwrite(row.data(), 1, row.size(), file);
    }
    return fclose(file) == 0;
}

} // namespace crt
