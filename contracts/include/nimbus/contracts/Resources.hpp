#pragma once

// Nimbus — cloud resource model interfaces (owner of real implementations: Steve, F1).
// This header defines the contract only. Test doubles live in TestDoubles.hpp.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct ResourceSpec {
    ResourceKind kind = ResourceKind::VirtualMachine;
    DesiredState desired = DesiredState::Absent;
    std::string name;
    std::string image;
    std::string templateName;
    std::string availabilityZone;
    Capacity requested;
    Tags tags;
    std::optional<HostId> pinnedHost;
    std::vector<ResourceId> affinity;
    std::vector<ResourceId> antiAffinity;
    std::int32_t priority = 0;
};

struct ResourceStatus {
    ObservedState observed = ObservedState::Unknown;
    Tick since{};
    std::string detail;
    std::optional<HostId> placedOn;
    std::vector<StateTransition> history;
};

/// Polymorphic hierarchy #1: every resource is an IResource; concrete families
/// (host, VM, network, volume, deployment) derive from it and override kind().
class IResource {
public:
    virtual ~IResource() = default;
    [[nodiscard]] virtual const ResourceId& id() const noexcept = 0;
    [[nodiscard]] virtual TenantId tenantId() const noexcept = 0;
    [[nodiscard]] virtual std::optional<ProjectId> projectId() const noexcept = 0;
    [[nodiscard]] virtual ResourceKind kind() const noexcept = 0;
    [[nodiscard]] virtual const ResourceSpec& spec() const noexcept = 0;
    [[nodiscard]] virtual const ResourceStatus& status() const noexcept = 0;
    [[nodiscard]] virtual const Tags& tags() const noexcept = 0;
    /// Idempotent reconciliation step; returns true when it changed something.
    virtual bool reconcile(const ResourceStatus& observed) = 0;
};

class IHost : public IResource {
public:
    [[nodiscard]] ResourceKind kind() const noexcept final { return ResourceKind::Host; }
    [[nodiscard]] virtual Capacity totalCapacity() const noexcept = 0;
    [[nodiscard]] virtual Capacity freeCapacity() const noexcept = 0;
    [[nodiscard]] virtual const std::string& zone() const noexcept = 0;
};

class IVirtualMachine : public IResource {
public:
    [[nodiscard]] virtual ResourceKind kind() const noexcept override {
        return isContainer() ? ResourceKind::Container : ResourceKind::VirtualMachine;
    }
    [[nodiscard]] virtual bool isContainer() const noexcept = 0;
    [[nodiscard]] virtual std::string image() const = 0;
};

class INetwork : public IResource {
public:
    [[nodiscard]] ResourceKind kind() const noexcept final { return ResourceKind::Network; }
    [[nodiscard]] virtual std::string cidr() const = 0;
    [[nodiscard]] virtual bool overlaps(const INetwork& other) const = 0;
};

class IVolume : public IResource {
public:
    [[nodiscard]] ResourceKind kind() const noexcept final { return ResourceKind::Volume; }
    [[nodiscard]] virtual Bytes sizeMiB() const noexcept = 0;
};

class IDeployment : public IResource {
public:
    [[nodiscard]] ResourceKind kind() const noexcept final { return ResourceKind::Deployment; }
    [[nodiscard]] virtual std::size_t desiredInstances() const noexcept = 0;
    [[nodiscard]] virtual std::size_t healthyInstances() const noexcept = 0;
};

/// CIDR arithmetic is implemented by Steve (F2); this is the shared description.
struct CidrBlock {
    std::string prefix;  // canonical "a.b.c.d/len", validated before use
    [[nodiscard]] bool operator==(const CidrBlock& other) const noexcept {
        return prefix == other.prefix;
    }
    [[nodiscard]] bool operator!=(const CidrBlock& other) const noexcept {
        return !(*this == other);
    }
};

struct IpAllocation {
    std::string address;
    ResourceId owner;
    Tick reservedUntil{};
    bool reserved = false;
};

struct SecurityGroupRule {
    bool ingress = true;
    std::string protocol;   // "tcp" | "udp" | "icmp"
    std::uint16_t portFrom = 0;
    std::uint16_t portTo = 0;
    std::string cidr;
    /// Stateful: a response to an allowed connection is implicitly allowed.
    bool stateful = true;
};

struct SimulationEvent {
    Tick at{};
    std::string type;       // "host.failed" | "zone.failed" | "link.latency" | ...
    std::string subject;    // identifier or zone name
    std::string detail;     // structured JSON, never a secret
    std::uint64_t sequence = 0;
};

class IEventSink {
public:
    virtual ~IEventSink() = default;
    virtual void publish(const SimulationEvent& event) = 0;
};

}  // namespace nimbus::contracts
