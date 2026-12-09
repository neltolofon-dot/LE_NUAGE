#pragma once

// Nimbus — F2 private networks: tenant network pairing.
// Owner: EDJROSSE Steve.
//
// A pairing links two networks owned by two different tenants. It is only
// activated once BOTH owners have given explicit consent, and only when the
// two CIDR blocks do not overlap. Invalid pairings are kept in the Refused
// state with a human-readable refusalReason() instead of throwing.

#include <string>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f2/Cidr.hpp"

namespace nimbus::f2 {

struct NetworkEndpoint {
    contracts::TenantId tenant;
    Cidr cidr;
};

enum class PairingState {
    Refused,
    AwaitingConsent,
    Active,
    Deactivated
};

class NetworkPairing {
public:
    /// Validates the endpoints: same tenant or overlapping CIDRs => Refused.
    NetworkPairing(NetworkEndpoint first, NetworkEndpoint second);

    /// Records explicit consent from one owner. A non-owner gets Forbidden.
    [[nodiscard]] contracts::Result<void> consent(const contracts::TenantId& tenant);

    /// Withdraws a previous consent, immediately deactivating the pairing.
    [[nodiscard]] contracts::Result<void> withdraw(const contracts::TenantId& tenant);

    [[nodiscard]] bool isActive() const noexcept { return state_ == PairingState::Active; }
    [[nodiscard]] PairingState state() const noexcept { return state_; }
    [[nodiscard]] const std::string& refusalReason() const noexcept { return refusalReason_; }

    [[nodiscard]] bool hasConsent(const contracts::TenantId& tenant) const noexcept;
    [[nodiscard]] const NetworkEndpoint& first() const noexcept { return first_; }
    [[nodiscard]] const NetworkEndpoint& second() const noexcept { return second_; }

private:
    NetworkEndpoint first_;
    NetworkEndpoint second_;
    PairingState state_ = PairingState::AwaitingConsent;
    std::string refusalReason_;
    bool firstConsent_ = false;
    bool secondConsent_ = false;
};

}  // namespace nimbus::f2
