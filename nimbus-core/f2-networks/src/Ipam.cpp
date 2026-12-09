#include "nimbus/f2/Ipam.hpp"

#include <cstddef>

namespace nimbus::f2 {
namespace {

[[nodiscard]] contracts::IpAllocation makeAllocation(const IPv4Address& address,
                                                     const contracts::ResourceId& owner,
                                                     contracts::Tick reservedUntil) {
    contracts::IpAllocation allocation;
    allocation.address = address.toString();
    allocation.owner = owner;
    allocation.reservedUntil = reservedUntil;
    allocation.reserved = reservedUntil > 0;
    return allocation;
}

}  // namespace

Ipam::Ipam(Cidr pool) : pool_(pool) {
    // Gateway is the first usable address; network and broadcast are reserved.
    // Only pools of prefix <= 30 have spare addresses between them.
    if (pool_.prefixLength() <= 30) {
        low_ = pool_.network() + 2u;
        high_ = pool_.broadcast() - 1u;
        hasSpace_ = low_ <= high_;
    }
    if (hasSpace_) {
        capacity_ = static_cast<std::uint64_t>(high_ - low_) + 1u;
        hint_ = low_;
    }
}

contracts::Result<contracts::IpAllocation> Ipam::allocate(const contracts::ResourceId& owner,
                                                          contracts::Tick reservedUntil) {
    if (!hasSpace_ || capacity_ == 0) {
        return contracts::Error{contracts::ErrorCode::QuotaExceeded,
                                "IP pool exhausted: " + pool_.toString()};
    }
    if (static_cast<std::uint64_t>(leases_.size()) >= capacity_) {
        return contracts::Error{contracts::ErrorCode::QuotaExceeded,
                                "IP pool exhausted: " + pool_.toString()};
    }
    for (std::uint64_t candidate = hint_; candidate <= high_; ++candidate) {
        const std::uint32_t key = static_cast<std::uint32_t>(candidate);
        if (leases_.find(key) != leases_.end()) continue;
        Lease lease;
        lease.owner = owner;
        lease.reservedUntil = reservedUntil;
        leases_.emplace(key, lease);
        hint_ = candidate + 1;
        return makeAllocation(IPv4Address(key), owner, reservedUntil);
    }
    // Only addresses below the hint may still be free (released after use).
    for (std::uint64_t candidate = low_; candidate < hint_; ++candidate) {
        const std::uint32_t key = static_cast<std::uint32_t>(candidate);
        if (leases_.find(key) != leases_.end()) continue;
        Lease lease;
        lease.owner = owner;
        lease.reservedUntil = reservedUntil;
        leases_.emplace(key, lease);
        hint_ = candidate + 1;
        return makeAllocation(IPv4Address(key), owner, reservedUntil);
    }
    return contracts::Error{contracts::ErrorCode::QuotaExceeded,
                            "IP pool exhausted: " + pool_.toString()};
}

contracts::Result<void> Ipam::release(const IPv4Address& address,
                                      const contracts::ResourceId& owner) {
    const auto it = leases_.find(address.value());
    if (it == leases_.end() || !(it->second.owner == owner)) {
        // Uniform answer: never reveal whether another owner holds the address.
        return contracts::Error{contracts::ErrorCode::NotFound, "IP address is not allocated"};
    }
    leases_.erase(it);
    if (address.value() < hint_) hint_ = address.value();
    return contracts::Result<void>{};
}

std::size_t Ipam::releaseExpired(contracts::Tick now) {
    std::size_t released = 0;
    for (auto it = leases_.begin(); it != leases_.end();) {
        if (it->second.reservedUntil > 0 && it->second.reservedUntil <= now) {
            if (it->first < hint_) hint_ = it->first;
            it = leases_.erase(it);
            ++released;
        } else {
            ++it;
        }
    }
    return released;
}

contracts::Result<void> Ipam::reserve(const IPv4Address& address,
                                      const contracts::ResourceId& owner,
                                      contracts::Tick reservedUntil) {
    if (!hasSpace_ || address.value() < low_ || address.value() > high_) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "address " + address.toString() +
                                    " is outside the allocatable range of " + pool_.toString()};
    }
    if (leases_.find(address.value()) != leases_.end()) {
        return contracts::Error{contracts::ErrorCode::Conflict,
                                "address already allocated: " + address.toString()};
    }
    Lease lease;
    lease.owner = owner;
    lease.reservedUntil = reservedUntil;
    leases_.emplace(address.value(), lease);
    if (address.value() < hint_) hint_ = address.value();
    return contracts::Result<void>{};
}

contracts::Result<contracts::IpAllocation> Ipam::find(const IPv4Address& address) const {
    const auto it = leases_.find(address.value());
    if (it == leases_.end()) {
        return contracts::Error{contracts::ErrorCode::NotFound, "IP address is not allocated"};
    }
    return makeAllocation(address, it->second.owner, it->second.reservedUntil);
}

std::uint64_t Ipam::freeCount() const noexcept {
    return capacity_ - static_cast<std::uint64_t>(leases_.size());
}

}  // namespace nimbus::f2
