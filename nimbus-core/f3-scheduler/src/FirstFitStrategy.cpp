#include "nimbus/f3/FirstFitStrategy.hpp"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>

#include "nimbus/f3/Constraints.hpp"

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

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

        const Eligibility eligibility = evaluateHost(*host, request, catalog_);
        if (eligibility.code != RejectionCode::None) {
            decision.rejections.push_back(Rejection{hostIdOf(*host), eligibility.reason});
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
        explanation += "; préemption autorisée, aucune victime de priorité inférieure évincée";
    }
    decision.explanation = std::move(explanation);
    return decision;
}

}  // namespace nimbus::f3
