#pragma once

#include <base/common.hpp>

namespace mite {

// The SD card's filesystem (FatFs over sd_card.cpp), mounted at boot, for what data_files.hpp lays
// out, and the folders and files of io.hpp. Paths are from the card's root. The functions block, and
// log their failures. Call them only once storage_mount() succeeded: before, they fail, and after a
// failed mount, each would first try again.

// Mounts the card's first FAT volume. Returns whether it's there.
bool storage_mount();

} // namespace mite
