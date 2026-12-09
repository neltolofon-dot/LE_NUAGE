#include "nimbus/hotes/Simulation.hpp"

#include <algorithm>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

namespace nimbus::hotes {
namespace {

const char* kHealthyDetail = "hôte simulé sain";

}  // namespace

SimulatedHost::SimulatedHost(contracts::HostId id, std::string name, std::string zone,
                             contracts::Capacity total)
    : hostId_(id),
      resourceId_(id.raw()),
      name_(std::move(name)),
      zone_(std::move(zone)),
      total_(total),
      free_(total) {
    spec_.kind = contracts::ResourceKind::Host;
    spec_.name = name_;
    spec_.availabilityZone = zone_;
    spec_.requested = total_;
    status_.observed = contracts::ObservedState::Running;
    status_.detail = kHealthyDetail;
}

bool SimulatedHost::setHostFailure(bool failed, const std::string& reason) {
    if (failed_ == failed) return false;
    failed_ = failed;
    refreshObserved(reason);
    return true;
}

bool SimulatedHost::setZoneFailure(bool down, const std::string& reason) {
    if (zoneDown_ == down) return false;
    zoneDown_ = down;
    refreshObserved(reason);
    return true;
}

void SimulatedHost::setUsed(const contracts::Capacity& used) noexcept {
    used_ = used;
    free_ = total_ - used;
}

void SimulatedHost::setLoadPercent(int percent) noexcept {
    loadPercent_ = std::clamp(percent, 0, 100);
}

void SimulatedHost::refreshObserved(const std::string& reason) {
    status_.observed = down() ? contracts::ObservedState::Failed
                              : contracts::ObservedState::Running;
    status_.detail = down() ? reason : kHealthyDetail;
}

contracts::HostId SimulatedFleet::addHost(const contracts::HostId& id, std::string name,
                                          std::string zone, contracts::Capacity total) {
    auto host = std::make_unique<SimulatedHost>(id, std::move(name), std::move(zone), total);
    hosts_.push_back(HostSlot{std::move(host), contracts::Capacity{}});
    return id;
}

bool SimulatedFleet::failHost(const contracts::HostId& host, const std::string& reason) {
    HostSlot* slotPtr = slot(host);
    if (slotPtr == nullptr) return false;
    return slotPtr->host->setHostFailure(true, reason);
}

bool SimulatedFleet::recoverHost(const contracts::HostId& host) {
    HostSlot* slotPtr = slot(host);
    if (slotPtr == nullptr) return false;
    return slotPtr->host->setHostFailure(false, kHealthyDetail);
}

std::size_t SimulatedFleet::failZone(std::string_view zone, const std::string& reason) {
    std::size_t changed = 0;
    for (auto& hostSlot : hosts_) {
        if (hostSlot.host->zone() != zone) continue;
        if (hostSlot.host->setZoneFailure(true, reason)) ++changed;
    }
    if (changed > 0) zonesDown_[std::string(zone)] = true;
    return changed;
}

std::size_t SimulatedFleet::recoverZone(std::string_view zone) {
    std::size_t changed = 0;
    for (auto& hostSlot : hosts_) {
        if (hostSlot.host->zone() != zone) continue;
        if (hostSlot.host->setZoneFailure(false, kHealthyDetail)) ++changed;
    }
    zonesDown_.erase(std::string(zone));
    return changed;
}

bool SimulatedFleet::isHostDown(const contracts::HostId& host) const {
    const HostSlot* hostSlot = slot(host);
    return hostSlot == nullptr || hostSlot->host->down();
}

bool SimulatedFleet::isZoneDown(std::string_view zone) const {
    const auto found = zonesDown_.find(std::string(zone));
    return found != zonesDown_.end() && found->second;
}

const SimulatedHost* SimulatedFleet::findHost(const contracts::HostId& host) const {
    const HostSlot* hostSlot = slot(host);
    return hostSlot == nullptr ? nullptr : hostSlot->host.get();
}

std::vector<contracts::HostId> SimulatedFleet::hostIds() const {
    std::vector<contracts::HostId> out;
    out.reserve(hosts_.size());
    for (const auto& hostSlot : hosts_) out.push_back(hostSlot.host->hostId());
    return out;
}

contracts::Result<void> SimulatedFleet::place(const SimulatedPlacement& placement) {
    HostSlot* hostSlot = slot(placement.host);
    if (hostSlot == nullptr) {
        return contracts::Error{contracts::ErrorCode::NotFound,
                                "hôte simulé inconnu: " + placement.host.toString()};
    }
    if (hostSlot->host->down()) {
        return contracts::Error{contracts::ErrorCode::Unavailable,
                                "hôte simulé indisponible: " + placement.host.toString()};
    }
    if (placementOf(placement.resource) != nullptr) {
        return contracts::Error{contracts::ErrorCode::AlreadyExists,
                                "ressource déjà placée: " + placement.resource.toString()};
    }
    const contracts::Capacity after = hostSlot->used + placement.capacity;
    if (!after.fitsWithin(hostSlot->host->totalCapacity()) || after.isNegative()) {
        return contracts::Error{contracts::ErrorCode::QuotaExceeded,
                                "capacité insuffisante sur " + placement.host.toString()};
    }
    hostSlot->used = after;
    hostSlot->host->setUsed(after);
    placements_.push_back(placement);
    return {};
}

void SimulatedFleet::unplace(const contracts::ResourceId& resource) {
    const auto found = std::find_if(
        placements_.begin(), placements_.end(),
        [&resource](const SimulatedPlacement& placement) { return placement.resource == resource; });
    if (found == placements_.end()) return;
    HostSlot* hostSlot = slot(found->host);
    if (hostSlot != nullptr) {
        const contracts::Capacity used =
            hostSlot->used - found->capacity;
        hostSlot->used = used.isNegative() ? contracts::Capacity{} : used;
        hostSlot->host->setUsed(hostSlot->used);
    }
    placements_.erase(found);
}

std::vector<SimulatedPlacement> SimulatedFleet::placementsOn(
    const contracts::HostId& host) const {
    std::vector<SimulatedPlacement> out;
    for (const auto& placement : placements_) {
        if (placement.host == host) out.push_back(placement);
    }
    return out;
}

std::vector<SimulatedPlacement> SimulatedFleet::placementsOnDownHosts() const {
    std::vector<SimulatedPlacement> out;
    for (const auto& placement : placements_) {
        const HostSlot* hostSlot = slot(placement.host);
        if (hostSlot == nullptr || hostSlot->host->down()) out.push_back(placement);
    }
    return out;
}

std::optional<contracts::HostId> SimulatedFleet::hostOf(
    const contracts::ResourceId& resource) const {
    const SimulatedPlacement* placement = placementOf(resource);
    if (placement == nullptr) return std::nullopt;
    return placement->host;
}

void SimulatedFleet::setLink(SimulatedLink link) {
    links_[link.name] = std::move(link);
}

std::optional<SimulatedLink> SimulatedFleet::link(std::string_view name) const {
    const auto found = links_.find(std::string(name));
    if (found == links_.end()) return std::nullopt;
    return found->second;
}

void SimulatedFleet::setLoad(const contracts::HostId& host, int percent) {
    HostSlot* hostSlot = slot(host);
    if (hostSlot != nullptr) hostSlot->host->setLoadPercent(percent);
}

std::vector<contracts::IHost*> SimulatedFleet::hosts() const {
    std::vector<contracts::IHost*> out;
    out.reserve(hosts_.size());
    for (const auto& hostSlot : hosts_) out.push_back(hostSlot.host.get());
    return out;
}

std::vector<contracts::ResourceId> SimulatedFleet::resourcesOn(
    const contracts::HostId& host) const {
    std::vector<contracts::ResourceId> out;
    for (const auto& placement : placements_) {
        if (placement.host == host) out.push_back(placement.resource);
    }
    return out;
}

contracts::Capacity SimulatedFleet::usedCapacity(const contracts::HostId& host) const {
    const HostSlot* hostSlot = slot(host);
    return hostSlot == nullptr ? contracts::Capacity{} : hostSlot->used;
}

std::int32_t SimulatedFleet::priorityOf(const contracts::ResourceId& resource) const {
    const SimulatedPlacement* placement = placementOf(resource);
    return placement == nullptr ? 0 : placement->priority;
}

contracts::Capacity SimulatedFleet::capacityOf(const contracts::ResourceId& resource) const {
    const SimulatedPlacement* placement = placementOf(resource);
    return placement == nullptr ? contracts::Capacity{} : placement->capacity;
}

SimulatedFleet::HostSlot* SimulatedFleet::slot(const contracts::HostId& host) {
    for (auto& hostSlot : hosts_) {
        if (hostSlot.host->hostId() == host) return &hostSlot;
    }
    return nullptr;
}

const SimulatedFleet::HostSlot* SimulatedFleet::slot(const contracts::HostId& host) const {
    for (const auto& hostSlot : hosts_) {
        if (hostSlot.host->hostId() == host) return &hostSlot;
    }
    return nullptr;
}

const SimulatedPlacement* SimulatedFleet::placementOf(
    const contracts::ResourceId& resource) const {
    for (const auto& placement : placements_) {
        if (placement.resource == resource) return &placement;
    }
    return nullptr;
}

void TranscriptSink::publish(const contracts::SimulationEvent& event) {
    contracts::SimulationEvent copy = event;
    copy.sequence = ++sequence_;
    events_.push_back(std::move(copy));
}

void TranscriptSink::clear() noexcept {
    sequence_ = 0;
    events_.clear();
}

std::uint64_t fingerprint(const std::vector<contracts::SimulationEvent>& events) noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    const auto mix = [&hash](std::string_view text) {
        for (const char raw : text) {
            hash ^= static_cast<unsigned char>(raw);
            hash *= 1099511628211ULL;
        }
    };
    for (const auto& event : events) {
        mix(std::to_string(event.at));
        mix("|");
        mix(event.type);
        mix("|");
        mix(event.subject);
        mix("|");
        mix(event.detail);
        mix("|");
        mix(std::to_string(event.sequence));
        mix("\n");
    }
    return hash;
}

