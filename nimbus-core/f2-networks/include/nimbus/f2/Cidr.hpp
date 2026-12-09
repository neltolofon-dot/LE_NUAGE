#pragma once

// Nimbus — F2 private networks: IPv4 addresses and CIDR blocks.
// Owner: EDJROSSE Steve. Pure logic, no system or network calls.
//
// Usable-host convention (documented and tested):
//   * prefix 0..30 : network and broadcast addresses are reserved, so the
//     host count is 2^(32-prefix) - 2, firstUsable() = network + 1 and
//     lastUsable() = broadcast - 1.
//   * prefix 31    : RFC 3021 point-to-point link, both addresses are usable
//     (2 hosts); firstUsable() = network, lastUsable() = broadcast.
//   * prefix 32    : a single-host block, the address itself is usable
//     (1 host); firstUsable() = lastUsable() = network.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Errors.hpp"

namespace nimbus::f2 {

/// A strict IPv4 address stored as a 32-bit host-order value.
class IPv4Address {
public:
    IPv4Address() noexcept = default;
    explicit IPv4Address(std::uint32_t value) noexcept : value_(value) {}

    /// Strict dotted-quad parsing: exactly four octets, digits only, no
    /// leading zeros (except the single digit "0"), each octet 0..255.
    [[nodiscard]] static contracts::Result<IPv4Address> parse(std::string_view text) noexcept;

    [[nodiscard]] std::uint32_t value() const noexcept { return value_; }
    [[nodiscard]] std::string toString() const;

    [[nodiscard]] bool operator==(const IPv4Address& other) const noexcept {
        return value_ == other.value_;
    }
    [[nodiscard]] bool operator!=(const IPv4Address& other) const noexcept {
        return !(*this == other);
    }
    [[nodiscard]] bool operator<(const IPv4Address& other) const noexcept {
        return value_ < other.value_;
    }

private:
    std::uint32_t value_ = 0;
};

/// An IPv4 CIDR block kept in canonical form (network address + prefix).
class Cidr {
public:
    /// Builds a canonical block. A prefix greater than 32 is clamped to 32;
    /// callers that need validation should use parse().
    Cidr(IPv4Address address, std::uint8_t prefixLength) noexcept;

    /// Strict "a.b.c.d/len" parsing; len must be 0..32 without leading zeros.
    [[nodiscard]] static contracts::Result<Cidr> parse(std::string_view text) noexcept;

    [[nodiscard]] std::uint32_t network() const noexcept { return network_; }
    [[nodiscard]] std::uint32_t broadcast() const noexcept;
    [[nodiscard]] IPv4Address firstUsable() const noexcept;
    [[nodiscard]] IPv4Address lastUsable() const noexcept;
    [[nodiscard]] std::uint8_t prefixLength() const noexcept { return prefixLength_; }
    /// The address exactly as supplied to the constructor (before masking).
    [[nodiscard]] IPv4Address address() const noexcept { return address_; }

    [[nodiscard]] bool contains(const IPv4Address& address) const noexcept;
    /// True when this block fully contains the other (nested).
    [[nodiscard]] bool contains(const Cidr& other) const noexcept;
    /// Symmetric overlap test.
    [[nodiscard]] bool overlaps(const Cidr& other) const noexcept;

    [[nodiscard]] std::uint64_t usableHostCount() const noexcept;

    /// Splits into equal child blocks of newPrefix, in ascending order.
    /// Fails when newPrefix < prefixLength(), when newPrefix > 32, or when the
    /// number of children would exceed 65536 (guarded against explosion).
    [[nodiscard]] contracts::Result<std::vector<Cidr>> subnets(std::uint8_t newPrefix) const;

    [[nodiscard]] std::string toString() const;

    [[nodiscard]] bool operator==(const Cidr& other) const noexcept {
        return network_ == other.network_ && prefixLength_ == other.prefixLength_;
    }
    [[nodiscard]] bool operator!=(const Cidr& other) const noexcept { return !(*this == other); }
    [[nodiscard]] bool operator<(const Cidr& other) const noexcept;

private:
    IPv4Address address_{};
    std::uint32_t network_ = 0;
    std::uint8_t prefixLength_ = 0;
};

}  // namespace nimbus::f2
