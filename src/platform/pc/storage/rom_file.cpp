#include <platform/pc/storage/rom_file.hpp>
#include <base/log.hpp>
#include <emu/cart.hpp>
#include <emu/emu.hpp>
#include <platform/common/storage/data_files.hpp>
#include <platform/common/storage/fds.hpp>
#include <platform/common/storage/nes20_db.hpp>
#include <cstring>
#include <string>

namespace mite {

MITE_COLD IOResult read_rom(const char* path, const DataBuffer& db, DataBuffer& rom, DataBuffer& fds_bios)
{
    fds_bios.clear();
    if (IOResult read = read_file(path, rom); read != IO_OK) {
        return read;
    }
    auto sides = fds_sides(rom.span(), (u32)rom.size());
    if (sides.count == 0) {
        apply_nes20_db(db, rom);
        return IO_OK;
    }

    DataBuffer image;
    image.resize(INES_HEADER_SIZE + sides.count * FDS_SIDE_STRIDE);
    memset(image.data(), 0, image.size());
    fds_ines_header(image.data(), sides.count);
    for (u32 i = 0; i < sides.count; i++) {
        memcpy(image.data() + INES_HEADER_SIZE + i * FDS_SIDE_STRIDE, rom.data() + sides.offset + i * FDS_SIDE_SIZE, FDS_SIDE_SIZE);
    }
    rom = move(image);

    fds_bios.resize(FDS_BIOS_SIZE);
    DataBuffer scratch;
    scratch.resize(FDS_BIOS_SCRATCH_SIZE);
    if (!load_fds_bios(path, nullptr, fds_bios.span(), scratch.span())) {
        MITE_LOGE("No FDS BIOS in %s or next to the game", FDS_BIOS_PATH);
        fds_bios.clear();
    }
    return IO_OK;
}

MITE_COLD void load_rom_sav(const char* rom_path)
{
    Span<byte> ram = emu_battery_ram();
    std::string path(strlen(rom_path) + 5, '\0');
    rom_sav_path(rom_path, path.data());
    u32 size = 0;
    IOResult read = ram.is_empty() || emu_disk_side_count() != 0 ? IO_NOT_FOUND : read_file(path.c_str(), ram, size);
    if (read != IO_OK || size != ram.size()) {
        emu_blank_battery_ram();
    }
}

} // namespace mite
