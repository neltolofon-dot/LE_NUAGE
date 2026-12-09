#pragma once

// Nimbus — F11 deterministic chaos event generator (owner: Steve).
//
// Produces a replayable fault schedule from an explicit seed and a caller
// supplied inventory (hosts, zones, links). The generator never mutates the
// injected RNG: every call to generate() forks independent streams from the
// same base seed, so repeated calls are pure and byte-identical.
//
// Rules honoured here:
//   * same seed + same inventory + same profile => identical events;
//   * every injected failure is paired with a later recovery;
//   * events are sorted by (at, sequence) and stay inside [0, horizon];
//   * latency / loss values are bounded by the documented ChaosProfile;
//   * detail is hand-built compact JSON (no Qt JSON, no secrets).
//
// The generator only *describes* faults. Applying them to the real engine is
// the responsibility of the host/controller layer.

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::f11 {

/// Canonical event type strings emitted by the generator.
inline constexpr std::string_view kHostFailed = "host.failed";
inline constexpr std::string_view kHostRecovered = "host.recovered";
inline constexpr std::string_view kZoneFailed = "zone.failed";
inline constexpr std::string_view kZoneRecovered = "zone.recovered";
inline constexpr std::string_view kLinkLatency = "link.latency";
inline constexpr std::string_view kLinkLoss = "link.loss";
inline constexpr std::string_view kLoadSpike = "load.spike";
inline constexpr std::string_view kLoadNormal = "load.normal";

/// A host known to the chaos generator, with the zone it belongs to.
struct HostEntry {
    contracts::HostId id;
    std::string zone;
};

/// A network link identified by name. Endpoints are usually zone names.
struct LinkEntry {
    std::string name;
    std::string from;
    std::string to;
};

/// Caller-supplied inventory. Order does not matter for reproducibility: the
/// generator sorts its own selections, but the same inventory must be supplied
/// on every replay to obtain the same schedule.
struct ChaosInventory {
    std::vector<HostEntry> hosts;
    std::vector<std::string> zones;
    std::vector<LinkEntry> links;
};

/// Documented, validated knobs for the deterministic schedule.
///
/// Defaults model normal operation with rare faults: at most one host failure,
/// one link degradation and one load spike over a one hour horizon. Zone
/// failures are opt-in because they are the most disruptive.
struct ChaosProfile {
    /// Total simulated span, in milliseconds. Events live in [0, horizon].
    contracts::Tick horizon = 3600 * 1000;
    /// Maximum number of host failure episodes (clamped to host count).
    std::uint32_t hostFailureCount = 1;
    /// Maximum number of zone failure episodes (clamped to zone count).
    std::uint32_t zoneFailureCount = 0;
    /// Maximum number of link degradation episodes (clamped to link count).
    std::uint32_t linkDegradationCount = 1;
    /// Maximum number of load spike episodes (clamped to host count).
    std::uint32_t loadSpikeCount = 1;
    /// Repair delay range applied to host/zone failures and load spikes.
    contracts::Tick minRepairDelayMs = 30 * 1000;
    contracts::Tick maxRepairDelayMs = 5 * 60 * 1000;
    /// Bounded link latency range, in milliseconds (inclusive).
    std::int32_t minLatencyMs = 20;
    std::int32_t maxLatencyMs = 800;
    /// Bounded link loss range, in percent 0..100 (inclusive).
    std::uint32_t minLossPercent = 1;
    std::uint32_t maxLossPercent = 40;

    /// True when the profile satisfies every documented bound.
    [[nodiscard]] bool isValid() const noexcept;
    /// Human readable reason for the first violated bound, empty when valid.
    [[nodiscard]] std::string validationError() const;
};

/// A fully materialised, immutable fault schedule with cheap per-subject
/// queries so controllers can ask "who is down at T" without scanning.
class ChaosSchedule {
public:
    /// Half-open downtime interval [start, end).
    struct Interval {
        contracts::Tick start = 0;
        contracts::Tick end = 0;
    };

    ChaosSchedule() = default;

    /// Events sorted by (at, sequence); sequence starts at 1 and is unique.
    [[nodiscard]] const std::vector<contracts::SimulationEvent>& events() const noexcept {
        return events_;
    }

    /// Host failure episodes for this host, already sorted by time.
    [[nodiscard]] const std::vector<contracts::SimulationEvent>& failuresOf(
        const contracts::HostId& host) const;

    /// True when the host is down at `at`: because of a direct host failure or
    /// because its zone is failed. `at` is interpreted as simulated time.
    [[nodiscard]] bool isHostDownAt(const contracts::HostId& host, contracts::Tick at) const;

    /// True when the zone is failed at `at`.
    [[nodiscard]] bool isZoneDownAt(std::string_view zone, contracts::Tick at) const;

    /// Seed used to build this schedule, for replay explanations.
    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }
    /// Deterministic stream label embedded in every detail payload.
    [[nodiscard]] std::string_view streamLabel() const noexcept { return streamLabel_; }

private:
    friend class ChaosGenerator;

    std::vector<contracts::SimulationEvent> events_;
    std::map<std::string, std::vector<contracts::SimulationEvent>> hostFailures_;
    std::map<std::string, std::vector<Interval>> hostDown_;
    std::map<std::string, std::vector<Interval>> zoneDown_;
    std::map<std::string, std::string> hostZone_;
    std::uint64_t seed_ = 0;
    std::string streamLabel_;
};

/// Pure, deterministic fault schedule builder.
///
/// The injected RNG is only used to fork named streams at construction time;
/// generate() is const and does not advance the injected RNG, so building two
/// generators with the same seed yields identical schedules regardless of call
/// order.
class ChaosGenerator {
public:
    /// Label of the deterministic chaos stream.
    static constexpr std::string_view kStreamLabel = "f11.chaos";

    ChaosGenerator(contracts::IDeterministicRng& rng, std::uint64_t seed,
                   ChaosProfile profile = {});

    /// Build the schedule. Returns InvalidArgument on duplicate or empty
    /// identifiers and on an invalid profile. An empty inventory yields an
    /// empty (but valid) schedule.
    [[nodiscard]] contracts::Result<ChaosSchedule> generate(
        const ChaosInventory& inventory) const;

    [[nodiscard]] std::uint64_t seed() const noexcept { return seed_; }
    [[nodiscard]] const ChaosProfile& profile() const noexcept { return profile_; }

private:
    contracts::IDeterministicRng& rng_;
    std::uint64_t seed_;
    ChaosProfile profile_;
    std::unique_ptr<contracts::IDeterministicRng> root_;
};

}  // namespace nimbus::f11
