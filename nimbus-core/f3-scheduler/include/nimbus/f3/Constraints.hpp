#pragma once

// Nimbus - F3 shared host eligibility rules (owner: Steve, F3).
//
// Both placement strategies and the preemption path of the Scheduler must agree
// on what makes a host ineligible, otherwise an explanation could contradict the
// decision. This header is the single source of truth for those rules.

#include <string>

#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/f3/HostCatalog.hpp"

namespace nimbus::f3 {

/// Why a host cannot receive the request.
enum class RejectionCode {
    None,
    NullHost,
    NotRunning,
    Zone,
    Cpu,
    Ram,
    Storage,
    AntiAffinity,
    Affinity
};

struct Eligibility {
    RejectionCode code = RejectionCode::None;
    std::string reason;  ///< French explanation, always populated unless code == None
};

/// Bridges IHost::id() (a ResourceId) to the HostId used by the catalog.
[[nodiscard]] contracts::HostId hostIdOf(const contracts::IHost& host);

/// True for the three capacity shortages, the only rejections preemption can fix.
[[nodiscard]] bool isCapacityShortage(RejectionCode code) noexcept;

/// Evaluates every hard constraint in a fixed order and stops at the first
/// failure. Affinity and anti-affinity are skipped when catalog is nullptr.
[[nodiscard]] Eligibility evaluateHost(const contracts::IHost& host,
                                       const contracts::PlacementRequest& request,
                                       const IHostCatalog* catalog);

}  // namespace nimbus::f3
