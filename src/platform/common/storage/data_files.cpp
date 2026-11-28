#include <platform/common/storage/data_files.hpp>
#include <base/crc32.hpp>
#include <base/hash.hpp>
#include <base/log.hpp>
#include <base/min_max.hpp>
#include <emu/cart.hpp>
#include <emu/emu.hpp>
#include <emu/memory.hpp>
#include <platform/common/storage/io.hpp>
#include <ui/menu.hpp>
#include <cstdio>
#include <cstring>

namespace mite {

static constexpr const char* QUICK_SAVE_FILE = "quick_save.mss";
static constexpr const char* SLOT_FILE = "save%u.mss";
static constexpr const char* BATTERY_FILE = "battery.sav";

MITE_COLD static SavePath save_folder(RomId id)
{
    SavePath path;
    snprintf(path.text, sizeof(path.text), "%s/%08x", SAVE_DATA_DIR, (uint)id.crc);
    return path;
}

MITE_COLD static SavePath save_path(RomId id, const char* name)
{
    SavePath path;
    snprintf(path.text, sizeof(path.text), "%s/%08x/%s", SAVE_DATA_DIR, (uint)id.crc, name);
    return path;
}

MITE_COLD IOResult read_settings(Settings& settings)
{
    settings = DEFAULT_SETTINGS;
    FileReader file;
    if (IOResult opened = file.open(SETTINGS_PATH); opened != IO_OK) {
        return opened;
    }
    u32 left = file.size();
    // the line being read, then what follows it
    char text[SETTINGS_LINE_CAPACITY];
    u32 kept = 0;
    bool skipping = false; // a line too long to be a setting, until its end
    SettingsParser parser;
    while (true) {
        u32 end = kept + min(left, (u32)sizeof(text) - kept);
        file.read(byte_span(text + kept, end - kept));
        if (file.result() != IO_OK) {
            return file.result();
        }
        left -= end - kept;
        u32 start = 0;
        for (u32 i = kept; i < end; i++) {
            if (text[i] == '\n') {
                if (!skipping) {
                    parser.parse_line({text + start, i - start});
                }
                skipping = false;
                start = i + 1;
            }
        }
        if (left == 0) {
            if (!skipping) {
                parser.parse_line({text + start, end - start});
            }
            break;
        }
        kept = end - start;
        memmove(text, text + start, kept);
        if (kept == sizeof(text)) {
            if (!skipping) {
                MITE_LOGW("Ignoring a setting line over %u bytes", (uint)sizeof(text));
            }
            skipping = true;
            kept = 0;
        }
    }
    settings = parser.settings();
    return IO_OK;
}

static char failure[48];

MITE_COLD const char* save_failure(const char* reason)
{
    snprintf(failure, sizeof(failure), "COULDN'T SAVE: %s", reason);
    return failure;
}

MITE_COLD const char* load_failure(const char* reason)
{
    snprintf(failure, sizeof(failure), "COULDN'T LOAD: %s", reason);
    return failure;
}

MITE_COLD const char* save_state_file(const char* path, s64 date_after)
{
    FileWriter file(path);
    file.date_after(date_after);
    if (auto saved = emu_save_state(file); !saved) {
        MITE_LOGE("Couldn't save state: %s", saved.error());
        return save_failure(saved.error());
    }
    if (file.close() != IO_OK) {
        return save_failure(IO_ERROR_REASON);
    }
    MITE_LOGI("Saved state %s", path);
    return nullptr;
}

MITE_COLD const char* load_state_file(const char* path)
{
    FileReader file;
    if (IOResult opened = file.open(path); opened == IO_NOT_FOUND) {
        MITE_LOGI("No save state %s", path);
        return nullptr;
    } else if (opened != IO_OK) {
        return load_failure(IO_ERROR_REASON);
    }
    Result<void> loaded;
    {
        SectorStream stream;
        loaded = emu_load_state(file);
    }
    if (file.result() != IO_OK) {
        return load_failure(IO_ERROR_REASON);
    }
    if (!loaded) {
        MITE_LOGE("Couldn't load state %s: %s", path, loaded.error());
        return load_failure(loaded.error());
    }
    MITE_LOGI("Loaded state %s", path);
    return nullptr;
}

MITE_COLD SavePath quick_save_path(RomId id)
{
    return save_path(id, QUICK_SAVE_FILE);
}

MITE_COLD SavePath save_slot_path(RomId id, u32 slot)
{
    char name[16];
    snprintf(name, sizeof(name), SLOT_FILE, (uint)slot);
    return save_path(id, name);
}

// From one listing of the game's folder, as it costs less than looking up each name (a few card
// reads each)
MITE_COLD SaveSlots list_save_slots(RomId id)
{
    SaveSlots slots = {0, 0, INT64_MIN};
    auto visit = [&](const FolderEntry& entry) {
        for (u32 slot = 0; slot < SAVE_SLOTS && !entry.folder; slot++) {
            char slot_name[16];
            snprintf(slot_name, sizeof(slot_name), SLOT_FILE, (uint)slot + 1);
            if (strcmp(entry.name, slot_name) != 0) {
                continue;
            }
            slots.used |= 1u << slot;
            // ties (as the board's saves from before it dated them) go to the first slot
            if (entry.timestamp > slots.newest_timestamp || (entry.timestamp == slots.newest_timestamp && slot < slots.newest)) {
                slots.newest = slot;
                slots.newest_timestamp = entry.timestamp;
            }
        }
    };
    list_folder(save_folder(id).text, visit, true);
    return slots;
}

MITE_COLD void BatterySave::load(RomId id)
{
    path_ = save_path(id, BATTERY_FILE);
    writable_ = false;
    Span<byte> ram = emu_battery_ram();
    if (ram.is_empty()) {
        return;
    }
    emu_blank_battery_ram();
    u32 size;
    IOResult read = read_file(path_.text, ram, size);
    bool loaded = read == IO_OK && size == ram.size();
    if (loaded) {
        MITE_LOGI("Loaded %s", path_.text);
    } else if (read != IO_NOT_FOUND) {
        if (read == IO_OK) {
            MITE_LOGW("Ignoring %s: %u bytes instead of %u", path_.text, (uint)size, (uint)ram.size());
        }
        emu_blank_battery_ram(); // partly read
    }
    writable_ = loaded || read == IO_NOT_FOUND;
    hash_ = ram_hash();
}

MITE_COLD void BatterySave::save()
{
    if (!writable_) {
        return;
    }
    u32 hash = ram_hash();
    if (hash != hash_ && write_file(path_.text, emu_battery_ram()) == IO_OK) {
        MITE_LOGI("Saved %s", path_.text);
        hash_ = hash;
    }
}

MITE_COLD u32 BatterySave::ram_hash()
{
    return fnv1a(emu_battery_ram());
}

MITE_COLD void rom_sav_path(const char* rom_path, char* out)
{
    const char* slash = strrchr(rom_path, '/');
    const char* dot = strrchr(rom_path, '.');
    size_t stem = dot != nullptr && (slash == nullptr || slash < dot) ? (size_t)(dot - rom_path) : strlen(rom_path);
    memcpy(out, rom_path, stem);
    memcpy(out + stem, ".sav", 5);
}

MITE_COLD void import_rom_sav(RomId id, Span<const byte> rom, const char* rom_path, Span<byte> scratch)
{
    CartConfig config;
    if (rom.size() < INES_HEADER_SIZE || !config.parse(rom.begin()) || config.disk_side_count != 0) {
        return;
    }
    u32 size = mem_battery_ram_size(config);
    SavePath battery_path = save_path(id, BATTERY_FILE);
    if (size == 0 || FileReader().open(battery_path.text) != IO_NOT_FOUND) {
        return;
    }
    MITE_ASSERT(size + strlen(rom_path) + 5 <= scratch.size());
    Span<byte> ram = scratch.sub(0, size);
    auto path = reinterpret_cast<char*>(ram.end());
    rom_sav_path(rom_path, path);
    u32 file_size;
    if (read_file(path, ram, file_size) != IO_OK) {
        return;
    }
    if (file_size != size) {
        MITE_LOGW("Ignoring %s: %u bytes instead of %u", path, (uint)file_size, (uint)size);
    } else if (write_file(battery_path.text, ram) == IO_OK) {
        MITE_LOGI("Imported %s as %s", path, battery_path.text);
    }
}

RomId rom_id(Span<const byte> rom)
{
    if (rom.size() < INES_HEADER_SIZE) {
        return {};
    }
    return {crc32(rom.begin() + INES_HEADER_SIZE, (u32)(rom.size() - INES_HEADER_SIZE))};
}

} // namespace mite
