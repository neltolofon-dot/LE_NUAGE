#pragma once

// Nimbus — shared value types.
// Ownership: TOLOFON Nelkaël (architecture / contracts). Do not edit without coordination.
// Rules: integer money only, strong identifiers, no raw pointers, no Qt Widgets here.

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>

namespace nimbus::contracts {

/// Simulated time in milliseconds since the beginning of the simulation.
using Tick = std::int64_t;
/// Money in the smallest monetary unit (e.g. centimes). NEVER floating point.
using Money = std::int64_t;
/// Integer bytes / MiB counters.
using Bytes = std::int64_t;

/// Compile-time-tagged 128-bit identifiers. Different tags never interconvert.
template <class Tag>
class StrongId {
public:
    using Storage = std::array<unsigned char, 16>;

    StrongId() noexcept = default;
    explicit StrongId(Storage raw) noexcept : raw_(raw) {}

    [[nodiscard]] bool isValid() const noexcept {
        for (const auto b : raw_) {
            if (b != 0) return true;
        }
        return false;
    }
    [[nodiscard]] const Storage& raw() const noexcept { return raw_; }

    [[nodiscard]] std::string toString() const noexcept;
    [[nodiscard]] static StrongId fromString(std::string_view text) noexcept;

    [[nodiscard]] bool operator==(const StrongId& other) const noexcept {
        return raw_ == other.raw_;
    }
    [[nodiscard]] bool operator!=(const StrongId& other) const noexcept {
        return !(*this == other);
    }

private:
    Storage raw_{};
};

struct OpaqueTag;
struct TenantTag;
struct ProjectTag;
struct HostTag;
struct ResourceTag;
struct UserTag;
struct RoleTag;
struct SessionTag;
struct PolicyTag;
struct SecretTag;
struct DeploymentTag;

using TenantId = StrongId<TenantTag>;
using ProjectId = StrongId<ProjectTag>;
using HostId = StrongId<HostTag>;
using ResourceId = StrongId<ResourceTag>;
using UserId = StrongId<UserTag>;
using RoleId = StrongId<RoleTag>;
using SessionId = StrongId<SessionTag>;
using PolicyId = StrongId<PolicyTag>;
using SecretId = StrongId<SecretTag>;
using DeploymentId = StrongId<DeploymentTag>;

/// Source of unpredictable 128-bit identifiers. Implementations are injectable:
/// a seeded implementation guarantees replayable demonstrations.
class IIdGenerator {
public:
    virtual ~IIdGenerator() = default;
    virtual StrongId<struct OpaqueTag> next128() = 0;
};

/// Creates any StrongId<Tag> from its public alias, e.g. makeId<TenantId>(generator).
template <class Id>
Id makeId(IIdGenerator& generator) {
    return Id(generator.next128().raw());
}

enum class ResourceKind : std::int32_t {
    Tenant,
    Project,
    Host,
    VirtualMachine,
    Container,
    Volume,
    Network,
    SecurityGroup,
    PublicAddress,
    Deployment
};
[[nodiscard]] const char* toString(ResourceKind kind) noexcept;

enum class DesiredState : std::int32_t {
    Unspecified = 0,
    Absent = 1,
    Present = 2,
    Running = 3,
    Stopped = 4
};
[[nodiscard]] const char* toString(DesiredState state) noexcept;

enum class ObservedState : std::int32_t {
    Unknown = 0,
    Pending = 1,
    Creating = 2,
    Running = 3,
    Degraded = 4,
    Stopped = 5,
    Failed = 6,
    Deleting = 7,
    Absent = 8
};
[[nodiscard]] const char* toString(ObservedState state) noexcept;

/// Resource capacity. All values are integral, saturating arithmetic is forbidden:
/// overflow is a programming error and is checked by helpers in core.
struct Capacity {
    std::int64_t cpuMilli = 0;    // milli-cores
    std::int64_t ramMiB = 0;      // mebibytes
    std::int64_t storageMiB = 0;  // mebibytes

    friend Capacity operator+(const Capacity& a, const Capacity& b) noexcept;
    friend Capacity operator-(const Capacity& a, const Capacity& b) noexcept;

    [[nodiscard]] bool operator==(const Capacity& other) const noexcept {
        return cpuMilli == other.cpuMilli && ramMiB == other.ramMiB &&
               storageMiB == other.storageMiB;
    }
    [[nodiscard]] bool operator!=(const Capacity& other) const noexcept {
        return !(*this == other);
    }

    [[nodiscard]] bool fitsWithin(const Capacity& other) const noexcept;
    [[nodiscard]] bool isNegative() const noexcept;
};

using Tags = std::map<std::string, std::string>;

struct StateTransition {
    Tick at{};
    ObservedState from = ObservedState::Unknown;
    ObservedState to = ObservedState::Unknown;
    std::string reason;
};

struct ResourceFilter {
    std::optional<ResourceKind> kind;
    std::optional<DesiredState> desired;
    std::optional<ObservedState> observed;
    std::optional<ProjectId> project;
    Tags tags;  // exact match on every supplied key/value
    std::size_t limit = 200;
};

}  // namespace nimbus::contracts

namespace std {
template <class Tag>
struct hash<nimbus::contracts::StrongId<Tag>> {
    std::size_t operator()(const nimbus::contracts::StrongId<Tag>& id) const noexcept {
        std::size_t h = 0;
        for (const auto b : id.raw()) {
            h ^= static_cast<std::size_t>(b) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
        }
        return h;
    }
};
}  // namespace std
