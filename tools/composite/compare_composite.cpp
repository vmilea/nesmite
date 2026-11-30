// Compares composite.cpp's signal with a modeled NES signal as pictures, through a modeled TV (crt_model.hpp),
// see scripts/compare_composite.sh. Both signals are on one time base and share the sync, burst and line
// positions, so that a line of one is compared with the same line of the other: at the same place in
// the 3-line color pattern. Checks that this holds come first, as metrics can't be trusted without.

#include "nes_signal.hpp"
#include <map>

// The stream as the DAC puts it out, with the PIO's sample lengths
template <typename Volts>
static std::vector<float> dac_signal(Volts sample_volts)
{
    static constexpr u32 CYCLES[CYCLE_SAMPLES] = {14, 15, 15, 14, 15, 15};
    static const auto starts = [] {
        std::array<u32, CYCLE_SAMPLES + 1> steps = {};
        u32 clock = 0;
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            steps[k] = (clock * FINE_PER_CYCLE + 44) / 88;
            clock += CYCLES[k];
        }
        steps[CYCLE_SAMPLES] = FINE_PER_CYCLE;
        return steps;
    }();
    std::vector<float> out(output_size());
    for (size_t n = 0; n < stream.size(); n++) {
        size_t position = n + cycle_start;
        size_t base = position / CYCLE_SAMPLES * FINE_PER_CYCLE;
        u32 k = (u32)(position % CYCLE_SAMPLES);
        float level = (float)sample_volts(n) / FINE_PER_OUTPUT;
        for (size_t step = base + starts[k]; step < base + starts[k + 1]; step++) {
            out[step / FINE_PER_OUTPUT] += level;
        }
    }
    return out;
}

static std::vector<float> ours_signal()
{
    return dac_signal([](size_t n) {
        return volts(stream[n]);
    });
}

// On every NES color, the picture must match the colors read straight from one cycle of each signal
static void check_flat_colors()
{
    send_frame(flat_colors_frame());
    Decoded ours = tv_decode(ours_signal(), crt::TV_PLAIN), nes = tv_decode(ppu_signal(), crt::TV_PLAIN);
    Picture ours_0 = scan_frame(ours, 0), ours_1 = scan_frame(ours, 1), nes_0 = scan_frame(nes, 0), nes_1 = scan_frame(nes, 1);
    auto patch = [](const Picture& a, const Picture& b, u32 row, u32 i) {
        double rgb[3] = {};
        u32 x0 = (i * PATCH_WIDTH + 5) * POINTS_PER_DOT, x1 = (i * PATCH_WIDTH + 11) * POINTS_PER_DOT;
        for (u32 y = row * PATCH_HEIGHT + 2; y < row * PATCH_HEIGHT + 5; y++) {
            for (u32 x = x0; x < x1; x++) {
                for (int c = 0; c < 3; c++) {
                    rgb[c] += (a.at((int)x, (int)y)[c] + b.at((int)x, (int)y)[c]) / 2.0 / 3 / (x1 - x0);
                }
            }
        }
        return to_lab(rgb);
    };
    double total = 0, worst = 0, off_model = 0;
    for (u32 row = 0; row < 32; row++) {
        for (u32 i = 0; i < COLORS_PER_ROW; i++) {
            Lab ours_lab = patch(ours_0, ours_1, row, i), nes_lab = patch(nes_0, nes_1, row, i);
            double delta = delta_e(ours_lab, nes_lab);
            total += delta;
            worst = std::max(worst, delta);
            // the same color, by hand: a TV only uses the wave's mean and fundamental
            u32 color = (row % 4) * COLORS_PER_ROW + i, emphasis = row / 4;
            double mean = 0;
            Complex fundamental = 0, burst = 0;
            for (u32 phase = 0; phase < 12; phase++) {
                double level = ppu_volts(color, emphasis, phase);
                Complex turn = std::polar(1.0, -2 * PI * (phase + 0.5) / 12);
                mean += level / 12;
                fundamental += level * turn * 2.0 / 12.0;
                burst += ((8 + phase) % 12 < 6 ? BURST_HIGH_VOLTS : BURST_LOW_VOLTS) * turn * 2.0 / 12.0;
            }
            fundamental *= std::polar(1.0, -(double)(color >> 4) * 3.75 * PI / 180);
            Complex chroma = fundamental * (-0.2 / burst);
            double rgb[3];
            double y = (mean - BLANK_VOLTS) / WHITE_VOLTS;
            rgb[0] = y + chroma.imag() / 0.877;
            rgb[2] = y + chroma.real() / 0.492;
            rgb[1] = (y - 0.299 * rgb[0] - 0.114 * rgb[2]) / 0.587;
            off_model = std::max(off_model, delta_e(nes_lab, to_lab(rgb)));
        }
    }
    printf("flat colors: mean delta E %.2f, worst %.1f (test_composite.sh: 1.41, 6.8); the TV against a NES's wave by hand: worst %.2f\n", total / 512, worst, off_model);
    expect(std::abs(total / 512 - 1.41) < 0.15 && worst < 8, "flat colors match test_composite.cpp's");
    expect(off_model < 1, "the TV reads a flat color as its wave's mean and fundamental");
}

