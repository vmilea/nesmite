#pragma once

#include <base/log.hpp>
#include <cassert>
#include <cstdlib>

namespace mite {

#define MITE_ASSERT(condition) assert(condition)

#define MITE_ASSERT_FATAL(condition)                                    \
    do {                                                                \
        if (!(condition)) {                                             \
            MITE_LOGF("Assertion failed at %s:%d", __FILE__, __LINE__); \
            abort();                                                    \
        }                                                               \
    } while (false)

} // namespace mite
