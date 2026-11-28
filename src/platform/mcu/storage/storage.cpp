#include <platform/mcu/storage/storage.hpp>
#include <base/log.hpp>
#include <base/min_max.hpp>
#include <platform/common/storage/data_files.hpp>
#include <platform/common/storage/io.hpp>
#include <platform/mcu/storage/sd_card.hpp>
#include <ff.h>
#include <cstdio>
#include <cstring>

namespace mite {

// FatFs's objects, too large for the stack, set up before use: one file and one folder are open at a
// time. FatFs takes paths from the root (FF_FS_RPATH 0), as storage.hpp does.
static MITE_COLD_BSS FATFS volume;
static MITE_COLD_BSS FIL file;
static MITE_COLD_BSS DIR dir;
static MITE_COLD_BSS FILINFO info;
static MITE_COLD_BSS bool file_open; // by a FileReader or a FileWriter

// The card has no clock: files are written dated 2026-01-01, unless FileWriter::date_after() says
// otherwise. A FAT date and time packs the date in the high half, the time in the low half (ordered as
// numbers).
static constexpr u32 DEFAULT_FAT_TIME = (2026 - 1980) << 25 | 1 << 21 | 1 << 16;

// the date of the file being written, set as it's created (get_fattime())
static u32 write_fat_time = DEFAULT_FAT_TIME;

// The FAT date and time of a file's info, as storage.hpp packs them
MITE_COLD static u32 fat_time_of(const FILINFO& file_info)
{
    return (u32)file_info.fdate << 16 | file_info.ftime;
}

// The FatFs result as an IOResult
MITE_COLD static IOResult to_result(FRESULT result)
{
    return result == FR_NO_FILE || result == FR_NO_PATH ? IO_NOT_FOUND : (IOResult)result;
}

MITE_COLD const char* io_error_text(IOResult result)
{
    static char text[24];
    if (result == IO_NOT_FOUND) {
        return "Not found";
    }
    if (result == IO_ERROR) {
        return "I/O error";
    }
    snprintf(text, sizeof(text), "FatFs error %d", result);
    return text;
}

MITE_COLD SectorStream::SectorStream()
{
    sd_card_begin_stream();
}

MITE_COLD SectorStream::~SectorStream()
{
    sd_card_end_stream();
}

MITE_COLD bool storage_mount()
{
    FRESULT result = f_mount(&volume, "", 1);
    if (result == FR_OK) {
        static constexpr const char* TYPES[] = {"FAT12", "FAT16", "FAT32", "exFAT"};
        MITE_LOGI("SD card mounted (%s)", TYPES[volume.fs_type - FS_FAT12]);
    } else if (result == FR_NOT_READY) {
        MITE_LOGI("No SD card");
    } else {
        MITE_LOGE("Couldn't mount the SD card: %s", io_error_text(to_result(result)));
    }
    return result == FR_OK;
}

MITE_COLD IOResult list_folder(const char* folder, void (*visit)(void* context, const FolderEntry& entry), void* context, bool with_timestamps)
{
    SectorStream stream;
    FRESULT result = f_opendir(&dir, folder);
    while (result == FR_OK && (result = f_readdir(&dir, &info)) == FR_OK && info.fname[0] != '\0') {
        visit(context, {info.fname, info.fsize <= UINT32_MAX ? (u32)info.fsize : 0, (info.fattrib & AM_DIR) != 0, (info.fattrib & (AM_HID | AM_SYS)) != 0, with_timestamps ? fat_time_of(info) : 0});
    }
    f_closedir(&dir);
    IOResult listed = to_result(result);
    if (listed != IO_OK && listed != IO_NOT_FOUND) {
        MITE_LOGE("Couldn't list %s: %s", folder, io_error_text(listed));
    }
    return listed;
}

MITE_COLD IOResult FileReader::open(const char* path)
{
    MITE_ASSERT_FATAL(!file_open);
    path_ = path;
    size_ = 0;
    FRESULT opened;
    {
        SectorStream stream;
        opened = f_open(&file, path, FA_READ);
    }
    result_ = to_result(opened);
    if (result_ != IO_OK) {
        if (result_ != IO_NOT_FOUND) {
            MITE_LOGE("Couldn't open %s: %s", path, io_error_text(result_));
        }
        return result_;
    }
    file_open = true;
    handle_ = &file;
    size_ = (u32)f_size(&file);
    return IO_OK;
}

MITE_COLD void FileReader::read(Span<byte> out)
{
    UINT read = 0;
    if (result_ == IO_OK) {
        FRESULT result = f_read(&file, out.begin(), (UINT)out.size(), &read);
        result_ = result != FR_OK ? to_result(result) : read != out.size() ? IO_ERROR
                                                                           : IO_OK; // or the file shrank
        if (result_ != IO_OK) {
            MITE_LOGE("Couldn't read %s: %s", path_, io_error_text(result_));
        }
    }
    memset(out.begin() + read, 0, out.size() - read);
}

MITE_COLD void FileReader::close()
{
    if (handle_ != nullptr) {
        f_close(&file);
        handle_ = nullptr;
        file_open = false;
    }
}

// The FAT date and time a tick (2 seconds) after fat_time, its days kept within each month's
MITE_COLD static u32 next_fat_time(u32 fat_time)
{
    // from the lowest: seconds / 2, minutes, hours, day, month and years from 1980, each wrapping to
    // its first value past its last (out of range ones too) and carrying into the next
    struct Field final
    {
        u8 shift, bits, first, last;
    };
    static constexpr Field FIELDS[] = {{0, 5, 0, 29}, {5, 6, 0, 59}, {11, 5, 0, 23}, {16, 5, 1, 28}, {21, 4, 1, 12}, {25, 7, 0, 127}};
    for (const Field& field : FIELDS) {
        u32 mask = ((1u << field.bits) - 1) << field.shift;
        if ((fat_time & mask) >> field.shift < field.last) {
            return fat_time + (1u << field.shift);
        }
        fat_time = (fat_time & ~mask) | (u32)field.first << field.shift;
    }
    return fat_time;
}

MITE_COLD FileWriter::~FileWriter()
{
    if (handle_ != nullptr) {
        f_close(&file);
        file_open = false;
    }
}

// Opens the file, replacing it, its folders made if missing.
MITE_COLD static FRESULT create(const char* path)
{
    FRESULT result = f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS);
    if (result != FR_NO_PATH) {
        return result;
    }
    SavePath folders;
    if (snprintf(folders.text, sizeof(folders.text), "%s", path) >= (int)sizeof(folders.text)) {
        return FR_INVALID_NAME;
    }
    for (char* c = folders.text; *c != '\0'; c++) {
        if (*c == '/') {
            *c = '\0';
            result = f_mkdir(folders.text);
            *c = '/';
            if (result != FR_OK && result != FR_EXIST) {
                return result;
            }
        }
    }
    return f_open(&file, path, FA_WRITE | FA_CREATE_ALWAYS);
}

