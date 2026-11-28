// Derived from emu2413 (https://github.com/digital-sound-antiques/emu2413), under its license:
//
// Copyright (c) 2001-2019 Mitsutaka Okazaki
//
// Permission is hereby granted, free of charge, to any person obtaining a copy of this software and
// associated documentation files (the "Software"), to deal in the Software without restriction,
// including without limitation the rights to use, copy, modify, merge, publish, distribute,
// sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is
// furnished to do so, subject to the following conditions:
//
// The above copyright notice and this permission notice shall be included in all copies or
// substantial portions of the Software.
//
// THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT
// NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND
// NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM,
// DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT
// OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.

#pragma once

#include <base/min_max.hpp>
#include <base/units.hpp>
#include <emu/apu_mapper.hpp>
#include <emu/common.hpp>
#include <cstring>
#include <type_traits>

namespace mite {

struct Vrc7FmProbe; // scripts/test_vrc7.sh

// The VRC7's sound: six channels of two-operator FM, a Yamaha YM2413 with its own instruments and
// without the drums. It follows emu2413, with two departures for speed. It makes the output's samples
// rather than the chip's, in tune and with the envelopes on the chip's clock, so that nothing needs
// resampling, which would add false tones. And it multiplies a sine by a volume where the chip adds
// logarithms and looks up the result, within a few steps of it. It lives in the chip RAM, with tables
// built there from flash so that only these carts pay for them.
class Vrc7Fm final
{
    friend struct Vrc7FmProbe;

public:
    static constexpr u16 SAVED_SIZE = 64; // the chip RAM's start, which saves keep

