#pragma once

#include <base/common.hpp>
#include <base/span.hpp>
#include <ui/home.hpp>
#include <string_view>

#ifndef MITE_ROM_ROOT
#define MITE_ROM_ROOT ""
#endif

namespace mite {

// The folder Home browses, as io.hpp takes it: the SD card's root on the board, ../roms on the PC
inline constexpr std::string_view ROM_ROOT = MITE_ROM_ROOT;

// A folder's subfolders and ROMs (.nes and .fds files), which Home browses from ROM_ROOT. Left out:
// hidden entries, those starting with '.', and the emulator's folder at the root. The root starts
// with the recently opened ROMs, a folder of their paths from a text file, if it has any: a line
// each, from the root (with a leading slash), newest first. A folder may hold far more entries than fit in memory lent by the frontend:
// a run of the sorted list is loaded, reading the whole folder for each, which Home moves along. It's
// packed as offsets of the names, then the names, a ROM's without its extension, each after a byte
// telling its kind and that extension's case. Sorting only sees titles, so the case of an extension
// can't change a ROM's place, unless two ROMs differ by nothing else.
class RomFolder final : public RomList
{
public:
    // of path(), with its NUL
    static constexpr u32 PATH_SIZE = 256;
    // of an entry's path (entry_path()), as a long name may take 765 bytes in UTF-8
    static constexpr u32 ENTRY_PATH_SIZE = PATH_SIZE + 768;
    // the recently opened ROMs kept
    static constexpr u32 RECENT_COUNT = 15;

    // Lists the folder in memory (2-byte aligned, up to 64 KiB used), and opens Home on it, with a
    // message if it couldn't be listed. recent_file lists the recently opened ROMs (RECENT_PATH), or is
    // nullptr for none.
    void show(Home& home, Span<byte> memory, const char* recent_file);

    // Goes into the folder Home picked (HOME_OPEN_FOLDER) or up to the parent folder
    // (HOME_PARENT_FOLDER, which focuses the folder left), and shows it as show() does. Or loads the
    // entries Home wants (HOME_LOAD_ENTRIES).
    void browse(Home& home, HomeAction action);

    // Once the ROM at a path as entry_path() gives (or one going up from ROM_ROOT on the PC), was
    // read, or failed to open: moves it to the top of the recently opened ROMs, or removes it from
    // them. A path too long for entry_path() isn't kept. buffer holds their file meanwhile, and may
    // overlap the memory lent, but not the path.
    void update_recent(const char* path, bool opened, Span<byte> buffer);

    MITE_COLD u32 count() const override
    {
        return total_;
    }

    MITE_COLD u32 first_loaded() const override
    {
        return first_;
    }

    MITE_COLD u32 loaded_count() const override
    {
        return count_;
    }

    std::string_view title(u32 index) const override;

    RomEntryKind kind(u32 index) const override;

    // "/" for the root, else e.g. "/games/usa"; for a recently opened ROM, its folder
    std::string_view path(u32 focus) const override;

    MITE_COLD bool has_parent() const override
    {
        return recent_ || path_[1] != '\0';
    }

    // An entry's path, as io.hpp takes it. out may overlap the memory lent, whose other
    // names it then overwrites. Returns where the entry's name starts in it, or nullptr if it doesn't
    // fit.
    const char* entry_path(u32 index, Span<char> out) const;

private:
    Span<byte> memory_;
    const char* recent_file_ = nullptr;
    u32 total_ = 0; // of the folder
    u32 first_ = 0; // the first loaded's index in the folder
    u32 count_ = 0; // loaded
    // Those loaded: the first ones of the folder from the anchor, or the last ones before it (upward),
    // the anchor being past the folder's start or end if not set
    bool anchored_ = false;
    bool upward_ = false;
    u8 anchor_header_ = 0;
    // An entry's title, cut short at worst among names that long, so that it stays a valid bound
    char anchor_[128] = "";
    bool recent_ = false; // listing the recently opened ROMs, path_ at the root
    bool recent_listed_ = false; // as the root's first entry, last scan()
    char path_[PATH_SIZE + 1] = "/"; // a byte to spare for keeping the name of the folder left

    u16* offsets() const
    {
        return reinterpret_cast<u16*>(memory_.begin());
    }

    // As kept: a ROM's title in a folder, or the path of a recently opened ROM
    MITE_COLD const char* name(u32 index) const
    {
        return reinterpret_cast<const char*>(memory_.begin()) + offsets()[index - first_];
    }

    // Lists the folder from the anchor. Returns false if it couldn't.
    bool scan();

    // From the anchor set as an entry loaded, upward or not
    void set_anchor(u32 index, bool upward);

    void clear_anchor();
};

} // namespace mite
