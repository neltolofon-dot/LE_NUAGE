#pragma once

// Nimbus - F4 desired/observed comparison for deployments (owner: Steve, F4).
//
// The controller never decides from a single flag: it compares the desired
// deployment (instance count, target state) with the observed replicas and
// derives an explicit plan. The comparison is pure and deterministic, so the
// same inputs always give the same plan and a converged deployment yields an
// empty plan (idempotent reconciliation).

#include <cstddef>
#include <string>
#include <vector>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::f4 {

/// One simulated instance of a deployment. The state is the observed state from
/// the shared contracts; Pending and Creating are in-flight slots that already
/// occupy the desired instance count, which keeps reconciliation idempotent.
struct Replica {
    contracts::ResourceId id;
    std::string revision;  ///< image tag the replica was created from
    contracts::ObservedState observed = contracts::ObservedState::Pending;
    bool healthy = true;  ///< last simulated health probe result
    contracts::Tick createdAt{};
    contracts::Tick readyAt{};  ///< simulated creation latency
};

/// What the deployment asks for.
struct DesiredDeployment {
    std::size_t instances = 0;
    contracts::DesiredState state = contracts::DesiredState::Running;
    std::string revision;
};

/// Work to apply, with a French explanation for the console.
struct Drift {
    std::vector<contracts::ResourceId> toDelete;   ///< surplus replicas
    std::vector<contracts::ResourceId> toReplace;  ///< unhealthy or lost running replicas
    std::size_t toCreate = 0;
    std::string explanation;

    [[nodiscard]] bool converged() const noexcept {
        return toCreate == 0 && toDelete.empty() && toReplace.empty();
    }
};

/// Compares the desired deployment with the observed replicas.
[[nodiscard]] Drift compareDeployment(const DesiredDeployment& desired,
                                      const std::vector<Replica>& replicas);

}  // namespace nimbus::f4
