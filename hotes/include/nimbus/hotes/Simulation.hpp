#pragma once

// Nimbus - simulated host fleet used by the hotes scenario runner (owner: Steve).
//
// hotes is the *simulated infrastructure* side of the control plane: hosts with
// capacity, zones, observed state, placed resources and degraded links. It is
// deliberately outside nimbus-core: the engine owns decisions, the simulator
// owns the physical world the engine observes.
//
// Everything is local and in-memory. No socket, no system clock, no random
// device: a scenario supplies identifiers from a seeded generator and time from
// a ManualSimClock, so two runs with the same seed produce the same transcript.

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f3/HostCatalog.hpp"

namespace nimbus::hotes {

/// One simulated physical host. Its observed state is controlled by the fault
/// injector; the scheduler only ever sees the contracts::IHost view.
class SimulatedHost final : public contracts::IHost {
public:
    SimulatedHost(contracts::HostId id, std::string name, std::string zone,
                  contracts::Capacity total);

    // --- contracts::IResource -------------------------------------------------
    [[nodiscard]] const contracts::ResourceId& id() const noexcept override { return resourceId_; }
    [[nodiscard]] contracts::TenantId tenantId() const noexcept override { return {}; }
    [[nodiscard]] std::optional<contracts::ProjectId> projectId() const noexcept override {
        return std::nullopt;
    }
    [[nodiscard]] const contracts::ResourceSpec& spec() const noexcept override { return spec_; }
    [[nodiscard]] const contracts::ResourceStatus& status() const noexcept override {
        return status_;
    }
    [[nodiscard]] const contracts::Tags& tags() const noexcept override { return tags_; }
    bool reconcile(const contracts::ResourceStatus&) override { return false; }

    // --- contracts::IHost ------------------------------------------------------
    [[nodiscard]] contracts::Capacity totalCapacity() const noexcept override { return total_; }
    [[nodiscard]] contracts::Capacity freeCapacity() const noexcept override { return free_; }
    [[nodiscard]] const std::string& zone() const noexcept override { return zone_; }

    // --- simulated controls -----------------------------------------------------
    [[nodiscard]] const contracts::HostId& hostId() const noexcept { return hostId_; }
    [[nodiscard]] const std::string& name() const noexcept { return name_; }
    [[nodiscard]] bool down() const noexcept { return failed_ || zoneDown_; }
    [[nodiscard]] int loadPercent() const noexcept { return loadPercent_; }

    /// Physical failure of this host only.
    bool setHostFailure(bool failed, const std::string& reason);
    /// Failure of the whole zone this host belongs to.
    bool setZoneFailure(bool down, const std::string& reason);
    /// Capacity currently reserved by placed resources (maintained by the fleet).
    void setUsed(const contracts::Capacity& used) noexcept;
    void setLoadPercent(int percent) noexcept;

private:
    void refreshObserved(const std::string& reason);

    contracts::HostId hostId_;
    contracts::ResourceId resourceId_;
    std::string name_;
    std::string zone_;
    contracts::Capacity total_{};
    contracts::Capacity free_{};
    contracts::Capacity used_{};
    contracts::ResourceSpec spec_{};
    contracts::ResourceStatus status_{};
    contracts::Tags tags_{};
    bool failed_ = false;
    bool zoneDown_ = false;
    int loadPercent_ = 20;
};

/// One resource placed on a simulated host, with the priority used by the
/// scheduler when a failure forces a re-placement.
struct SimulatedPlacement {
    contracts::ResourceId resource;
    contracts::TenantId tenant;
    contracts::HostId host;
    contracts::Capacity capacity;
    std::int32_t priority = 0;
    std::string deployment;
};

/// Degraded link observed by the simulator. Link faults are one-shot
/// degradations: latency and loss stay until a later event changes them.
struct SimulatedLink {
    std::string name;
    std::string from;
    std::string to;
    std::int32_t latencyMs = 0;
    std::uint32_t lossPercent = 0;
};

/// The whole simulated infrastructure: host inventory, placements, zone state
/// and link conditions. It implements the scheduler's catalog contract, so the
/// engine's placement rules run unchanged against simulated hosts.
class SimulatedFleet final : public f3::IHostCatalog {
public:
    SimulatedFleet() = default;
    SimulatedFleet(const SimulatedFleet&) = delete;
    SimulatedFleet& operator=(const SimulatedFleet&) = delete;

