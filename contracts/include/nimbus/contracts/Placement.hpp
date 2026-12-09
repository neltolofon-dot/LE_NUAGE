#pragma once

// Nimbus — placement decisions and interchangeable strategies (owner: Steve, F3).

#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct PlacementRequest {
    TenantId tenant;
    ProjectId project;
    ResourceId resource;
    Capacity required;
    std::string preferredZone;
    std::vector<ResourceId> affinity;
    std::vector<ResourceId> antiAffinity;
    std::int32_t priority = 0;
    bool allowPreemption = false;
    Tick at{};
};

struct Rejection {
    HostId host;
    std::string reason;  // e.g. "host H: mémoire insuffisante (requested 4096 MiB > free 2048 MiB)"
};

struct PlacementDecision {
    bool placed = false;
    std::optional<HostId> host;
    std::string strategy;               // "first-fit" | "weighted-score"
    std::string explanation;            // always populated, even on refusal
    std::vector<Rejection> rejections;  // ordered, for explicability
    bool preempted = false;
    std::vector<ResourceId> preemptedVictims;
};

/// Strategy hierarchy (second concrete polymorphic family in the scheduler).
class IPlacementStrategy {
public:
    virtual ~IPlacementStrategy() = default;
    [[nodiscard]] virtual std::string name() const noexcept = 0;
    [[nodiscard]] virtual PlacementDecision decide(const PlacementRequest& request,
                                                   const std::vector<IHost*>& hosts) const = 0;
};

struct PlatformUtilization {
    Capacity total;
    Capacity allocated;
    double fillRatio = 0.0;       // display only, never used for money
    double fragmentation = 0.0;   // 0..1
};

}  // namespace nimbus::contracts