MITE_COLD void FileWriter::write(Span<const byte> data)
{
    if (!started_) {
        MITE_ASSERT_FATAL(!file_open);
        started_ = true;
        write_fat_time = date_after_ != INT64_MIN ? next_fat_time((u32)date_after_) : DEFAULT_FAT_TIME;
        result_ = to_result(create(path_));
        if (result_ == IO_OK) {
            file_open = true;
            handle_ = &file;
        }
    }
    if (result_ == IO_OK) {
        UINT written;
        FRESULT result = f_write(&file, data.begin(), (UINT)data.size(), &written);
        result_ = result != FR_OK ? to_result(result) : written != data.size() ? IO_ERROR
                                                                               : IO_OK; // or the card is full
    }
}

MITE_COLD IOResult FileWriter::close()
{
    if (!started_) {
        write({});
    }
    if (handle_ != nullptr) {
        IOResult closed = to_result(f_close(&file));
        result_ = result_ != IO_OK ? result_ : closed;
        handle_ = nullptr;
        file_open = false;
    }
    if (result_ != IO_OK) {
        MITE_LOGE("Couldn't write %s: %s", path_, io_error_text(result_));
    }
    return result_;
}

} // namespace mite

// FatFs's clock
extern "C" MITE_EXPORT MITE_COLD DWORD get_fattime()
{
    return mite::write_fat_time;
}