    MITE_COLD void hard_reset(u32 time)
    {
        // clang-format off
        static constexpr u16 QUARTER_SINE[256] MITE_COLD_RODATA = {
            101, 302, 503, 704, 905, 1106, 1307, 1507, 1708, 1909, 2110, 2310, 2511, 2711, 2911, 3112,
            3312, 3512, 3712, 3911, 4111, 4310, 4509, 4708, 4907, 5106, 5305, 5503, 5701, 5899, 6096, 6294,
            6491, 6688, 6885, 7081, 7277, 7473, 7669, 7864, 8059, 8254, 8448, 8642, 8836, 9030, 9223, 9416,
            9608, 9800, 9992, 10183, 10374, 10564, 10754, 10944, 11133, 11322, 11511, 11699, 11886, 12074, 12260, 12446,
            12632, 12817, 13002, 13187, 13370, 13554, 13736, 13919, 14101, 14282, 14462, 14643, 14822, 15001, 15180, 15358,
            15535, 15712, 15888, 16063, 16238, 16413, 16586, 16759, 16932, 17104, 17275, 17445, 17615, 17784, 17953, 18121,
            18288, 18454, 18620, 18785, 18950, 19113, 19276, 19438, 19600, 19761, 19921, 20080, 20238, 20396, 20553, 20709,
            20865, 21019, 21173, 21326, 21479, 21630, 21781, 21930, 22079, 22227, 22375, 22521, 22667, 22812, 22956, 23099,
            23241, 23382, 23522, 23662, 23801, 23938, 24075, 24211, 24346, 24480, 24613, 24746, 24877, 25007, 25137, 25265,
            25393, 25519, 25645, 25770, 25893, 26016, 26138, 26259, 26378, 26497, 26615, 26732, 26848, 26962, 27076, 27189,
            27300, 27411, 27521, 27629, 27737, 27843, 27949, 28053, 28157, 28259, 28360, 28460, 28560, 28658, 28755, 28850,
            28945, 29039, 29131, 29223, 29313, 29403, 29491, 29578, 29664, 29749, 29832, 29915, 29997, 30077, 30156, 30234,
            30311, 30387, 30462, 30535, 30607, 30679, 30749, 30818, 30885, 30952, 31017, 31082, 31145, 31206, 31267, 31327,
            31385, 31442, 31498, 31553, 31607, 31659, 31710, 31760, 31809, 31857, 31903, 31949, 31993, 32036, 32077, 32118,
            32157, 32195, 32232, 32267, 32302, 32335, 32367, 32397, 32427, 32455, 32482, 32508, 32533, 32556, 32578, 32599,
            32619, 32637, 32655, 32671, 32685, 32699, 32711, 32722, 32732, 32741, 32748, 32755, 32759, 32763, 32766, 32767,
        };
        // clang-format on
        static constexpr Tables TABLES MITE_COLD_RODATA = {
            // clang-format off
            .volumes = {
                65359, 62588, 59934, 57393, 54960, 52630, 50399, 48262, 46216, 44256, 42380, 40583, 38863, 37215, 35637, 34126,
                32680, 31294, 29967, 28697, 27480, 26315, 25199, 24131, 23108, 22128, 21190, 20292, 19431, 18608, 17819, 17063,
                16340, 15647, 14984, 14348, 13740, 13158, 12600, 12065, 11554, 11064, 10595, 10146, 9716, 9304, 8909, 8532,
                8170, 7823, 7492, 7174, 6870, 6579, 6300, 6033, 5777, 5532, 5298, 5073, 4858, 4652, 4455, 4266,
                4085, 3912, 3746, 3587, 3435, 3289, 3150, 3016, 2888, 2766, 2649, 2536, 2429, 2326, 2227, 2133,
                2042, 1956, 1873, 1794, 1718, 1645, 1575, 1508, 1444, 1383, 1324, 1268, 1214, 1163, 1114, 1066,
                1021, 978, 936, 897, 859, 822, 787, 754, 722, 692, 662, 634, 607, 581, 557, 533,
                511, 489, 468, 448, 429, 411, 394, 377, 361, 346, 331, 317, 304, 291, 278, 267,
            },
            .patches = {
                {0x03, 0x21, 0x05, 0x06, 0xE8, 0x81, 0x42, 0x27},
                {0x13, 0x41, 0x14, 0x0D, 0xD8, 0xF6, 0x23, 0x12},
                {0x11, 0x11, 0x08, 0x08, 0xFA, 0xB2, 0x20, 0x12},
                {0x31, 0x61, 0x0C, 0x07, 0xA8, 0x64, 0x61, 0x27},
                {0x32, 0x21, 0x1E, 0x06, 0xE1, 0x76, 0x01, 0x28},
                {0x02, 0x01, 0x06, 0x00, 0xA3, 0xE2, 0xF4, 0xF4},
                {0x21, 0x61, 0x1D, 0x07, 0x82, 0x81, 0x11, 0x07},
                {0x23, 0x21, 0x22, 0x17, 0xA2, 0x72, 0x01, 0x17},
                {0x35, 0x11, 0x25, 0x00, 0x40, 0x73, 0x72, 0x01},
                {0xB5, 0x01, 0x0F, 0x0F, 0xA8, 0xA5, 0x51, 0x02},
                {0x17, 0xC1, 0x24, 0x07, 0xF8, 0xF8, 0x22, 0x12},
                {0x71, 0x23, 0x11, 0x06, 0x65, 0x74, 0x18, 0x16},
                {0x01, 0x02, 0xD3, 0x05, 0xC9, 0x95, 0x03, 0x02},
                {0x61, 0x63, 0x0C, 0x00, 0x94, 0xC0, 0x33, 0xF6},
                {0x21, 0x72, 0x0D, 0x00, 0xC1, 0xD5, 0x56, 0x06},
            },
            .multiples = {1, 2, 4, 6, 8, 10, 12, 14, 16, 18, 20, 20, 24, 24, 30, 30},
            .key_scales = {0, 18, 24, 27, 30, 32, 33, 35, 36, 37, 38, 39, 39, 40, 41, 42},
            // clang-format on
        };
        memcpy(&tables_, &TABLES, sizeof(TABLES));
        for (u32 i = 0; i < 256; i++) {
            s16 value = (s16)QUARTER_SINE[i];
            sines_[0][i] = sines_[0][511 - i] = sines_[1][i] = sines_[1][511 - i] = value;
            sines_[0][512 + i] = sines_[0][1023 - i] = (s16)-value;
            sines_[1][512 + i] = sines_[1][1023 - i] = 0;
        }
        saved_ = {};
        saved_.time = time + 1 + (ENVELOPE_SAMPLES - 1) * CHIP_SAMPLE_CYCLES;
        for (Slot& slot : saved_.slots) {
            slot.eg = EG_MUTE;
            slot.eg_state = EG_RELEASE;
        }
        restart();
    }

