#include <platform/common/storage/rom_folder.hpp>
#include <base/min_max.hpp>
#include <platform/common/storage/data_files.hpp>
#include <platform/common/storage/io.hpp>
#include <cstdio>
#include <cstring>

namespace mite {

// Unlike a file's name, as FAT doesn't allow its brackets
static constexpr const char* RECENT_NAME = "<RECENT>";

// Whether a name is that of the emulator's folder, ignoring case as the SD card does
MITE_COLD static bool is_data_dir(const char* name)
{
    u32 i = 0;
    for (; DATA_DIR[i] != '\0'; i++) {
        if ((name[i] | 0x20) != DATA_DIR[i]) {
            return false;
        }
    }
    return name[i] == '\0';
}

// Calls visit(line) for each ROM's path in a text of the recently opened ROMs, size bytes followed by
// a byte to spare, each line ended by a NUL in place of its line break. A last line without a break
// is left out unless the text is complete.
template <typename Visit>
MITE_COLD static void visit_recent(char* text, u32 size, bool complete, Visit&& visit)
{
    text[size] = '\0';
    for (char* line = text; line < text + size;) {
        char* end = strchr(line, '\n');
        if (end == nullptr && !complete) {
            break;
        }
        end = end != nullptr ? end : text + size;
        *end = '\0';
        if (end != line && end[-1] == '\r') {
            end[-1] = '\0';
        }
        if (line[0] == '/') {
            visit(line);
        }
        line = end + 1;
    }
}

// Sets how many entries may load, from the memory lent: most names fit, with room to spare
static constexpr u32 BYTES_PER_ENTRY = 38;

// An entry's byte before its name: its kind, and for a ROM, whether its extension is ".fds" rather
// than ".nes" (ENTRY_FDS), and which of its letters are capitals (by bit, the first letter lowest). As
// a number, it breaks a tie between titles.
static constexpr u32 ENTRY_KIND_SHIFT = 4;
static constexpr u8 ENTRY_FDS = 0x08;
// on a name no longer listed, until compacted away
static constexpr u8 ENTRY_DROPPED = 0x80;

// Orders an entry of the folder (a title of title_size bytes) against one kept (ended by its NUL), as
// less than 0 if it comes first: by kind, from the last, then by title, ignoring case, then by the
// bytes of the title and the extension's case, so that only an entry equals itself. Most entries
// differ early, and a listing compares far more than it keeps.
MITE_COLD static s32 compare_entries(u8 header, const char* title, size_t title_size, u8 kept_header, const char* kept)
{
    s32 kinds = (s32)(kept_header >> ENTRY_KIND_SHIFT) - (s32)(header >> ENTRY_KIND_SHIFT);
    if (kinds != 0) {
        return kinds;
    }
    auto lower = [](char c) {
        return (u8)('A' <= c && c <= 'Z' ? c + ('a' - 'A') : c);
    };
    for (size_t i = 0;; i++) {
        bool ended = i == title_size, kept_ended = kept[i] == '\0';
        if (ended || kept_ended) {
            if (ended != kept_ended) {
                return ended ? -1 : 1;
            }
            s32 bytes = memcmp(title, kept, i);
            return bytes != 0 ? bytes : (s32)header - (s32)kept_header;
        }
        if (lower(title[i]) != lower(kept[i])) {
            return lower(title[i]) < lower(kept[i]) ? -1 : 1;
        }
    }
}

MITE_COLD bool RomFolder::scan()
{
    first_ = 0;
    total_ = 0;
    count_ = 0;
    u8* memory = reinterpret_cast<u8*>(memory_.begin());
    u32 size = (u32)min(memory_.size(), (size_t)0xFFFF); // as offsets fit 16 bits
    u32 max_entries = size / BYTES_PER_ENTRY;
    u32 start = sizeof(*offsets()) * max_entries;
    if (recent_) {
        // the file's lines in place, each after the NUL ending the one before (ROM_ENTRY_ROM)
        memory[start] = ROM_ENTRY_ROM;
        auto text = reinterpret_cast<char*>(memory) + start + 1;
        u32 capacity = size - min(size, start + 2);
        u32 file_size;
        if (read_file(recent_file_, byte_span(text, capacity), file_size) != IO_OK) {
            return false;
        }
        visit_recent(text, min(file_size, capacity), file_size <= capacity, [&](char* line) {
            if (count_ < max_entries) {
                offsets()[count_++] = (u16)(reinterpret_cast<u8*>(line) - memory);
            }
        });
        total_ = count_;
        return true;
    }
    u16* offsets = this->offsets();
    u32 used = start; // up to the names' end, those dropped included
    u32 live = 0; // the bytes of the names kept, with their headers
    u32 below = 0; // the folder's entries before the anchor
    bool cut = false; // entries were left out, so none past the far end may join anymore
    auto name_at = [&](u32 offset) {
        return reinterpret_cast<const char*>(memory) + offset;
    };
    auto stored_size = [&](u32 offset) {
        return 1 + (u32)strlen(name_at(offset)) + 1;
    };
    // Moves the names over those dropped. Each name's first 2 bytes (it has them, with its NUL) hold
    // its offset's index meanwhile, and that offset the bytes.
    auto compact = [&] {
        for (u32 i = 0; i < count_; i++) {
            u8* name = memory + offsets[i];
            offsets[i] = (u16)(name[0] | name[1] << 8);
            name[0] = (u8)i;
            name[1] = (u8)(i >> 8);
        }
        u32 to = start;
        for (u32 at = start; at < used;) {
            u32 offset = at + 1;
            if ((memory[at] & ENTRY_DROPPED) != 0) {
                at += stored_size(offset);
                continue;
            }
            u32 i = memory[offset] | memory[offset + 1] << 8;
            memory[offset] = (u8)offsets[i];
            memory[offset + 1] = (u8)(offsets[i] >> 8);
            u32 length = stored_size(offset);
            memmove(memory + to, memory + at, length);
            offsets[i] = (u16)(to + 1);
            to += length;
            at += length;
        }
        used = to;
    };
    auto add = [&](RomEntryKind kind, const char* name) {
        total_++;
        u32 title_size = (u32)strlen(name);
        u32 header = (u32)kind << ENTRY_KIND_SHIFT;
        if (kind == ROM_ENTRY_ROM) {
            title_size -= 4;
            header |= (name[title_size + 1] | 0x20) == 'f' ? ENTRY_FDS : 0;
            for (u32 i = 0; i < 3; i++) {
                header |= (name[title_size + 1 + i] & 0x20) == 0 ? 1u << i : 0;
            }
        }
        auto compare = [&](u32 kept) {
            return compare_entries((u8)header, name, title_size, (u8)memory[kept - 1], name_at(kept));
        };
        if (anchored_) {
            bool is_below = compare_entries((u8)header, name, title_size, anchor_header_, anchor_) < 0;
            below += is_below ? 1 : 0;
            if (is_below != upward_) {
                return;
            }
        } else if (upward_) {
            below++;
        }
        // past the far end of those kept
        auto is_past_end = [&] {
            s32 order = compare(offsets[upward_ ? 0 : count_ - 1]);
            return upward_ ? order < 0 : order > 0;
        };
        auto drop_end = [&] {
            u32 end = offsets[upward_ ? 0 : count_ - 1];
            live -= stored_size(end);
            memory[end - 1] |= ENTRY_DROPPED;
            count_--;
            if (upward_) {
                memmove(offsets, offsets + 1, sizeof(*offsets) * count_);
            }
        };
        if (cut && count_ != 0 && is_past_end()) {
            return;
        }
        u32 needed = 1 + title_size + 1;
        while (count_ == max_entries || start + live + needed > size) {
            cut = true;
            if (count_ == 0 || is_past_end()) {
                return;
            }
            drop_end();
        }
        if (used + needed > size) {
            // with room left over, or each name added past here would compact again
            while (live > (size - start) / 16 * 15) {
                cut = true;
                if (is_past_end()) {
                    return;
                }
                drop_end();
            }
            compact();
        }
        u32 offset = used + 1;
        memory[used] = (u8)header;
        memcpy(memory + offset, name, title_size);
        memory[offset + title_size] = '\0';
        used += needed;
        live += needed;
        // inserted in order after a binary search, as std::sort's code would take RAM for a list
        // sorted once per opening
        u32 low = 0, high = count_;
        while (low < high) {
            u32 middle = (low + high) / 2;
            if (compare(offsets[middle]) < 0) {
                high = middle;
            } else {
                low = middle + 1;
            }
        }
        memmove(offsets + low + 1, offsets + low, sizeof(*offsets) * (count_ - low));
        offsets[low] = (u16)offset;
        count_++;
    };
    bool at_root = path_[1] == '\0';
    auto has_recent = [&] {
        FileReader file;
        return file.open(recent_file_) == IO_OK && file.size() != 0;
    };
    recent_listed_ = at_root && recent_file_ != nullptr && has_recent();
    if (recent_listed_) {
        add(ROM_ENTRY_RECENT, RECENT_NAME);
    }
    auto list = [&](const char* folder) {
        return list_folder(folder, [&](const FolderEntry& entry) {
            bool is_listed = !entry.hidden && entry.name[0] != '.' && (entry.folder ? !at_root || !is_data_dir(entry.name) : rom_title(entry.name).size() != strlen(entry.name));
            if (is_listed) {
                add(entry.folder ? ROM_ENTRY_FOLDER : ROM_ENTRY_ROM, entry.name);
            }
        }) == IO_OK;
    };
    bool listed;
    if constexpr (ROM_ROOT.empty()) {
        listed = list(path_ + 1);
    } else {
        char folder[ROM_ROOT.size() + 1 + PATH_SIZE];
        snprintf(folder, sizeof(folder), "%s%s", ROM_ROOT.data(), path_[1] != '\0' ? path_ : "");
        listed = list(folder);
    }
    if (count_ == 0) {
        if (listed && anchored_) {
            // nothing on that side of the anchor anymore, as the card changed
            clear_anchor();
            return scan();
        }
        total_ = 0;
        return listed;
    }
    first_ = upward_ ? below - count_ : below;
    return listed;
}

MITE_COLD RomEntryKind RomFolder::kind(u32 index) const
{
    return (RomEntryKind)((u8)name(index)[-1] >> ENTRY_KIND_SHIFT);
}

MITE_COLD std::string_view RomFolder::title(u32 index) const
{
    std::string_view entry = name(index);
    if (!recent_) {
        return entry;
    }
    // a recently opened ROM's name is its path
    entry.remove_prefix(entry.find_last_of('/') + 1); // none: npos + 1 = 0
    return rom_title(entry);
}

MITE_COLD void RomFolder::set_anchor(u32 index, bool upward)
{
    anchored_ = true;
    upward_ = upward;
    anchor_header_ = (u8)name(index)[-1];
    snprintf(anchor_, sizeof(anchor_), "%s", name(index));
}

MITE_COLD void RomFolder::clear_anchor()
{
    anchored_ = false;
    upward_ = false;
}

MITE_COLD void RomFolder::show(Home& home, Span<byte> memory, const char* recent_file)
{
    // the folder listed before, if any, unless browse() focuses anew
    bool again = !memory_.is_empty();
    bool was_listed = recent_listed_;
    memory_ = memory;
    recent_file_ = recent_file;
    bool listed = scan();
    bool emptied = recent_ && count_ == 0;
    if (emptied) {
        // none left (or the file is gone): the root
        recent_ = false;
        listed = scan();
    }
    home.open(*this);
    if (recent_ || emptied) {
        home.focus(0); // the ROM opened last
    } else if (again && recent_listed_ != was_listed) {
        // the entry focused moved with the recent ROMs' coming or going
        home.focus((u32)max((s32)home.entry() + (recent_listed_ ? 1 : -1), (s32)0));
    }
    if (!listed) {
        home.show_error("COULDN'T READ FOLDER");
    }
}

MITE_COLD void RomFolder::browse(Home& home, HomeAction action)
{
    if (action == HOME_LOAD_ENTRIES) {
        // past the entries the view needs by a part of those loaded, for turning back without a wait
        u32 first = home.wanted_first(), end = home.wanted_end();
        u32 last_loaded = first_ + count_ - min(count_, (u32)1);
        u32 margin = count_ / 8;
        if (first == 0 || count_ == 0) {
            clear_anchor();
        } else if (end == total_) {
            clear_anchor();
            upward_ = true;
        } else if (first >= first_ && end > last_loaded + 1) {
            set_anchor(clamp(first - min(first, margin), first_, last_loaded), false);
        } else {
            set_anchor(clamp(end + margin, first_, last_loaded), true);
        }
        bool listed = scan();
        home.entries_loaded();
        if (!listed) {
            home.show_error("COULDN'T READ FOLDER");
        }
        return;
    }
    clear_anchor();
    if (recent_ || (action == HOME_OPEN_FOLDER && kind(home.entry()) == ROM_ENTRY_RECENT)) {
        // into the recently opened ROMs, or back to the root, focusing them (they come first)
        recent_ = !recent_;
        show(home, memory_, recent_file_);
        home.focus(0);
        return;
    }
    u32 length = (u32)strlen(path_);
    if (action == HOME_OPEN_FOLDER) {
        const char* name = this->name(home.entry());
        u32 name_length = (u32)strlen(name);
        char* end = path_ + length;
        if (length + 1 + name_length >= PATH_SIZE) {
            home.show_error("PATH TOO LONG");
            return;
        }
        if (length != 1) {
            *end++ = '/';
        }
        memcpy(end, name, name_length + 1);
        show(home, memory_, recent_file_);
        home.focus(0);
        return;
    }
    // the folder left's name stays past the parent's NUL, moved along at the root to keep its "/"
    char* slash = path_ + length - 1;
    while (*slash != '/') {
        slash--;
    }
    if (slash == path_) {
        memmove(path_ + 2, path_ + 1, length);
        slash++;
    }
    *slash = '\0';
    const char* left = slash + 1;
    show(home, memory_, recent_file_);
    for (u32 i = first_; i < first_ + count_ && kind(i) != ROM_ENTRY_ROM; i++) {
        if (strcmp(name(i), left) == 0) {
            home.focus(i);
            return;
        }
    }
    if (count_ < total_) {
        // past those loaded: from it
        anchored_ = true;
        anchor_header_ = ROM_ENTRY_FOLDER << ENTRY_KIND_SHIFT;
        snprintf(anchor_, sizeof(anchor_), "%s", left);
        if (!scan()) {
            home.show_error("COULDN'T READ FOLDER");
        }
        home.focus(first_);
    }
}

MITE_COLD std::string_view RomFolder::path(u32 focus) const
{
    if (!recent_ || count_ == 0) {
        return path_;
    }
    // up to its last slash, kept if the first
    std::string_view entry = name(focus);
    return {entry.data(), max(entry.find_last_of('/'), (size_t)1)};
}

MITE_COLD const char* RomFolder::entry_path(u32 index, Span<char> out) const
{
    // from the root: a recently opened ROM's name is its path, without the folder listed
    const char* folder = recent_ ? "" : path_ + 1;
    const char* name = this->name(index) + (recent_ ? 1 : 0);
    u32 folder_length = (u32)strlen(folder), name_length = (u32)strlen(name);
    u32 folder_at = (u32)ROM_ROOT.size() + (ROM_ROOT.empty() ? 0 : 1);
    u32 name_at = folder_at + folder_length + (folder_length != 0 ? 1 : 0);
    bool has_extension = !recent_ && kind(index) == ROM_ENTRY_ROM;
    u32 header = (u8)name[-1];
    if (name_at + name_length + (has_extension ? 4 : 0) >= out.size()) {
        return nullptr;
    }
    memmove(out.begin() + name_at, name, name_length + 1);
    if (has_extension) {
        char* extension = out.begin() + name_at + name_length;
        memcpy(extension, (header & ENTRY_FDS) != 0 ? ".fds" : ".nes", 5);
        for (u32 i = 0; i < 3; i++) {
            extension[1 + i] = (char)(extension[1 + i] - ((header >> i & 1) != 0 ? 'a' - 'A' : 0));
        }
    }
    memcpy(out.begin() + folder_at, folder, folder_length);
    if (folder_length != 0) {
        out[folder_at + folder_length] = '/';
    }
    if (!ROM_ROOT.empty()) {
        memcpy(out.begin(), ROM_ROOT.data(), ROM_ROOT.size());
        out[ROM_ROOT.size()] = '/';
    }
    const char* file = out.begin() + name_at;
    for (const char* c = file; *c != '\0'; c++) {
        file = *c == '/' ? c + 1 : file;
    }
    return file;
}

MITE_COLD void RomFolder::update_recent(const char* path, bool opened, Span<byte> buffer)
{
    // kept from the root
    if (!ROM_ROOT.empty() && strncmp(path, ROM_ROOT.data(), ROM_ROOT.size()) == 0 && path[ROM_ROOT.size()] == '/') {
        path += ROM_ROOT.size() + 1;
    }
    u32 path_length = (u32)strlen(path);
    if (recent_file_ == nullptr || path_length >= ENTRY_PATH_SIZE) {
        return;
    }
    // the path's line first if opened, then the file's other lines, read in after it and moved up
    auto text = reinterpret_cast<char*>(buffer.begin());
    u32 start = opened ? path_length + 2 : 0;
    u32 capacity = (u32)buffer.size() - start - 1;
    u32 file_size = 0;
    if (read_failed(read_file(recent_file_, byte_span(text + start, capacity), file_size))) {
        return; // rather than lose the others
    }
    u32 size = start;
    u32 lines = opened ? 1 : 0;
    u32 visited = 0;
    bool found = false, on_top = false;
    visit_recent(text + start, min(file_size, capacity), file_size <= capacity, [&](char* line) {
        if (strcmp(line + 1, path) == 0) {
            on_top |= visited == 0;
            found = true;
        } else if (lines < RECENT_COUNT) {
            u32 length = (u32)strlen(line);
            memmove(text + size, line, length);
            text[size + length] = '\n';
            size += length + 1;
            lines++;
        }
        visited++;
    });
    if (opened ? on_top : !found) {
        return;
    }
    if (opened) {
        text[0] = '/';
        memcpy(text + 1, path, path_length);
        text[path_length + 1] = '\n';
    }
    write_file(recent_file_, byte_span(text, size));
}

} // namespace mite
