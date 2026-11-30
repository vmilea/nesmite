#pragma once

// A modeled NES and the TV it plays on, for the tools that compare pictures: composite.cpp's stream says
// what each sample stands for, and the PPU's own wave is sent on the same time base instead.

#include "crt_model.hpp"
#include "harness.hpp"
#include <array>
#include <string>

static constexpr u32 FINE_PER_CYCLE = 288; // fine enough for the PPU's turn per row, 1.25 degrees each
static constexpr u32 FINE_PER_SAMPLE = FINE_PER_CYCLE / CYCLE_SAMPLES;
static constexpr u32 FINE_PER_HALF_CLOCK = FINE_PER_CYCLE / 12;
static constexpr u32 FINE_PER_OUTPUT = FINE_PER_CYCLE / crt::SAMPLES_PER_CYCLE;
static constexpr u32 OUTPUT_PER_SAMPLE = crt::SAMPLES_PER_CYCLE / CYCLE_SAMPLES;
static constexpr u32 OUTPUT_PER_DOT = OUTPUT_PER_SAMPLE * SAMPLES_PER_WORD;
static constexpr u32 STREAM_FRAMES = 6; // the first ones aren't compared, as the burst's loop settles
static constexpr size_t FIRST_FRAME = 2;
static constexpr size_t LINES_TO_PICTURE = V_TOTAL - V_ACTIVE - V_FRONT_PORCH;
#ifndef SCAN_POINTS_PER_DOT
#define SCAN_POINTS_PER_DOT 4
#endif
static constexpr int POINTS_PER_DOT = SCAN_POINTS_PER_DOT;
static constexpr double SCAN_OFFSET = ACTIVE_OFFSET * OUTPUT_PER_SAMPLE;
static constexpr double SCAN_POINT = (double)OUTPUT_PER_DOT / POINTS_PER_DOT;

// The PPU's chroma lags by this per palette row, in fine steps: 2.5, 5, and as nes_color_signal()
static constexpr u32 TURN_2C02E = 2;
static constexpr u32 TURN_2C02G = 4;
static constexpr u32 TURN_CHOSEN = 3;
static_assert(TURN_CHOSEN == PPU_ROW_TURN * FINE_PER_HALF_CLOCK);

using crt::Decoded;
using crt::Picture;
using crt::Tv;

// A frame as `mite_headless --capture-colors` saves it
struct NesLine final
{
    u8 colors[32];
    u8 emphasis;
    u8 pixels[256];
};
static_assert(sizeof(NesLine) == 289);
using NesFrame = std::vector<NesLine>;

static int failures;

static void expect(bool ok, const char* what)
{
    printf("%s: %s\n", ok ? "ok" : "FAILED", what);
    failures += ok ? 0 : 1;
}

// What each sample of the stream stands for, for a NES to send instead: a color, with its emphasis
// above it and the border's flag, or one of these
static constexpr u16 TAG_BORDER = 0x0200; // a NES fills the borders with the backdrop, and ours are black
static constexpr u16 TAG_BLANK = 0x8000;
static constexpr u16 TAG_SYNC = 0x8001;
static constexpr u16 TAG_BURST = 0x8002;
static std::vector<u16> tags;
static u32 cycle_start; // added to a sample index, it counts from the start of a subcarrier cycle

