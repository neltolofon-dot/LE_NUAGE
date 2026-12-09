#include "nimbus/f3/WeightedScoreStrategy.hpp"

#include <cmath>
#include <cstddef>
#include <iomanip>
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

// Weights of the three capacity dimensions in the placement score. They sum to
// 1.0 so the score stays in [0, 1] for consistent hosts.
constexpr double kCpuWeight = 0.45;
constexpr double kRamWeight = 0.35;
constexpr double kStorageWeight = 0.20;

// Two scores closer than this are treated as equal and resolved by HostId.
constexpr double kTieEpsilon = 1e-9;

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

double ratio(std::int64_t remaining, std::int64_t total) {
    if (total <= 0) {
        return 0.0;
    }
    return static_cast<double>(remaining) / static_cast<double>(total);
}

/// Scores the remaining capacity after placing the request. Higher is better.
double scoreAfterPlacement(const IHost& host, const Capacity& need) {
    const Capacity remaining = host.freeCapacity() - need;
    const Capacity total = host.totalCapacity();
    return kCpuWeight * ratio(remaining.cpuMilli, total.cpuMilli) +
           kRamWeight * ratio(remaining.ramMiB, total.ramMiB) +
           kStorageWeight * ratio(remaining.storageMiB, total.storageMiB);
}

std::string formatScore(double score) {
    std::ostringstream out;
    out << std::fixed << std::setprecision(4) << score;
    return out.str();
}

}  // namespace

WeightedScoreStrategy::WeightedScoreStrategy(const IHostCatalog* catalog) noexcept
    : catalog_(catalog) {}

std::string WeightedScoreStrategy::name() const noexcept {
    return "weighted-score";
}

PlacementDecision WeightedScoreStrategy::decide(const PlacementRequest& request,
                                                const std::vector<IHost*>& hosts) const {
    PlacementDecision decision;
    decision.strategy = name();

    if (request.required.isNegative()) {
        decision.placed = false;
        decision.explanation = "requête invalide: capacité requise négative";
        return decision;
    }

    std::optional<HostId> chosen;
    std::string chosenKey;
    double chosenScore = 0.0;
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

        const double score = scoreAfterPlacement(*host, request.required);
        const std::string key = hostIdOf(*host).toString();

        bool better = !chosen.has_value();
        if (!better && score > chosenScore + kTieEpsilon) {
            better = true;
        } else if (!better && std::abs(score - chosenScore) <= kTieEpsilon && key < chosenKey) {
            better = true;  // deterministic tie-break on HostId::toString()
        }

        if (better) {
            chosen = hostIdOf(*host);
            chosenKey = key;
            chosenScore = score;
        }
    }

    if (chosen.has_value()) {
        decision.placed = true;
        decision.host = chosen;
        decision.explanation =
            "hôte " + chosen->toString() + " sélectionné en weighted-score (score " +
            formatScore(chosenScore) + "; 0.45*cpu + 0.35*ram + 0.20*stockage restants)";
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
