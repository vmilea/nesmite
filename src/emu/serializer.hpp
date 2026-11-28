#pragma once

#include <base/common.hpp>
#include <emu/common.hpp>
#include <emu/state_codec.hpp>
#include <type_traits>

namespace mite {

// Values are saved as they are in memory, so they must have no padding: its bytes are indeterminate,
// and without it, fixed-size fields keep the layout the same on every platform.

class Serializer final
{
private:
    StateEncoder& encoder_;

public:
    explicit Serializer(StateEncoder& encoder)
        : encoder_(encoder)
    {
    }

    template <typename T>
    void operator()(const T& value)
    {
        static_assert(std::has_unique_object_representations_v<T>);
        encoder_.write(byte_span(value));
    }

    template <typename T>
    void operator()(const T* values, size_t n)
    {
        static_assert(std::has_unique_object_representations_v<T>);
        encoder_.write({reinterpret_cast<const byte*>(values), n * sizeof(T)});
    }

private:
    MITE_NOT_COPYABLE(Serializer);
};

class Deserializer final
{
private:
    StateDecoder& decoder_;

public:
    explicit Deserializer(StateDecoder& decoder)
        : decoder_(decoder)
    {
    }

    template <typename T>
    void operator()(T& out_value)
    {
        static_assert(std::has_unique_object_representations_v<T>);
        decoder_.read(byte_span(out_value));
    }

    template <typename T>
    void operator()(T* out_values, size_t n)
    {
        static_assert(std::has_unique_object_representations_v<T>);
        decoder_.read({reinterpret_cast<byte*>(out_values), n * sizeof(T)});
    }

private:
    MITE_NOT_COPYABLE(Deserializer);
};

} // namespace mite
