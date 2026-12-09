#include "nimbus/f3/WeightedScoreStrategy.hpp"

#include <cmath>
#include <cstddef>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>
#include <utility>

#include "nimbus/f3/Constraints.hpp"

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

// Weights of the three capacity dimensions in the placement score. They sum to
// 1.0 so the score stays in [0, 1] for consistent hosts.
constexpr double kCpuWeight = 0.45;
constexpr double kRamWeight = 0.35;
constexpr double kStorageWeight = 0.20;

// Two scores closer than this are treated as equal and resolved by HostId.
constexpr double kTieEpsilon = 1e-9;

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

        const Eligibility eligibility = evaluateHost(*host, request, catalog_);
        if (eligibility.code != RejectionCode::None) {
            decision.rejections.push_back(Rejection{hostIdOf(*host), eligibility.reason});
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
        explanation += "; préemption autorisée, aucune victime de priorité inférieure évincée";
    }
    decision.explanation = std::move(explanation);
    return decision;
}

}  // namespace nimbus::f3
