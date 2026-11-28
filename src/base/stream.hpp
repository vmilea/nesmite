#pragma once

#include <base/span.hpp>
#include <cstring>

namespace mite {

// Where bytes come from and go in pieces, so that they needn't be in memory at once (a file, the host
// link): save states, the settings' text. A failure sticks, for the caller to check at the end, and
// reads give zeros after it.

class Reader
{
public:
    virtual u32 size() const = 0; // of the whole stream

    // the next bytes, never past size()
    virtual void read(Span<byte> out) = 0;

protected:
    ~Reader() = default;
};

class Writer
{
public:
    virtual void write(Span<const byte> data) = 0;

protected:
    ~Writer() = default;
};

class SpanReader final : public Reader
{
public:
    explicit SpanReader(Span<const byte> data)
        : data_(data)
    {
    }

    u32 size() const override
    {
        return (u32)data_.size();
    }

    void read(Span<byte> out) override
    {
        memcpy(out.begin(), data_.begin() + pos_, out.size());
        pos_ += out.size();
    }

private:
    Span<const byte> data_;
    size_t pos_ = 0;
};

} // namespace mite
