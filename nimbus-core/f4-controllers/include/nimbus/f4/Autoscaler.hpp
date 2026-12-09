#pragma once

// Nimbus - F4 autoscaling policy with hysteresis and cooldown (owner: Steve, F4).
//
// The load is a simulated integer percentage in [0, 100]. Two thresholds create
// a dead band: growth needs load >= upThresholdPercent, shrinkage needs
// load <= downThresholdPercent, anything in between is left untouched. A single
// cooldown (per direction or global) prevents flapping: no action is taken less
// than cooldownMs after the previous one. All inputs are explicit, so the same
// samples always produce the same decisions (no clock read here).

#include <cstddef>
#include <cstdint>
#include <string>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::f4 {

struct AutoscalerPolicy {
    std::size_t minReplicas = 1;
    std::size_t maxReplicas = 4;
    std::int32_t upThresholdPercent = 70;
    std::int32_t downThresholdPercent = 30;
    contracts::Tick cooldownMs = 60000;
    std::size_t upStep = 1;
    std::size_t downStep = 1;
};

struct ScaleDecision {
    bool changed = false;
    bool cooling = false;
    std::size_t before = 0;
    std::size_t after = 0;
    std::string explanation;  ///< always populated, in French
};

class Autoscaler final {
public:
    /// Bounds are normalised: maxReplicas is raised to minReplicas if inverted,
    /// and desired is clamped into [minReplicas, maxReplicas].
    explicit Autoscaler(AutoscalerPolicy policy, std::size_t desired,
                        contracts::Tick at = 0) noexcept;

    /// Feeds one simulated load sample. Idempotent for a repeated identical
    /// sample inside the dead band or during cooldown.
    [[nodiscard]] ScaleDecision observe(int loadPercent, contracts::Tick at) noexcept;

    /// Re-anchors the autoscaler after an explicit (manual) desired change.
    void reset(std::size_t desired, contracts::Tick at) noexcept;

    [[nodiscard]] std::size_t desired() const noexcept { return desired_; }
    [[nodiscard]] const AutoscalerPolicy& policy() const noexcept { return policy_; }
    [[nodiscard]] contracts::Tick lastChangeAt() const noexcept { return lastChangeAt_; }

private:
    [[nodiscard]] bool coolingDown(contracts::Tick at) const noexcept;

    AutoscalerPolicy policy_;
    std::size_t desired_ = 0;
    contracts::Tick lastChangeAt_ = 0;
};

}  // namespace nimbus::f4
