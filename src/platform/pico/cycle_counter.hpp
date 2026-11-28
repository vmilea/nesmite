#pragma once

#include <base/common.hpp>

namespace mite {

// Core 0's cycle count, wrapping, to time the frames
void cycle_counter_start();
u32 cycle_count();

} // namespace mite
