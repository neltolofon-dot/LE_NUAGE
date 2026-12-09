#include "nimbus/contracts/Types.hpp"

#include <cctype>
#include <utility>

namespace nimbus::contracts {
namespace {

constexpr char kHex[] = "0123456789abcdef";

}  // namespace

template <class Tag>
std::string StrongId<Tag>::toString() const noexcept {
    std::string out;
    out.reserve(32);
    for (const auto b : raw_) {
        out.push_back(kHex[(b >> 4) & 0x0F]);
        out.push_back(kHex[b & 0x0F]);
    }
    return out;
}

template <class Tag>
StrongId<Tag> StrongId<Tag>::fromString(std::string_view text) noexcept {
    StrongId<Tag> id;
    if (text.size() != 32) return id;
    auto nibble = [](char c) noexcept -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    for (std::size_t i = 0; i < 16; ++i) {
        const int hi = nibble(text[2 * i]);
        const int lo = nibble(text[2 * i + 1]);
        if (hi < 0 || lo < 0) return StrongId<Tag>{};
        id.raw_[i] = static_cast<unsigned char>((hi << 4) | lo);
    }
    return id;
}

// Explicit instantiations keep the template implementation in this translation unit
// while all tagged id types remain usable from other modules.
template class StrongId<TenantTag>;
template class StrongId<ProjectTag>;
template class StrongId<HostTag>;
template class StrongId<ResourceTag>;
template class StrongId<UserTag>;
template class StrongId<RoleTag>;
template class StrongId<SessionTag>;
template class StrongId<PolicyTag>;
template class StrongId<SecretTag>;
template class StrongId<DeploymentTag>;
template class StrongId<OpaqueTag>;

const char* toString(ResourceKind kind) noexcept {
    switch (kind) {
        case ResourceKind::Tenant: return "tenant";
        case ResourceKind::Project: return "project";
        case ResourceKind::Host: return "host";
        case ResourceKind::VirtualMachine: return "vm";
        case ResourceKind::Container: return "container";
        case ResourceKind::Volume: return "volume";
        case ResourceKind::Network: return "network";
        case ResourceKind::SecurityGroup: return "security-group";
        case ResourceKind::PublicAddress: return "public-address";
        case ResourceKind::Deployment: return "deployment";
    }
    return "unknown";
}

const char* toString(DesiredState state) noexcept {
    switch (state) {
        case DesiredState::Unspecified: return "unspecified";
        case DesiredState::Absent: return "absent";
        case DesiredState::Present: return "present";
        case DesiredState::Running: return "running";
        case DesiredState::Stopped: return "stopped";
    }
    return "unknown";
}

const char* toString(ObservedState state) noexcept {
    switch (state) {
        case ObservedState::Unknown: return "unknown";
        case ObservedState::Pending: return "pending";
        case ObservedState::Creating: return "creating";
        case ObservedState::Running: return "running";
        case ObservedState::Degraded: return "degraded";
        case ObservedState::Stopped: return "stopped";
        case ObservedState::Failed: return "failed";
        case ObservedState::Deleting: return "deleting";
        case ObservedState::Absent: return "absent";
    }
    return "unknown";
}

Capacity operator+(const Capacity& a, const Capacity& b) noexcept {
    return Capacity{a.cpuMilli + b.cpuMilli, a.ramMiB + b.ramMiB,
                    a.storageMiB + b.storageMiB};
}

Capacity operator-(const Capacity& a, const Capacity& b) noexcept {
    return Capacity{a.cpuMilli - b.cpuMilli, a.ramMiB - b.ramMiB,
                    a.storageMiB - b.storageMiB};
}

bool Capacity::fitsWithin(const Capacity& other) const noexcept {
    return cpuMilli <= other.cpuMilli && ramMiB <= other.ramMiB &&
           storageMiB <= other.storageMiB;
}

bool Capacity::isNegative() const noexcept {
    return cpuMilli < 0 || ramMiB < 0 || storageMiB < 0;
}

}  // namespace nimbus::contracts