    // after a reset or a load
    MITE_COLD void restart()
    {
        memset(voices_, 0, sizeof(voices_));
        last_sum_ = 0;
        cycles_per_sample_ = 0; // unknown
        rebuild();
    }

    // when the registers changed all at once
    MITE_COLD void rebuild()
    {
        am_level_ = am_level_at(saved_.counter - saved_.am_origin);
        pm_step_ = (saved_.counter >> 10) & 0x07;
        for (u8 channel = 0; channel < CHANNELS; channel++) {
            update_channel(channel);
        }
    }

    void pause(u32 cycles)
    {
        saved_.time += cycles;
    }

    void write_address(u8 val)
    {
        saved_.address = val;
    }

    // Needs catching up first
    MITE_COLD void write_data(u8 val)
    {
        u8 reg = saved_.address;
        if (reg < sizeof(saved_.custom_patch)) {
            saved_.custom_patch[reg] = val;
            for (u8 channel = 0; channel < CHANNELS; channel++) {
                if ((saved_.instrument[channel] >> 4) == 0) {
                    update_channel(channel);
                }
            }
            return;
        }
        u8 channel = reg & 0x0F;
        if (0x09 <= channel) {
            channel -= 9; // mirrors
        }
        if (reg < 0x10 || 0x40 <= reg || CHANNELS <= channel) {
            return;
        }
        switch (reg >> 4) {
        case 1:
            saved_.frequency[channel] = val;
            break;
        case 2: {
            u8 changed = saved_.control[channel] ^ val;
            saved_.control[channel] = val;
            if (changed & KEY_ON) {
                if (val & KEY_ON) {
                    saved_.slots[channel * 2].eg_state = EG_DAMP;
                    saved_.slots[channel * 2 + 1].eg_state = EG_DAMP;
                } else {
                    saved_.slots[channel * 2 + 1].eg_state = EG_RELEASE;
                }
            }
            break;
        }
        default:
            saved_.instrument[channel] = val;
            break;
        }
        update_channel(channel);
    }

    bool muted() const
    {
        return saved_.muted;
    }

    // Muting also clears the registers, and restarts the tremolo but not the vibrato
    MITE_COLD void set_muted(bool muted)
    {
        saved_.muted = muted;
        if (muted) {
            memset(saved_.custom_patch, 0, sizeof(saved_.custom_patch));
            memset(saved_.frequency, 0, sizeof(saved_.frequency));
            memset(saved_.control, 0, sizeof(saved_.control));
            memset(saved_.instrument, 0, sizeof(saved_.instrument));
            for (Slot& slot : saved_.slots) {
                slot.eg = EG_MUTE;
                slot.eg_state = EG_RELEASE;
            }
            saved_.am_origin = saved_.counter % (AM_STEPS * AM_STEP_SAMPLES);
            rebuild();
        }
    }

    // Produces the output's samples completed by time
    MITE_NEVER_INLINE void catch_up(u32 time)
    {
        while ((s32)(time - saved_.time) >= 0) {
            u32 envelope_time = saved_.time;
            saved_.time += ENVELOPE_SAMPLES * CHIP_SAMPLE_CYCLES;
            u32 counter = saved_.counter + ENVELOPE_SAMPLES;
            saved_.counter = counter;
            if ((counter & eg_any_mask_) == 0 || ((counter - saved_.am_origin) & (AM_STEP_SAMPLES - 1)) == 0 || (counter & (PM_STEP_SAMPLES - 1)) == 0) {
                render_until(envelope_time);
                update_envelopes(counter);
            }
        }
        render_until(time);
    }

private:
    static constexpr u32 CHIP_SAMPLE_CYCLES = 36; // in CPU cycles: 49,716 samples per second
    static constexpr u32 ENVELOPE_SAMPLES = 4; // the chip's samples per envelope update
    static constexpr u32 AM_STEPS = 210; // of the tremolo's triangle wave
    static constexpr u32 AM_STEP_SAMPLES = 64;
    static constexpr u32 PM_STEP_SAMPLES = 1024; // of the vibrato
    static constexpr s32 LEVEL_SCALE = 42; // in 1/256: NSFe's 11 dB over an APU square, for its "pseudo square" instrument
    static constexpr u8 CHANNELS = 6;
    static constexpr u8 SLOTS = CHANNELS * 2; // each channel's modulator, then its carrier
    static constexpr u8 SINE_SHIFT = 22; // of a phase, to its index in a sine
    static constexpr u8 PRODUCT_SHIFT = 19; // of a sine's value by a volume, to a slot's output, up to 4084
    static constexpr u32 STEP_BITS = 19; // of a phase in Voice::step's units, which the chip's phases have
    static constexpr u8 KEY_ON = 0x10;
    static constexpr u8 SUSTAIN_ON = 0x20;
    static constexpr u8 EG_MAX = 123;
    static constexpr u8 EG_MUTE = 127;
    static constexpr u8 DAMP_RATE = 12;

