#pragma once

#include <base/cast.hpp>
#include <base/math.hpp>
#include <base/span.hpp>
#include <base/stream.hpp>
#include <cstdlib>
#include <cstring>

namespace mite {

class DataBuffer final
{
public:
    DataBuffer() = default;

    DataBuffer(const byte* first, const byte* last)
    {
        assign(first, last);
    }

    explicit DataBuffer(Span<const byte> data)
        : DataBuffer{data.begin(), data.end()}
    {
    }

    DataBuffer(const DataBuffer& other)
        : DataBuffer{other.begin(), other.end()}
    {
    }

    DataBuffer(DataBuffer&& other) noexcept
    {
        *this = move(other);
    }

    ~DataBuffer()
    {
        free(data_);
    }

    DataBuffer& operator=(const DataBuffer& other) noexcept
    {
        if (this == &other) {
            return *this;
        }

        assign(other.begin(), other.end());
        return *this;
    }

    DataBuffer& operator=(DataBuffer&& other) noexcept
    {
        MITE_ASSERT(this != &other);

        free(data_);
        data_ = xmove(other.data_);
        capacity_ = xmove(other.capacity_);
        size_ = xmove(other.size_);
        return *this;
    }

    DataBuffer& operator=(Span<const byte> data)
    {
        assign(data.begin(), data.end());
        return *this;
    }

    /* implicit */ operator Span<const byte>() const
    {
        return Span<const byte>(data_, size_);
    }

    /* implicit */ operator Span<byte>()
    {
        return Span<byte>(data_, size_);
    }

    Span<const byte> span() const
    {
        return *this;
    }

    Span<byte> span()
    {
        return *this;
    }

    const byte* data() const
    {
        return data_;
    }

    byte* data()
    {
        return data_;
    }

    const byte* begin() const
    {
        return data_;
    }

    byte* begin()
    {
        return data_;
    }

    const byte* end() const
    {
        return data_ + size_;
    }

    byte* end()
    {
        return data_ + size_;
    }

    const byte* cbegin() const
    {
        return data_;
    }

    const byte* cend() const
    {
        return data_ + size_;
    }

    size_t capacity() const
    {
        return capacity_;
    }

    size_t size() const
    {
        return size_;
    }

    bool is_empty() const
    {
        return size_ == 0;
    }

    void clear()
    {
        size_ = 0;
    }

    void resize(size_t size)
    {
        // note: new elements are left uninitialized after increasing size!

        if (capacity_ == 0) {
            reserve(size);
        } else {
            ensure_capacity(size);
        }
        size_ = size;
    }

    void assign(const byte* first, const byte* last)
    {
        clear();
        append(first, last);
    }

    void append(const byte* first, const byte* last)
    {
        MITE_ASSERT(first <= last);

        if (first == last) {
            return;
        }
        MITE_ASSERT(first != nullptr);

        size_t count = last - first;
        size_t pos = size_;
        resize(size_ + count);
        memcpy(data_ + pos, first, count);
    }

    void append(Span<const byte> data)
    {
        append(data.begin(), data.end());
    }

    void reserve(size_t capacity)
    {
        MITE_ASSERT(size_ <= capacity_);

        if (capacity <= capacity_) {
            return;
        }

        size_t required_capacity = align_up(capacity, ALLOCATION_GRANULARITY);
        MITE_ASSERT_FATAL(capacity <= required_capacity);
        data_ = as_byte_ptr(realloc(data_, required_capacity));
        MITE_ASSERT_FATAL(data_ != nullptr);
        capacity_ = required_capacity;
    }

private:
    static constexpr size_t ALLOCATION_GRANULARITY = 128;

    void ensure_capacity(size_t capacity)
    {
        if (capacity_ < capacity) {
            reserve(std::bit_ceil(capacity)); // next power of two
        }
    }

    byte* data_ = nullptr;
    size_t capacity_ = 0;
    size_t size_ = 0;
};

//
// operator overloading
//

inline bool operator==(const DataBuffer& l, const DataBuffer& r)
{
    if (l.size() != r.size()) {
        return false;
    }
    if (l.size() == 0) {
        return true;
    }
    return memcmp(l.data(), r.data(), l.size()) == 0;
}

// Appends what's written to a buffer
class BufferWriter final : public Writer
{
public:
    explicit BufferWriter(DataBuffer& buffer)
        : buffer_(buffer)
    {
    }

    void write(Span<const byte> data) override
    {
        buffer_.append(data);
    }

private:
    DataBuffer& buffer_;
};

} // namespace mite
