#pragma once

#include <base/assert.hpp>
#include <type_traits>

namespace mite {

template <typename T>
class Result;

//
// Result<void>
//

template <>
class [[nodiscard]] Result<void> final
{
public:
    using value_type = void;

    Result() = default;

    bool has_value() const
    {
        return error_ == nullptr;
    }

    bool has_error() const
    {
        return error_ != nullptr;
    }

    explicit operator bool() const
    {
        return has_value();
    }

    const char* error() const
    {
        MITE_ASSERT(has_error());

        return error_;
    }

private:
    explicit Result(const char* error)
        : error_(error)
    {
    }

    const char* error_ = nullptr;

    friend Result<void> err(const char* error);
};

//
// Result<T>
//

template <typename T>
class [[nodiscard]] Result final
{
    static_assert(std::is_trivially_copyable_v<T>);

public:
    using value_type = T;

    /* implicit */ Result(const T& value)
        : value_(value)
        , has_value_(true)
    {
    }

    /* implicit */ Result(const Result<void>& error)
        : error_(error.error())
        , has_value_(false)
    {
    }

    bool has_value() const
    {
        return has_value_;
    }

    bool has_error() const
    {
        return !has_value_;
    }

    explicit operator bool() const
    {
        return has_value_;
    }

    const T& value() const
    {
        MITE_ASSERT(has_value_);

        return value_;
    }

    T& value()
    {
        MITE_ASSERT(has_value_);

        return value_;
    }

    const char* error() const
    {
        MITE_ASSERT(!has_value_);

        return error_;
    }

private:
    union
    {
        T value_;
        const char* error_;
    };
    bool has_value_;
};

//
// err
//

inline Result<void> err(const char* error)
{
    MITE_ASSERT(error != nullptr);

    return Result<void>{error};
}

template <typename T>
Result<void> err(const Result<T>& result)
{
    return err(result.error());
}

} // namespace mite
