#include "nimbus/f2/NetworkPairing.hpp"

#include <utility>

namespace nimbus::f2 {

NetworkPairing::NetworkPairing(NetworkEndpoint first, NetworkEndpoint second)
    : first_(std::move(first)), second_(std::move(second)) {
    if (first_.tenant == second_.tenant) {
        state_ = PairingState::Refused;
        refusalReason_ = "refused: a network cannot be paired with itself (same tenant)";
        return;
    }
    if (first_.cidr.overlaps(second_.cidr)) {
        state_ = PairingState::Refused;
        refusalReason_ = "refused: the two network CIDRs overlap";
        return;
    }
    state_ = PairingState::AwaitingConsent;
}

contracts::Result<void> NetworkPairing::consent(const contracts::TenantId& tenant) {
    if (state_ == PairingState::Refused) {
        return contracts::Error{contracts::ErrorCode::Conflict, refusalReason_};
    }
    if (tenant == first_.tenant) {
        firstConsent_ = true;
    } else if (tenant == second_.tenant) {
        secondConsent_ = true;
    } else {
        return contracts::Error{contracts::ErrorCode::Forbidden,
                                "tenant is not an owner of either network"};
    }
    state_ = (firstConsent_ && secondConsent_) ? PairingState::Active
                                              : PairingState::AwaitingConsent;
    return contracts::Result<void>{};
}

contracts::Result<void> NetworkPairing::withdraw(const contracts::TenantId& tenant) {
    if (state_ == PairingState::Refused) {
        return contracts::Error{contracts::ErrorCode::Conflict, refusalReason_};
    }
    if (tenant == first_.tenant) {
        if (!firstConsent_) {
            return contracts::Error{contracts::ErrorCode::NotFound,
                                    "consent was not given by this tenant"};
        }
        firstConsent_ = false;
    } else if (tenant == second_.tenant) {
        if (!secondConsent_) {
            return contracts::Error{contracts::ErrorCode::NotFound,
                                    "consent was not given by this tenant"};
        }
        secondConsent_ = false;
    } else {
        return contracts::Error{contracts::ErrorCode::Forbidden,
                                "tenant is not an owner of either network"};
    }
    state_ = PairingState::Deactivated;
    return contracts::Result<void>{};
}

bool NetworkPairing::hasConsent(const contracts::TenantId& tenant) const noexcept {
    if (tenant == first_.tenant) return firstConsent_;
    if (tenant == second_.tenant) return secondConsent_;
    return false;
}

}  // namespace nimbus::f2
