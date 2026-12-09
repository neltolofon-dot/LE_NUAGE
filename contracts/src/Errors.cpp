#include "nimbus/contracts/Errors.hpp"

#include <string_view>

namespace nimbus::contracts {

const char* toString(ErrorCode code) noexcept {
    switch (code) {
        case ErrorCode::Ok: return "OK";
        case ErrorCode::InvalidArgument: return "INVALID_ARGUMENT";
        case ErrorCode::Unauthenticated: return "UNAUTHENTICATED";
        case ErrorCode::Forbidden: return "FORBIDDEN";
        case ErrorCode::NotFound: return "NOT_FOUND";
        case ErrorCode::Conflict: return "CONFLICT";
        case ErrorCode::AlreadyExists: return "ALREADY_EXISTS";
        case ErrorCode::RateLimited: return "RATE_LIMITED";
        case ErrorCode::QuotaExceeded: return "QUOTA_EXCEEDED";
        case ErrorCode::ReplayDetected: return "REPLAY_DETECTED";
        case ErrorCode::SignatureInvalid: return "SIGNATURE_INVALID";
        case ErrorCode::Expired: return "EXPIRED";
        case ErrorCode::ValidationFailed: return "VALIDATION_FAILED";
        case ErrorCode::PreconditionFailed: return "PRECONDITION_FAILED";
        case ErrorCode::StorageFailure: return "STORAGE_FAILURE";
        case ErrorCode::Unavailable: return "UNAVAILABLE";
        case ErrorCode::Internal: return "INTERNAL";
    }
    return "INTERNAL";
}

ErrorCode errorCodeFromString(std::string_view name) noexcept {
#define NIMBUS_CODE(x) if (name == toString(ErrorCode::x)) return ErrorCode::x
    NIMBUS_CODE(Ok);
    NIMBUS_CODE(InvalidArgument);
    NIMBUS_CODE(Unauthenticated);
    NIMBUS_CODE(Forbidden);
    NIMBUS_CODE(NotFound);
    NIMBUS_CODE(Conflict);
    NIMBUS_CODE(AlreadyExists);
    NIMBUS_CODE(RateLimited);
    NIMBUS_CODE(QuotaExceeded);
    NIMBUS_CODE(ReplayDetected);
    NIMBUS_CODE(SignatureInvalid);
    NIMBUS_CODE(Expired);
    NIMBUS_CODE(ValidationFailed);
    NIMBUS_CODE(PreconditionFailed);
    NIMBUS_CODE(StorageFailure);
    NIMBUS_CODE(Unavailable);
    NIMBUS_CODE(Internal);
#undef NIMBUS_CODE
    return ErrorCode::Internal;
}

std::string publicMessage(ErrorCode code) noexcept {
    // Uniform messages: they must not disclose whether a resource exists or belongs
    // to another tenant, nor why exactly authentication failed (PDF F7 / S3).
    switch (code) {
        case ErrorCode::Ok: return "OK";
        case ErrorCode::InvalidArgument:
        case ErrorCode::ValidationFailed:
        case ErrorCode::PreconditionFailed: return "Invalid request.";
        case ErrorCode::Unauthenticated:
        case ErrorCode::SignatureInvalid:
        case ErrorCode::ReplayDetected:
        case ErrorCode::Expired: return "Request rejected.";
        case ErrorCode::Forbidden: return "Access denied.";
        case ErrorCode::NotFound: return "Resource not found.";
        case ErrorCode::Conflict:
        case ErrorCode::AlreadyExists: return "Conflict.";
        case ErrorCode::RateLimited: return "Too many requests.";
        case ErrorCode::QuotaExceeded: return "Quota exceeded.";
        case ErrorCode::StorageFailure:
        case ErrorCode::Unavailable:
        case ErrorCode::Internal: return "Service unavailable.";
    }
    return "Service unavailable.";
}

ErrorCode codeOf(const std::exception& e) noexcept {
    if (const auto* nimbus = dynamic_cast<const NimbusException*>(&e)) {
        return nimbus->code();
    }
    return ErrorCode::Internal;
}

}  // namespace nimbus::contracts
