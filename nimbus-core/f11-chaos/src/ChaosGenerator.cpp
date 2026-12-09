#include "nimbus/f11/ChaosGenerator.hpp"

#include <algorithm>
#include <cstddef>
#include <numeric>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace nimbus::f11 {
namespace {

/// JSON string escaping (quotes, backslashes, control characters). Never emits
/// anything but valid ASCII/UTF-8 passthrough: names come from the inventory.
std::string jsonEscape(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 8);
    constexpr char kHex[] = "0123456789abcdef";
    for (const char rawChar : text) {
        const auto c = static_cast<unsigned char>(rawChar);
        switch (c) {
            case '"':
                out += "\\\"";
                break;
            case '\\':
                out += "\\\\";
                break;
            case '\b':
                out += "\\b";
                break;
            case '\f':
                out += "\\f";
                break;
            case '\n':
                out += "\\n";
                break;
            case '\r':
                out += "\\r";
                break;
            case '\t':
                out += "\\t";
                break;
            default:
                if (c < 0x20U) {
                    out += "\\u00";
                    out.push_back(kHex[(c >> 4U) & 0x0FU]);
                    out.push_back(kHex[c & 0x0FU]);
                } else {
                    out.push_back(rawChar);
                }
                break;
        }
    }
    return out;
}

/// Common JSON prefix shared by every detail payload: seed, stream and type.
std::string detailHead(std::uint64_t seed, std::string_view type) {
    return "{\"seed\":" + std::to_string(seed) + ",\"stream\":\"" +
           std::string(ChaosGenerator::kStreamLabel) + "\",\"type\":\"" +
           std::string(type) + "\"";
}

/// Uniform value in [lo, hi] (inclusive) driven by the injected stream.
contracts::Tick randomInclusive(contracts::IDeterministicRng& rng, contracts::Tick lo,
                                contracts::Tick hi) {
    if (hi <= lo) return lo;
    const auto span = static_cast<std::uint64_t>(hi - lo) + 1U;
    return lo + static_cast<contracts::Tick>(rng.nextUint64() % span);
}

/// Deterministic Fisher-Yates permutation of [0, n).
std::vector<std::size_t> shuffledIndices(contracts::IDeterministicRng& rng, std::size_t n) {
    std::vector<std::size_t> idx(n);
    std::iota(idx.begin(), idx.end(), std::size_t{0});
    for (std::size_t i = 0; i + 1 < n; ++i) {
        const auto remaining = static_cast<std::uint32_t>(n - i);
        const std::size_t j = i + static_cast<std::size_t>(rng.bounded(remaining));
        std::swap(idx[i], idx[j]);
    }
    return idx;
}

contracts::Tick repairDelay(contracts::IDeterministicRng& rng, const ChaosProfile& profile) {
    return randomInclusive(rng, profile.minRepairDelayMs, profile.maxRepairDelayMs);
}

bool containsInterval(const std::map<std::string, std::vector<ChaosSchedule::Interval>>& map,
                      const std::string& key, contracts::Tick at) {
    const auto it = map.find(key);
    if (it == map.end()) return false;
    for (const auto& interval : it->second) {
        if (at >= interval.start && at < interval.end) return true;
    }
    return false;
}

void sortIntervals(std::map<std::string, std::vector<ChaosSchedule::Interval>>& map) {
    for (auto& entry : map) {
        std::sort(entry.second.begin(), entry.second.end(),
                  [](const ChaosSchedule::Interval& a, const ChaosSchedule::Interval& b) {
                      return a.start < b.start;
                  });
    }
}

}  // namespace

bool ChaosProfile::isValid() const noexcept {
    if (horizon <= 0) return false;
    if (minRepairDelayMs <= 0) return false;
    if (maxRepairDelayMs < minRepairDelayMs) return false;
    if (maxRepairDelayMs > horizon) return false;
    if (minLatencyMs < 1) return false;
    if (maxLatencyMs < minLatencyMs) return false;
    if (minLossPercent > 100U) return false;
    if (maxLossPercent < minLossPercent) return false;
    if (maxLossPercent > 100U) return false;
    return true;
}

