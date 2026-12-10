#pragma once

// Nimbus — real engine adapter (integration boundary, owner: Nel).
//
// Bridges Steve's real components (F1 ResourceStore, F2 CIDR/IPAM objects,
// F3 Scheduler, F4 controllers, F11 chaos journal and the hotes host simulator)
// onto the shared ICloudEngine contract consumed by the API and the console.
// No test double is used here: FakeCloudEngine stays confined to tests.
//
// Every call derives the tenant from AuthContext. SQLite connections created by
// the adapter are confined to the thread that constructed it.

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <QString>

#include "nimbus/contracts/Audit.hpp"
#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Engine.hpp"
#include "nimbus/f4/DeploymentController.hpp"

namespace nimbus::api {

class RealCloudEngine final : public contracts::ICloudEngine {
public:
    /// Throws contracts::StorageException when engine.sqlite cannot be opened.
    /// `billing` and `meter` are borrowed for the adapter lifetime and are the
    /// real F10 components; they enforce quotas and record integer usage.
    RealCloudEngine(const QString& engineDatabasePath,
                    contracts::ISimClock& clock,
                    contracts::IIdGenerator& ids,
                    const contracts::IBillingEngine* billing,
                    contracts::IMeter* meter,
                    contracts::IAuditLog* audit,
                    std::uint64_t seed = 0x4E494D425553ULL);
    ~RealCloudEngine() override;

    RealCloudEngine(const RealCloudEngine&) = delete;
    RealCloudEngine& operator=(const RealCloudEngine&) = delete;

    // --- ICloudEngine ---------------------------------------------------------
    [[nodiscard]] contracts::Result<std::vector<contracts::ResourceSnapshot>> listResources(
        const contracts::AuthContext& context,
        const contracts::ResourceFilter& filter) const override;
    [[nodiscard]] contracts::Result<contracts::ResourceSnapshot> getResource(
        const contracts::AuthContext& context, const contracts::ResourceId& id) const override;
    [[nodiscard]] contracts::Result<contracts::ResourceId> createResource(
        const contracts::AuthContext& context, const contracts::ResourceSpec& spec,
        const std::string& idempotencyKey) override;
    [[nodiscard]] contracts::Result<void> setDesiredState(
        const contracts::AuthContext& context, const contracts::ResourceId& id,
        contracts::DesiredState desired) override;
    [[nodiscard]] contracts::Result<contracts::PlacementDecision> previewPlacement(
        const contracts::AuthContext& context,
        const contracts::PlacementRequest& request) const override;
    [[nodiscard]] contracts::Result<contracts::ConsoleSnapshot> snapshot(
        const contracts::AuthContext& context) const override;
    [[nodiscard]] contracts::Result<contracts::PlatformUtilization> utilization(
        const contracts::AuthContext& context) const override;
    void inject(const contracts::SimulationEvent& event) override;
    [[nodiscard]] contracts::Result<void> applySimulationEvent(
        const contracts::SimulationEvent& event);
    [[nodiscard]] contracts::ISimClock& clock() noexcept override;

    // --- Integrated operations used by the seven demonstration scenes --------
    /// Fictional, persistent demonstration data for one locally provisioned
    /// tenant: reference registry, one private network and two machines.
    /// Idempotent: a second call with the same tenant never duplicates effects.
    [[nodiscard]] contracts::Result<void> seedDemoTenant(
        const contracts::TenantId& tenant, const std::string& label);

    /// Persisted simulation transcript, filtered by tenant before disclosure.
    [[nodiscard]] contracts::Result<std::vector<contracts::SimulationEvent>> events(
        const contracts::TenantId& tenant) const;

    /// Re-runs F4 reconciliation on the current fleet: idempotent and safe to
    /// call after any injected fault. Desired states are never rewritten.
    [[nodiscard]] contracts::Result<void> reconcile(const contracts::AuthContext& context);
    [[nodiscard]] contracts::Result<void> configureNetwork(
        const contracts::AuthContext&, const contracts::ResourceId&, const std::string& cidr);
    // Rules use the existing F1 schema; F2 connection trackers remain volatile.
    [[nodiscard]] contracts::Result<void> configureSecurityGroup(
        const contracts::AuthContext&, const contracts::ResourceId&,
        const std::vector<contracts::SecurityGroupRule>&);
    [[nodiscard]] contracts::Result<bool> evaluateSecurityGroup(
        const contracts::AuthContext&, const contracts::ResourceId&, bool ingress,
        const std::string& protocol, int port, const std::string& remote);
    [[nodiscard]] contracts::Result<bool> evaluateResourceTraffic(
        const contracts::AuthContext&, const contracts::ResourceId&, bool ingress,
        const std::string& protocol, int port, const std::string& remote);
    [[nodiscard]] contracts::Result<std::string> allocateAddress(
        const contracts::AuthContext&, const contracts::ResourceId& network,
        const contracts::ResourceId& owner);
    /// Reconcile at the current clock time; does not advance the shared clock.
    [[nodiscard]] contracts::Result<void> tick(const contracts::AuthContext&);
    [[nodiscard]] contracts::Result<void> settleUsage(const contracts::AuthContext&);
    [[nodiscard]] contracts::Result<contracts::QuotaUsage> quotaUsage(
        const contracts::AuthContext&);
    [[nodiscard]] contracts::Result<contracts::ResourceId> createDeployment(
        const contracts::AuthContext&, const f4::DeploymentConfig&, const std::string& key);
    [[nodiscard]] contracts::Result<void> requestRevision(
        const contracts::AuthContext&, const contracts::ResourceId&, const std::string&);
    [[nodiscard]] contracts::Result<void> observeLoad(
        const contracts::AuthContext&, const contracts::ResourceId&, int percent);
    [[nodiscard]] contracts::Result<f4::DeploymentSnapshot> deploymentSnapshot(
        const contracts::AuthContext&, const contracts::ResourceId&) const;
    [[nodiscard]] contracts::Result<void> setReplicaHealth(
        const contracts::AuthContext&, const contracts::ResourceId& deployment,
        const contracts::ResourceId& replica, bool healthy);

private:
    [[nodiscard]] contracts::Result<contracts::ResourceId> createResourceImpl(
        const contracts::AuthContext&, const contracts::ResourceSpec&, const std::string&,
        const contracts::ResourceId* deployment, const contracts::ResourceId* replica);
    [[nodiscard]] contracts::Result<void> projectDeployment(
        const contracts::AuthContext&, const contracts::ResourceId&);
    struct Impl;
    std::unique_ptr<Impl> d_;
};

}  // namespace nimbus::api
