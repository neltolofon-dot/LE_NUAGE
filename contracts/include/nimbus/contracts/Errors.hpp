#pragma once

// Nimbus — stable error taxonomy and Result<T>.
// Error codes are part of the wire protocol: never renumber them.
// Public messages must be uniform (S3): a missing resource and a resource owned by
// another tenant produce exactly the same externally visible answer.

#include <cstdint>
#include <exception>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>

namespace nimbus::contracts {

enum class ErrorCode : std::int32_t {
    Ok = 0,
    InvalidArgument = 1,
    Unauthenticated = 2,
    Forbidden = 3,
    NotFound = 4,
    Conflict = 5,
    AlreadyExists = 6,
    RateLimited = 7,
    QuotaExceeded = 8,
    ReplayDetected = 9,
    SignatureInvalid = 10,
    Expired = 11,
    ValidationFailed = 12,
    PreconditionFailed = 13,
    StorageFailure = 14,
    Unavailable = 15,
    Internal = 16
};

[[nodiscard]] const char* toString(ErrorCode code) noexcept;
[[nodiscard]] ErrorCode errorCodeFromString(std::string_view name) noexcept;

struct Error {
    ErrorCode code = ErrorCode::Internal;
    std::string detail;  // internal only, never sent over the wire or logged verbatim to the client

    Error() = default;
    Error(ErrorCode c, std::string d) : code(c), detail(std::move(d)) {}
};

/// Stable, non-revealing message returned to clients and written to the audit journal.
[[nodiscard]] std::string publicMessage(ErrorCode code) noexcept;

template <class T>
class Result {
public:
    Result(T value) : value_(std::move(value)) {}  // NOLINT(google-explicit-constructor)
    Result(Error error) : value_(std::move(error)) {}

    [[nodiscard]] bool isOk() const noexcept { return std::holds_alternative<T>(value_); }
    [[nodiscard]] explicit operator bool() const noexcept { return isOk(); }

    [[nodiscard]] T& value() { return std::get<T>(value_); }
    [[nodiscard]] const T& value() const { return std::get<T>(value_); }
    [[nodiscard]] T&& take() && { return std::get<T>(std::move(value_)); }

    [[nodiscard]] Error& error() { return std::get<Error>(value_); }
    [[nodiscard]] const Error& error() const { return std::get<Error>(value_); }

    [[nodiscard]] ErrorCode code() const noexcept {
        return isOk() ? ErrorCode::Ok : std::get<Error>(value_).code;
    }

    template <class Fn>
    [[nodiscard]] auto map(Fn&& fn) const -> Result<decltype(fn(value()))> {
        if (!isOk()) return std::get<Error>(value_);
        return fn(value());
    }

private:
    std::variant<T, Error> value_;
};

template <>
class Result<void> {
public:
    Result() = default;
    Result(Error error) : error_(std::move(error)) {}

    [[nodiscard]] bool isOk() const noexcept { return !error_.has_value(); }
    [[nodiscard]] explicit operator bool() const noexcept { return isOk(); }
    [[nodiscard]] const Error& error() const { return *error_; }
    [[nodiscard]] ErrorCode code() const noexcept {
        return error_ ? error_->code : ErrorCode::Ok;
    }

private:
    std::optional<Error> error_;
};

/// Polymorphic hierarchy #2: project exceptions. Never swallow silently.
class NimbusException : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
    [[nodiscard]] virtual ErrorCode code() const noexcept = 0;
    ~NimbusException() override = default;
};

class ValidationException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::ValidationFailed; }
};
class AuthenticationException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::Unauthenticated; }
};
class AuthorizationException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::Forbidden; }
};
class NotFoundException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::NotFound; }
};
class StorageException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::StorageFailure; }
};
class InternalException final : public NimbusException {
public:
    using NimbusException::NimbusException;
    [[nodiscard]] ErrorCode code() const noexcept override { return ErrorCode::Internal; }
};

/// Convert an exception into a uniform Result error code.
[[nodiscard]] ErrorCode codeOf(const std::exception& e) noexcept;

}  // namespace nimbus::contracts
