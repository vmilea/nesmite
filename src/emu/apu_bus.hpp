#pragma once

#include <emu/common.hpp>
#include <cstdint>

namespace mite {

u8 apu_mem_peek(u16 addr);

u8 apu_mem_read(u16 addr);

void apu_mem_write(u16 addr, u8 val);

} // namespace mite