static void check_edges()
{
    NesFrame frame = make_frame();
    for (auto& line : frame) {
        line.colors[1] = 0x30;
        line.colors[2] = 0x16;
        for (u32 x = 128; x < H_ACTIVE; x++) {
            line.pixels[x] = 1;
        }
    }
    send_frame(frame);
    Decoded ours = tv_decode(ours_signal(), crt::TV_PLAIN), nes = tv_decode(ppu_signal(), crt::TV_PLAIN);
    double ours_edge = edge_position(scan_frame(ours, 0), 128, 1), nes_edge = edge_position(scan_frame(nes, 0), 128, 1);
    printf("a black to white edge at dot 128: ours %+.3f dots, NES %+.3f\n", ours_edge, nes_edge);
    expect(std::abs(ours_edge - nes_edge) < 0.125, "edges fall in the same place in both signals");
    expect(std::abs(nes_edge) < 0.25, "an edge falls on its pixels' edge");

    for (auto& line : frame) {
        memset(line.pixels, 0, 128);
        memset(line.pixels + 128, 2, 128);
    }
    send_frame(frame);
    Picture red = scan_frame(tv_decode(ppu_signal(), crt::TV_PLAIN), 0);
    Picture luma = red;
    for (size_t i = 0; i < luma.rgb.size(); i += 3) {
        luma.rgb[i] = 0.299f * luma.rgb[i] + 0.587f * luma.rgb[i + 1] + 0.114f * luma.rgb[i + 2];
    }
    double red_edge = edge_position(red, 128, 0), luma_edge = edge_position(luma, 128, 0);
    printf("a black to red edge: red %+.3f dots, brightness %+.3f\n", red_edge, luma_edge);
    expect(std::abs(red_edge - luma_edge) < 0.5, "color lands on brightness");
}

// In the same frames, both signals' lines must sit at the same place in the color pattern
static void check_line_phases()
{
    NesFrame frame = make_frame();
    for (u32 y = 0; y < V_ACTIVE; y++) {
        frame[y].colors[1] = (u8)(0x11 + y % 12);
        memset(frame[y].pixels + 64, 1, 128);
    }
    send_frame(frame);
    Decoded ours = tv_decode(ours_signal(), crt::TV_PLAIN), nes = tv_decode(ppu_signal(), crt::TV_PLAIN);
    expect(ours.lines.size() == nes.lines.size(), "both signals have the same lines");
    double worst_start = 0, worst_phase = 0, drift = 0;
    size_t from = ours.frames[FIRST_FRAME];
    // up to the end of the last frame, as the last line of a stream isn't whole
    for (size_t l = from; l < ours.frames.back(); l++) {
        worst_start = std::max(worst_start, std::abs((double)ours.lines[l].start - (double)nes.lines[l].start));
        double phase = std::abs(std::arg(ours.bursts[l] / nes.bursts[l])) * 180 / PI;
        worst_phase = std::max(worst_phase, phase);
        drift = std::max(drift, std::abs(std::arg(nes.bursts[l] / nes.bursts[from])) * 180 / PI);
    }
    printf("lines: syncs apart by %.0f samples at most, bursts by %.2f degrees, a NES's own drifts by %.3f\n", worst_start, worst_phase, drift);
    expect(worst_start == 0, "each line of one signal starts with the other's");
    // the PIO's uneven sample lengths move our burst a little: a wrong line would be 120 degrees off
    expect(worst_phase < 2, "the bursts agree on the phase on every line");
    expect(drift < 0.01, "the subcarrier runs on through lines and frames");
}

