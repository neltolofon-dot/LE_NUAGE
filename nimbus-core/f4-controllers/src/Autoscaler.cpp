#include "nimbus/f4/Autoscaler.hpp"

#include <cstddef>
#include <string>
#include <utility>

namespace nimbus::f4 {

namespace {

std::size_t clampDesired(std::size_t value, const AutoscalerPolicy& policy) noexcept {
    if (value < policy.minReplicas) return policy.minReplicas;
    if (value > policy.maxReplicas) return policy.maxReplicas;
    return value;
}

}  // namespace

Autoscaler::Autoscaler(AutoscalerPolicy policy, std::size_t desired,
                       contracts::Tick at) noexcept
    : policy_(std::move(policy)) {
    if (policy_.maxReplicas < policy_.minReplicas) policy_.maxReplicas = policy_.minReplicas;
    if (policy_.upStep == 0) policy_.upStep = 1;
    if (policy_.downStep == 0) policy_.downStep = 1;
    desired_ = clampDesired(desired, policy_);
    // The first sample may act immediately: no cooldown is inherited from a
    // change that never happened.
    lastChangeAt_ = at - policy_.cooldownMs;
}

bool Autoscaler::coolingDown(contracts::Tick at) const noexcept {
    return at - lastChangeAt_ < policy_.cooldownMs;
}

void Autoscaler::reset(std::size_t desired, contracts::Tick at) noexcept {
    desired_ = clampDesired(desired, policy_);
    lastChangeAt_ = at - policy_.cooldownMs;
}

ScaleDecision Autoscaler::observe(int loadPercent, contracts::Tick at) noexcept {
    ScaleDecision decision;
    decision.before = desired_;
    decision.after = desired_;

    if (loadPercent < 0 || loadPercent > 100) {
        decision.explanation = "charge simulée invalide (" + std::to_string(loadPercent) +
                               " %): attendu entre 0 et 100";
        return decision;
    }
    if (loadPercent > policy_.downThresholdPercent &&
        loadPercent < policy_.upThresholdPercent) {
        decision.explanation = "charge " + std::to_string(loadPercent) +
                               " % dans la bande morte (" +
                               std::to_string(policy_.downThresholdPercent) + "-" +
                               std::to_string(policy_.upThresholdPercent) +
                               " %): aucune action";
        return decision;
    }

    if (coolingDown(at)) {
        decision.cooling = true;
        decision.explanation = "charge " + std::to_string(loadPercent) +
                               " %: refroidissement en cours, prochaine action possible dans " +
                               std::to_string(policy_.cooldownMs - (at - lastChangeAt_)) + " ms";
        return decision;
    }

    if (loadPercent >= policy_.upThresholdPercent) {
        if (desired_ >= policy_.maxReplicas) {
            decision.explanation = "charge " + std::to_string(loadPercent) +
                                   " % >= seuil " + std::to_string(policy_.upThresholdPercent) +
                                   " % mais plafond de " +
                                   std::to_string(policy_.maxReplicas) +
                                   " instance(s) atteint";
            return decision;
        }
        desired_ = desired_ + policy_.upStep;
        if (desired_ > policy_.maxReplicas) desired_ = policy_.maxReplicas;
        decision.changed = true;
        decision.after = desired_;
        decision.explanation =
            "charge " + std::to_string(loadPercent) + " % >= seuil " +
            std::to_string(policy_.upThresholdPercent) + " %: montée en charge " +
            std::to_string(decision.before) + " -> " + std::to_string(decision.after) +
            " instance(s)";
        lastChangeAt_ = at;
        return decision;
    }

    if (desired_ <= policy_.minReplicas) {
        decision.explanation = "charge " + std::to_string(loadPercent) + " % <= seuil " +
                               std::to_string(policy_.downThresholdPercent) +
                               " % mais plancher de " + std::to_string(policy_.minReplicas) +
                               " instance(s) atteint";
        return decision;
    }
    const std::size_t before = desired_;
    desired_ = desired_ > policy_.minReplicas + policy_.downStep
                   ? desired_ - policy_.downStep
                   : policy_.minReplicas;
    decision.changed = true;
    decision.after = desired_;
    decision.explanation = "charge " + std::to_string(loadPercent) + " % <= seuil " +
                           std::to_string(policy_.downThresholdPercent) +
                           " %: réduction " + std::to_string(before) + " -> " +
                           std::to_string(desired_) + " instance(s)";
    lastChangeAt_ = at;
    return decision;
}

}  // namespace nimbus::f4
