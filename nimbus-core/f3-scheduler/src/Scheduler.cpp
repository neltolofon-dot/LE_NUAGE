#include "nimbus/f3/Scheduler.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/f3/Constraints.hpp"

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

/// Read-only host view: the real host plus the capacity already simulated by the
/// current recovery pass. It never mutates the host it borrows.
class HostView final : public IHost {
public:
    HostView(const IHost& base, const Capacity& extraUsed) : base_(base), extraUsed_(extraUsed) {}

    [[nodiscard]] const ResourceId& id() const noexcept override { return base_.id(); }
    [[nodiscard]] TenantId tenantId() const noexcept override { return base_.tenantId(); }
    [[nodiscard]] std::optional<ProjectId> projectId() const noexcept override {
        return base_.projectId();
    }
    [[nodiscard]] const ResourceSpec& spec() const noexcept override { return base_.spec(); }
    [[nodiscard]] const ResourceStatus& status() const noexcept override { return base_.status(); }
    [[nodiscard]] const Tags& tags() const noexcept override { return base_.tags(); }
    bool reconcile(const ResourceStatus&) override { return false; }

    [[nodiscard]] Capacity totalCapacity() const noexcept override { return base_.totalCapacity(); }
    [[nodiscard]] Capacity freeCapacity() const noexcept override {
        return clampNonNegative(base_.freeCapacity() - extraUsed_);
    }
    [[nodiscard]] const std::string& zone() const noexcept override { return base_.zone(); }

private:
    static Capacity clampNonNegative(const Capacity& capacity) noexcept {
        return Capacity{std::max<std::int64_t>(0, capacity.cpuMilli),
                        std::max<std::int64_t>(0, capacity.ramMiB),
                        std::max<std::int64_t>(0, capacity.storageMiB)};
    }

    const IHost& base_;
    Capacity extraUsed_;
};

Capacity overlayOf(const std::map<std::string, Capacity>& used, const HostId& host) {
    const auto it = used.find(host.toString());
    return it == used.end() ? Capacity{} : it->second;
}

void addOverlay(std::map<std::string, Capacity>& overlay, const HostId& host,
                const Capacity& delta) {
    overlay[host.toString()] = overlayOf(overlay, host) + delta;
}

void subtractOverlay(std::map<std::string, Capacity>& overlay, const HostId& host,
                     const Capacity& delta) {
    overlay[host.toString()] = overlayOf(overlay, host) - delta;
}

bool fits(const Capacity& available, const Capacity& need) noexcept {
    return available.cpuMilli >= need.cpuMilli && available.ramMiB >= need.ramMiB &&
           available.storageMiB >= need.storageMiB;
}

std::string describeCapacity(const Capacity& capacity) {
    return "cpu " + std::to_string(capacity.cpuMilli) + " mCPU, ram " +
           std::to_string(capacity.ramMiB) + " MiB, stockage " +
           std::to_string(capacity.storageMiB) + " MiB";
}

std::string victimList(const std::vector<ResourceId>& victims) {
    std::string text;
    for (std::size_t i = 0; i < victims.size(); ++i) {
        if (i != 0) text += ", ";
        text += victims[i].toString();
    }
    return text;
}

}  // namespace

Scheduler::Scheduler(const IPlacementStrategy& strategy, const IHostCatalog& catalog,
                     const IBillingEngine* quotas)
    : strategy_(strategy), catalog_(catalog), quotas_(quotas) {}

Result<PlacementDecision> Scheduler::place(const PlacementRequest& request,
                                           const std::vector<IHost*>& hosts) const {
    Overlay overlay;
    return placeWithOverlay(request, hosts, overlay);
}

Result<PlacementDecision> Scheduler::placeWithOverlay(const PlacementRequest& request,
                                                      const std::vector<IHost*>& hosts,
                                                      Overlay& overlay) const {
    if (request.required.isNegative()) {
        return Error(ErrorCode::InvalidArgument, "capacité requise négative");
    }

    std::string quotaNote;
    if (quotas_ != nullptr) {
        const auto quota = quotas_->checkQuota(request.tenant, request.required);
        if (!quota) return Error(quota.error());
        if (quota.value().kind == QuotaDecisionKind::HardLimit) {
            PlacementDecision refused;
            refused.strategy = strategy_.name();
            refused.explanation = "quota du locataire dépassé: " + quota.value().explanation;
            return refused;
        }
        if (quota.value().kind == QuotaDecisionKind::SoftLimit) {
            quotaNote = "; quota souple dépassé: " + quota.value().explanation;
        }
    }

    // Simulated hosts: real capacity minus what this recovery pass already used.
    std::vector<HostView> views;
    views.reserve(hosts.size());
    std::vector<IHost*> viewPtrs;
    viewPtrs.reserve(hosts.size());
    for (IHost* host : hosts) {
        if (host == nullptr) {
            viewPtrs.push_back(nullptr);
            continue;
        }
        views.emplace_back(*host, overlayOf(overlay.used, hostIdOf(*host)));
        viewPtrs.push_back(&views.back());
    }

    PlacementDecision decision = strategy_.decide(request, viewPtrs);
    if (decision.placed) {
        decision.explanation += quotaNote;
        if (decision.host.has_value()) {
            addOverlay(overlay.used, *decision.host, request.required);
        }
        return decision;
    }

    if (!request.allowPreemption) {
        decision.explanation += quotaNote;
        return decision;
    }

    const auto plan = planPreemption(request, hosts, overlay);
    if (!plan.has_value()) {
        decision.explanation +=
            "; préemption: aucune victime de priorité strictement inférieure ne libère "
            "assez de capacité";
        decision.explanation += quotaNote;
        return decision;
    }

    // Apply the preemption to the simulated overlay so a later recovery request
    // does not count the evicted capacity twice, then reserve the request itself.
    subtractOverlay(overlay.used, plan->host, plan->freed);
    addOverlay(overlay.used, plan->host, request.required);
    for (const ResourceId& victim : plan->victims) {
        overlay.evicted.insert(victim.toString());
    }

    PlacementDecision preempted;
    preempted.strategy = decision.strategy;
    preempted.placed = true;
    preempted.host = plan->host;
    preempted.preempted = true;
    preempted.preemptedVictims = plan->victims;
    preempted.explanation = plan->explanation + quotaNote;
    preempted.rejections = std::move(decision.rejections);
    return preempted;
}

