#pragma once

#include <base/common.hpp>
#include <base/data_buffer.hpp>
#include <base/stream.hpp>
#include <type_traits>

namespace mite {

// Folders and files in storage: in the current folder on the PC (pc/storage/io.cpp), on the SD card
// on the board (storage.cpp). They log their failures, except IO_NOT_FOUND, which callers often
// expect.

// IO_OK, a failure below, or the platform's own error code (errno on the PC, a FatFs FRESULT on the
// board)
using IOResult = int;
inline constexpr IOResult IO_OK = 0;
inline constexpr IOResult IO_ERROR = -1;
inline constexpr IOResult IO_NOT_FOUND = -2;

// For the log. The text may last only until the next call.
const char* io_error_text(IOResult result);

// Whether reading failed, except for a missing file
constexpr bool read_failed(IOResult result)
{
    return result != IO_OK && result != IO_NOT_FOUND;
}

// An entry of a folder, as list_folder() visits it
struct FolderEntry final
{
    const char* name;
    u32 size; // a file's, in bytes (0 if 4 GiB or more)
    bool folder;
    bool hidden; // or a system file (the SD card's attributes)
    // of the last write, if asked: to order entries (on the board, a FAT date and time)
    s64 timestamp;
};

// Calls visit(context, entry) for each entry of a folder ("" for the root), with their sizes and
// their timestamps if asked (else 0): each costs a lookup per entry on the PC.
IOResult list_folder(const char* folder, void (*visit)(void* context, const FolderEntry& entry), void* context, bool with_timestamps);

// list_folder()'s visit through a lambda, cold as listing is
template <typename Visit>
MITE_COLD void visit_folder_entry(void* context, const FolderEntry& entry)
{
    (*static_cast<Visit*>(context))(entry);
}

template <typename Visit>
IOResult list_folder(const char* folder, Visit&& visit, bool with_timestamps = false)
{
    return list_folder(folder, visit_folder_entry<std::remove_reference_t<Visit>>, &visit, with_timestamps);
}

// A file read from its start. On the board, only one file is open at a time (a FileReader or a
// FileWriter).
class FileReader final : public Reader
{
public:
    FileReader() = default;

    ~FileReader()
    {
        close();
    }

    IOResult open(const char* path);

    u32 size() const override
    {
        return size_;
    }

    void read(Span<byte> out) override;

    // of open() and the reads since
    IOResult result() const
    {
        return result_;
    }

    void close();

private:
    void* handle_ = nullptr;
    const char* path_ = nullptr;
    u32 size_ = 0;
    IOResult result_ = IO_OK;

    MITE_NOT_COPYABLE(FileReader);
};

// Writes a file, replacing it, its folders made if missing. It's opened on the first write (or by
// close()), so that a save failing before it writes leaves the file alone.
class FileWriter final : public Writer
{
public:
    explicit FileWriter(const char* path)
        : path_(path)
    {
    }

    // Closes the file if opened, as close() without its result
    ~FileWriter();

    void write(Span<const byte> data) override;

    // Storage without a clock (the board's card) dates the files it writes with a fixed time: this
    // dates the file just after a FolderEntry::timestamp instead, so that it lists as newer. Call
    // before the first write.
    void date_after(s64 timestamp)
    {
        date_after_ = timestamp;
    }

    // Returns whether all was written.
    IOResult close();

private:
    void* handle_ = nullptr;
    const char* path_;
    s64 date_after_ = INT64_MIN; // none
    IOResult result_ = IO_OK;
    bool started_ = false;

    MITE_NOT_COPYABLE(FileWriter);
};

// Speeds up an operation that reads a little at a time, such as listing a folder or loading a state:
// the board then reads consecutive sectors in one go, without paying the latency of the card each
// time. Can be nested. Not for saves, and large reads gain little from it.
class SectorStream final
{
public:
    SectorStream();
    ~SectorStream();

    MITE_NOT_COPYABLE(SectorStream);
};

// Reads the start of a file into out, as much as fits, and sets out_size to the file's size if
// opened: min(out_size, out.size()) bytes were read.
IOResult read_file(const char* path, Span<byte> out, u32& out_size);

// Reads a whole file.
IOResult read_file(const char* path, DataBuffer& out);

// Writes a file as FileWriter does.
IOResult write_file(const char* path, Span<const byte> data);

} // namespace mite
