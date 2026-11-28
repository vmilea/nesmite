#pragma once

#include <base/common.hpp>
#include <base/span.hpp>
#include <emu/frontend_emu.hpp>
#include <emu/palette.hpp>
#include <cstdint>

namespace mite {

// Running FNV-1a hashes of the video and audio output, to check that platforms emulate identically.
struct OutputHash final
{
    // Frames between the hashes reported while running, to locate where runs diverge.
    static constexpr u32 CHECKPOINT_FRAMES = 60;

    u32 video = 2166136261u;
    u32 audio = 2166136261u;
    u32 argb[32]; // the scanline colors

    void set_colors(const ScanlineColors& colors)
    {
        for (u32 i = 0; i < 32; i++) {
            argb[i] = nes_color(colors.emphasis, colors.colors[i]);
        }
    }

    // Hashes the ARGB pixels.
    void add_scanline(const Scanline& scanline)
    {
        u32 h = video;
        for (u32 i = 0; i < 256; i++) {
            h = (h ^ argb[scanline.pixel(i)]) * 16777619u;
        }
        video = h;
    }

    void add_audio(Span<const s16> samples)
    {
        u32 h = audio;
        for (s16 sample : samples) {
            h = (h ^ (u16)sample) * 16777619u;
        }
        audio = h;
    }
};

} // namespace mite