static double brightness(const Decoded& d, size_t i)
{
    return 0.299 * d.r[i] + 0.587 * d.g[i] + 0.114 * d.b[i];
}

// A Genesis-like signal, at 15 master clocks per subcarrier cycle: a line of exactly 228 cycles, and
// pixels of 8 master clocks in H40. Gray levels by pixel, on a plain standard burst.
static constexpr int GENESIS_FINE_PER_CYCLE = 240;
static constexpr int GENESIS_FINE_PER_PIXEL = 128;
static constexpr int GENESIS_CYCLES_TO_PICTURE = 36;
template <typename Pixel>
static std::vector<float> genesis_signal(Pixel pixel_volts)
{
    static constexpr int FINE_PER_POINT = GENESIS_FINE_PER_CYCLE / crt::SAMPLES_PER_CYCLE;
    static constexpr int LINE_CYCLES = 228, LINES = 262;
    std::vector<float> out((size_t)STREAM_FRAMES * LINES * LINE_CYCLES * crt::SAMPLES_PER_CYCLE);
    const int picture = GENESIS_CYCLES_TO_PICTURE * GENESIS_FINE_PER_CYCLE;
    for (size_t i = 0; i < out.size(); i++) {
        int line_position = (int)(i / crt::SAMPLES_PER_CYCLE % LINE_CYCLES);
        int line = (int)(i / crt::SAMPLES_PER_CYCLE / LINE_CYCLES % LINES);
        double level = BLANK_VOLTS;
        for (int step = 0; step < FINE_PER_POINT; step++) {
            int fine = (int)(i % crt::SAMPLES_PER_CYCLE) * FINE_PER_POINT + step + line_position * GENESIS_FINE_PER_CYCLE;
            double v = BLANK_VOLTS;
            if (245 <= line && line < 248 ? line_position < 200 : line_position < 17) {
                v = SYNC_VOLTS;
            } else if (20 <= line_position && line_position < 30) {
                v += 0.2 * WHITE_VOLTS * std::sin(2 * PI * fine / GENESIS_FINE_PER_CYCLE);
            } else if (line < 240 && fine >= picture && fine < picture + 320 * GENESIS_FINE_PER_PIXEL) {
                v = pixel_volts((fine - picture) / GENESIS_FINE_PER_PIXEL, line);
            }
            level += (v - BLANK_VOLTS) / FINE_PER_POINT;
        }
        out[i] = (float)level;
    }
    return out;
}

// B - Y along part of a line, off a TV's sync, so that the burst doesn't count
static std::vector<double> color_difference(const Decoded& d, size_t line, double offset, double point, int width)
{
    std::vector<double> row;
    size_t start = d.lines[line].start + (size_t)offset;
    for (int x = 0; x < width; x++) {
        size_t i = start + (size_t)std::lround(x * point);
        row.push_back(d.b[i] - brightness(d, i));
    }
    return row;
}

static double correlation(const std::vector<double>& a, const std::vector<double>& b)
{
    double ab = 0, aa = 0, bb = 0;
    for (size_t i = 0; i < a.size(); i++) {
        ab += a[i] * b[i];
        aa += a[i] * a[i];
        bb += b[i] * b[i];
    }
    return ab / std::sqrt(aa * bb);
}