    enum EgState : u8
    {
        EG_ATTACK,
        EG_DECAY,
        EG_SUSTAIN,
        EG_RELEASE,
        EG_DAMP,
    };

    struct Slot final
    {
        u8 eg; // attenuation
        u8 eg_state;
    };

    // What makes a channel's samples, its modulator's and its carrier's. Not saved: a load restarts
    // the phases, which keeps a note's tone, as both restart together.
    struct Voice final
    {
        u32 phase[2]; // the sine's index in the top bits
        s32 output[2]; // the modulator's last two, for its feedback
        u32 step[2]; // per chip sample
        s32 volume[2];
        const s16* sine[2];
        u32 feedback_shift; // 0: none
        bool stopped;
    };

    struct Saved final
    {
        u32 time; // of the next envelope update
        u32 counter; // the chip's samples
        Slot slots[SLOTS];
        u8 custom_patch[8];
        u8 frequency[CHANNELS]; // $10-$15
        u8 control[CHANNELS]; // $20-$25: sustain, key on, block, top bit of the frequency
        u8 instrument[CHANNELS]; // $30-$35: instrument, volume
        u8 address;
        bool muted;
        u16 am_origin; // the counter's value, in the tremolo's period, when the tremolo restarted
        u8 padding_[2]; // saved
    };

    // what the saved state implies
    struct SlotCache final
    {
        u32 eg_mask; // the envelope may change only when the counter has none of these bits
        u8 eg_rate_high;
        u8 eg_rate_low;
        u8 eg_shift;
        u8 total_level;
        u8 rate_scale;
        bool am;
        bool pm;
        u8 multiple;
    };

    struct Tables final
    {
        u16 volumes[128]; // by attenuation
        u8 patches[15][8];
        u8 multiples[16];
        u8 key_scales[16];
    };

    template <bool Feedback>
    MITE_ALWAYS_INLINE static void render_voice(Voice& voice, s32* out, const s32* end, u32 phase_scale)
    {
        u32 phase0 = voice.phase[0];
        u32 phase1 = voice.phase[1];
        u32 step0 = voice.step[0] * phase_scale;
        u32 step1 = voice.step[1] * phase_scale;
        s32 output0 = voice.output[0];
        s32 output1 = voice.output[1];
        s32 volume0 = voice.volume[0];
        s32 volume1 = voice.volume[1];
        const s16* sine0 = voice.sine[0];
        const s16* sine1 = voice.sine[1];
        u32 feedback_shift = voice.feedback_shift;
        do {
            phase0 += step0;
            u32 position = phase0;
            if constexpr (Feedback) {
                position += (u32)((output0 + output1) >> feedback_shift) << SINE_SHIFT;
                output1 = output0;
            }
            output0 = (sine0[position >> SINE_SHIFT] * volume0) >> PRODUCT_SHIFT;
            phase1 += step1;
            position = phase1 + ((u32)output0 << SINE_SHIFT);
            *out++ += (sine1[position >> SINE_SHIFT] * volume1) >> PRODUCT_SHIFT;
        } while (out != end);
        voice.phase[0] = phase0;
        voice.phase[1] = phase1;
        voice.output[0] = output0;
        voice.output[1] = Feedback ? output1 : output0;
    }

