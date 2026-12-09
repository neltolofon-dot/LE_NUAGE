#include "nimbus/f2/SecurityGroup.hpp"

namespace nimbus::f2 {

bool SecurityGroup::isKnownProtocol(std::string_view protocol) noexcept {
    return protocol == "tcp" || protocol == "udp" || protocol == "icmp";
}

contracts::Result<void> SecurityGroup::addRule(const contracts::SecurityGroupRule& rule) {
    if (!isKnownProtocol(rule.protocol)) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "security group protocol must be tcp, udp or icmp"};
    }
    auto cidr = Cidr::parse(rule.cidr);
    if (!cidr.isOk()) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "security group rule has an invalid CIDR: " + rule.cidr};
    }
    if (rule.protocol == "icmp") {
        if (rule.portFrom != 0 || rule.portTo != 0) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "icmp rules must not specify ports"};
        }
    } else if (rule.portFrom > rule.portTo) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "security group rule has portFrom greater than portTo"};
    }
    rules_.push_back(Rule{rule, cidr.value()});
    return contracts::Result<void>{};
}

std::vector<contracts::SecurityGroupRule> SecurityGroup::rules() const {
    std::vector<contracts::SecurityGroupRule> result;
    result.reserve(rules_.size());
    for (const auto& rule : rules_) result.push_back(rule.spec);
    return result;
}

bool SecurityGroup::ruleMatches(const Rule& rule, bool ingress, std::string_view protocol,
                                std::uint16_t port, const IPv4Address& remote) noexcept {
    if (rule.spec.ingress != ingress) return false;
    if (rule.spec.protocol != protocol) return false;
    if (!rule.cidr.contains(remote)) return false;
    if (rule.spec.protocol == "icmp") return true;
    return port >= rule.spec.portFrom && port <= rule.spec.portTo;
}

bool SecurityGroup::isAllowed(bool ingress, std::string_view protocol, std::uint16_t port,
                              const IPv4Address& remote, contracts::Tick now) {
    if (!isKnownProtocol(protocol)) return false;

    if (!ingress) {
        const ConnectionKey key{std::string(protocol), port, remote.value()};
        const auto it = connections_.find(key);
        if (it != connections_.end() && it->second > now) {
            return true;
        }
    }

    for (const auto& rule : rules_) {
        if (!ruleMatches(rule, ingress, protocol, port, remote)) continue;
        if (ingress && rule.spec.stateful) {
            ConnectionKey key{std::string(protocol), port, remote.value()};
            connections_[key] = now + connectionTimeoutMs_;
        }
        return true;
    }
    return false;
}

void SecurityGroup::expireConnections(contracts::Tick now) {
    for (auto it = connections_.begin(); it != connections_.end();) {
        if (it->second <= now) {
            it = connections_.erase(it);
        } else {
            ++it;
        }
    }
}

void SecurityGroup::closeConnection(std::string_view protocol, std::uint16_t localPort,
                                    const IPv4Address& remote) {
    const ConnectionKey key{std::string(protocol), localPort, remote.value()};
    connections_.erase(key);
}

std::size_t SecurityGroup::activeConnections(contracts::Tick now) const {
    std::size_t count = 0;
    for (const auto& entry : connections_) {
        if (entry.second > now) ++count;
    }
    return count;
}

void SecurityGroup::setConnectionTimeout(contracts::Tick durationMs) noexcept {
    connectionTimeoutMs_ = durationMs > 0 ? durationMs : 1;
}

}  // namespace nimbus::f2