// One-pixel stripes, by datasheets' gains at their frequencies, and the patterns that games rely on
static void check_patterns()
{
    NesFrame frame = make_frame();
    for (auto& line : frame) {
        line.colors[0] = 0x00;
        line.colors[1] = 0x10;
        for (u32 x = 0; x < H_ACTIVE; x++) {
            line.pixels[x] = x & 1;
        }
    }
    send_frame(frame);
    std::vector<float> nes_signal = ppu_signal();
    Decoded nes = tv_decode(nes_signal, crt::TV_PLAIN);
    {
        size_t start = nes.lines[nes.frames[FIRST_FRAME] + 100].start + (size_t)SCAN_OFFSET + 64 * OUTPUT_PER_DOT;
        double in = tone([&](int i) { return (double)nes_signal[start + i]; }, 60, 2.0 * OUTPUT_PER_DOT);
        double out = tone([&](int i) { return brightness(nes, start + i); }, 60, 2.0 * OUTPUT_PER_DOT);
        double gain = out * WHITE_VOLTS / in;
        printf("gray stripes of 1 NES pixel (2.68 MHz): %.2f of their strength kept (datasheets, as worked out in Lola Retro's notes: 0.72-0.89)\n", gain);
        expect(0.7 < gain && gain < 0.9, "NES stripes keep most of their strength");

        size_t first = nes.frames[FIRST_FRAME];
        auto line = [&](int y) {
            return color_difference(nes, first + y, SCAN_OFFSET + 32 * OUTPUT_PER_DOT, SCAN_POINT, 192 * POINTS_PER_DOT);
        };
        double next = correlation(line(100), line(101)), third = correlation(line(100), line(103));
        printf("NES stripes' false color, line by line: with the next line %+.2f, 3 lines on %+.2f\n", next, third);
        expect(third > 0.95 && next < -0.3, "NES false color moves line by line, in a 3-line pattern");
    }

    const double middle = 0.70, swing = 0.10;
    std::vector<float> stripes = genesis_signal([&](int x, int) { return middle + ((x & 1) != 0 ? swing : -swing); });
    Decoded genesis = crt::decode(stripes, crt::TV_PLAIN, LINES_TO_PICTURE);
    const double point = (double)GENESIS_FINE_PER_PIXEL * crt::SAMPLES_PER_CYCLE / GENESIS_FINE_PER_CYCLE;
    size_t first = genesis.frames[FIRST_FRAME];
    auto picture_start = [&](int y) {
        return genesis.lines[first + y].start + (size_t)(GENESIS_CYCLES_TO_PICTURE * crt::SAMPLES_PER_CYCLE);
    };
    double in = tone([&](int i) { return (double)stripes[picture_start(100) + 512 + i]; }, 80, 2 * point);
    double out = tone([&](int i) { return brightness(genesis, picture_start(100) + 512 + i); }, 80, 2 * point);
    double gain = out * WHITE_VOLTS / in;
    printf("gray stripes of 1 H40 pixel (3.36 MHz): %.3f kept (datasheets: 0.16-0.24)\n", gain);
    expect(0.16 < gain && gain < 0.25, "the notch takes H40 stripes out of brightness");

    auto row_of = [&](const Decoded& d, int y) {
        return color_difference(d, d.frames[FIRST_FRAME] + y, GENESIS_CYCLES_TO_PICTURE * crt::SAMPLES_PER_CYCLE + 40 * point, point, 240);
    };
    std::vector<double> rainbow = row_of(genesis, 100);
    int crossings = 0;
    int first_crossing = 0, last_crossing = 0;
    for (size_t i = 1; i < rainbow.size(); i++) {
        if ((rainbow[i - 1] < 0) != (rainbow[i] < 0)) {
            first_crossing = crossings == 0 ? (int)i : first_crossing;
            last_crossing = (int)i;
            crossings++;
        }
    }
    double period = 2.0 * (last_crossing - first_crossing) / std::max(crossings - 1, 1);
    double size = 0;
    for (double value : rainbow) {
        size = std::max(size, std::abs(value));
    }
    printf("H40 stripes' rainbow: a color cycle of %.1f pixels (a beat at 0.224 MHz: 30.0), %.2f strong; with the next line %+.3f\n", period, size, correlation(rainbow, row_of(genesis, 101)));
    expect(std::abs(period / 30 - 1) < 0.1 && size > 0.05, "H40 stripes turn into a rainbow at the beat with the subcarrier");
    expect(correlation(rainbow, row_of(genesis, 101)) > 0.99, "with 228 cycles per line, the rainbow stands still");

    std::vector<float> checks = genesis_signal([&](int x, int y) { return middle + (((x + y) & 1) != 0 ? swing : -swing); });
    Decoded checker = crt::decode(checks, crt::TV_PLAIN, LINES_TO_PICTURE);
    double flip = correlation(row_of(checker, 100), row_of(checker, 101));
    printf("an H40 checkerboard's false color: with the next line %+.3f\n", flip);
    expect(flip < -0.99, "a checkerboard's false color flips by line, for the beam and the eye to cancel");
}

