// Checks the composite output on a PC, see scripts/test_composite.sh. As a display would, it reads:
//
// - Each color of the palette, at all emphasis settings, from one subcarrier cycle at system clock
//   resolution. A display only uses its average (brightness) and its fundamental (color, relative to
//   the burst, scaled by it): those give the decoded color, compared in CIE76 delta E.
// - Each NES color the same way, against a model of the PPU's wave from nesdev's measured levels.
// - The stream of samples that composite.cpp sends over a few frames, from its DMA lists, through its
//   IRQ and line encoding: the syncs, the subcarrier's phase, and a test picture of NES colors.

#include "harness.hpp"

static constexpr u8 TEST_COLORS[] = {0x0F, 0x16, 0x2A, 0x12, 0x00, 0x10, 0x20, 0x30, 0x24, 0x38, 0x1C, 0x05};

static constexpr u32 FRAMES = 12;

static int failures;

static void expect(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    failures += ok ? 0 : 1;
}

// A color decoded from its brightness and its fundamental, given the burst's, in volts
static void decoded_rgb(double mean, Complex fundamental, Complex burst, double rgb[3])
{
    Complex chroma = fundamental * (-0.2 * WHITE_VOLTS / burst) / WHITE_VOLTS;
    double y = (mean - volts(DAC.blank)) / WHITE_VOLTS;
    rgb[0] = y + chroma.imag() / 0.877;
    rgb[2] = y + chroma.real() / 0.492;
    rgb[1] = (y - 0.299 * rgb[0] - 0.114 * rgb[2]) / 0.587;
}

// Words in slots 0, 1 and 2 follow each other in a line: 2 cycles of the color. Its mean and
// fundamental, with the PIO's sample lengths.
static void read_cycle(const SlotWords& words, double& mean, Complex& fundamental, bool& repeats)
{
    u8 samples[SLOTS * SAMPLES_PER_WORD];
    for (u32 i = 0; i < std::size(samples); i++) {
        samples[i] = (u8)(words.words[i / SAMPLES_PER_WORD] >> (8 * (i % SAMPLES_PER_WORD)));
    }
    static constexpr u32 CYCLES[CYCLE_SAMPLES] = {14, 15, 15, 14, 15, 15};
    double sum = 0;
    Complex wave = 0;
    u32 clock = 0;
    for (u32 k = 0; k < CYCLE_SAMPLES; k++) {
        repeats = repeats && samples[k] == samples[k + CYCLE_SAMPLES];
        for (u32 c = 0; c < CYCLES[k]; c++, clock++) {
            sum += volts(samples[k]);
            wave += volts(samples[k]) * std::polar(1.0, -2 * PI * (clock + 0.5) / 88);
        }
    }
    mean = sum / 88;
    fundamental = wave * 2.0 / 88.0;
}

static void test_colors()
{
    select_nes_palette(PALETTE_FBX_COMPOSITE_DIRECT);
    double burst_mean;
    Complex burst;
    bool repeats = true;
    read_cycle(burst_words(DAC), burst_mean, burst, repeats);
    double total = 0, worst = 0;
    u32 count = 0;
    for (u32 emphasis = 0; emphasis < 8; emphasis++) {
        for (u32 color = 0; color < NES_COLORS; color++) {
            u32 rgb = nes_color(emphasis, color) & 0xFFFFFF;
            double mean;
            Complex fundamental;
            read_cycle(cycle_words(DAC, color_signal(rgb)), mean, fundamental, repeats);
            double decoded[3];
            decoded_rgb(mean, fundamental, burst, decoded);
            const double wanted[3] = {((rgb >> 16) & 0xFF) / 255.0, ((rgb >> 8) & 0xFF) / 255.0, (rgb & 0xFF) / 255.0};
            double delta = delta_e(to_lab(decoded), to_lab(wanted));
            total += delta;
            worst = std::max(worst, delta);
            count++;
        }
    }
    printf("palette: mean delta E %.2f, worst %.1f; burst %.3f V\n", total / count, worst, std::abs(burst));
    expect(repeats, "colors repeat each subcarrier cycle");
    expect(total / count < 3.5 && worst < 15, "palette colors decode close to the palette");
    double gray_tint = 0, gray_error = 0;
    for (u32 gray = 0; gray < 256; gray++) {
        double mean;
        Complex fundamental;
        read_cycle(cycle_words(DAC, color_signal(gray * 0x010101)), mean, fundamental, repeats);
        gray_tint = std::max(gray_tint, std::abs(fundamental));
        gray_error = std::max(gray_error, std::abs(mean - volts(DAC.blank) - gray / 255.0 * WHITE_VOLTS));
    }
    printf("grays: worst tint %.1f mV, level error %.1f mV\n", gray_tint * 1000, gray_error * 1000);
    expect(gray_tint < 0.002, "grays carry no tint");
    expect(gray_error < 0.012, "grays keep their level");
    SlotWords black = cycle_words(DAC, color_signal(0));
    expect(black.words[0] == BLANK_WORD && black.words[1] == BLANK_WORD && black.words[2] == BLANK_WORD, "black is flat, at blanking");
}

