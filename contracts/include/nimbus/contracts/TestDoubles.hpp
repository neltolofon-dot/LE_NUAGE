#pragma once

// Nimbus — deterministic test doubles. TEST-ONLY. Never claim these prove the real engine.
// Enough fixture data for Nel to build the API and the console before Steve's engine exists.

#include <cstdint>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "nimbus/contracts/Audit.hpp"
#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Engine.hpp"
#include "nimbus/contracts/Policy.hpp"

namespace nimbus::contracts {

struct FakeFixtureTenants {
    TenantId alpha;
    TenantId beta;
    TenantId chacal;
};

/// Builds the same tenants, ids and resources for a given seed.
FakeFixtureTenants makeFakeFixture(IIdGenerator& ids, std::vector<ResourceSnapshot>& out,
                                   ISimClock& clock);

class FakeCloudEngine final : public ICloudEngine {
public:
    explicit FakeCloudEngine(std::uint64_t seed = 0xC0FFEEULL);

    [[nodiscard]] Result<std::vector<ResourceSnapshot>> listResources(
        const AuthContext& context, const ResourceFilter& filter) const override;
    [[nodiscard]] Result<ResourceSnapshot> getResource(
        const AuthContext& context, const ResourceId& id) const override;
    [[nodiscard]] Result<ResourceId> createResource(
        const AuthContext& context, const ResourceSpec& spec,
        const std::string& idempotencyKey) override;
    [[nodiscard]] Result<void> setDesiredState(
        const AuthContext& context, const ResourceId& id, DesiredState desired) override;
    [[nodiscard]] Result<PlacementDecision> previewPlacement(
        const AuthContext& context, const PlacementRequest& request) const override;
    [[nodiscard]] Result<ConsoleSnapshot> snapshot(const AuthContext& context) const override;
    [[nodiscard]] Result<PlatformUtilization> utilization(const AuthContext& context) const override;
    void inject(const SimulationEvent& event) override;
    [[nodiscard]] ISimClock& clock() noexcept override { return clock_; }

    [[nodiscard]] const FakeFixtureTenants& fixture() const noexcept { return fixture_; }
    [[nodiscard]] const std::vector<SimulationEvent>& injectedEvents() const noexcept {
        return injectedEvents_;
    }

private:
    ManualSimClock clock_;
    SeededIdGenerator ids_;
    FakeFixtureTenants fixture_{};
    std::vector<ResourceSnapshot> resources_;
    std::vector<SimulationEvent> injectedEvents_;
    std::unordered_map<std::string, ResourceId> idempotency_;
};

/// In-memory policy engine used by UI and API tests. Real engine belongs to F5.
class FakePolicyEngine final : public IPolicyEngine {
public:
    std::vector<PolicyDocument> documents;
    [[nodiscard]] Decision evaluate(const AccessRequest& request) const override;
    [[nodiscard]] std::vector<PolicyValidationIssue> validate(const PolicyDocument&) const override {
        return {};
    }
    [[nodiscard]] std::vector<std::string> whoCanAccess(const TenantId&, const ResourceId&) const override {
        return {};
    }
};

/// In-memory journal with a valid in-process chain; real SQLite chain belongs to F9.
class FakeAuditLog final : public IAuditLog {
public:
    Result<void> append(const AuditEvent& event) override;
    [[nodiscard]] Result<std::vector<AuditEvent>> query(const AuditQuery& q) const override;
    [[nodiscard]] Result<std::vector<Anomaly>> anomalies(const TenantId&) const override {
        return std::vector<Anomaly>{};
    }
    [[nodiscard]] Result<std::size_t> verifyChain() const override { return std::size_t{0}; }
    [[nodiscard]] const std::vector<AuditEvent>& entries() const noexcept { return entries_; }

private:
    std::vector<AuditEvent> entries_;
};

}  // namespace nimbus::contracts
