#pragma once

#include <base/common.hpp>
#include <type_traits>
#include <utility>

namespace mite {

template <typename T>
T&& move(T& value)
{
    static_assert(!std::is_reference_v<T>);
    static_assert(!std::is_const_v<T>);

    return static_cast<T&&>(value);
}

template <typename T>
T xmove(T& value)
{
    static_assert(!std::is_reference_v<T>);
    static_assert(!std::is_const_v<T>);

    T original{move(value)};
    value = {};
    return original;
}

} // namespace mite
