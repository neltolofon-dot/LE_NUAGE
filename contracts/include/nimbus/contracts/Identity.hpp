#pragma once

// Nimbus — authenticated identity context (owner: Nel, F5/F7).
// CRITICAL: the tenant ALWAYS comes from AuthContext, never from a client-supplied field.
// A request whose principal lacks a tenant is rejected before any business call.

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct Origin {
    std::string host = "127.0.0.1";
    std::uint16_t port = 0;
    [[nodiscard]] std::string toString() const;
};

enum class AuthenticationLevel : std::int32_t { None = 0, Signed = 1, Mfa = 2, AssumedRole = 3 };

struct AuthContext {
    TenantId tenant;             // authoritative, extracted from verified signature
    UserId actor;
    SessionId session;
    std::set<RoleId> roles;
    std::optional<RoleId> assumedRole;
    AuthenticationLevel level = AuthenticationLevel::None;
    bool mfaVerified = false;
    Origin origin;
    Tick authenticatedAt{};
    Tick expiresAt{};
    std::string requestNonce;

    [[nodiscard]] bool isAuthenticated() const noexcept {
        return tenant.isValid() && actor.isValid() && level != AuthenticationLevel::None;
    }
    [[nodiscard]] bool isExpired(Tick now) const noexcept {
        return now >= expiresAt;
    }
};

struct RoleAssumption {
    RoleId role;
    UserId actor;
    Tick issuedAt{};
    Tick expiresAt{};
    std::string nonce;
    bool revoked = false;
};

struct PermissionBound {
    std::vector<std::string> maxActions;
    Capacity maxResources;
    Money maxSpend = 0;
};

}  // namespace nimbus::contracts
