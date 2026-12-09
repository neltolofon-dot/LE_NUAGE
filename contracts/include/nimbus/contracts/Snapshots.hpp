#pragma once

// Nimbus — immutable DTOs crossing the worker/GUI thread boundary (owner: Nel, F12).
// A snapshot is a value copy. GUI code must never touch a repository or a socket.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Audit.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct ResourceSnapshot {
    ResourceId id;
    TenantId tenant;
    std::optional<ProjectId> project;
    std::optional<HostId> host;
    ResourceKind kind = ResourceKind::VirtualMachine;
    DesiredState desired = DesiredState::Absent;
    ObservedState observed = ObservedState::Unknown;
    std::string name;
    std::string zone;
    std::string image;
    Capacity capacity;
    Tags tags;
    Tick updatedAt{};
};

struct TopologyNodeSnapshot {
    std::string id;
    std::string label;
    std::string zone;
    ResourceKind kind = ResourceKind::Host;
    ObservedState state = ObservedState::Unknown;
    double x = 0.0;
    double y = 0.0;
    bool repairAnimation = false;
};

struct TopologyLinkSnapshot {
    std::string from;
    std::string to;
    std::string label;
    bool degraded = false;
};

struct DashboardMetrics {
    double fillRatio = 0.0;
    double fragmentation = 0.0;
    Money cost = 0;
    std::uint32_t callsPerSecond = 0;
    std::uint32_t activeAlerts = 0;
    PlatformUtilization utilization;
};

struct ConsoleSnapshot {
    Tick at{};
    TenantId focusedTenant;  // console filter, never an authority for data access
    std::vector<ResourceSnapshot> resources;
    std::vector<TopologyNodeSnapshot> nodes;
    std::vector<TopologyLinkSnapshot> links;
    std::vector<Anomaly> alerts;
    DashboardMetrics metrics;
};

class IConsoleFeed {
public:
    virtual ~IConsoleFeed() = default;
    /// Must be cheap: asynchronous producer, GUI consumes a queued signal.
    [[nodiscard]] virtual Result<ConsoleSnapshot> snapshot(const AuthContext& context) const = 0;
};

}  // namespace nimbus::contracts
