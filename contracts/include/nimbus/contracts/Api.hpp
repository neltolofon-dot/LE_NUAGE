#pragma once

// Nimbus — protocol-level value types shared by server, console and Chacal.
// Wire encoding (length prefix, canonical string, limits) is specified in docs/PROTOCOL.md.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct ApiRequest {
    std::string method;       // uppercase, e.g. "GET"
    std::string path;         // begins with '/'
    std::string canonical;    // exact bytes that were signed
    std::string body;         // compact JSON
    std::string keyId;        // public account key identifier, NOT the secret
    std::string signatureHex; // HMAC-SHA256 over canonical string
    Tick timestamp{};
    std::string nonce;
    std::uint32_t idempotencyKey = 0;
};

struct ApiResponse {
    std::uint16_t status = 200;
    ErrorCode code = ErrorCode::Ok;
    std::string body;         // compact JSON; uniform error object on failure
    std::string requestId;
};

/// Client abstraction: console and Chacal use this only. No direct DB or core call.
class IApiClient {
public:
    virtual ~IApiClient() = default;
    [[nodiscard]] virtual Result<ApiResponse> call(const ApiRequest& request) = 0;
    [[nodiscard]] virtual bool isConnected() const noexcept = 0;
};

struct RateLimitState {
    TenantId tenant;
    std::uint32_t tokens = 0;
    Tick replenishedAt{};
};

}  // namespace nimbus::contracts
