#include "nimbus/f2/Cidr.hpp"

#include <cstddef>

namespace nimbus::f2 {
namespace {

constexpr std::uint32_t kFullMask = 0xFFFFFFFFu;

[[nodiscard]] std::uint32_t maskFor(std::uint8_t prefix) noexcept {
    if (prefix == 0) return 0u;
    const std::uint64_t full = kFullMask;
    return static_cast<std::uint32_t>(full << (32u - prefix));
}

[[nodiscard]] bool parseOctet(std::string_view token, std::uint32_t& out) noexcept {
    if (token.empty() || token.size() > 3) return false;
    if (token.size() > 1 && token.front() == '0') return false;  // leading zero / ambiguity
    std::uint32_t value = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') return false;
        value = value * 10u + static_cast<std::uint32_t>(c - '0');
    }
    if (value > 255u) return false;
    out = value;
    return true;
}

[[nodiscard]] bool parsePrefix(std::string_view token, std::uint8_t& out) noexcept {
    if (token.empty() || token.size() > 2) return false;
    if (token.size() > 1 && token.front() == '0') return false;
    std::uint32_t value = 0;
    for (const char c : token) {
        if (c < '0' || c > '9') return false;
        value = value * 10u + static_cast<std::uint32_t>(c - '0');
    }
    if (value > 32u) return false;
    out = static_cast<std::uint8_t>(value);
    return true;
}

}  // namespace

contracts::Result<IPv4Address> IPv4Address::parse(std::string_view text) noexcept {
    if (text.empty()) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument, "empty IPv4 address"};
    }
    std::uint32_t octets[4] = {0, 0, 0, 0};
    std::size_t count = 0;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= text.size(); ++i) {
        if (i == text.size() || text[i] == '.') {
            if (count >= 4) {
                return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                        "too many octets in IPv4 address"};
            }
            if (!parseOctet(text.substr(start, i - start), octets[count])) {
                return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                        "invalid octet in IPv4 address"};
            }
            ++count;
            start = i + 1;
        }
    }
    if (count != 4) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "IPv4 address must have exactly four octets"};
    }
    const std::uint32_t value = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    return IPv4Address(value);
}

std::string IPv4Address::toString() const {
    std::string result;
    result.reserve(15);
    result += std::to_string((value_ >> 24) & 0xFFu);
    result += '.';
    result += std::to_string((value_ >> 16) & 0xFFu);
    result += '.';
    result += std::to_string((value_ >> 8) & 0xFFu);
    result += '.';
    result += std::to_string(value_ & 0xFFu);
    return result;
}

Cidr::Cidr(IPv4Address address, std::uint8_t prefixLength) noexcept
    : address_(address), prefixLength_(prefixLength > 32 ? 32 : prefixLength) {
    network_ = address.value() & maskFor(prefixLength_);
}

contracts::Result<Cidr> Cidr::parse(std::string_view text) noexcept {
    if (text.empty()) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument, "empty CIDR"};
    }
    const std::size_t slash = text.find('/');
    if (slash == std::string_view::npos) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument, "CIDR is missing a prefix"};
    }
    if (text.find('/', slash + 1) != std::string_view::npos) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument, "CIDR has extra '/' characters"};
    }
    const std::string_view addressPart = text.substr(0, slash);
    const std::string_view prefixPart = text.substr(slash + 1);
    if (addressPart.empty() || prefixPart.empty()) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument, "CIDR missing address or prefix"};
    }
    auto address = IPv4Address::parse(addressPart);
    if (!address.isOk()) return address.error();
    std::uint8_t prefix = 0;
    if (!parsePrefix(prefixPart, prefix)) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "CIDR prefix must be 0..32 without leading zeros"};
    }
    return Cidr(address.value(), prefix);
}

std::uint32_t Cidr::broadcast() const noexcept {
    return network_ | ~maskFor(prefixLength_);
}

IPv4Address Cidr::firstUsable() const noexcept {
    if (prefixLength_ >= 31) return IPv4Address(network_);
    return IPv4Address(network_ + 1u);
}

IPv4Address Cidr::lastUsable() const noexcept {
    if (prefixLength_ == 32) return IPv4Address(network_);
    if (prefixLength_ == 31) return IPv4Address(broadcast());
    return IPv4Address(broadcast() - 1u);
}

bool Cidr::contains(const IPv4Address& address) const noexcept {
    return (address.value() & maskFor(prefixLength_)) == network_;
}

bool Cidr::contains(const Cidr& other) const noexcept {
    return other.prefixLength_ >= prefixLength_ && contains(IPv4Address(other.network_));
}

bool Cidr::overlaps(const Cidr& other) const noexcept {
    return contains(other) || other.contains(*this);
}

std::uint64_t Cidr::usableHostCount() const noexcept {
    if (prefixLength_ == 32) return 1;
    if (prefixLength_ == 31) return 2;
    const std::uint64_t hosts = std::uint64_t{1} << (32u - prefixLength_);
    return hosts - 2u;
}

contracts::Result<std::vector<Cidr>> Cidr::subnets(std::uint8_t newPrefix) const {
    if (newPrefix < prefixLength_) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "subnet prefix is shorter than the parent prefix"};
    }
    if (newPrefix > 32) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "subnet prefix must be 0..32"};
    }
    const std::uint64_t count = std::uint64_t{1} << (newPrefix - prefixLength_);
    constexpr std::uint64_t kMaxChildren = 65536;
    if (count > kMaxChildren) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "subnet explosion refused: more than 65536 children requested"};
    }
    const std::uint64_t blockSize = std::uint64_t{1} << (32u - newPrefix);
    std::vector<Cidr> children;
    children.reserve(static_cast<std::size_t>(count));
    for (std::uint64_t i = 0; i < count; ++i) {
        const std::uint32_t childNetwork =
            static_cast<std::uint32_t>(static_cast<std::uint64_t>(network_) + i * blockSize);
        children.emplace_back(IPv4Address(childNetwork), newPrefix);
    }
    return children;
}

std::string Cidr::toString() const {
    return IPv4Address(network_).toString() + "/" + std::to_string(prefixLength_);
}

bool Cidr::operator<(const Cidr& other) const noexcept {
    if (network_ != other.network_) return network_ < other.network_;
    return prefixLength_ < other.prefixLength_;
}

}  // namespace nimbus::f2