// Color goes by its size relative to the burst, the TV's automatic color control: the big burst of
// an NES is why its colors aren't too strong, so a burst of twice the size must halve them
static void check_burst_gain()
{
    NesFrame frame = make_frame();
    for (auto& line : frame) {
        line.colors[0] = 0x16;
    }
    send_frame(frame);
    Decoded plain = tv_decode(ppu_signal(), crt::TV_PLAIN), doubled = tv_decode(ppu_signal({.burst_gain = 2}), crt::TV_PLAIN);
    auto color = [](const Decoded& d) {
        std::vector<double> row = color_difference(d, d.frames[FIRST_FRAME] + 100, SCAN_OFFSET + 64 * OUTPUT_PER_DOT, SCAN_POINT, 128 * POINTS_PER_DOT);
        double sum = 0;
        for (double value : row) {
            sum += value;
        }
        return sum / (double)row.size();
    };
    double ratio = color(doubled) / color(plain);
    printf("a burst of twice the size: color times %.3f\n", ratio);
    expect(std::abs(ratio - 0.5) < 0.02, "color goes by the burst's size");
}

// Other ways to send the picture than composite.cpp's, by the sample
struct Encoding final
{
    const char* name;
    bool rgb; // from the palette RGB, rather than the PPU wave
    bool standard_burst; // of 40 IRE, with chroma down to match, rather than the NES's
    u32 pins; // of the ladder, 0 for an ideal DAC
};

static constexpr Encoding ENCODINGS[] = {
    {"RGB path, standard burst", true, true, 5},
    {"NES Signal, standard burst", false, true, 5},
    {"NES Signal, 6 pins", false, false, 6},
    {"NES Signal, an ideal DAC", false, false, 0},
};

// The ladder's levels, as dac_table(), or a list of none for an ideal DAC
static std::vector<double> ladder_volts(u32 pins)
{
    std::vector<double> levels;
    if (pins == 0) {
        return levels;
    }
    std::vector<double> resistors(std::begin(COMPOSITE_RESISTORS), std::end(COMPOSITE_RESISTORS));
    if (pins == DAC_BITS + 1) {
        resistors.insert(resistors.begin(), 10000);
    }
    double total = 1.0 / 75;
    for (double r : resistors) {
        total += 1 / (r + 35);
    }
    for (u32 code = 0; code < 1u << pins; code++) {
        double set = 0;
        for (u32 bit = 0; bit < pins; bit++) {
            set += ((code >> bit) & 1) != 0 ? 1 / (resistors[bit] + 35) : 0;
        }
        levels.push_back(3.3 * set / total);
    }
    return levels;
}

static std::vector<float> encoded_signal(const Encoding& encoding)
{
    std::vector<double> levels = ladder_volts(encoding.pins);
    auto nearest = [&](double level) {
        if (levels.empty()) {
            return level;
        }
        return *std::min_element(levels.begin(), levels.end(), [&](double a, double b) {
            return std::abs(a - level) < std::abs(b - level);
        });
    };
    const double blank = nearest(BLANK_VOLTS), sync = nearest(SYNC_VOLTS);
    // a cycle of a wave around blanking, each rounding's error carried, as cycle_words()
    using Cycle = std::array<float, CYCLE_SAMPLES>;
    auto cycle_of = [&](const std::array<double, CYCLE_SAMPLES>& wave) {
        Cycle cycle = {};
        double error = 0;
        for (u32 lap = 0; lap < 2; lap++) {
            for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
                double level = wave[k] + error;
                cycle[k] = (float)nearest(level);
                error = level - cycle[k];
            }
        }
        return cycle;
    };
    Cycle burst;
    if (encoding.standard_burst) {
        std::array<double, CYCLE_SAMPLES> wave;
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            wave[k] = blank - 0.2 * WHITE_VOLTS * std::sin((60.0 * k + 90) * PI / 180);
        }
        burst = cycle_of(wave);
    } else {
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            burst[k] = (float)nearest(k >= 2 && k <= 4 ? BURST_HIGH_VOLTS : BURST_LOW_VOLTS);
        }
    }
    const double chroma = encoding.standard_burst ? 1 / COMPOSITE_CHROMA_GAIN : 1;
    select_nes_palette(encoding.rgb ? PALETTE_FBX_COMPOSITE_DIRECT : PALETTE_NES_SIGNAL);
    std::map<u16, Cycle> colors;
    for (u16 tag : tags) {
        if (tag >= TAG_BORDER || colors.count(tag) != 0) {
            continue;
        }
        u32 color = tag & 0x3F, emphasis = (tag >> 6) & 7;
        ColorSignal signal = encoding.rgb ? color_signal(nes_color(emphasis, color) & 0xFFFFFF) : nes_color_signal(PPU, emphasis, color, BRIGHTNESS_FULL);
        const double y = signal.y, u = signal.half_u * chroma, v = signal.v_cos30 * chroma;
        const double wave[CYCLE_SAMPLES] = {y + 2 * u, y + u - v, y - u - v, y - 2 * u, y - u + v, y + u + v};
        std::array<double, CYCLE_SAMPLES> levels_of_wave;
        for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
            levels_of_wave[k] = blank + wave[k] / 256 / LEVELS_PER_VOLT;
        }
        colors[tag] = cycle_of(levels_of_wave);
    }
    select_nes_palette(PALETTE_NES_SIGNAL);
    return dac_signal([&](size_t n) -> double {
        u32 k = (u32)((n + cycle_start) % CYCLE_SAMPLES);
        u16 tag = tags[n];
        if (tag < TAG_BORDER) {
            return colors[tag][k];
        }
        return tag == TAG_SYNC ? sync : tag == TAG_BURST ? burst[k]
                                                         : blank; // the borders are black, as composite.cpp's
    });
}

