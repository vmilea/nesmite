#pragma once

#include <emu/common.hpp>
#include <emu/emu_internal.hpp>

namespace mite {

using PpuTick = void (*)();

extern PpuTick ppu_tick_handler;
extern u16 first_relevant_dot_for_tick;

void ppu_hard_reset();

void ppu_soft_reset();

bool ppu_odd_frames_skip_dot();

void ppu_set_limit_sprites(bool limit);

void ppu_update_nametable_layout();

MITE_ALWAYS_INLINE void ppu_tick()
{
    emu.dot++;
    if (first_relevant_dot_for_tick <= emu.dot) {
        ppu_tick_handler();
    }
}

//
// serialization
//

template <typename Serializer>
void ppu_serialize(Serializer& s);

} // namespace mite
