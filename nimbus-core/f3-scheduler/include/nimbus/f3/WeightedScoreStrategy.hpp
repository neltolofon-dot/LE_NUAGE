#pragma once

// Nimbus - F3 weighted-score placement strategy (owner: Steve, F3).
//
// WeightedScoreStrategy evaluates every host that satisfies the hard constraints
// (observed state Running, requested zone, capacity, affinity/anti-affinity) and
// scores the remaining capacity after placement:
//
//   score = 0.45 * remainingCpu / totalCpu
//         + 0.35 * remainingRam / totalRam
//         + 0.20 * remainingStorage / totalStorage
//
// The host with the highest score wins, which favours balanced hosts and avoids
// fragmentation. Ties are broken deterministically on HostId::toString() (the
// lexicographically smallest identifier wins), so the result is stable across
// repeated calls and host orderings.
//
// The catalog is optional (nullptr is allowed). Without a catalog the placement
// information needed by affinity and anti-affinity is unavailable, so those two
// constraints are documented as ignored; state, zone and capacity checks still
// apply.

#include <string>
#include <vector>

#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/f3/HostCatalog.hpp"

namespace nimbus::f3 {

class WeightedScoreStrategy final : public contracts::IPlacementStrategy {
public:
    /// @param catalog borrowed catalog used for affinity/anti-affinity lookups.
    ///        May be nullptr: affinity/anti-affinity are then ignored.
    explicit WeightedScoreStrategy(const IHostCatalog* catalog = nullptr) noexcept;

    [[nodiscard]] std::string name() const noexcept override;
    [[nodiscard]] contracts::PlacementDecision decide(
        const contracts::PlacementRequest& request,
        const std::vector<contracts::IHost*>& hosts) const override;

private:
    const IHostCatalog* catalog_;
};

}  // namespace nimbus::f3
