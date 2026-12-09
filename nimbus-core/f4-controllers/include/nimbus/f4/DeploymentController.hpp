#pragma once

// Nimbus - F4 deployment controller (owner: Steve, F4).
//
// One controller drives one simulated deployment:
//
//   * reconciliation: the desired state (instance count, running/stopped/absent)
//     is compared with the observed replicas on every tick; missing replicas are
//     created, surplus ones deleted, unhealthy or lost ones replaced. A converged
//     deployment produces no work and no event, so repeated ticks are idempotent;
//   * autoscaling: a simulated integer load percentage feeds the hysteresis and
//     cooldown policy (nimbus/f4/Autoscaler.hpp) and moves the desired count;
//   * progressive update: requestRevision() performs a rolling update by waves
//     (surge a batch, wait until it is running and healthy, delete the same number
//     of old replicas, repeat). Any unhealthy or lost new replica, or a batch that
//     misses its health deadline, triggers an automatic rollback to the previous
//     revision;
//   * console view: snapshot() returns the desired/observed state, the phase, the
//     rollout progress and the counters Nel's console (F12) needs. It is a value
//     copy: never call it from the GUI thread while a tick runs.
//
// Time comes only from the injected contracts::ISimClock and every published
// event is a contracts::SimulationEvent, so a replay with the same clock ticks
// and the same load samples produces exactly the same events.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f4/Autoscaler.hpp"
#include "nimbus/f4/Reconciler.hpp"

namespace nimbus::f4 {

/// Lifecycle phase shown by the console.
enum class DeploymentPhase {
    Absent,
    Converged,
    Scaling,
    Recovering,
    RollingOut,
    RollingBack,
    Stopped
};

[[nodiscard]] const char* toString(DeploymentPhase phase) noexcept;

/// Controller input. Field names mirror the persisted f1::DeploymentRecord so the
/// engine can build one from the other without a translation table.
struct DeploymentConfig {
    contracts::TenantId tenant;
    std::optional<contracts::ProjectId> project;
    std::string name;
    std::string templateName;
    std::string zone;
    std::string revision = "v1";
    std::size_t desiredInstances = 1;
    std::size_t minInstances = 1;
    std::size_t maxInstances = 4;
    std::int32_t upThresholdPercent = 70;
    std::int32_t downThresholdPercent = 30;
    contracts::Tick cooldownMs = 60000;
    contracts::Tick creationDelayMs = 1000;   ///< simulated launch latency
    contracts::Tick healthTimeoutMs = 5000;   ///< a wave waiting longer rolls back
    std::size_t rolloutBatchSize = 1;         ///< replicas per rolling wave
    contracts::Capacity capacityPerReplica;   ///< display only, for the console
};

/// Progress of the rolling update, for the console.
struct RolloutProgress {
    bool active = false;
    std::string fromRevision;
    std::string toRevision;
    std::size_t wave = 0;
    std::size_t waves = 0;
    std::size_t replaced = 0;
};

/// Counters and gauges exposed to the console.
struct DeploymentMetrics {
    std::size_t desiredInstances = 0;
    std::size_t observedInstances = 0;
    std::size_t healthyInstances = 0;
    std::size_t provisioningInstances = 0;
    std::size_t unhealthyInstances = 0;
    contracts::Capacity provisionedCapacity;
    std::uint64_t reconciliations = 0;
    std::uint64_t healthChecks = 0;
    std::uint64_t creationRequests = 0;
    std::uint64_t deletions = 0;
    std::uint64_t replacements = 0;
    std::uint64_t autoscaleEvents = 0;
    std::uint64_t rolloutEvents = 0;
    std::uint64_t rollbacks = 0;
    std::uint64_t publishedEvents = 0;
    contracts::Tick lastChangeAt = 0;
    /// healthy / desired, clamped to [0, 1]; 1 for an empty desired set.
    double convergence = 0.0;
};

/// Immutable view of one deployment, safe to copy across the worker/GUI boundary.
struct DeploymentSnapshot {
    contracts::ResourceId id;
    contracts::TenantId tenant;
    std::optional<contracts::ProjectId> project;
    std::string name;
    std::string templateName;
    std::string zone;
    std::string currentRevision;
    std::string targetRevision;
    DeploymentPhase phase = DeploymentPhase::Absent;
    contracts::DesiredState desired = contracts::DesiredState::Absent;
    contracts::ObservedState observed = contracts::ObservedState::Absent;
    std::size_t desiredInstances = 0;
    std::size_t observedInstances = 0;
    std::size_t healthyInstances = 0;
    RolloutProgress rollout;
    DeploymentMetrics metrics;
    std::vector<Replica> replicas;
};

class DeploymentController final {
public:
    /// @param ids    injected identifier source (seeded in replayable scenes).
    /// @param clock  simulated clock, the only source of ticks.
    /// @param sink   optional event sink; publishing is skipped when nullptr.
    DeploymentController(contracts::IIdGenerator& ids, contracts::ISimClock& clock,
                         contracts::IEventSink* sink, DeploymentConfig config);