    [[nodiscard]] contracts::HostId addHost(const contracts::HostId& id, std::string name,
                                            std::string zone, contracts::Capacity total);

    /// Physical failures. Return false when the state did not change.
    bool failHost(const contracts::HostId& host, const std::string& reason);
    bool recoverHost(const contracts::HostId& host);
    std::size_t failZone(std::string_view zone, const std::string& reason);
    std::size_t recoverZone(std::string_view zone);

    [[nodiscard]] bool isHostDown(const contracts::HostId& host) const;
    [[nodiscard]] bool isZoneDown(std::string_view zone) const;
    [[nodiscard]] std::size_t hostCount() const noexcept { return hosts_.size(); }
    [[nodiscard]] const SimulatedHost* findHost(const contracts::HostId& host) const;
    [[nodiscard]] std::vector<contracts::HostId> hostIds() const;

    /// Reserves capacity on a host. Fails on an unknown or down host, an already
    /// placed resource, or a capacity shortage: the simulator never overbooks.
    [[nodiscard]] contracts::Result<void> place(const SimulatedPlacement& placement);
    /// Releases a placement; a no-op when the resource is not placed.
    void unplace(const contracts::ResourceId& resource);
    [[nodiscard]] std::vector<SimulatedPlacement> placementsOn(
        const contracts::HostId& host) const;
    [[nodiscard]] std::vector<SimulatedPlacement> placementsOnDownHosts() const;
    [[nodiscard]] const std::vector<SimulatedPlacement>& placements() const noexcept {
        return placements_;
    }

    [[nodiscard]] std::optional<contracts::HostId> hostOf(
        const contracts::ResourceId& resource) const;

    void setLink(SimulatedLink link);
    [[nodiscard]] std::optional<SimulatedLink> link(std::string_view name) const;
    [[nodiscard]] std::size_t linkCount() const noexcept { return links_.size(); }

    void setLoad(const contracts::HostId& host, int percent);

    // --- f3::IHostCatalog -------------------------------------------------------
    [[nodiscard]] std::vector<contracts::IHost*> hosts() const override;
    [[nodiscard]] std::vector<contracts::ResourceId> resourcesOn(
        const contracts::HostId& host) const override;
    [[nodiscard]] contracts::Capacity usedCapacity(const contracts::HostId& host) const override;
    [[nodiscard]] std::int32_t priorityOf(const contracts::ResourceId& resource) const override;
    [[nodiscard]] contracts::Capacity capacityOf(const contracts::ResourceId& resource) const override;

private:
    struct HostSlot {
        std::unique_ptr<SimulatedHost> host;
        contracts::Capacity used;
    };

    [[nodiscard]] HostSlot* slot(const contracts::HostId& host);
    [[nodiscard]] const HostSlot* slot(const contracts::HostId& host) const;
    [[nodiscard]] const SimulatedPlacement* placementOf(
        const contracts::ResourceId& resource) const;

    std::vector<HostSlot> hosts_;
    std::vector<SimulatedPlacement> placements_;
    std::map<std::string, bool> zonesDown_;
    std::map<std::string, SimulatedLink> links_;
};

/// Event sink that makes the transcript a console would consume: every event
/// gets a single, strictly increasing sequence number.
class TranscriptSink final : public contracts::IEventSink {
public:
    void publish(const contracts::SimulationEvent& event) override;

    [[nodiscard]] const std::vector<contracts::SimulationEvent>& events() const noexcept {
        return events_;
    }
    void clear() noexcept;

private:
    std::uint64_t sequence_ = 0;
    std::vector<contracts::SimulationEvent> events_;
};

/// Stable 64-bit fingerprint of a transcript, used to prove replay determinism.
[[nodiscard]] std::uint64_t fingerprint(const std::vector<contracts::SimulationEvent>& events) noexcept;

/// Minimal JSON number extraction for generator payloads (chaos details).
[[nodiscard]] std::optional<std::int64_t> jsonInteger(std::string_view json,
                                                      std::string_view key) noexcept;
/// Minimal JSON string extraction for generator payloads (link endpoints).
[[nodiscard]] std::optional<std::string> jsonString(std::string_view json,
                                                    std::string_view key) noexcept;

}  // namespace nimbus::hotes
