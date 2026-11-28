#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

// square channels, shared by the APU and the MMC5, VRC6 and Sunsoft 5B

extern MITE_MAPPER_API const u8 LENGTH_TABLE[32];
extern MITE_MAPPER_API const u8 DUTY_SEQUENCES[4][8];
extern MITE_MAPPER_API const u8 DUTY_STEPS[4][8]; // to the next level change

inline constexpr u8 SQUARE_WEIGHT = 32; // per volume step, in 1/32 steps of the APU's pulse mixer input

struct Envelope final
{
    u8 ctrl; // $4000/$4004/$400C: duty (squares), loop, constant volume, volume or decay period
    u8 divider;
    u8 decay_level;
    bool start;
};

MITE_ALWAYS_INLINE void clock_envelope(Envelope& envelope, bool loop)
{
    if (envelope.start) {
        envelope.start = false;
        envelope.decay_level = 15;
        envelope.divider = envelope.ctrl & 0x0F;
    } else if (envelope.divider != 0) {
        envelope.divider--;
    } else {
        envelope.divider = envelope.ctrl & 0x0F;
        if (envelope.decay_level != 0) {
            envelope.decay_level--;
        } else if (loop) {
            envelope.decay_level = 15;
        }
    }
}

struct SynthChannel final
{
    u32 edge_time; // next timer step
    u16 position; // sequencer position, or the noise shift register
    u16 output; // weighted
};

// Steps a square's timer up to and including time, with its current settings (period in CPU cycles,
// volume 0 if silent), calling add_delta(time, delta) for each level change.
template <typename AddDelta>
MITE_ALWAYS_INLINE void catch_up_square(SynthChannel& ch, u32 time, u32 period, u8 duty, u8 volume, AddDelta add_delta)
{
    u32 edge = ch.edge_time;
    u16 position = ch.position;
    u16 output = ch.output;
    if (volume == 0) {
        // only keeps the timer's phase and the sequencer position
        if ((s32)(time - edge) >= 0) {
            u32 steps = (time - edge) / period + 1;
            ch.edge_time = edge + steps * period;
            ch.position = (position + steps) & 0x07;
        }
        return;
    }
    // from change to change (two per waveform period)
    for (;;) {
        u8 steps = DUTY_STEPS[duty][position];
        u32 change_time = edge + (steps - 1) * period;
        if ((s32)(time - change_time) < 0) {
            break;
        }
        position = (position + steps) & 0x07;
        u16 level = DUTY_SEQUENCES[duty][position] * SQUARE_WEIGHT * volume;
        add_delta(change_time, level - output);
        output = level;
        edge = change_time + period;
    }
    while ((s32)(time - edge) >= 0) {
        position = (position + 1) & 0x07;
        edge += period;
    }
    ch.edge_time = edge;
    ch.position = position;
    ch.output = output;
}

// the output after a settings change
MITE_ALWAYS_INLINE u16 square_level(const SynthChannel& ch, u8 duty, u8 volume)
{
    return DUTY_SEQUENCES[duty][ch.position] * SQUARE_WEIGHT * volume;
}

} // namespace mite