std::string ChaosProfile::validationError() const {
    if (horizon <= 0) return "horizon must be positive";
    if (minRepairDelayMs <= 0) return "minRepairDelayMs must be positive";
    if (maxRepairDelayMs < minRepairDelayMs) return "maxRepairDelayMs below minRepairDelayMs";
    if (maxRepairDelayMs > horizon) return "maxRepairDelayMs exceeds horizon";
    if (minLatencyMs < 1) return "minLatencyMs must be at least 1";
    if (maxLatencyMs < minLatencyMs) return "maxLatencyMs below minLatencyMs";
    if (minLossPercent > 100U) return "minLossPercent above 100";
    if (maxLossPercent < minLossPercent) return "maxLossPercent below minLossPercent";
    if (maxLossPercent > 100U) return "maxLossPercent above 100";
    return {};
}

const std::vector<contracts::SimulationEvent>& ChaosSchedule::failuresOf(
    const contracts::HostId& host) const {
    static const std::vector<contracts::SimulationEvent> kEmpty;
    const auto it = hostFailures_.find(host.toString());
    return it == hostFailures_.end() ? kEmpty : it->second;
}

bool ChaosSchedule::isHostDownAt(const contracts::HostId& host, contracts::Tick at) const {
    const std::string key = host.toString();
    if (containsInterval(hostDown_, key, at)) return true;
    const auto zoneIt = hostZone_.find(key);
    if (zoneIt == hostZone_.end()) return false;
    return containsInterval(zoneDown_, zoneIt->second, at);
}

bool ChaosSchedule::isZoneDownAt(std::string_view zone, contracts::Tick at) const {
    return containsInterval(zoneDown_, std::string(zone), at);
}

ChaosGenerator::ChaosGenerator(contracts::IDeterministicRng& rng, std::uint64_t seed,
                               ChaosProfile profile)
    : rng_(rng), seed_(seed), profile_(profile), root_(rng_.fork(kStreamLabel)) {
    // Defensive: an injected RNG must supply a fork, but never crash if it does
    // not. Falling back keeps the generator deterministic and usable.
    if (!root_) {
        root_ = std::make_unique<contracts::SplitMix64Rng>(seed_);
    }
}

