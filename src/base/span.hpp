#pragma once

#include <base/assert.hpp>
#include <base/cast.hpp>
#include <base/utility.hpp>
#include <array>
#include <vector>

namespace mite {

template <typename T>
class Span final
{
public:
    using value_type = T;

    Span() = default;

    Span(T* begin, T* end)
        : begin_(begin)
        , end_(end)
    {
        MITE_ASSERT(begin_ <= end_);
        MITE_ASSERT(begin != nullptr || end == nullptr);
        MITE_ASSERT((uintptr_t(end) - uintptr_t(begin)) % sizeof(T) == 0);

        MITE_ASSERT(uintptr_t(begin) % alignof(T) == 0);
    }

    Span(T* data, size_t size)
        : Span(data, data + size)
    {
    }

    template <typename U>
        requires std::is_same_v<T, const U>
    /* implicit */ Span(Span<U> other)
        : Span(other.begin(), other.end())
    {
    }

    /* implicit */ Span(std::initializer_list<T> init)
        : Span(init.begin(), init.end())
    {
        static_assert(std::is_const_v<T>);
    }

    template <size_t N>
    /* implicit */ Span(T (&array)[N])
        : Span(array, N)
    {
    }

    template <size_t N>
    /* implicit */ Span(const std::array<std::remove_const_t<T>, N>& container)
        : Span(container.data(), N)
    {
        // T must be const
    }

    template <size_t N>
    /* implicit */ Span(std::array<std::remove_const_t<T>, N>& container)
        : Span(container.data(), N)
    {
    }

    /* implicit */ Span(const std::vector<std::remove_const_t<T>>& container)
        : Span(container.data(), container.size())
    {
        // T must be const
    }

    /* implicit */ Span(std::vector<std::remove_const_t<T>>& container)
        : Span(container.data(), container.size())
    {
    }

    T* begin() const
    {
        return begin_;
    }

    T* end() const
    {
        return end_;
    }

    const T* cbegin() const
    {
        return begin_;
    }

    const T* cend() const
    {
        return end_;
    }

    T& front() const
    {
        MITE_ASSERT(!is_empty());

        return *begin_;
    }

    T& back() const
    {
        MITE_ASSERT(!is_empty());

        return *(end_ - 1);
    }

    const T& operator[](size_t index) const
    {
        MITE_ASSERT(index < size());

        return begin_[index];
    }

    T& operator[](size_t index)
    {
        MITE_ASSERT(index < size());

        return begin_[index];
    }

    Span sub(size_t pos) const
    {
        MITE_ASSERT(pos <= size());

        return {begin_ + pos, end_};
    }

    Span sub(size_t pos, size_t size) const
    {
        MITE_ASSERT(pos <= this->size());
        MITE_ASSERT(size <= this->size());
        MITE_ASSERT(pos + size <= this->size());

        return {begin_ + pos, begin_ + pos + size};
    }

    size_t size() const
    {
        return end_ - begin_;
    }

    bool is_empty() const
    {
        return begin_ == end_;
    }

private:
    T* begin_ = nullptr;
    T* end_ = nullptr;
};

//
// additional functions
//

template <typename T>
Span<const T> cspan(T* begin, T* end)
{
    return {begin, end};
}

template <typename T>
Span<const T> cspan(T* data, size_t size)
{
    return {data, size};
}

template <typename T>
Span<const T> cspan(Span<T> span)
{
    return {span.cbegin(), span.cend()};
}

template <typename T, size_t N>
Span<const T> cspan(T (&array)[N])
{
    return array;
}

template <typename Container>
auto cspan(const Container& container)
{
    return Span(container.data(), container.size());
}

//
// byte cast
//

inline auto byte_span(const byte* data, size_t size)
{
    return Span<const byte>(data, size);
}

inline auto byte_span(byte* data, size_t size)
{
    return Span<byte>(data, size);
}

inline auto byte_span(const char* data, size_t size)
{
    return Span<const byte>(as_byte_ptr(data), size);
}

inline auto byte_span(char* data, size_t size)
{
    return Span<byte>(as_byte_ptr(data), size);
}

inline auto byte_span(const unsigned char* data, size_t size)
{
    return Span<const byte>(as_byte_ptr(data), size);
}

inline auto byte_span(unsigned char* data, size_t size)
{
    return Span<byte>(as_byte_ptr(data), size);
}

template <typename T>
auto byte_span(Span<T> span)
{
    static_assert(std::is_trivially_copyable_v<T>);

    if constexpr (std::is_const_v<T>) {
        return Span<const byte>(as_byte_ptr(span.begin()), as_byte_ptr(span.end()));
    } else {
        return Span<byte>(as_byte_ptr(span.begin()), as_byte_ptr(span.end()));
    }
}

template <typename T, size_t N>
Span<const byte> byte_span(const T (&array)[N])
{
    return byte_span(Span<const T>(array));
}

template <typename T>
Span<const byte> byte_span(const T& value)
{
    static_assert(std::is_trivially_copyable_v<T>);

    return {as_byte_ptr(&value), sizeof(T)};
}

template <typename T>
    requires(!std::is_const_v<T>)
Span<byte> byte_span(T& value)
{
    static_assert(std::is_trivially_copyable_v<T>);

    return {as_byte_ptr(&value), sizeof(T)};
}

} // namespace mite
