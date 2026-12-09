#include "nimbus/f3/FirstFitStrategy.hpp"

#include <cstddef>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

/// IHost exposes its identifier as a ResourceId; the catalog addresses hosts by
/// HostId. Both share the same 128-bit storage, so bridge them explicitly.
HostId hostIdOf(const IHost& host) {
    return HostId(host.id().raw());
}

/// Returns an empty string when the host is eligible, otherwise a precise
/// French rejection reason. Exactly one reason is produced per host.
std::string rejectionReason(const IHost& host, const PlacementRequest& request,
                            const IHostCatalog* catalog) {
    const std::string hostName = host.id().toString();

    const ObservedState observed = host.status().observed;
    if (observed != ObservedState::Running) {
        return "hôte " + hostName + ": état observé " + toString(observed);
    }

    if (!request.preferredZone.empty() && host.zone() != request.preferredZone) {
        return "hôte " + hostName + ": zone " + host.zone() + " refusée (zone demandée " +
               request.preferredZone + ")";
    }

    const Capacity free = host.freeCapacity();
    const Capacity& need = request.required;
    if (need.cpuMilli > free.cpuMilli) {
        return "hôte " + hostName + ": processeur insuffisant (demandé " +
               std::to_string(need.cpuMilli) + " mCPU > libre " +
               std::to_string(free.cpuMilli) + " mCPU)";
    }
    if (need.ramMiB > free.ramMiB) {
        return "hôte " + hostName + ": mémoire insuffisante (demandé " +
               std::to_string(need.ramMiB) + " MiB > libre " + std::to_string(free.ramMiB) +
               " MiB)";
    }
    if (need.storageMiB > free.storageMiB) {
        return "hôte " + hostName + ": stockage insuffisant (demandé " +
               std::to_string(need.storageMiB) + " MiB > libre " +
               std::to_string(free.storageMiB) + " MiB)";
    }

    if (catalog != nullptr) {
        const HostId self = hostIdOf(host);
        for (const ResourceId& resource : request.antiAffinity) {
            if (catalog->hostOf(resource) == self) {
                return "hôte " + hostName + ": anti-affinité (ressource " +
                       resource.toString() + " déjà placée sur cet hôte)";
            }
        }
        if (!request.affinity.empty()) {
            for (const ResourceId& resource : request.affinity) {
                if (catalog->hostOf(resource) != self) {
                    return "hôte " + hostName + ": affinité non satisfaite (ressource " +
                           resource.toString() + " absente de cet hôte)";
                }
            }
        }
    }

    return {};
}

std::string describeRemaining(const Capacity& remaining) {
    return "cpu " + std::to_string(remaining.cpuMilli) + " mCPU, ram " +
           std::to_string(remaining.ramMiB) + " MiB, stockage " +
           std::to_string(remaining.storageMiB) + " MiB";
}

}  // namespace

FirstFitStrategy::FirstFitStrategy(const IHostCatalog* catalog) noexcept : catalog_(catalog) {}

std::string FirstFitStrategy::name() const noexcept {
    return "first-fit";
}

PlacementDecision FirstFitStrategy::decide(const PlacementRequest& request,
                                           const std::vector<IHost*>& hosts) const {
    PlacementDecision decision;
    decision.strategy = name();

    if (request.required.isNegative()) {
        decision.placed = false;
        decision.explanation = "requête invalide: capacité requise négative";
        return decision;
    }

    std::optional<HostId> chosen;
    Capacity chosenRemaining{};
    std::size_t rejected = 0;

    for (IHost* host : hosts) {
        if (host == nullptr) {
            decision.rejections.push_back(Rejection{HostId{}, "hôte inconnu: pointeur nul"});
            ++rejected;
            continue;
        }

        const std::string reason = rejectionReason(*host, request, catalog_);
        if (!reason.empty()) {
            decision.rejections.push_back(Rejection{hostIdOf(*host), reason});
            ++rejected;
            continue;
        }

        if (!chosen.has_value()) {
            chosen = hostIdOf(*host);
            chosenRemaining = host->freeCapacity() - request.required;
        }
        // Eligible hosts after the first one are not selected and have no
        // rejection reason, so they do not appear in the rejection list.
    }

    if (chosen.has_value()) {
        decision.placed = true;
        decision.host = chosen;
        decision.explanation = "hôte " + chosen->toString() +
                               " sélectionné en first-fit; capacité restante après placement: " +
                               describeRemaining(chosenRemaining);
        return decision;
    }

    decision.placed = false;
    std::string explanation = "aucun hôte éligible (" + std::to_string(hosts.size()) +
                              " examinés, " + std::to_string(rejected) + " rejetés)";
    if (request.allowPreemption) {
        explanation += "; la préemption relève de la décision de l'ordonnanceur";
    }
    decision.explanation = std::move(explanation);
    return decision;
}

}  // namespace nimbus::f3