contracts::Result<ChaosSchedule> ChaosGenerator::generate(
    const ChaosInventory& inventory) const {
    if (!profile_.isValid()) {
        return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                "invalid chaos profile: " + profile_.validationError()};
    }

    // Validate identifiers: non-empty, and unique within their category.
    std::set<std::string> hostIds;
    std::set<std::string> zoneNames;
    std::set<std::string> linkNames;
    for (const auto& host : inventory.hosts) {
        if (host.zone.empty()) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "host has an empty zone name"};
        }
        const std::string key = host.id.toString();
        if (!hostIds.insert(key).second) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "duplicate host id in inventory"};
        }
    }
    for (const auto& zone : inventory.zones) {
        if (zone.empty()) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "empty zone name in inventory"};
        }
        if (!zoneNames.insert(zone).second) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "duplicate zone name in inventory"};
        }
    }
    for (const auto& link : inventory.links) {
        if (link.name.empty()) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "empty link name in inventory"};
        }
        if (!linkNames.insert(link.name).second) {
            return contracts::Error{contracts::ErrorCode::InvalidArgument,
                                    "duplicate link name in inventory"};
        }
    }

    ChaosSchedule schedule;
    schedule.seed_ = seed_;
    schedule.streamLabel_ = std::string(kStreamLabel);
    for (const auto& host : inventory.hosts) {
        schedule.hostZone_[host.id.toString()] = host.zone;
    }

    // Empty inventory: a valid but empty schedule (no crash, no events).
    if (inventory.hosts.empty() && inventory.zones.empty() && inventory.links.empty()) {
        return schedule;
    }

    std::vector<contracts::SimulationEvent> events;
    events.reserve(4U * (static_cast<std::size_t>(profile_.hostFailureCount) +
                         static_cast<std::size_t>(profile_.zoneFailureCount) +
                         static_cast<std::size_t>(profile_.linkDegradationCount) +
                         static_cast<std::size_t>(profile_.loadSpikeCount) + 1U));

    const auto horizon = profile_.horizon;

    // --- Host failures: one episode per selected host, each with recovery. ---
    if (!inventory.hosts.empty() && profile_.hostFailureCount > 0U) {
        const auto stream = root_->fork("hosts");
        if (stream) {
            const std::size_t count = std::min<std::size_t>(
                profile_.hostFailureCount, inventory.hosts.size());
            const auto order = shuffledIndices(*stream, inventory.hosts.size());
            for (std::size_t i = 0; i < count; ++i) {
                const HostEntry& host = inventory.hosts[order[i]];
                const contracts::Tick delay = repairDelay(*stream, profile_);
                const contracts::Tick latestStart = horizon - delay;
                if (latestStart < 0) continue;
                const contracts::Tick start = randomInclusive(*stream, 0, latestStart);
                const contracts::Tick end = start + delay;
                const std::string key = host.id.toString();
                const std::string safeHost = jsonEscape(key);
                const std::string safeZone = jsonEscape(host.zone);

                contracts::SimulationEvent failed;
                failed.at = start;
                failed.type = std::string(kHostFailed);
                failed.subject = key;
                failed.detail = detailHead(seed_, kHostFailed) + ",\"host\":\"" + safeHost +
                                "\",\"zone\":\"" + safeZone +
                                "\",\"repairDelayMs\":" + std::to_string(delay) + "}";
                events.push_back(failed);

                contracts::SimulationEvent recovered;
                recovered.at = end;
                recovered.type = std::string(kHostRecovered);
                recovered.subject = key;
                recovered.detail = detailHead(seed_, kHostRecovered) + ",\"host\":\"" + safeHost +
                                   "\",\"zone\":\"" + safeZone +
                                   "\",\"downtimeMs\":" + std::to_string(delay) + "}";
                events.push_back(recovered);

                schedule.hostDown_[key].push_back(ChaosSchedule::Interval{start, end});
            }
        }
    }

    // --- Zone failures: one episode per selected zone, each with recovery. ---
    if (!inventory.zones.empty() && profile_.zoneFailureCount > 0U) {
        const auto stream = root_->fork("zones");
        if (stream) {
            const std::size_t count =
                std::min<std::size_t>(profile_.zoneFailureCount, inventory.zones.size());
            const auto order = shuffledIndices(*stream, inventory.zones.size());
            for (std::size_t i = 0; i < count; ++i) {
                const std::string& zone = inventory.zones[order[i]];
                const contracts::Tick delay = repairDelay(*stream, profile_);
                const contracts::Tick latestStart = horizon - delay;
                if (latestStart < 0) continue;
                const contracts::Tick start = randomInclusive(*stream, 0, latestStart);
                const contracts::Tick end = start + delay;
                const std::string safeZone = jsonEscape(zone);

                contracts::SimulationEvent failed;
                failed.at = start;
                failed.type = std::string(kZoneFailed);
                failed.subject = zone;
                failed.detail = detailHead(seed_, kZoneFailed) + ",\"zone\":\"" + safeZone +
                                "\",\"repairDelayMs\":" + std::to_string(delay) + "}";
                events.push_back(failed);

                contracts::SimulationEvent recovered;
                recovered.at = end;
                recovered.type = std::string(kZoneRecovered);
                recovered.subject = zone;
                recovered.detail = detailHead(seed_, kZoneRecovered) + ",\"zone\":\"" + safeZone +
                                   "\",\"downtimeMs\":" + std::to_string(delay) + "}";
                events.push_back(recovered);

                schedule.zoneDown_[zone].push_back(ChaosSchedule::Interval{start, end});
            }
        }
    }

    // --- Link degradation: latency or loss, bounded by the profile. ---
    if (!inventory.links.empty() && profile_.linkDegradationCount > 0U) {
        const auto stream = root_->fork("links");
        if (stream) {
            const std::size_t count =
                std::min<std::size_t>(profile_.linkDegradationCount, inventory.links.size());
            const auto order = shuffledIndices(*stream, inventory.links.size());
            for (std::size_t i = 0; i < count; ++i) {
                const LinkEntry& link = inventory.links[order[i]];
                const contracts::Tick at = randomInclusive(*stream, 0, horizon);
                const std::string safeName = jsonEscape(link.name);
                const std::string safeFrom = jsonEscape(link.from);
                const std::string safeTo = jsonEscape(link.to);
                const bool latency = stream->bounded(2U) == 0U;

                contracts::SimulationEvent event;
                event.at = at;
                event.subject = link.name;
                if (latency) {
                    const contracts::Tick value = randomInclusive(
                        *stream, profile_.minLatencyMs, profile_.maxLatencyMs);
                    event.type = std::string(kLinkLatency);
                    event.detail = detailHead(seed_, kLinkLatency) + ",\"link\":\"" + safeName +
                                   "\",\"from\":\"" + safeFrom + "\",\"to\":\"" + safeTo +
                                   "\",\"latencyMs\":" + std::to_string(value) + "}";
                } else {
                    const contracts::Tick value = randomInclusive(
                        *stream, profile_.minLossPercent, profile_.maxLossPercent);
                    event.type = std::string(kLinkLoss);
                    event.detail = detailHead(seed_, kLinkLoss) + ",\"link\":\"" + safeName +
                                   "\",\"from\":\"" + safeFrom + "\",\"to\":\"" + safeTo +
                                   "\",\"lossPercent\":" + std::to_string(value) + "}";
                }
                events.push_back(std::move(event));
            }
        }
    }

    // --- Load spikes: a spike followed by a normalisation on the same host. ---
    if (!inventory.hosts.empty() && profile_.loadSpikeCount > 0U) {
        const auto stream = root_->fork("load");
        if (stream) {
            const std::size_t count =
                std::min<std::size_t>(profile_.loadSpikeCount, inventory.hosts.size());
            const auto order = shuffledIndices(*stream, inventory.hosts.size());
            for (std::size_t i = 0; i < count; ++i) {
                const HostEntry& host = inventory.hosts[order[i]];
                const contracts::Tick delay = repairDelay(*stream, profile_);
                const contracts::Tick latestStart = horizon - delay;
                if (latestStart < 0) continue;
                const contracts::Tick start = randomInclusive(*stream, 0, latestStart);
                const contracts::Tick end = start + delay;
                const std::uint32_t loadPercent =
                    70U + stream->bounded(30U);  // 70..99 %
                const std::string safeHost = jsonEscape(host.id.toString());
                const std::string safeZone = jsonEscape(host.zone);

                contracts::SimulationEvent spike;
                spike.at = start;
                spike.type = std::string(kLoadSpike);
                spike.subject = host.id.toString();
                spike.detail = detailHead(seed_, kLoadSpike) + ",\"host\":\"" + safeHost +
                               "\",\"zone\":\"" + safeZone +
                               "\",\"loadPercent\":" + std::to_string(loadPercent) + "}";
                events.push_back(spike);

                contracts::SimulationEvent normal;
                normal.at = end;
                normal.type = std::string(kLoadNormal);
                normal.subject = host.id.toString();
                // A normalisation event reports normal load, not the spike value:
                // the controller must see the load actually going down.
                constexpr std::uint32_t kNormalLoadPercent = 25;
                normal.detail = detailHead(seed_, kLoadNormal) + ",\"host\":\"" + safeHost +
                                "\",\"zone\":\"" + safeZone +
                                "\",\"loadPercent\":" + std::to_string(kNormalLoadPercent) + "}";
                events.push_back(normal);
            }
        }
    }

    // Stable order by time; ties keep generation order. Sequence is assigned
    // once, in sorted order, so it is strictly increasing and never reused.
    std::stable_sort(events.begin(), events.end(),
                     [](const contracts::SimulationEvent& a,
                        const contracts::SimulationEvent& b) { return a.at < b.at; });
    for (std::size_t i = 0; i < events.size(); ++i) {
        events[i].sequence = static_cast<std::uint64_t>(i) + 1U;
    }

    schedule.events_ = std::move(events);
    for (const auto& event : schedule.events_) {
        if (event.type == std::string(kHostFailed)) {
            schedule.hostFailures_[event.subject].push_back(event);
        }
    }
    sortIntervals(schedule.hostDown_);
    sortIntervals(schedule.zoneDown_);

    return schedule;
}

}  // namespace nimbus::f11
