#pragma once

// Nimbus - hotes demonstration scenes 1 to 4 (owner: Steve).
//
// The four scenes are deterministic, self-checking runs of the real engine
// components: F1 ResourceStore (SQLite), F2 CIDR/IPAM/security groups, F3
// scheduler and F4 deployment controller. Each run returns a transcript plus
// the checks it performed, so both the CLI and CTest can prove the criteria
// from docs/DEMONSTRATION.md without parsing console output.
//
// The simulated infrastructure lives in nimbus/hotes/Simulation.hpp. A scene
// never reads the system clock, never opens a socket and never uses real
// entropy: replaying the same seed gives the same fingerprint.

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Resources.hpp"

namespace nimbus::hotes {

enum class SceneId {
    RegionOpening = 1,  ///< scene 1: open the region, networks and first machines
    FirstClients = 2,   ///< scene 2: simultaneous deployments, placement, quotas
    Failure = 3,        ///< scene 3: host then zone failure, priority repair
    LoadSpike = 4       ///< scene 4: load spike and failed rollout with rollback
};

/// One checked acceptance criterion of a scene.
struct SceneCheck {
    std::string label;
    bool passed = false;
    std::string detail;
};

/// Result of one scene run. `events` is the console transcript (chaos,
/// placement, reconciliation), `decisions` the human explanations and `checks`
/// the criteria proven by the run.
struct SceneReport {
    SceneId scene = SceneId::RegionOpening;
    std::string title;
    std::uint64_t seed = 0;
    std::vector<contracts::SimulationEvent> events;
    std::vector<std::string> decisions;
    std::vector<SceneCheck> checks;

    [[nodiscard]] std::size_t violations() const noexcept;
    [[nodiscard]] std::size_t passed() const noexcept;
    /// Order-sensitive fingerprint of the transcript, decisions and checks.
    [[nodiscard]] std::uint64_t fingerprint() const noexcept;
};

[[nodiscard]] const char* sceneTitle(SceneId scene) noexcept;
[[nodiscard]] std::string sceneKey(SceneId scene);
[[nodiscard]] std::optional<SceneId> sceneFromString(std::string_view text) noexcept;

/// Runs one scene. Never throws for simulation reasons; every failed step is
/// reported as a violated check so the caller can display the cause.
[[nodiscard]] SceneReport runScene(SceneId scene, std::uint64_t seed);

}  // namespace nimbus::hotes