std::optional<Scheduler::PreemptionPlan> Scheduler::planPreemption(
    const PlacementRequest& request, const std::vector<IHost*>& hosts,
    const Overlay& overlay) const {
    std::optional<PreemptionPlan> best;

    for (IHost* host : hosts) {
        if (host == nullptr) continue;

        const Eligibility eligibility = evaluateHost(*host, request, &catalog_);
        if (eligibility.code != RejectionCode::None &&
            !isCapacityShortage(eligibility.code)) {
            continue;  // preemption cannot fix state, zone, affinity or anti-affinity
        }

        const HostId hostId = hostIdOf(*host);
        const Capacity free = host->freeCapacity() - overlayOf(overlay.used, hostId);
        if (fits(free, request.required)) continue;  // nothing to preempt

        std::vector<ResourceId> candidates = catalog_.resourcesOn(hostId);
        candidates.erase(std::remove_if(candidates.begin(), candidates.end(),
                                        [&overlay](const ResourceId& resource) {
                                            return overlay.evicted.count(resource.toString()) != 0;
                                        }),
                         candidates.end());
        std::sort(candidates.begin(), candidates.end(),
                  [this](const ResourceId& left, const ResourceId& right) {
                      const std::int32_t leftPriority = catalog_.priorityOf(left);
                      const std::int32_t rightPriority = catalog_.priorityOf(right);
                      if (leftPriority != rightPriority) return leftPriority < rightPriority;
                      return left.toString() < right.toString();
                  });

        Capacity available = free;
        PreemptionPlan plan;
        plan.host = hostId;
        for (const ResourceId& candidate : candidates) {
            if (fits(available, request.required)) break;
            if (catalog_.priorityOf(candidate) >= request.priority) break;  // sorted: rest is too high
            const Capacity reserved = catalog_.capacityOf(candidate);
            if (reserved.isNegative() ||
                (reserved.cpuMilli == 0 && reserved.ramMiB == 0 && reserved.storageMiB == 0)) {
                continue;  // unknown reservation: fail closed
            }
            plan.victims.push_back(candidate);
            plan.freed = plan.freed + reserved;
            available = available + reserved;
        }

        if (plan.victims.empty() || !fits(available, request.required)) continue;

        plan.explanation = "hôte " + hostId.toString() + " choisi par préemption; " +
                           std::to_string(plan.victims.size()) +
                           " ressource(s) de priorité inférieure évincée(s) (" +
                           victimList(plan.victims) + ") libérant " + describeCapacity(plan.freed);

        if (!best.has_value() || plan.victims.size() < best->victims.size()) {
            best = std::move(plan);
        }
    }

    return best;
}

std::vector<ReplacementOutcome> Scheduler::replan(std::vector<PlacementRequest> pending,
                                                  const std::vector<IHost*>& hosts) const {
    std::stable_sort(pending.begin(), pending.end(),
                     [](const PlacementRequest& left, const PlacementRequest& right) {
                         if (left.priority != right.priority) return left.priority > right.priority;
                         return left.resource.toString() < right.resource.toString();
                     });

    Overlay overlay;
    std::vector<ReplacementOutcome> outcomes;
    outcomes.reserve(pending.size());

    for (const PlacementRequest& request : pending) {
        ReplacementOutcome outcome;
        outcome.resource = request.resource;
        outcome.priority = request.priority;

        const auto decision = placeWithOverlay(request, hosts, overlay);
        if (decision.isOk()) {
            outcome.placed = decision.value().placed;
            outcome.host = decision.value().host;
            outcome.preemptedVictims = decision.value().preemptedVictims;
            outcome.explanation = decision.value().explanation;
        } else {
            outcome.placed = false;
            outcome.explanation = "refus: " + decision.error().detail;
        }
        outcomes.push_back(std::move(outcome));
    }

    return outcomes;
}

PlatformUtilization Scheduler::utilization(const std::vector<IHost*>& hosts) const noexcept {
    return f3::utilization(hosts);
}

}  // namespace nimbus::f3