    // Sums the voices in the samples, then turns them into the changes the APU wants
    MITE_NEVER_INLINE void render_until(u32 time)
    {
        u32 cycles_per_sample = apu_cycles_per_sample();
        if (cycles_per_sample != cycles_per_sample_) [[unlikely]] {
            cycles_per_sample_ = cycles_per_sample;
            phase_scale_ = cycles_per_sample / (CHIP_SAMPLE_CYCLES << (16 - (32 - STEP_BITS)));
        }
        Span<s32> samples = apu_expansion_samples(time);
        if (samples.size() == 0) {
            return;
        }
        s32* first = samples.begin();
        const s32* end = samples.end();
        for (Voice& voice : voices_) {
            if (voice.stopped) {
                continue;
            }
            if (voice.feedback_shift != 0) {
                render_voice<true>(voice, first, end, phase_scale_);
            } else {
                render_voice<false>(voice, first, end, phase_scale_);
            }
        }
        s32 last = last_sum_;
        for (s32* sample = first; sample != end; sample++) {
            s32 sum = *sample;
            *sample = (last - sum) * (LEVEL_SCALE << 8);
            last = sum;
        }
        last_sum_ = last;
    }

    // from the samples since the tremolo restarted
    MITE_NEVER_INLINE static u8 am_level_at(u32 samples)
    {
        u32 position = (samples / AM_STEP_SAMPLES) % AM_STEPS;
        if (position < 104) {
            return (u8)(position >> 3);
        }
        return (position < 107) ? 13 : (u8)(12 - ((position - 107) >> 3));
    }

    MITE_NEVER_INLINE void update_envelopes(u32 counter)
    {
        u32 am_samples = counter - saved_.am_origin;
        if ((am_samples % AM_STEP_SAMPLES) == 0) {
            u8 am_level = am_level_at(am_samples);
            if (am_level != am_level_) {
                am_level_ = am_level;
                for (u8 i = 0; i < SLOTS; i++) {
                    if (cache_[i].am) {
                        update_volume(i);
                    }
                }
            }
        }
        if ((counter & (PM_STEP_SAMPLES - 1)) == 0) {
            pm_step_ = (counter >> 10) & 0x07;
            for (u8 i = 0; i < SLOTS; i++) {
                if (cache_[i].pm) {
                    update_phase_step(i);
                }
            }
        }
        for (u8 i = 0; i < SLOTS; i++) {
            if ((counter & cache_[i].eg_mask) == 0) {
                step_envelope(i, counter);
            }
        }
    }

    // The chip's samples from counter on, up to ENVELOPE_SAMPLES
    MITE_NEVER_INLINE void step_envelope(u8 i, u32 counter)
    {
        Slot& slot = saved_.slots[i];
        u8 before = slot.eg;
        u32 end = counter + ENVELOPE_SAMPLES;
        while ((s32)(end - counter) > 0) {
            const SlotCache& cache = cache_[i];
            u8 state = slot.eg_state;
            u32 mask = (1u << cache.eg_shift) - 1;
            bool due = (counter & mask) == 0;
            if (slot.eg_state == EG_ATTACK) {
                if (slot.eg != 0 && cache.eg_rate_high != 0 && (counter & mask & ~3u) == 0) {
                    u8 shift = attack_shift(cache, counter);
                    if (shift != 0) {
                        slot.eg = (u8)max(0, slot.eg - (slot.eg >> shift) - 1);
                    }
                }
            } else if (cache.eg_rate_high != 0 && due) {
                slot.eg = (u8)min<u32>(EG_MUTE, slot.eg + decay_step(cache, counter));
            }

            if (slot.eg_state == EG_DAMP) {
                if (EG_MAX <= slot.eg && due) {
                    start_envelope(i, counter);
                }
            } else if (slot.eg_state == EG_ATTACK && slot.eg == 0) {
                set_eg_state(i, EG_DECAY);
            } else if (slot.eg_state == EG_DECAY && at_sustain_level(i)) {
                set_eg_state(i, EG_SUSTAIN);
            }
            // on to the sample that can change anything
            counter = (slot.eg_state == state && state != EG_ATTACK) ? (counter | mask) + 1 : counter + 1;
        }
        if (slot.eg != before) {
            update_volume(i);
            if (slot.eg == EG_MUTE && slot.eg_state == EG_RELEASE) {
                update_eg_rate(i); // done until the next note
            }
        }
    }

    MITE_NEVER_INLINE static u8 eg_step(const SlotCache& cache, u32 index)
    {
        // four rows of 8 steps
        return (0xFEEEBAAAu >> (cache.eg_rate_low * 8 + (index & 7))) & 1;
    }