static Scores compare(const Decoded& a, const Decoded& b, const Tv& tv)
{
    if (a.lines.size() != b.lines.size() || a.frames != b.frames) {
        printf("FAILED: signals of different lines can't be compared\n");
        exit(1);
    }
    Picture a0 = frame_cells(a, 0, tv), a1 = frame_cells(a, 1, tv), b0 = frame_cells(b, 0, tv), b1 = frame_cells(b, 1, tv);
    return {(cells_delta(a0, b0, tv) + cells_delta(a1, b1, tv)) / 2, cells_delta(pair_cells(a0, a1), pair_cells(b0, b1), tv)};
}

static constexpr size_t TV_COUNT = std::size(crt::TVS);
static constexpr size_t ROWS = 1 + std::size(ENCODINGS) + 4;
static double table[ROWS][TV_COUNT][2];
static const char* row_names[ROWS];

// Scores a signal against another on every TV, averaged over the scenes
static void add_row(size_t row, const char* name, const std::vector<Decoded>& a, const std::vector<Decoded>& b, size_t scenes)
{
    row_names[row] = name;
    for (size_t t = 0; t < TV_COUNT; t++) {
        Scores scores = compare(a[t], b[t], crt::TVS[t]);
        table[row][t][0] += scores.frame / (double)scenes;
        table[row][t][1] += scores.pair / (double)scenes;
    }
}

static std::vector<Decoded> on_every_tv(const std::vector<float>& signal)
{
    std::vector<Decoded> decoded;
    for (const Tv& tv : crt::TVS) {
        decoded.push_back(tv_decode(signal, tv));
    }
    return decoded;
}

