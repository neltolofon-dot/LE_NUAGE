#include "nimbus/contracts/TestDoubles.hpp"

#include <algorithm>
#include <array>
#include <string_view>
#include <utility>

#include "nimbus/contracts/Clock.hpp"

namespace nimbus::contracts {
namespace {

bool matchesPattern(std::string_view pattern, std::string_view value) {
    if (pattern == "*") return true;
    const std::size_t star = pattern.find('*');
    if (star == std::string_view::npos) return pattern == value;
    const auto prefix = pattern.substr(0, star);
    const auto suffix = pattern.substr(star + 1);
    if (value.size() < prefix.size() + suffix.size()) return false;
    return value.substr(0, prefix.size()) == prefix &&
           value.substr(value.size() - suffix.size()) == suffix;
}

std::string weakChainHash(std::string_view previous, std::uint64_t sequence) {
    // TEST ONLY — the real HMAC-SHA256 chain lives in nimbus-core.
    return std::to_string(sequence) + ":" + std::to_string(seedFromLabel(previous));
}

}  // namespace

FakeFixtureTenants makeFakeFixture(IIdGenerator& ids, std::vector<ResourceSnapshot>& out,
                                   ISimClock& clock) {
    FakeFixtureTenants fixture;
    fixture.alpha = makeId<TenantId>(ids);
    fixture.beta = makeId<TenantId>(ids);
    fixture.chacal = makeId<TenantId>(ids);
    const ProjectId project = makeId<ProjectId>(ids);

    const auto add = [&](const TenantId& tenant, ResourceKind kind, std::string name,
                         std::string zone, Capacity capacity, ObservedState observed) {
        ResourceSnapshot r;
        r.id = makeId<ResourceId>(ids);
        r.tenant = tenant;
        r.project = project;
        r.kind = kind;
        r.name = std::move(name);
        r.zone = std::move(zone);
        r.capacity = capacity;
        r.desired = DesiredState::Running;
        r.observed = observed;
        r.updatedAt = clock.now();
        out.push_back(std::move(r));
    };

    add(fixture.alpha, ResourceKind::Host, "h-alfa-1", "zone-a", {8000, 16384, 512000},
        ObservedState::Running);
    add(fixture.alpha, ResourceKind::VirtualMachine, "vm-web-1", "zone-a", {2000, 4096, 20000},
        ObservedState::Running);
    add(fixture.alpha, ResourceKind::Network, "net-alfa", "zone-a", {}, ObservedState::Running);
    add(fixture.alpha, ResourceKind::Volume, "vol-alfa", "zone-a", {0, 0, 50000},
        ObservedState::Running);
    add(fixture.beta, ResourceKind::Host, "h-beta-1", "zone-b", {8000, 16384, 512000},
        ObservedState::Running);
    add(fixture.beta, ResourceKind::VirtualMachine, "vm-api-1", "zone-b", {4000, 8192, 40000},
        ObservedState::Degraded);
    add(fixture.beta, ResourceKind::Network, "net-beta", "zone-b", {}, ObservedState::Running);
    add(fixture.chacal, ResourceKind::VirtualMachine, "vm-chacal", "zone-c", {1000, 1024, 10000},
        ObservedState::Running);
    return fixture;
}

FakeCloudEngine::FakeCloudEngine(std::uint64_t seed)
    : clock_(0), ids_(seed) {
    fixture_ = makeFakeFixture(ids_, resources_, clock_);
}

Result<std::vector<ResourceSnapshot>> FakeCloudEngine::listResources(
    const AuthContext& context, const ResourceFilter& filter) const {
    if (!context.isAuthenticated()) return Error{ErrorCode::Unauthenticated, "no context"};
    std::vector<ResourceSnapshot> out;
    for (const auto& r : resources_) {
        // Tenant filter is applied BEFORE any other filtering: isolation by construction.
        if (r.tenant != context.tenant) continue;
        if (filter.kind && r.kind != *filter.kind) continue;
        if (filter.desired && r.desired != *filter.desired) continue;
        if (filter.observed && r.observed != *filter.observed) continue;
        if (filter.project && r.project != *filter.project) continue;
        bool tagsMatch = true;
        for (const auto& [key, value] : filter.tags) {
            const auto it = r.tags.find(key);
            if (it == r.tags.end() || it->second != value) {
                tagsMatch = false;
                break;
            }
        }
        if (!tagsMatch) continue;
        out.push_back(r);
        if (out.size() >= filter.limit) break;
    }
    return out;
}

Result<ResourceSnapshot> FakeCloudEngine::getResource(const AuthContext& context,
                                                      const ResourceId& id) const {
    if (!context.isAuthenticated()) return Error{ErrorCode::Unauthenticated, "no context"};
    for (const auto& r : resources_) {
        if (r.id == id && r.tenant == context.tenant) return r;
    }
    // Foreign tenant and missing id are indistinguishable on purpose (S3).
    return Error{ErrorCode::NotFound, "resource unavailable"};
}

Result<ResourceId> FakeCloudEngine::createResource(const AuthContext& context,
                                                   const ResourceSpec& spec,
                                                   const std::string& idempotencyKey) {
    if (!context.isAuthenticated()) return Error{ErrorCode::Unauthenticated, "no context"};
    if (!idempotencyKey.empty()) {
        const auto it = idempotency_.find(idempotencyKey);
        if (it != idempotency_.end()) return it->second;
    }
    ResourceSnapshot r;
    r.id = makeId<ResourceId>(ids_);
    r.tenant = context.tenant;
    r.project = std::nullopt;  // AuthContext carries tenant authority, not a project claim
    r.kind = spec.kind;
    r.name = spec.name;
    r.zone = spec.availabilityZone;
    r.image = spec.image;
    r.capacity = spec.requested;
    r.tags = spec.tags;
    r.desired = spec.desired;
    r.observed = ObservedState::Pending;
    r.updatedAt = clock_.now();
    resources_.push_back(r);
    if (!idempotencyKey.empty()) idempotency_[idempotencyKey] = r.id;
    return r.id;
}

Result<void> FakeCloudEngine::setDesiredState(const AuthContext& context, const ResourceId& id,
                                              DesiredState desired) {
    auto current = getResource(context, id);
    if (!current) return current.error();
    for (auto& r : resources_) {
        if (r.id == id && r.tenant == context.tenant) {
            r.desired = desired;
            r.updatedAt = clock_.now();
            return Result<void>{};
        }
    }
    return Error{ErrorCode::NotFound, "resource unavailable"};
}

Result<PlacementDecision> FakeCloudEngine::previewPlacement(const AuthContext& context,
                                                            const PlacementRequest& request) const {
    if (!context.isAuthenticated()) return Error{ErrorCode::Unauthenticated, "no context"};
    PlacementDecision decision;
    decision.strategy = "fake-first-fit";
    for (const auto& r : resources_) {
        if (r.tenant != context.tenant || r.kind != ResourceKind::Host) continue;
        if (r.capacity.fitsWithin(request.required)) {
            decision.placed = true;
            decision.host = HostId::fromString(r.id.toString());  // deterministic fake value
            decision.explanation = "fake host has enough capacity (test double only)";
            return decision;
        }
        decision.rejections.push_back(
            {HostId::fromString(r.id.toString()), "fake host: capacité insuffisante"});
    }
    decision.explanation = "aucun hôte factice ne peut accueillir la machine (test double)";
    return decision;
}

Result<ConsoleSnapshot> FakeCloudEngine::snapshot(const AuthContext& context) const {
    auto list = listResources(context, ResourceFilter{});
    if (!list) return list.error();
    ConsoleSnapshot snapshot;
    snapshot.at = clock_.now();
    snapshot.focusedTenant = context.tenant;
    snapshot.resources = std::move(list.value());
    for (const auto& r : snapshot.resources) {
        if (r.kind != ResourceKind::Host && r.kind != ResourceKind::VirtualMachine) continue;
        TopologyNodeSnapshot node;
        node.id = r.id.toString();
        node.label = r.name;
        node.zone = r.zone;
        node.kind = r.kind;
        node.state = r.observed;
        node.x = static_cast<double>(node.label.size()) * 12.0;
        node.y = node.zone == "zone-b" ? 120.0 : 40.0;
        snapshot.nodes.push_back(std::move(node));
    }
    return snapshot;
}

Result<PlatformUtilization> FakeCloudEngine::utilization(const AuthContext& context) const {
    auto list = listResources(context, ResourceFilter{});
    if (!list) return list.error();
    PlatformUtilization usage;
    for (const auto& r : list.value()) {
        if (r.kind == ResourceKind::Host) usage.total = usage.total + r.capacity;
        if (r.kind == ResourceKind::VirtualMachine) usage.allocated = usage.allocated + r.capacity;
    }
    if (usage.total.cpuMilli > 0) {
        usage.fillRatio = static_cast<double>(usage.allocated.cpuMilli) /
                          static_cast<double>(usage.total.cpuMilli);
    }
    return usage;
}

void FakeCloudEngine::inject(const SimulationEvent& event) {
    auto copy = event;
    copy.at = clock_.now();
    copy.sequence = injectedEvents_.size() + 1;
    injectedEvents_.push_back(std::move(copy));
}

Decision FakePolicyEngine::evaluate(const AccessRequest& request) const {
    // Explicit deny first, then explicit allow, then implicit deny.
    Decision decision;
    for (const auto& doc : documents) {
        if (doc.tenant != request.context.tenant) continue;
        for (const auto& statement : doc.statements) {
            bool actionMatches = false;
            for (const auto& action : statement.actions) {
                if (matchesPattern(action, request.action)) actionMatches = true;
            }
            if (!actionMatches) continue;
            decision.evaluatedStatements.push_back(doc.id.toString() + ":" + statement.sid);
            if (statement.effect == Effect::Deny) {
                decision.allowed = false;
                decision.effect = Effect::Deny;
                decision.reason = "explicit deny by policy " + doc.id.toString();
                decision.policyId = doc.id.toString();
                return decision;
            }
            decision.allowed = true;
            decision.effect = Effect::Allow;
            decision.policyId = doc.id.toString();
            decision.reason = "explicit allow by policy " + doc.id.toString();
        }
    }
    if (decision.allowed) return decision;
    decision.reason = "implicit deny (no matching allow)";
    return decision;
}

Result<void> FakeAuditLog::append(const AuditEvent& event) {
    auto copy = event;
    copy.sequence = entries_.size() + 1;
    copy.previousHash = entries_.empty() ? "0" : entries_.back().hash;
    copy.hash = weakChainHash(copy.previousHash, copy.sequence);
    entries_.push_back(std::move(copy));
    return Result<void>{};
}

Result<std::vector<AuditEvent>> FakeAuditLog::query(const AuditQuery& q) const {
    std::vector<AuditEvent> out;
    for (const auto& entry : entries_) {
        if (q.tenant && entry.tenant != *q.tenant) continue;
        if (entry.at < q.from || entry.at > q.to) continue;
        out.push_back(entry);
        if (out.size() >= q.limit) break;
    }
    return out;
}

}  // namespace nimbus::contracts