    static u8 attack_shift(const SlotCache& cache, u32 counter)
    {
        u32 index = (counter & 0x0C) >> 1;
        switch (cache.eg_rate_high) {
        case 12:
            return (u8)(4 - eg_step(cache, index));
        case 13:
            return (u8)(3 - eg_step(cache, index));
        case 14:
            return (u8)(2 - eg_step(cache, index));
        case 15:
            return 0;
        default:
            return eg_step(cache, counter >> cache.eg_shift) ? 4 : 0;
        }
    }

    static u8 decay_step(const SlotCache& cache, u32 counter)
    {
        u32 index = (counter & 0x0C) >> 1;
        switch (cache.eg_rate_high) {
        case 13:
            return eg_step(cache, index | (counter & 1));
        case 14:
            return (u8)(eg_step(cache, index) + 1);
        case 15:
            return 2;
        default:
            return eg_step(cache, counter >> cache.eg_shift);
        }
    }

    // once per note
    MITE_COLD void start_envelope(u8 i, u32 counter)
    {
        Slot& slot = saved_.slots[i];
        if (i & 1) {
            // At this sample of the chip's, which ours may reach only later, the carrier is one
            // step in and the modulator at 0
            Voice& voice = voices_[i >> 1];
            u32 steps = (counter & (ENVELOPE_SAMPLES - 1)) + 1;
            voice.phase[1] = voice.step[1] * phase_scale_ * (1 - steps);
            voice.phase[0] = voice.step[0] * phase_scale_ * (0 - steps);
        }
        if (min<u32>(15, (slot_patch(i)[4 + (i & 1)] >> 4) + (cache_[i].rate_scale >> 2)) == 15) {
            slot.eg = 0;
            set_eg_state(i, EG_DECAY);
        } else {
            set_eg_state(i, EG_ATTACK);
        }
        update_volume(i);
    }

    MITE_NEVER_INLINE bool at_sustain_level(u8 i) const
    {
        return (saved_.slots[i].eg >> 3) == (slot_patch(i)[6 + (i & 1)] >> 4);
    }

    MITE_NEVER_INLINE void set_eg_state(u8 i, u8 state)
    {
        saved_.slots[i].eg_state = state;
        update_eg_rate(i);
    }

    MITE_NEVER_INLINE void update_volume(u8 i)
    {
        const Slot& slot = saved_.slots[i];
        const SlotCache& cache = cache_[i];
        Voice& voice = voices_[i >> 1];
        bool silent = EG_MAX < slot.eg;
        voice.volume[i & 1] = silent ? 0 : tables_.volumes[min<u32>(EG_MUTE, slot.eg + cache.total_level + (cache.am ? am_level_ : 0))];
        if (i & 1) {
            voice.stopped = silent && slot.eg_state != EG_ATTACK; // while attacking, the phases set the note's tone
        }
    }

    MITE_COLD void update_eg_rate(u8 i)
    {
        const u8* patch = slot_patch(i);
        u8 op = i & 1;
        u8 control = saved_.control[i >> 1];
        u8 state = saved_.slots[i].eg_state;
        u8 rate = 0;
        if (op != 0 || (control & KEY_ON)) {
            switch (state) {
            case EG_ATTACK:
                rate = patch[4 + op] >> 4;
                break;
            case EG_DECAY:
                rate = patch[4 + op] & 0x0F;
                break;
            case EG_SUSTAIN:
                rate = (patch[op] & 0x20) ? 0 : (patch[6 + op] & 0x0F);
                break;
            case EG_RELEASE:
                rate = (op != 0 && (control & SUSTAIN_ON)) ? 5 : ((patch[op] & 0x20) ? (patch[6 + op] & 0x0F) : 7);
                break;
            default:
                rate = DAMP_RATE;
                break;
            }
        }
        SlotCache& cache = cache_[i];
        if (rate == 0) {
            cache.eg_rate_high = 0;
            cache.eg_rate_low = 0;
            cache.eg_shift = 0;
            cache.eg_mask = ~0u;
        } else {
            u8 high = (u8)min<u32>(15, rate + (cache.rate_scale >> 2));
            cache.eg_rate_high = high;
            cache.eg_rate_low = cache.rate_scale & 0x03;
            cache.eg_shift = (high < ((state == EG_ATTACK) ? 12 : 13)) ? (13 - high) : 0;
            cache.eg_mask = ((1u << cache.eg_shift) - 1) & ~(ENVELOPE_SAMPLES - 1);
        }
        // these leave their state on the next sample, whatever the rate: a modulator keyed off while
        // damping, and reaching the sustain level, which the chip checks on every sample
        if (state == EG_DAMP || (state == EG_DECAY && at_sustain_level(i))) {
            cache.eg_mask = 0;
        } else if (state == EG_RELEASE && saved_.slots[i].eg == EG_MUTE) {
            cache.eg_mask = ~0u;
        }
        u32 any_mask = ~0u;
        for (const SlotCache& slot_cache : cache_) {
            any_mask &= slot_cache.eg_mask;
        }
        eg_any_mask_ = any_mask;
    }

