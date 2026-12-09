#pragma once

// Nimbus - persistence of the cloud resource model in engine.sqlite (owner: Steve, F1).
// Every query is prepared and every tenant-scoped query filters on tenant_id BEFORE the
// row lookup, so a foreign resource is indistinguishable from a missing one (NotFound).
// Hosts, networks, allocations and chaos events are global infrastructure owned by the
// engine; tenant resources stay isolated by their tenant_id column.

#include <QString>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f1/EngineDatabase.hpp"
#include "nimbus/f1/ResourceModel.hpp"

namespace nimbus::f1 {

/// Description of a simulated physical host.
struct HostDefinition {
    std::string name;
    std::string zone;
    contracts::Capacity total;
};

/// A recorded placement (resource -> host) with its explanation.
struct PlacementRecord {
    contracts::ResourceId resource;
    contracts::TenantId tenant;
    contracts::HostId host;
    std::string strategy;
    std::string explanation;
    std::int32_t priority = 0;
    contracts::Tick at{};
};

/// One address of a tenant network, with its optional owner.
struct IpRecord {
    std::string address;
    std::optional<contracts::ResourceId> owner;
    bool reserved = false;
    contracts::Tick expiresAt{};
};

/// Persisted deployment configuration (F4 controller input).
struct DeploymentRecord {
    contracts::DeploymentId id;
    contracts::TenantId tenant;
    std::int32_t desiredInstances = 1;
    std::int32_t minInstances = 1;
    std::int32_t maxInstances = 4;
    std::int32_t upThresholdPercent = 70;
    std::int32_t downThresholdPercent = 30;
    contracts::Tick cooldownMs = 60000;
    std::string templateName;
    std::string version = "v1";
    std::string previousVersion;
};

class ResourceStore final {
public:
    /// One fully loaded resource row. Public only because the free helper functions
    /// that attach tags and history operate on it; not part of the intended API.
    struct LoadedRow {
        ResourceFields fields;
        ResourceExtras extras;
    };

    ResourceStore(EngineDatabase& database, contracts::IIdGenerator& ids, contracts::ISimClock& clock);

    ResourceStore(const ResourceStore&) = delete;
    ResourceStore& operator=(const ResourceStore&) = delete;

    // --- reference registry (display copies; IAM remains authoritative) ---------
    contracts::Result<void> upsertTenant(const contracts::TenantId& tenant,
                                         const std::string& label);
    contracts::Result<void> upsertProject(const contracts::ProjectId& project,
                                          const contracts::TenantId& tenant,
                                          const std::string& name);

    // --- hosts (global simulated infrastructure) --------------------------------
    contracts::Result<contracts::HostId> createHost(const HostDefinition& host);
    contracts::Result<void> setHostState(const contracts::HostId& host,
                                         contracts::ObservedState state,
                                         const std::string& detail);
    contracts::Result<std::vector<std::unique_ptr<contracts::IHost>>> hosts() const;
    contracts::Result<std::unique_ptr<contracts::IHost>> host(const contracts::HostId& id) const;

    // --- tenant resources -------------------------------------------------------
    contracts::Result<contracts::ResourceId> create(const contracts::TenantId& tenant,
                                                    const contracts::ResourceSpec& spec,
                                                    const std::string& idempotencyKey);
    contracts::Result<std::unique_ptr<contracts::IResource>> get(const contracts::TenantId& tenant,
                                                                const contracts::ResourceId& id) const;
    contracts::Result<std::vector<std::unique_ptr<contracts::IResource>>> list(
        const contracts::TenantId& tenant, const contracts::ResourceFilter& filter) const;
    contracts::Result<void> setDesired(const contracts::TenantId& tenant,
                                       const contracts::ResourceId& id,
                                       contracts::DesiredState desired);
    contracts::Result<void> updateStatus(const contracts::TenantId& tenant,
                                         const contracts::ResourceId& id,
                                         const contracts::ResourceStatus& observed);
    contracts::Result<void> remove(const contracts::TenantId& tenant,
                                   const contracts::ResourceId& id);

    // --- placements -------------------------------------------------------------
    contracts::Result<void> place(const PlacementRecord& placement);
    contracts::Result<void> unplace(const contracts::TenantId& tenant,
                                    const contracts::ResourceId& id);
    contracts::Result<std::vector<PlacementRecord>> placements() const;

    // --- networks and addresses -------------------------------------------------
    contracts::Result<void> setNetworkCidr(const contracts::TenantId& tenant,
                                           const contracts::ResourceId& network,
                                           const std::string& cidr);
    /// Allocates the lowest free address of the network to owner and persists it.
    contracts::Result<std::string> allocateAddress(const contracts::TenantId& tenant,
                                                   const contracts::ResourceId& network,
                                                   const contracts::ResourceId& owner);
    contracts::Result<std::vector<IpRecord>> addresses(const contracts::TenantId& tenant,
                                                       const contracts::ResourceId& network) const;

    // --- deployments (F4) -------------------------------------------------------
    contracts::Result<void> saveDeployment(const DeploymentRecord& deployment);
    contracts::Result<DeploymentRecord> deployment(const contracts::TenantId& tenant,
                                                   const contracts::DeploymentId& id) const;
    contracts::Result<std::vector<contracts::ResourceId>> instances(
        const contracts::TenantId& tenant, const contracts::DeploymentId& deployment) const;

    // --- chaos journal (F11) ----------------------------------------------------
    contracts::Result<void> appendEvent(const contracts::SimulationEvent& event, std::uint64_t seed);
    contracts::Result<std::vector<contracts::SimulationEvent>> events() const;

    /// Stable fingerprint of a resource specification, used for idempotent creation.
    [[nodiscard]] static std::string fingerprint(const contracts::ResourceSpec& spec);

private:
    contracts::Result<std::vector<LoadedRow>> loadRows(const QString& whereSql,
                                                       const std::vector<QVariant>& binds,
                                                       std::size_t limit = 0) const;
    contracts::Result<std::unique_ptr<contracts::IResource>> loadOne(
        const contracts::TenantId& tenant, const contracts::ResourceId& id) const;
    contracts::Result<void> insertFamilyRow(const contracts::ResourceId& id,
                                            const contracts::TenantId& tenant,
                                            const contracts::ResourceSpec& spec);
    contracts::Result<std::size_t> instanceCount(const contracts::TenantId& tenant,
                                                 const contracts::DeploymentId& deployment,
                                                 std::optional<contracts::ObservedState> only) const;

    EngineDatabase& database_;
    contracts::IIdGenerator& ids_;
    contracts::ISimClock& clock_;
};

}  // namespace nimbus::f1
