#pragma once

#include <base/data_buffer.hpp>
#include <platform/common/storage/io.hpp>

namespace mite {

// Reads a ROM file as the emulator runs it: an .fds file as its image (fds.hpp), with the BIOS in
// fds_bios (else left empty), another with its header from the DB (which may be empty).
IOResult read_rom(const char* path, const DataBuffer& db, DataBuffer& rom, DataBuffer& fds_bios);

// Before emu_hard_reset(), for a script, which doesn't depend on what was played: sets
// emu_battery_ram() from the ROM's .sav (data_files.hpp) if of its size, else blank.
void load_rom_sav(const char* rom_path);

} // namespace mite