std::optional<std::int64_t> jsonInteger(std::string_view json, std::string_view key) noexcept {
    const std::string needle = "\"" + std::string(key) + "\":";
    const auto at = json.find(needle);
    if (at == std::string_view::npos) return std::nullopt;
    std::string_view rest = json.substr(at + needle.size());
    while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) rest.remove_prefix(1);
    std::int64_t value = 0;
    const char* begin = rest.data();
    const char* end = rest.data() + rest.size();
    if (begin == end || *begin == '-') return std::nullopt;
    const auto parsed = std::from_chars(begin, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr == begin) return std::nullopt;
    return value;
}

std::optional<std::string> jsonString(std::string_view json, std::string_view key) noexcept {
    const std::string needle = "\"" + std::string(key) + "\":\"";
    const auto at = json.find(needle);
    if (at == std::string_view::npos) return std::nullopt;
    std::size_t index = at + needle.size();
    std::string out;
    while (index < json.size()) {
        const char c = json[index];
        if (c == '"') return out;
        if (c == '\\' && index + 1 < json.size()) {
            const char escaped = json[index + 1];
            if (escaped == '"' || escaped == '\\') {
                out.push_back(escaped);
                index += 2;
                continue;
            }
        }
        out.push_back(c);
        ++index;
    }
    return std::nullopt;
}

}  // namespace nimbus::hotes
