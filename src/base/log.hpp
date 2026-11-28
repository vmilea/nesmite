#pragma once

#include <base/common.hpp>

namespace mite {

enum LogLevel : u8
{
    LOG_DEBUG,
    LOG_INFO,
    LOG_WARNING,
    LOG_ERROR,
    LOG_FATAL,
};

// writes a formatted line, newline included (provided by the platform)
void log_output(LogLevel level, const char* line, size_t size);

namespace detail {

MITE_MAPPER_API void log_impl(LogLevel level, const char* format, ...);

}

} // namespace mite

#ifndef MITE_MIN_LOG_LEVEL
#define MITE_MIN_LOG_LEVEL LOG_INFO
#endif

// The format is kept with the cold code, as logs are rare
#define MITE_FILTERED_LOG(level, format, ...)                                              \
    do {                                                                                   \
        if constexpr (mite::LogLevel::MITE_MIN_LOG_LEVEL <= mite::LogLevel::level) {       \
            static const char mite_log_format[] MITE_COLD_RODATA = format;                 \
            mite::detail::log_impl(mite::LogLevel::level, mite_log_format, ##__VA_ARGS__); \
        }                                                                                  \
    } while (false)

#define MITE_LOGD(format, ...) MITE_FILTERED_LOG(LOG_DEBUG, format, ##__VA_ARGS__)
#define MITE_LOGI(format, ...) MITE_FILTERED_LOG(LOG_INFO, format, ##__VA_ARGS__)
#define MITE_LOGW(format, ...) MITE_FILTERED_LOG(LOG_WARNING, format, ##__VA_ARGS__)
#define MITE_LOGE(format, ...) MITE_FILTERED_LOG(LOG_ERROR, format, ##__VA_ARGS__)
#define MITE_LOGF(format, ...) MITE_FILTERED_LOG(LOG_FATAL, format, ##__VA_ARGS__)
