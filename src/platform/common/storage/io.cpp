#include <platform/common/storage/io.hpp>
#include <base/min_max.hpp>

namespace mite {

MITE_COLD IOResult read_file(const char* path, Span<byte> out, u32& out_size)
{
    FileReader file;
    if (IOResult opened = file.open(path); opened != IO_OK) {
        return opened;
    }
    out_size = file.size();
    file.read(out.sub(0, min((size_t)file.size(), out.size())));
    return file.result();
}

MITE_COLD IOResult read_file(const char* path, DataBuffer& out)
{
    FileReader file;
    if (IOResult opened = file.open(path); opened != IO_OK) {
        return opened;
    }
    out.resize(file.size());
    file.read(out.span());
    return file.result();
}

MITE_COLD IOResult write_file(const char* path, Span<const byte> data)
{
    FileWriter file(path);
    file.write(data);
    return file.close();
}

} // namespace mite
