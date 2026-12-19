#pragma once

#include <platform/common/storage/io.hpp>

namespace mite {

// The filesystem on the SD card (FatFs, on top of sd_card.cpp), behind the files and folders of
// io.hpp. Paths start from the root of the card. The functions block, and log their failures. Use
// them only if storage_mount() succeeded: after a failed mount, each would try it again.

// Mounts the first FAT volume of the card. IO_NOT_FOUND means that there's no card.
IOResult storage_mount();

} // namespace mite