// Sends a frame through composite.cpp and works out what each sample stands for
static void send_frame(const NesFrame& frame)
{
    std::vector<std::array<u8, 33>> sets;
    for (u32 y = 0; y < V_ACTIVE; y++) {
        std::array<u8, 33> set;
        memcpy(set.data(), frame[y].colors, 33);
        auto found = std::find(sets.begin(), sets.end(), set);
        screen.line_colors[y] = (u8)(found - sets.begin());
        if (found == sets.end()) {
            sets.push_back(set);
        }
        memset(&screen.lines[y], 0, sizeof(Scanline));
        for (u32 x = 0; x < H_ACTIVE; x++) {
            set_pixel(screen.lines[y], x, frame[y].pixels[x]);
        }
    }
    if (sets.size() > std::size(screen.colors)) {
        printf("FAILED: a frame of %zu sets of colors, past the screen's\n", sets.size());
        exit(1);
    }
    for (size_t i = 0; i < sets.size(); i++) {
        memcpy(screen.colors[i].colors, sets[i].data(), 32);
        screen.colors[i].emphasis = sets[i][32];
    }
    select_nes_palette(PALETTE_NES_SIGNAL);
    collect_stream(STREAM_FRAMES);

    tags.assign(stream.size(), TAG_BLANK);
    std::vector<Pulse> pulses = find_pulses();
    auto fill = [&](size_t start, u32 words, u16 tag) {
        std::fill_n(tags.begin() + (ptrdiff_t)start, words * SAMPLES_PER_WORD, tag);
    };
    size_t row_0 = 0; // the pulse of a frame's first picture line
    u32 vertical_syncs = 0;
    SlotWords burst = burst_words(DAC);
    bool found_cycle = false, cycle_ok = true;
    for (size_t i = 0; i < pulses.size(); i++) {
        size_t line = pulses[i].start;
        if (line + LINE_SAMPLES > stream.size()) {
            break;
        }
        std::fill_n(tags.begin() + (ptrdiff_t)line, pulses[i].length, TAG_SYNC);
        if (pulses[i].length != SYNC_SAMPLES) {
            if (i == 0 || pulses[i - 1].length == SYNC_SAMPLES) {
                row_0 = i + LINES_TO_PICTURE;
                vertical_syncs++;
            }
            continue;
        }
        size_t burst_start = line + BURST_OFFSET;
        fill(burst_start, H_BURST, TAG_BURST);
        if (vertical_syncs < 2) {
            continue; // the signal's first line goes out before the IRQ sets a slot
        }
        u32 start = 0;
        for (u32 slot = 0; slot < SLOTS; slot++) {
            if (memcmp(&stream[burst_start], &burst.words[slot], SAMPLES_PER_WORD) == 0) {
                start = (u32)(4 * slot + CYCLE_SAMPLES - burst_start % CYCLE_SAMPLES) % CYCLE_SAMPLES;
            }
        }
        cycle_ok = cycle_ok && (cycle_start == start || !found_cycle);
        cycle_start = start;
        found_cycle = true;
        if (i < row_0 || i >= row_0 + V_ACTIVE) {
            continue;
        }
        const NesLine& nes_line = frame[i - row_0];
        auto color_tag = [&](u32 index) {
            return (u16)(nes_line.colors[index] | (nes_line.emphasis & 7) << 6);
        };
        size_t active = line + ACTIVE_OFFSET;
        fill(active - H_LEFT_BORDER * SAMPLES_PER_WORD, H_LEFT_BORDER, color_tag(0) | TAG_BORDER);
        for (u32 x = 0; x < H_ACTIVE; x++) {
            fill(active + x * SAMPLES_PER_WORD, 1, color_tag(nes_line.pixels[x]));
        }
        fill(active + H_ACTIVE * SAMPLES_PER_WORD, H_RIGHT_BORDER, color_tag(0) | TAG_BORDER);
    }
    if (!found_cycle || !cycle_ok) {
        printf("FAILED: the subcarrier doesn't run on through the stream's bursts\n");
        exit(1);
    }
}

static size_t output_size()
{
    return (stream.size() + CYCLE_SAMPLES) * OUTPUT_PER_SAMPLE;
}

// The same frames from a modeled NES: the PPU wave, turned later for each palette row, by the half
// clocks of one counter that runs through the pixels and the burst
struct Ppu final
{
    u32 turn = TURN_CHOSEN;
    double burst_gain = 1;
    bool black_borders = false;
};

static std::vector<float> ppu_signal(const Ppu& ppu = {})
{
    std::vector<float> out(output_size());
    const double burst_middle = (BURST_HIGH_VOLTS + BURST_LOW_VOLTS) / 2;
    const double burst_swing = (BURST_HIGH_VOLTS - BURST_LOW_VOLTS) / 2 * ppu.burst_gain;
    for (size_t n = 0; n < stream.size(); n++) {
        size_t first = (n + cycle_start) * FINE_PER_SAMPLE;
        u16 tag = tags[n];
        for (size_t step = first; step < first + FINE_PER_SAMPLE; step++) {
            double level = BLANK_VOLTS;
            if (tag == TAG_SYNC) {
                level = SYNC_VOLTS;
            } else if (tag == TAG_BURST) {
                level = burst_middle + (((8 + step / FINE_PER_HALF_CLOCK) % 12 < 6) ? burst_swing : -burst_swing);
            } else if (tag != TAG_BLANK && !(ppu.black_borders && (tag & TAG_BORDER) != 0)) {
                u32 color = tag & 0x3F;
                u32 emphasis = (tag >> 6) & 7;
                size_t late = step - (color >> 4) * ppu.turn;
                level = ppu_volts(color, emphasis, (u32)(late / FINE_PER_HALF_CLOCK % 12));
            }
            out[step / FINE_PER_OUTPUT] += (float)(level / FINE_PER_OUTPUT);
        }
    }
    return out;
}

static Decoded tv_decode(const std::vector<float>& signal, const Tv& tv)
{
    return crt::decode(signal, tv, LINES_TO_PICTURE);
}

static Picture scan_frame(const Decoded& d, size_t frame)
{
    return crt::scan(d, d.frames[FIRST_FRAME + frame], V_ACTIVE, SCAN_OFFSET, SCAN_POINT, H_ACTIVE * POINTS_PER_DOT);
}

