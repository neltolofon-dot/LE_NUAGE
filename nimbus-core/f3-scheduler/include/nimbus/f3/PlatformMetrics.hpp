#pragma once

// Nimbus - F3 platform utilization and fragmentation (owner: Steve, F3).
//
// Both figures are display-only doubles, never used for money or decisions.
//
// fillRatio: weighted mean of the per-dimension utilization, with the same
//   weights as the weighted-score strategy (0.45 cpu, 0.35 ram, 0.20 storage),
//   clamped to [0, 1]. A dimension with no total capacity is ignored.
//
// fragmentation: mean over hosts of the capacity stranded by a disproportion
//   between the three free dimensions. For one host, with u_d = free_d / total_d:
//     fragmentation = 1 - min(u_d) / max(u_d)   when max(u_d) > 0
//     fragmentation = 0                         when the host is full (max == 0)
//   A host whose free capacity is proportionate scores 0; a host with one
//   exhausted dimension scores 1 (no request can use the remaining capacity).

#include <vector>

#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"

namespace nimbus::f3 {

[[nodiscard]] contracts::PlatformUtilization utilization(
    const std::vector<contracts::IHost*>& hosts) noexcept;

}  // namespace nimbus::f3