    MITE_NEVER_INLINE void update_phase_step(u8 i)
    {
        u8 channel = i >> 1;
        u8 control = saved_.control[channel];
        s32 frequency = saved_.frequency[channel] | ((control & 0x01) << 8);
        s32 offset = 0;
        if (cache_[i].pm) {
            // a triangle of 8 steps, as deep as the frequency's top 3 bits
            s32 depth = frequency >> 6;
            offset = (pm_step_ & 1) ? (depth >> 1) : ((pm_step_ & 2) ? depth : 0);
            offset = (pm_step_ & 4) ? -offset : offset;
        }
        u32 step = (u32)((frequency * 2 + offset) * cache_[i].multiple) << ((control >> 1) & 0x07);
        voices_[channel].step[i & 1] = step >> 2;
    }

    MITE_COLD void update_channel(u8 channel)
    {
        const u8* patch = channel_patch(channel);
        u8 control = saved_.control[channel];
        u8 block = (control >> 1) & 0x07;
        u32 frequency = saved_.frequency[channel] | ((control & 0x01) << 8);
        for (u8 op = 0; op < 2; op++) {
            u8 i = channel * 2 + op;
            SlotCache& cache = cache_[i];
            u8 character = patch[op];
            cache.am = (character & 0x80) != 0;
            cache.pm = (character & 0x40) != 0;
            cache.multiple = tables_.multiples[character & 0x0F];
            u8 key_scale_rate = (u8)((block << 1) | (frequency >> 8));
            cache.rate_scale = (character & 0x10) ? key_scale_rate : (key_scale_rate >> 2);

            u8 level = (op == 0) ? (patch[2] & 0x3F) : (u8)((saved_.instrument[channel] & 0x0F) << 2);
            u8 key_scale = patch[2 + op] >> 6;
            u32 total_level = level * 2;
            if (key_scale != 0) {
                s32 scale = tables_.key_scales[frequency >> 5] - 6 * (7 - block);
                if (0 < scale) {
                    total_level += (u32)(scale >> (3 - key_scale)) * 8 / 3;
                }
            }
            cache.total_level = (u8)total_level;

            voices_[channel].sine[op] = sines_[(patch[3] >> (3 + op)) & 1];

            update_phase_step(i);
            update_eg_rate(i);
            update_volume(i);
        }
        u8 feedback = patch[3] & 0x07;
        voices_[channel].feedback_shift = (feedback != 0) ? (9 - feedback) : 0;
    }

    const u8* channel_patch(u8 channel) const
    {
        u8 instrument = saved_.instrument[channel] >> 4;
        return (instrument == 0) ? saved_.custom_patch : tables_.patches[instrument - 1];
    }

    const u8* slot_patch(u8 i) const
    {
        return channel_patch(i >> 1);
    }

    Saved saved_;
    Voice voices_[CHANNELS];
    SlotCache cache_[SLOTS];
    u32 eg_any_mask_; // of all slots' eg_mask
    u32 cycles_per_sample_; // the output's, as of phase_scale_
    u32 phase_scale_; // the chip's samples per output sample, in 1/8192: from Voice::step to a phase's top bits
    s32 last_sum_; // of the channels, in the last sample
    u8 am_level_;
    u8 pm_step_;
    Tables tables_;
    s16 sines_[2][1024]; // full, half

    static_assert(sizeof(Saved) == SAVED_SIZE && std::has_unique_object_representations_v<Saved>);
};

static_assert(sizeof(Vrc7Fm) <= 5_KiB); // see pool_layout()

} // namespace mite
