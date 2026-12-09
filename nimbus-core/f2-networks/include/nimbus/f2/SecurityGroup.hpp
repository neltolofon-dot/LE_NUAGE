#pragma once

// Nimbus — F2 private networks: security groups with stateful connections.
// Owner: EDJROSSE Steve.

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f2/Cidr.hpp"

namespace nimbus::f2 {

/// Ordered set of ingress/egress rules plus an implicit stateful connection
/// tracker. Rules are validated on insertion; evaluation is default-deny.
class SecurityGroup {
public:
    SecurityGroup() = default;

    /// Validates and stores a rule: protocol must be tcp/udp/icmp, ports within
    /// 0..65535 with portFrom <= portTo (and both zero for icmp), CIDR valid.
    [[nodiscard]] contracts::Result<void> addRule(const contracts::SecurityGroupRule& rule);

    [[nodiscard]] std::vector<contracts::SecurityGroupRule> rules() const;
    [[nodiscard]] std::size_t ruleCount() const noexcept { return rules_.size(); }

    /// Evaluates a flow. An allowed inbound flow opens a stateful connection so
    /// that its reverse egress flow (same protocol/remote, local port equal to
    /// the inbound destination port) is allowed without an egress rule.
    [[nodiscard]] bool isAllowed(bool ingress, std::string_view protocol, std::uint16_t port,
                                 const IPv4Address& remote, contracts::Tick now);

    /// Drops connections whose expiry is at or before now.
    void expireConnections(contracts::Tick now);

    /// Explicitly closes a connection (e.g. TCP FIN/RST).
    void closeConnection(std::string_view protocol, std::uint16_t localPort,
                         const IPv4Address& remote);

    [[nodiscard]] std::size_t activeConnections(contracts::Tick now) const;

    /// Lifetime of a tracked stateful connection; default 120000 ms.
    void setConnectionTimeout(contracts::Tick durationMs) noexcept;

private:
    struct Rule {
        contracts::SecurityGroupRule spec;
        Cidr cidr;
    };

    struct ConnectionKey {
        std::string protocol;
        std::uint16_t localPort = 0;
        std::uint32_t remote = 0;

        [[nodiscard]] bool operator<(const ConnectionKey& other) const noexcept {
            return std::tie(protocol, localPort, remote) <
                   std::tie(other.protocol, other.localPort, other.remote);
        }
    };

    [[nodiscard]] static bool isKnownProtocol(std::string_view protocol) noexcept;
    [[nodiscard]] static bool ruleMatches(const Rule& rule, bool ingress, std::string_view protocol,
                                          std::uint16_t port, const IPv4Address& remote) noexcept;

    std::vector<Rule> rules_;
    std::map<ConnectionKey, contracts::Tick> connections_;
    contracts::Tick connectionTimeoutMs_ = 120000;
};

}  // namespace nimbus::f2
