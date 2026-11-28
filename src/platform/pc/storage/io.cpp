#include <platform/common/storage/io.hpp>
#include <base/log.hpp>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace mite {

// errno as an IOResult, IO_ERROR if a failure didn't set it
static IOResult last_error()
{
    return errno == ENOENT ? IO_NOT_FOUND : errno != 0 ? errno
                                                       : IO_ERROR;
}

static IOResult to_result(const std::error_code& error)
{
    return !error ? IO_OK : error == std::errc::no_such_file_or_directory ? IO_NOT_FOUND
        : error.value() > 0                                               ? error.value()
                                                                          : IO_ERROR;
}

const char* io_error_text(IOResult result)
{
    return result == IO_ERROR ? "I/O error" : strerror(result == IO_NOT_FOUND ? ENOENT : result);
}

// the files are read at once
SectorStream::SectorStream() = default;
SectorStream::~SectorStream() = default;

IOResult list_folder(const char* folder, void (*visit)(void* context, const FolderEntry& entry), void* context, bool with_timestamps)
{
    std::error_code error;
    std::filesystem::directory_iterator entries(folder[0] != '\0' ? folder : ".", error);
    if (IOResult result = to_result(error); result != IO_OK) {
        if (result != IO_NOT_FOUND) {
            MITE_LOGE("Couldn't list %s: %s", folder, io_error_text(result));
        }
        return result;
    }
    for (const auto& entry : entries) {
        bool is_folder = entry.is_directory(error);
        if (is_folder || entry.is_regular_file(error)) {
            s64 timestamp = with_timestamps ? entry.last_write_time(error).time_since_epoch().count() : 0;
            uintmax_t size = is_folder ? 0 : entry.file_size(error);
            visit(context, {entry.path().filename().string().c_str(), size <= UINT32_MAX ? (u32)size : 0, is_folder, false, timestamp});
        }
    }
    return IO_OK;
}

IOResult FileReader::open(const char* path)
{
    MITE_ASSERT_FATAL(handle_ == nullptr);
    path_ = path;
    size_ = 0;
    errno = 0;
    auto file = fopen(path, "rb");
    long size = -1;
    if (file != nullptr && fseek(file, 0, SEEK_END) == 0) {
        size = ftell(file);
    }
    if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
        result_ = last_error();
        if (file != nullptr) {
            fclose(file);
        }
        if (result_ != IO_NOT_FOUND) {
            MITE_LOGE("Couldn't open %s: %s", path, io_error_text(result_));
        }
        return result_;
    }
    handle_ = file;
    size_ = (u32)size;
    result_ = IO_OK;
    return IO_OK;
}

void FileReader::read(Span<byte> out)
{
    size_t read = 0;
    if (result_ == IO_OK) {
        errno = 0;
        read = fread(out.begin(), 1, out.size(), static_cast<FILE*>(handle_));
        if (read != out.size()) {
            result_ = last_error();
            MITE_LOGE("Couldn't read %s: %s", path_, io_error_text(result_));
        }
    }
    memset(out.begin() + read, 0, out.size() - read);
}

void FileReader::close()
{
    if (handle_ != nullptr) {
        fclose(static_cast<FILE*>(handle_));
        handle_ = nullptr;
    }
}

FileWriter::~FileWriter()
{
    if (handle_ != nullptr) {
        fclose(static_cast<FILE*>(handle_));
    }
}

void FileWriter::write(Span<const byte> data)
{
    if (!started_) {
        started_ = true;
        std::error_code error;
        if (auto folder = std::filesystem::path(path_).parent_path(); !folder.empty()) {
            std::filesystem::create_directories(folder, error);
        }
        result_ = to_result(error);
        if (result_ == IO_OK) {
            errno = 0;
            handle_ = fopen(path_, "wb");
            result_ = handle_ != nullptr ? IO_OK : last_error();
        }
    }
    if (result_ == IO_OK) {
        errno = 0;
        if (fwrite(data.begin(), 1, data.size(), static_cast<FILE*>(handle_)) != data.size()) {
            result_ = last_error();
        }
    }
}

IOResult FileWriter::close()
{
    if (!started_) {
        write({});
    }
    if (handle_ != nullptr) {
        errno = 0;
        if (fclose(static_cast<FILE*>(handle_)) != 0 && result_ == IO_OK) {
            result_ = last_error();
        }
        handle_ = nullptr;
    }
    if (result_ != IO_OK) {
        MITE_LOGE("Couldn't write %s: %s", path_, io_error_text(result_));
    }
    return result_;
}

} // namespace mite
