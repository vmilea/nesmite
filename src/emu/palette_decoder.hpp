#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

struct Scanline;

void palette_decoder_initialize();

void palette_decoder_update_map(const u8 map[32]);

void palette_decoder_update_map(u8 index, u8 value);

void palette_decoder_fill(u8 src_index, Scanline* dst, u8 ppu_mask);

// sprites: whether src may hold sprite pixels (16-31)
void palette_decoder_transform(const u8* src, Scanline* dst, u8 ppu_mask, bool sprites);

} // namespace mite
