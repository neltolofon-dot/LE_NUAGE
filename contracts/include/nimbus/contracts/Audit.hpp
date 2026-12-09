#pragma once

// Nimbus — tamper-evident audit journal (owner: Nel, F9).
// Each entry hashes (seq || timestamp || tenant || actor || method || path || origin ||
// result || policyId || requestHash || previousHash) with HMAC-SHA256 in core.
// Secrets are NEVER stored, not even as a hash of their value.

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct AuditEvent {
    std::uint64_t sequence = 0;
    Tick at{};
    std::optional<TenantId> tenant;
    std::optional<UserId> actor;
    std::string method;
    std::string path;
    Origin origin;
    ErrorCode result = ErrorCode::Ok;
    std::string policyId;
    std::string requestHash;   // SHA-256 of the canonical request, hex
    std::string previousHash;  // hex
    std::string hash;          // HMAC-SHA256 chain value, hex
};

enum class AnomalyKind : std::int32_t {
    Burst,
    Enumeration,
    RepeatedDenials,
    UnusualOrigin,
    ReplayAttempt
};
[[nodiscard]] const char* toString(AnomalyKind kind) noexcept;

struct Anomaly {
    AnomalyKind kind = AnomalyKind::Burst;
    Tick at{};
    std::optional<TenantId> tenant;
    Origin origin;
    std::string detail;
    std::int32_t confidence = 0;
};

struct AuditQuery {
    std::optional<TenantId> tenant;
    Tick from{};
    Tick to = std::numeric_limits<Tick>::max();
    std::size_t limit = 200;
};

class IAuditLog {
public:
    virtual ~IAuditLog() = default;
    /// Appends to the hash chain; a failed append must fail the whole request (fail-closed).
    virtual Result<void> append(const AuditEvent& event) = 0;
    [[nodiscard]] virtual Result<std::vector<AuditEvent>> query(const AuditQuery& query) const = 0;
    [[nodiscard]] virtual Result<std::vector<Anomaly>> anomalies(const TenantId& tenant) const = 0;
    /// Verifies the full chain; returns the 1-based index of the first broken link or 0.
    [[nodiscard]] virtual Result<std::size_t> verifyChain() const = 0;
};

}  // namespace nimbus::contracts