// Writes each signal's picture, and the difference between them, and adds to the table
static void compare_scene(const std::string& path, const char* out_dir, bool grille, size_t scenes)
{
    send_frame(read_frame(path));
    std::string name = scene_name(path);

    std::vector<Decoded> ours = on_every_tv(ours_signal()), nes = on_every_tv(ppu_signal());
    for (size_t t = 0; t < TV_COUNT; t++) {
        Scores scores = compare(ours[t], nes[t], crt::TVS[t]);
        printf("%-12s %-8s %6.2f %6.2f\n", name.c_str(), crt::TVS[t].name, scores.frame, scores.pair);
        std::string base = std::string(out_dir) + "/" + name + "_" + crt::TVS[t].name;
        Picture ours_face = crt::raster(scan_frame(ours[t], 0), POINTS_PER_DOT, crt::TVS[t]), nes_face = crt::raster(scan_frame(nes[t], 0), POINTS_PER_DOT, crt::TVS[t]);
        if (grille) {
            crt::apply_grille(ours_face);
            crt::apply_grille(nes_face);
        }
        crt::write_ppm(ours_face, crt::TVS[t], (base + "_ours.ppm").c_str());
        crt::write_ppm(nes_face, crt::TVS[t], (base + "_nes.ppm").c_str());
        Picture ours_cells = frame_cells(ours[t], 0, crt::TVS[t]), nes_cells = frame_cells(nes[t], 0, crt::TVS[t]);
        Picture difference(H_ACTIVE, V_ACTIVE);
        for (int y = 0; y < difference.height; y++) {
            for (int x = 0; x < difference.width; x++) {
                float gray = (float)(delta_e(cell_lab(ours_cells, crt::TVS[t], x, y), cell_lab(nes_cells, crt::TVS[t], x, y)) / 16);
                std::fill_n(difference.at(x, y), 3, gray);
            }
        }
        crt::write_ppm(difference, crt::TVS[t], (base + "_difference.ppm").c_str());
    }

    size_t row = 0;
    add_row(row++, "NES Signal, as built", ours, nes, scenes);
    for (const Encoding& encoding : ENCODINGS) {
        add_row(row++, encoding.name, on_every_tv(encoded_signal(encoding)), nes, scenes);
    }
    add_row(row++, "As built, a NES's borders black", ours, on_every_tv(ppu_signal({.black_borders = true})), scenes);
    std::vector<Decoded> early = on_every_tv(ppu_signal({.turn = TURN_2C02E})), late = on_every_tv(ppu_signal({.turn = TURN_2C02G}));
    add_row(row++, "As built, against a 2C02E", ours, early, scenes);
    add_row(row++, "As built, against a 2C02G", ours, late, scenes);
    add_row(row++, "A 2C02E against a 2C02G", early, late, scenes);
}

// Dither patterns as games use them, on the TV and tube, to look at: stripes and a checkerboard at a
// Genesis's H40
static void write_patterns(const char* out_dir)
{
    static constexpr double MIDDLE = 0.70, SWING = 0.10;
    const double point = (double)GENESIS_FINE_PER_PIXEL * crt::SAMPLES_PER_CYCLE / GENESIS_FINE_PER_CYCLE;
    auto write = [&](const char* name, const std::vector<float>& signal) {
        Decoded d = tv_decode(signal, crt::TV_PLAIN);
        Picture picture = crt::scan(d, d.frames[FIRST_FRAME], V_ACTIVE, GENESIS_CYCLES_TO_PICTURE * crt::SAMPLES_PER_CYCLE, point / 2, 640);
        crt::write_ppm(crt::raster(picture, 2 * 320.0 / H_ACTIVE, crt::TV_PLAIN), crt::TV_PLAIN, (std::string(out_dir) + "/" + name + ".ppm").c_str());
    };
    write("h40_stripes", genesis_signal([](int x, int) { return MIDDLE + ((x & 1) != 0 ? SWING : -SWING); }));
    write("h40_checkerboard", genesis_signal([](int x, int y) { return MIDDLE + (((x + y) & 1) != 0 ? SWING : -SWING); }));
}

int main(int argc, char** argv)
{
    if (argc == 1) {
        check_flat_colors();
        check_edges();
        check_line_phases();
        check_patterns();
        check_burst_gain();
        printf(failures == 0 ? "All passed\n" : "%d FAILED\n", failures);
        return failures == 0 ? 0 : 1;
    }
    bool grille = !strcmp(argv[1], "--grille");
    int first = grille ? 2 : 1;
    if (argc < first + 2) {
        fprintf(stderr, "Usage: %s (checks)\n       %s [--grille] OUT_DIR FRAME.colors...\n", argv[0], argv[0]);
        return 1;
    }
    printf("%-12s %-8s %6s %6s\n", "scene", "tv", "frame", "pair");
    size_t scenes = (size_t)(argc - first - 1);
    for (int i = first + 1; i < argc; i++) {
        compare_scene(argv[i], argv[first], grille, scenes);
    }
    printf("\nMean delta E over the scenes, against a modeled NES unless named: one frame / a frame pair\n%-32s", "");
    for (const Tv& tv : crt::TVS) {
        printf(" %-13s", tv.name);
    }
    printf("\n");
    for (size_t row = 0; row < ROWS; row++) {
        printf("%-32s", row_names[row]);
        for (size_t t = 0; t < TV_COUNT; t++) {
            printf(" %5.2f / %-5.2f", table[row][t][0], table[row][t][1]);
        }
        printf("\n");
    }
    write_patterns(argv[first]);
    return 0;
}
