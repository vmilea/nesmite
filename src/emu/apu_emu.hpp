#pragma once

#include <base/span.hpp>
#include <emu/common.hpp>

namespace mite {

extern u32 apu_deadline;

void apu_hard_reset();

void apu_soft_reset();

void apu_handle_deadline();

// overclocking: stands still for cycles, delaying the times it keeps
void apu_pause(u32 cycles);

//
// DMC DMA
//

u16 apu_dmc_read_address();

void apu_dmc_set_read_buffer(u8 value);

//
// audio output
//

void apu_set_audio_rate(u32 cycles_per_sample_q16);

Span<const s16> apu_audio_samples();

Span<const s16> apu_mixed_audio_samples();

//
// serialization
//

template <typename Serializer>
void apu_serialize(Serializer& s);

} // namespace mite
