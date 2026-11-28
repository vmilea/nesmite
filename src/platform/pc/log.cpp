#include <base/log.hpp>
#include <cstdio>

namespace mite {

void log_output(LogLevel level, const char* line, size_t size)
{
    fwrite(line, 1, size, stderr);
    if (level == LOG_FATAL) {
        fflush(nullptr); // fatal errors are followed by abort(), which doesn't flush
    }
}

} // namespace mite
