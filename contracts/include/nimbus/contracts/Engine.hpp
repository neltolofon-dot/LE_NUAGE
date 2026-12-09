#pragma once

// Nimbus — the single boundary used by API, console and Chacal.
// Everything a caller does goes through ICloudEngine with an AuthContext.
// The real engine is Steve's (F1-F4, F11). FakeCloudEngine is a TEST DOUBLE ONLY:
// it is never evidence that the real engine works.

#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Snapshots.hpp"

namespace nimbus::contracts {

class ICloudEngine {
public:
    virtual ~ICloudEngine() = default;

    /// All list/get calls are filtered by context.tenant BEFORE execution.
    [[nodiscard]] virtual Result<std::vector<ResourceSnapshot>> listResources(
        const AuthContext& context, const ResourceFilter& filter) const = 0;

    /// A missing resource and a foreign-tenant resource return identical Error::NotFound.
    [[nodiscard]] virtual Result<ResourceSnapshot> getResource(
        const AuthContext& context, const ResourceId& id) const = 0;

    [[nodiscard]] virtual Result<ResourceId> createResource(
        const AuthContext& context, const ResourceSpec& spec,
        const std::string& idempotencyKey) = 0;

    [[nodiscard]] virtual Result<void> setDesiredState(
        const AuthContext& context, const ResourceId& id, DesiredState desired) = 0;

    [[nodiscard]] virtual Result<PlacementDecision> previewPlacement(
        const AuthContext& context, const PlacementRequest& request) const = 0;

    [[nodiscard]] virtual Result<ConsoleSnapshot> snapshot(const AuthContext& context) const = 0;

    [[nodiscard]] virtual Result<PlatformUtilization> utilization(
        const AuthContext& context) const = 0;

    virtual void inject(const SimulationEvent& event) = 0;

    [[nodiscard]] virtual ISimClock& clock() noexcept = 0;
};

}  // namespace nimbus::contracts
