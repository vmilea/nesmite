#pragma once

// composite.cpp on a PC, with its DMA played here: what the tools in this folder share, along with a
// model of the PPU's wave from nesdev's measured levels.

#include "composite.cpp"
#include <emu/palette.hpp>
#include <algorithm>
#include <cmath>
#include <complex>
#include <cstdio>
#include <cstring>
#include <vector>

namespace mite {
Screen screen;
std::atomic<u32> extra_margin;
AudioQueue audio_queue;

void output_init_screen()
{
}

void audio_output_start()
{
}

void audio_output_feed()
{
}
} // namespace mite

using namespace mite;
using Complex = std::complex<double>;

static const double PI = std::acos(-1.0);
static constexpr u32 SAMPLES_PER_WORD = 4;
static constexpr u32 SYNC_SAMPLES = H_SYNC * SAMPLES_PER_WORD;
static constexpr u32 LINE_SAMPLES = H_TOTAL * SAMPLES_PER_WORD;
static constexpr u32 BURST_OFFSET = (H_SYNC + H_BREEZEWAY) * SAMPLES_PER_WORD; // from the sync's start
static constexpr u32 BURST_SAMPLES = H_BURST * SAMPLES_PER_WORD;
static constexpr u32 ACTIVE_OFFSET = BURST_OFFSET + (H_BURST + H_BACK_PORCH + H_LEFT_BORDER) * SAMPLES_PER_WORD;

// The samples composite.cpp sends, as DAC codes
static std::vector<u8> stream;
static u32 stream_frames;

struct FramesDone final
{
};

static void send(const CompositeDmaBlock& block)
{
    auto words = (const u32*)block.read;
    for (u32 i = 0; i < block.count; i++) {
        u32 word = words[(block.ctrl & FAKE_CTRL_INCREMENT) != 0 ? i : 0];
        for (u32 sample = 0; sample < SAMPLES_PER_WORD; sample++) {
            stream.push_back((u8)(word >> (8 * sample)));
        }
    }
}

// Runs the DMA up to its next IRQ, which comes once the following block is loaded, and sends that one.
void __wfe()
{
    if (output.line_count >= V_TOTAL * stream_frames) {
        throw FramesDone{};
    }
    for (bool irq = false;;) {
        auto& control = fake_dma.ch[output.control_channel].read_addr;
        auto block = (const CompositeDmaBlock*)control;
        control += sizeof(CompositeDmaBlock);
        fake_dma_debug.ch[output.data_channel].dbg_tcr = block->count;
        if (irq) {
            fake_irq();
        }
        send(*block);
        if (irq) {
            return;
        }
        irq = (block->ctrl & FAKE_CTRL_IRQ) != 0;
    }
}

// Sends the picture in screen for a number of frames, from scratch, with odd frames skipping a dot as
// most games have them, or not (Battletoads).
static void collect_stream(u32 frames, bool odd_frames_skip_dot = true)
{
    stream.clear();
    stream_frames = frames;
    screen.odd_frames_skip_dot.store(odd_frames_skip_dot, std::memory_order_relaxed);
    fake_next_channel = 0;
    try {
        output_start();
    } catch (FramesDone&) {
    }
}

struct Pulse final
{
    size_t start;
    size_t length;
};

// The stream's syncs
static std::vector<Pulse> find_pulses()
{
    std::vector<Pulse> pulses;
    for (size_t n = 1; n < stream.size(); n++) {
        if (stream[n] == DAC.sync && stream[n - 1] != DAC.sync) {
            size_t end = n;
            while (end < stream.size() && stream[end] == DAC.sync) {
                end++;
            }
            pulses.push_back({n, end - n});
        }
    }
    return pulses;
}

// Sets a pixel of a line of zeros, in the emulator's format (see Scanline)
static void set_pixel(Scanline& line, u32 x, u32 index)
{
    u32* group = line.pixels + x / 32 * 5;
    u32 n = (x >> 3) & 3, i = x & 3, high = (x >> 2) & 1;
    group[n] |= (index & 0x0F) << (8 * i + 4 * high);
    group[4] |= (index >> 4) << (8 * i + 2 * n + high);
}

static double volts(u32 code)
{
    return (double)DAC.levels[code] / LEVELS_PER_VOLT;
}

struct Lab final
{
    double l, a, b;
};

static double delta_e(const Lab& a, const Lab& b)
{
    return std::hypot(a.l - b.l, a.a - b.a, a.b - b.b);
}

// From light in sRGB's primaries, where 1 is white
static Lab linear_to_lab(double r, double g, double b)
{
    auto f = [](double t) {
        return t > 0.008856 ? std::cbrt(t) : 7.787 * t + 16.0 / 116;
    };
    double x = f((0.4124 * r + 0.3576 * g + 0.1805 * b) / 0.95047);
    double y = f(0.2126 * r + 0.7152 * g + 0.0722 * b);
    double z = f((0.0193 * r + 0.1192 * g + 0.9505 * b) / 1.08883);
    return {116 * y - 16, 500 * (x - y), 200 * (y - z)};
}

static Lab to_lab(const double rgb[3])
{
    auto linear = [](double c) {
        c = std::clamp(c, 0.0, 1.0);
        return c <= 0.04045 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
    };
    return linear_to_lab(linear(rgb[0]), linear(rgb[1]), linear(rgb[2]));
}
