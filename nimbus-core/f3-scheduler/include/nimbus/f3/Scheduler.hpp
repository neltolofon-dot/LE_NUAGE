#pragma once

// Nimbus - F3 scheduler orchestration (owner: Steve, F3).
//
// The strategies decide *where* a request fits. The Scheduler adds the three
// rules that must hold across strategies:
//
//   * quota gate: the tenant quota agreed with IAM/billing (contracts::IBillingEngine
//     ::checkQuota) is consulted before any placement; a hard limit refuses the
//     request, a soft limit places it and says so;
//   * preemption: only when PlacementRequest::allowPreemption is set, and only
//     against placed resources of strictly lower priority. Victims are reported;
//   * recovery ordering: after a failure, pending requests are re-placed by
//     decreasing priority (ties on resource id) against a simulated capacity
//     overlay, so two recovered machines never overbook the same host.
//
// Everything is simulated: no real machine, no network call, no clock read.

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/f3/HostCatalog.hpp"
#include "nimbus/f3/PlatformMetrics.hpp"

namespace nimbus::f3 {

/// Outcome of one request during a recovery pass.
struct ReplacementOutcome {
    contracts::ResourceId resource;
    std::int32_t priority = 0;
    bool placed = false;
    std::optional<contracts::HostId> host;
    /// Resources evicted on this host when the request could only be placed by
    /// preemption (empty otherwise).
    std::vector<contracts::ResourceId> preemptedVictims;
    std::string explanation;
};

class Scheduler final {
public:
    /// @param strategy decision policy, borrowed for the lifetime of the scheduler.
    /// @param catalog  placement registry used for affinity, anti-affinity and
    ///                 preemption victims.
    /// @param quotas   optional quota source (Nel's IBillingEngine); nullptr
    ///                 disables the quota gate.
    Scheduler(const contracts::IPlacementStrategy& strategy, const IHostCatalog& catalog,
              const contracts::IBillingEngine* quotas = nullptr);

    /// Places one request: quota gate, strategy decision, then preemption when the
    /// request allows it and the strategy found no host. The returned decision is
    /// always explained, including every rejection.
    [[nodiscard]] contracts::Result<contracts::PlacementDecision> place(
        const contracts::PlacementRequest& request,
        const std::vector<contracts::IHost*>& hosts) const;

    /// Re-places pending requests after a failure, highest priority first (ties on
    /// resource id). Capacity is simulated cumulatively so the plan is consistent.
    [[nodiscard]] std::vector<ReplacementOutcome> replan(
        std::vector<contracts::PlacementRequest> pending,
        const std::vector<contracts::IHost*>& hosts) const;

    /// Fill ratio and fragmentation of the given fleet.
    [[nodiscard]] contracts::PlatformUtilization utilization(
        const std::vector<contracts::IHost*>& hosts) const noexcept;

    [[nodiscard]] const contracts::IPlacementStrategy& strategy() const noexcept {
        return strategy_;
    }

private:
    /// Capacity consumed by the current recovery pass, plus the resources it has
    /// already evicted: a second preemption must never claim the same victim twice.
    struct Overlay {
        std::map<std::string, contracts::Capacity> used;
        std::set<std::string> evicted;
    };

    /// Chosen preemption: evicted victims and the capacity they release.
    struct PreemptionPlan {
        contracts::HostId host;
        std::vector<contracts::ResourceId> victims;
        contracts::Capacity freed;
        std::string explanation;
    };

    [[nodiscard]] contracts::Result<contracts::PlacementDecision> placeWithOverlay(
        const contracts::PlacementRequest& request, const std::vector<contracts::IHost*>& hosts,
        Overlay& overlay) const;

    /// Finds the cheapest set of strictly lower priority victims that makes room
    /// for the request on one host. Never mutates anything.
    [[nodiscard]] std::optional<PreemptionPlan> planPreemption(
        const contracts::PlacementRequest& request, const std::vector<contracts::IHost*>& hosts,
        const Overlay& overlay) const;

    const contracts::IPlacementStrategy& strategy_;
    const IHostCatalog& catalog_;
    const contracts::IBillingEngine* quotas_;
};

}  // namespace nimbus::f3