// Light per dot and line of the picture: what the beam and the eye leave of a signal's finer
// ripple, such as the harmonics of the PPU's square wave
static Picture face_cells(const Picture& face)
{
    Picture cells(H_ACTIVE, V_ACTIVE);
    const int points_per_dot = face.width / H_ACTIVE;
    const float scale = 1.0f / (float)(points_per_dot * crt::ROWS_PER_LINE);
    for (int y = 0; y < face.height; y++) {
        for (int x = 0; x < face.width; x++) {
            for (int c = 0; c < 3; c++) {
                cells.at(x / points_per_dot, y / crt::ROWS_PER_LINE)[c] += face.at(x, y)[c] * scale;
            }
        }
    }
    return cells;
}

static Picture frame_cells(const Decoded& d, size_t frame, const Tv& tv)
{
    return face_cells(crt::raster(scan_frame(d, frame), POINTS_PER_DOT, tv));
}

// A frame pair's light as the eye adds it up, which cancels most of the crawl
static Picture pair_cells(const Picture& a, const Picture& b)
{
    Picture pair = a;
    for (size_t i = 0; i < pair.rgb.size(); i++) {
        pair.rgb[i] = (a.rgb[i] + b.rgb[i]) / 2;
    }
    return pair;
}

// Delta E per dot, on one frame and on a frame pair
struct Scores final
{
    double frame, pair;
};

static Lab cell_lab(const Picture& cells, const Tv& tv, int x, int y)
{
    double srgb[3];
    crt::phosphors_to_srgb(cells.at(x, y), tv, srgb);
    return linear_to_lab(srgb[0], srgb[1], srgb[2]);
}

static double cells_delta(const Picture& a, const Picture& b, const Tv& tv)
{
    double sum = 0;
    for (int y = 0; y < a.height; y++) {
        for (int x = 0; x < a.width; x++) {
            sum += delta_e(cell_lab(a, tv, x, y), cell_lab(b, tv, x, y));
        }
    }
    return sum / a.width / a.height;
}

static NesFrame make_frame()
{
    NesFrame frame(V_ACTIVE);
    for (auto& line : frame) {
        memset(&line, 0, sizeof(line));
        memset(line.colors, 0x0F, sizeof(line.colors));
    }
    return frame;
}

// Every NES color in a patch of its own, under all 8 emphasis settings
static constexpr u32 PATCH_WIDTH = 16, PATCH_HEIGHT = 7, COLORS_PER_ROW = H_ACTIVE / PATCH_WIDTH;
static NesFrame flat_colors_frame()
{
    NesFrame frame = make_frame();
    for (u32 y = 0; y < 32 * PATCH_HEIGHT; y++) {
        u32 row = y / PATCH_HEIGHT;
        frame[y].emphasis = (u8)(row / 4);
        for (u32 i = 0; i < COLORS_PER_ROW; i++) {
            frame[y].colors[i] = (u8)((row % 4) * COLORS_PER_ROW + i);
        }
        for (u32 x = 0; x < H_ACTIVE; x++) {
            frame[y].pixels[x] = (u8)(x / PATCH_WIDTH);
        }
    }
    return frame;
}

// A frame as `mite_headless --capture-colors` saves it
static NesFrame read_frame(const std::string& path)
{
    NesFrame frame(V_ACTIVE);
    FILE* file = fopen(path.c_str(), "rb");
    if (file == nullptr || fread(frame.data(), sizeof(NesLine), V_ACTIVE, file) != V_ACTIVE) {
        printf("FAILED: can't read %s\n", path.c_str());
        exit(1);
    }
    fclose(file);
    return frame;
}

static std::string scene_name(const std::string& path)
{
    std::string name = path.substr(path.rfind('/') + 1);
    return name.substr(0, name.rfind('.'));
}

// Where a row-averaged channel crosses halfway, in dots from a position's left, going up from there
static double edge_position(const Picture& scanned, u32 dot, int channel)
{
    auto value = [&](int x) {
        double sum = 0;
        for (int y = 40; y < 200; y++) {
            sum += scanned.at(x, y)[channel];
        }
        return sum / 160;
    };
    int center = (int)dot * POINTS_PER_DOT;
    double low = value(center - 8 * POINTS_PER_DOT), high = value(center + 8 * POINTS_PER_DOT), half = (low + high) / 2;
    for (int x = center - 4 * POINTS_PER_DOT; x < center + 4 * POINTS_PER_DOT; x++) {
        double a = value(x), b = value(x + 1);
        if (a < half && b >= half) {
            return (x + 0.5 + (half - a) / (b - a)) / POINTS_PER_DOT - dot;
        }
    }
    return 1e9;
}

// The amplitude of a tone of a number of samples per cycle, over whole cycles
template <typename Value>
static double tone(Value value, int cycles, double samples_per_cycle)
{
    Complex sum = 0;
    int count = (int)std::lround(cycles * samples_per_cycle);
    for (int i = 0; i < count; i++) {
        sum += value(i) * std::polar(1.0, -2 * PI * i / samples_per_cycle);
    }
    return std::abs(sum) * 2 / count;
}