    // --- commands ---------------------------------------------------------------
    /// Manual desired count. Bounded by minInstances/maxInstances from the config.
    [[nodiscard]] contracts::Result<void> setDesiredInstances(std::size_t instances);

    /// Stops, starts or removes the whole deployment.
    [[nodiscard]] contracts::Result<void> setDesiredState(contracts::DesiredState state);

    /// Starts a rolling update towards \p revision. Refused on an empty or
    /// identical revision, while another rollout is active, or when stopped.
    [[nodiscard]] contracts::Result<void> requestRevision(std::string revision);

    // --- simulated signals -------------------------------------------------------
    /// Feeds one load sample to the autoscaler; may change the desired count.
    void observeLoad(int loadPercent);

    /// Simulated health probe results (a chaos generator or the scene driver).
    void markReplicaHealthy(const contracts::ResourceId& replica);
    void markReplicaUnhealthy(const contracts::ResourceId& replica);
    /// The replica disappeared: the next tick replaces it. Repeated calls are no-ops.
    void markReplicaLost(const contracts::ResourceId& replica);

    // --- control loop ------------------------------------------------------------
    /// Applies one idempotent reconciliation tick. Returns true when it changed
    /// something (a replica transitioned, was created/deleted, a wave moved or a
    /// rollback happened).
    bool reconcile();

    // --- views -------------------------------------------------------------------
    [[nodiscard]] DeploymentSnapshot snapshot() const;
    [[nodiscard]] const std::vector<Replica>& replicas() const noexcept { return replicas_; }
    [[nodiscard]] DeploymentPhase phase() const noexcept { return phase_; }
    [[nodiscard]] const DeploymentConfig& config() const noexcept { return config_; }
    [[nodiscard]] std::string lastExplanation() const { return lastExplanation_; }
    [[nodiscard]] contracts::Tick lastChangeAt() const noexcept { return metrics_.lastChangeAt; }

private:
    contracts::ResourceId createReplica(const std::string& revision,
                                        contracts::Tick now, const std::string& cause);
    void deleteReplica(const contracts::ResourceId& replica, const std::string& cause,
                       contracts::Tick now);
    [[nodiscard]] std::size_t countRevision(const std::string& revision) const noexcept;

    bool advanceLifecycle(contracts::Tick now);
    bool enforceDesired(contracts::Tick now);
    bool stepRollout(contracts::Tick now);
    bool finishRollout(contracts::Tick now);
    bool rollbackRollout(contracts::Tick now, const std::string& reason);
    [[nodiscard]] DeploymentMetrics currentMetrics() const;
    [[nodiscard]] DeploymentPhase computePhase() const noexcept;
    void refreshMetrics();

    void publish(const char* type, const std::string& subject, const std::string& detail,
                 contracts::Tick now);

    contracts::IIdGenerator& ids_;
    contracts::ISimClock& clock_;
    contracts::IEventSink* sink_ = nullptr;
    DeploymentConfig config_;
    Autoscaler autoscaler_;

    contracts::ResourceId id_;
    std::vector<Replica> replicas_;
    std::size_t desiredInstances_ = 0;
    contracts::DesiredState desiredState_ = contracts::DesiredState::Running;

    std::string currentRevision_;
    std::string targetRevision_;
    bool rolloutActive_ = false;
    bool rollingBack_ = false;
    bool batchInFlight_ = false;
    std::size_t batchCreated_ = 0;
    std::size_t replaced_ = 0;
    std::size_t wave_ = 0;
    std::size_t waves_ = 0;
    contracts::Tick batchDeadline_ = 0;

    DeploymentPhase phase_ = DeploymentPhase::Absent;
    DeploymentMetrics metrics_;
    std::uint64_t sequence_ = 0;
    std::string lastExplanation_;
};

}  // namespace nimbus::f4
