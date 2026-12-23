#pragma once
// Result<T>: a value or an Error. Used wherever something can fail for a reason the caller (often
// an AI) should be told about. Errors carry a stable code, a message and an optional hint.
#include <cassert>
#include <optional>
#include <string>
#include <utility>
#include <variant>

namespace bitlody {

struct Error {
    std::string code;      // stable, snake_case: "not_found", "invalid_params", "out_of_range", ...
    std::string message;   // what went wrong, with the offending value
    std::string hint;      // what to do instead (may be empty)
};

inline Error makeError(std::string code, std::string message, std::string hint = {}) {
    return Error{std::move(code), std::move(message), std::move(hint)};
}

template <class T>
class [[nodiscard]] Result {
public:
    Result(T value) : v_(std::in_place_index<0>, std::move(value)) {}
    Result(Error error) : v_(std::in_place_index<1>, std::move(error)) {}

    bool ok() const noexcept { return v_.index() == 0; }
    explicit operator bool() const noexcept { return ok(); }

    T& value() & { assert(ok()); return std::get<0>(v_); }
    const T& value() const& { assert(ok()); return std::get<0>(v_); }
    T&& value() && { assert(ok()); return std::get<0>(std::move(v_)); }
    T& operator*() & { return value(); }
    const T& operator*() const& { return value(); }
    T* operator->() { return &value(); }
    const T* operator->() const { return &value(); }

    const Error& error() const { assert(!ok()); return std::get<1>(v_); }

private:
    std::variant<T, Error> v_;
};

template <>
class [[nodiscard]] Result<void> {
public:
    Result() = default;
    Result(Error error) : e_(std::move(error)) {}
    bool ok() const noexcept { return !e_.has_value(); }
    explicit operator bool() const noexcept { return ok(); }
    const Error& error() const { assert(e_); return *e_; }

private:
    std::optional<Error> e_;
};

}  // namespace bitlody