// The mean and fundamental of a wave over the 12 half clocks of a cycle
template <typename Wave>
static void read_ppu_cycle(Wave wave, double& mean, Complex& fundamental)
{
    mean = 0;
    fundamental = 0;
    for (u32 phase = 0; phase < 12; phase++) {
        double volts = wave(phase);
        mean += volts / 12;
        fundamental += volts * std::polar(1.0, -2 * PI * (phase + 0.5) / 12) * 2.0 / 12.0;
    }
}

static void test_ppu_colors()
{
    select_nes_palette(PALETTE_NES_SIGNAL);
    double burst_mean, ppu_burst_mean;
    Complex burst, ppu_burst;
    bool repeats = true;
    read_cycle(burst_words(DAC), burst_mean, burst, repeats);
    read_ppu_cycle([](u32 phase) { return (8 + phase) % 12 < 6 ? BURST_HIGH_VOLTS : BURST_LOW_VOLTS; }, ppu_burst_mean, ppu_burst);
    printf("burst: %.0f mV peak to peak (NES %.0f), %+.0f mV above blanking (NES %+.0f)\n", 2000 * std::abs(burst), 2000 * std::abs(ppu_burst), 1000 * (burst_mean - volts(DAC.blank)), 1000 * (ppu_burst_mean - BLANK_VOLTS));
    expect(std::abs(std::abs(burst) / std::abs(ppu_burst) - 1) < 0.08, "the burst has the NES's size");
    double total = 0, worst = 0;
    u32 count = 0;
    auto distance = [&](u32 emphasis, u32 color) {
        double mean, ppu_mean;
        Complex fundamental, ppu_fundamental;
        read_cycle(cycle_words(DAC, nes_color_signal(PPU, emphasis, color, BRIGHTNESS_FULL)), mean, fundamental, repeats);
        read_ppu_cycle([&](u32 phase) { return ppu_volts(color, emphasis, phase); }, ppu_mean, ppu_fundamental);
        // each row's chroma turns a little later (see nes_color_signal())
        ppu_fundamental *= std::polar(1.0, -(double)(color >> 4) * 3.75 * PI / 180);
        double decoded[3], wanted[3];
        decoded_rgb(mean, fundamental, burst, decoded);
        decoded_rgb(ppu_mean - BLANK_VOLTS + volts(DAC.blank), ppu_fundamental, ppu_burst, wanted);
        return delta_e(to_lab(decoded), to_lab(wanted));
    };
    double unemphasized = 0;
    for (u32 emphasis = 0; emphasis < 8; emphasis++) {
        for (u32 color = 0; color < NES_COLORS; color++) {
            double delta = distance(emphasis, color);
            unemphasized += emphasis == 0 ? delta / NES_COLORS : 0;
            total += delta;
            worst = std::max(worst, delta);
            count++;
        }
    }
    printf("NES colors: mean delta E %.2f (no emphasis %.2f), worst %.1f\n", total / count, unemphasized, worst);
    expect(repeats, "NES colors repeat each subcarrier cycle");
    expect(total / count < 2.5 && worst < 10, "NES colors decode close to the PPU's");
    SlotWords black = cycle_words(DAC, nes_color_signal(PPU, 7, 0x0F, BRIGHTNESS_FULL));
    expect(black.words[0] == BLANK_WORD && black.words[1] == BLANK_WORD && black.words[2] == BLANK_WORD, "black ignores emphasis, at blanking");
    double mean, half_mean;
    Complex fundamental, half_fundamental;
    read_cycle(cycle_words(DAC, nes_color_signal(PPU, 0, 0x26, BRIGHTNESS_FULL)), mean, fundamental, repeats);
    read_cycle(cycle_words(DAC, nes_color_signal(PPU, 0, 0x26, BRIGHTNESS_FULL / 2)), half_mean, half_fundamental, repeats);
    expect(std::abs((half_mean - volts(DAC.blank)) / (mean - volts(DAC.blank)) - 0.5) < 0.05 && std::abs(std::abs(half_fundamental) / std::abs(fundamental) - 0.5) < 0.05, "brightness dims the signal");
    select_nes_palette(PALETTE_FBX_COMPOSITE_DIRECT);
}

