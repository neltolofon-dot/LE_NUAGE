#pragma once

// Nimbus — F2 private networks: deterministic IP address allocator.
// Owner: EDJROSSE Steve.
//
// Reserved addresses inside a pool (never handed out):
//   * the network address,
//   * the broadcast address,
//   * the first usable address, used as the gateway.
// For prefix <= 30 the allocatable range is therefore [network + 2, broadcast - 1].
// Blocks of prefix 31 or 32 expose no allocatable address.

#include <cstdint>
#include <map>
#include <string>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f2/Cidr.hpp"

namespace nimbus::f2 {

class Ipam {
public:
    explicit Ipam(Cidr pool);

    /// Allocates the lowest free usable address to owner. When reservedUntil is
    /// non-zero the lease expires at that tick and IpAllocation::reserved is set.
    [[nodiscard]] contracts::Result<contracts::IpAllocation> allocate(
        const contracts::ResourceId& owner, contracts::Tick reservedUntil = 0);

    /// Releases an address. The owner must match: an unknown or foreign address
    /// yields NotFound without revealing that another owner holds it.
    [[nodiscard]] contracts::Result<void> release(const IPv4Address& address,
                                                  const contracts::ResourceId& owner);

    /// Drops every expired reservation with reservedUntil <= now; returns count.
    std::size_t releaseExpired(contracts::Tick now);

    /// Registers an address that already exists outside this allocator (used when
    /// reloading persisted allocations). Fails with Conflict when the address is
    /// out of the pool, reserved, or already leased.
    [[nodiscard]] contracts::Result<void> reserve(const IPv4Address& address,
                                                  const contracts::ResourceId& owner,
                                                  contracts::Tick reservedUntil = 0);

    /// Returns the allocation for an address or NotFound when it is not leased.
    [[nodiscard]] contracts::Result<contracts::IpAllocation> find(
        const IPv4Address& address) const;

    [[nodiscard]] std::size_t allocatedCount() const noexcept { return leases_.size(); }
    [[nodiscard]] std::uint64_t freeCount() const noexcept;
    [[nodiscard]] std::uint64_t capacity() const noexcept { return capacity_; }
    [[nodiscard]] const Cidr& pool() const noexcept { return pool_; }

private:
    struct Lease {
        contracts::ResourceId owner;
        contracts::Tick reservedUntil = 0;
    };

    Cidr pool_;
    bool hasSpace_ = false;
    std::uint32_t low_ = 0;
    std::uint32_t high_ = 0;
    std::uint32_t hint_ = 0;  ///< first candidate for the lowest-free scan
    std::uint64_t capacity_ = 0;
    std::map<std::uint32_t, Lease> leases_;
};

}  // namespace nimbus::f2
