#include "nimbus/f4/Reconciler.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

namespace nimbus::f4 {

namespace {

using namespace nimbus::contracts;

bool occupiesSlot(ObservedState state) noexcept {
    return state == ObservedState::Pending || state == ObservedState::Creating ||
           state == ObservedState::Running;
}

std::string stateText(DesiredState state) {
    switch (state) {
        case DesiredState::Running:
            return "en cours d'exécution";
        case DesiredState::Stopped:
            return "arrêté";
        case DesiredState::Absent:
            return "absent";
        case DesiredState::Present:
            return "présent";
        case DesiredState::Unspecified:
            break;
    }
    return "non spécifié";
}

}  // namespace

Drift compareDeployment(const DesiredDeployment& desired,
                        const std::vector<Replica>& replicas) {
    Drift drift;

    std::vector<const Replica*> alive;
    std::vector<const Replica*> broken;
    std::size_t provisioning = 0;

    for (const Replica& replica : replicas) {
        if (!occupiesSlot(replica.observed)) continue;
        alive.push_back(&replica);
        if (replica.observed != ObservedState::Running) {
            ++provisioning;
        } else if (!replica.healthy) {
            broken.push_back(&replica);
        }
    }

    const std::string prefix = "état désiré " + stateText(desired.state) + " (" +
                               std::to_string(desired.instances) + " instance(s), révision " +
                               desired.revision + ")";

    if (desired.state != DesiredState::Running) {
        drift.toReplace = {};
        for (const Replica* replica : alive) drift.toDelete.push_back(replica->id);
        std::string explanation = prefix + ": " + std::to_string(alive.size()) +
                                  " instance(s) à supprimer.";
        if (alive.empty()) explanation = prefix + ": déjà tout supprimé.";
        drift.explanation = std::move(explanation);
        return drift;
    }

    for (const Replica* replica : broken) drift.toReplace.push_back(replica->id);

    const std::size_t usable = alive.size() - broken.size();
    const std::size_t missing = desired.instances > usable ? desired.instances - usable : 0;
    const std::size_t surplus = usable > desired.instances ? usable - desired.instances : 0;

    // Surplus deletions prefer replicas that are still provisioning so a
    // converged set of running instances is never torn down needlessly.
    std::vector<const Replica*> deletable;
    for (const Replica* replica : alive) {
        if (std::find(drift.toReplace.begin(), drift.toReplace.end(), replica->id) !=
            drift.toReplace.end()) {
            continue;
        }
        deletable.push_back(replica);
    }
    std::stable_sort(deletable.begin(), deletable.end(),
                     [](const Replica* left, const Replica* right) {
                         const bool leftProvisioning = left->observed != ObservedState::Running;
                         const bool rightProvisioning = right->observed != ObservedState::Running;
                         if (leftProvisioning != rightProvisioning) return leftProvisioning;
                         return left->createdAt < right->createdAt;
                     });
    for (std::size_t i = 0; i < surplus; ++i) {
        drift.toDelete.push_back(deletable[i]->id);
    }

    drift.toCreate = missing;

    const std::string observedText = std::to_string(alive.size()) + " instance(s) observée(s), " +
                                     std::to_string(provisioning) + " en création, " +
                                     std::to_string(broken.size()) + " en échec";
    if (drift.converged()) {
        drift.explanation = prefix + ": " + observedText + ", aucun écart à corriger.";
    } else {
        drift.explanation = prefix + ": " + observedText + "; plan: créer " +
                            std::to_string(drift.toCreate) + ", remplacer " +
                            std::to_string(drift.toReplace.size()) + ", supprimer " +
                            std::to_string(drift.toDelete.size()) + ".";
    }
    return drift;
}

}  // namespace nimbus::f4