// The subcarrier over samples of the stream, by their count since the start
static Complex wave_at(size_t start, size_t count)
{
    Complex wave = 0;
    for (size_t n = start; n < start + count; n++) {
        wave += volts(stream[n]) * std::polar(1.0, -2 * PI * ((double)(n % CYCLE_SAMPLES) + 0.5) / CYCLE_SAMPLES);
    }
    return wave * 2.0 / (double)count;
}

static double mean_at(size_t start, size_t count)
{
    double sum = 0;
    for (size_t n = start; n < start + count; n++) {
        sum += volts(stream[n]);
    }
    return sum / (double)count;
}

// Vertical bars of a NES color each, in the emulator's format (see Scanline)
static void draw_test_picture()
{
    for (u32 i = 0; i < std::size(TEST_COLORS); i++) {
        screen.colors[0].colors[i] = TEST_COLORS[i];
    }
    for (auto& line : screen.lines) {
        memset(&line, 0, sizeof(line));
        for (u32 x = 0; x < H_ACTIVE; x++) {
            set_pixel(line, x, x * (u32)std::size(TEST_COLORS) / H_ACTIVE);
        }
    }
}

static void test_stream(bool odd_frames_skip_dot)
{
    printf("odd frames %s:\n", odd_frames_skip_dot ? "skipping a dot" : "whole (Battletoads)");
    draw_test_picture();
    collect_stream(FRAMES, odd_frames_skip_dot);
    expect(output.late_lines == 0, "no late lines");

    std::vector<Pulse> pulses = find_pulses();
    bool lengths_ok = true, periods_ok = true;
    u32 short_lines = 0;
    std::vector<size_t> vsyncs; // indices of each vertical sync's first pulse
    for (size_t i = 0; i < pulses.size(); i++) {
        bool vsync = pulses[i].length == V_SYNC_WORDS * SAMPLES_PER_WORD;
        lengths_ok = lengths_ok && (vsync || pulses[i].length == SYNC_SAMPLES);
        if (vsync && (i == 0 || pulses[i - 1].length == SYNC_SAMPLES)) {
            vsyncs.push_back(i);
        }
        if (i > 0) {
            size_t period = pulses[i].start - pulses[i - 1].start;
            short_lines += period == LINE_SAMPLES - SAMPLES_PER_WORD ? 1 : 0;
            periods_ok = periods_ok && (period == LINE_SAMPLES || period == LINE_SAMPLES - SAMPLES_PER_WORD);
        }
    }
    expect(lengths_ok, "line and vertical sync lengths");
    expect(periods_ok, "lines of 1364 samples, or 1360");
    expect(vsyncs.size() >= FRAMES - 2, "a vertical sync per frame");
    bool frames_ok = true;
    for (size_t i = 1; i < vsyncs.size(); i++) {
        frames_ok = frames_ok && vsyncs[i] - vsyncs[i - 1] == V_TOTAL;
        frames_ok = frames_ok && (i + 1 == vsyncs.size() || pulses[vsyncs[i] + 1].length == V_SYNC_WORDS * SAMPLES_PER_WORD);
    }
    expect(frames_ok, "262 lines per frame, 3 of vertical sync");
    if (odd_frames_skip_dot) {
        expect(short_lines == (u32)(vsyncs.size() + 1) / 2 || short_lines == (u32)vsyncs.size() / 2, "a short line every other frame");
    } else {
        expect(short_lines == 0, "no short line");
    }

    // from the first frame on (the signal's first line goes out before the IRQ sets a slot): the
    // subcarrier runs on from each line's burst to the next
    double first_phase = 0, phase_error = 0;
    bool first = true;
    for (size_t i = vsyncs[1]; i < pulses.size(); i++) {
        if (pulses[i].length != SYNC_SAMPLES) {
            continue;
        }
        double phase = std::arg(wave_at(pulses[i].start + BURST_OFFSET, BURST_SAMPLES / CYCLE_SAMPLES * CYCLE_SAMPLES)) * 180 / PI;
        first_phase = first ? phase : first_phase;
        first = false;
        phase_error = std::max(phase_error, std::abs(phase - first_phase));
    }
    expect(phase_error < 0.01, "the burst's phase holds across lines and frames");

    // each row of the test picture, against its own line's burst
    double worst = 0;
    u32 patches = 0;
    bool blank_ok = true;
    for (size_t v = 1; v + 1 < vsyncs.size(); v++) {
        size_t row_0 = vsyncs[v] + V_TOTAL - V_ACTIVE - V_FRONT_PORCH;
        for (u32 row = 0; row < V_ACTIVE; row++) {
            size_t line = pulses[row_0 + row].start;
            Complex burst = wave_at(line + BURST_OFFSET, BURST_SAMPLES / CYCLE_SAMPLES * CYCLE_SAMPLES);
            blank_ok = blank_ok && std::abs(mean_at(line + BURST_OFFSET + BURST_SAMPLES, H_BACK_PORCH * SAMPLES_PER_WORD) - volts(DAC.blank)) < 1e-9;
            blank_ok = blank_ok && std::abs(mean_at(line + ACTIVE_OFFSET - H_LEFT_BORDER * SAMPLES_PER_WORD, H_LEFT_BORDER * SAMPLES_PER_WORD) - volts(DAC.blank)) < 1e-9;
            blank_ok = blank_ok && std::abs(mean_at(line + ACTIVE_OFFSET + H_ACTIVE * SAMPLES_PER_WORD, H_RIGHT_BORDER * SAMPLES_PER_WORD) - volts(DAC.blank)) < 1e-9;
            u32 parts = (u32)std::size(TEST_COLORS);
            for (u32 part = 0; part < parts; part++) {
                u32 rgb = nes_color(0, TEST_COLORS[part]) & 0xFFFFFF;
                size_t x = part * H_ACTIVE / parts + H_ACTIVE / parts / 2 - SLOTS;
                size_t start = line + ACTIVE_OFFSET + x * SAMPLES_PER_WORD;
                double decoded[3];
                decoded_rgb(mean_at(start, 2 * CYCLE_SAMPLES), wave_at(start, 2 * CYCLE_SAMPLES), burst, decoded);
                worst = std::max({worst, std::abs(decoded[0] - ((rgb >> 16) & 0xFF) / 255.0), std::abs(decoded[1] - ((rgb >> 8) & 0xFF) / 255.0), std::abs(decoded[2] - (rgb & 0xFF) / 255.0)});
                patches++;
            }
        }
    }
    printf("test picture: %u patches, worst channel error %.3f\n", patches, worst);
    expect(blank_ok, "blanking is exact on the back porch and the borders");
    expect(patches != 0 && worst < 0.15, "the test picture decodes as drawn");
}

int main()
{
    test_colors();
    test_ppu_colors();
    test_stream(true);
    test_stream(false);
    printf(failures == 0 ? "All passed\n" : "%d FAILED\n", failures);
    return failures == 0 ? 0 : 1;
}
