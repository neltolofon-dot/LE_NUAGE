#pragma once

// Nimbus - F3 first-fit placement strategy (owner: Steve, F3).
//
// FirstFitStrategy walks the host list in catalog order and keeps the first
// host that satisfies every hard constraint: observed state Running, requested
// zone, capacity on all three dimensions, and affinity/anti-affinity.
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

class FirstFitStrategy final : public contracts::IPlacementStrategy {
public:
    /// @param catalog borrowed catalog used for affinity/anti-affinity lookups.
    ///        May be nullptr: affinity/anti-affinity are then ignored.
    explicit FirstFitStrategy(const IHostCatalog* catalog = nullptr) noexcept;

    [[nodiscard]] std::string name() const noexcept override;
    [[nodiscard]] contracts::PlacementDecision decide(
        const contracts::PlacementRequest& request,
        const std::vector<contracts::IHost*>& hosts) const override;

private:
    const IHostCatalog* catalog_;
};

}  // namespace nimbus::f3
