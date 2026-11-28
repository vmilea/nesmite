#pragma once

#include <base/common.hpp>
#include <type_traits>

namespace mite {

//
// byte ptr cast
//

template <typename T = byte>
[[nodiscard]] T* as_byte_ptr(void* p)
{
    static_assert(std::is_same_v<T, byte> || std::is_same_v<T, char> || std::is_same_v<T, unsigned char>);

    return reinterpret_cast<T*>(p);
}

template <typename T = byte>
[[nodiscard]] const T* as_byte_ptr(const void* p)
{
    static_assert(std::is_same_v<T, byte> || std::is_same_v<T, char> || std::is_same_v<T, unsigned char>);

    return reinterpret_cast<const T*>(p);
}

} // namespace mite
