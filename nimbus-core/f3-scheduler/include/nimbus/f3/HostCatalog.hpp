#pragma once

// Nimbus - scheduler view of the host fleet (owner: Steve, F3).
// Hosts are borrowed pointers, never owned. The catalog is the only place that
// knows which resource is placed on which host: IHost deliberately exposes no
// placement information in the shared contracts.

#include <optional>
#include <vector>

#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::f3 {

class IHostCatalog {
public:
    virtual ~IHostCatalog() = default;

    /// All hosts visible to the scheduler. Order must be stable between calls.
    [[nodiscard]] virtual std::vector<contracts::IHost*> hosts() const = 0;

    /// Resources currently placed on the host, including degraded ones.
    [[nodiscard]] virtual std::vector<contracts::ResourceId> resourcesOn(
        const contracts::HostId& host) const = 0;

    /// Placement of a resource, if it is placed at all.
    [[nodiscard]] virtual std::optional<contracts::HostId> hostOf(
        const contracts::ResourceId& resource) const = 0;

    /// Capacity already consumed by placed resources. Never negative.
    [[nodiscard]] virtual contracts::Capacity usedCapacity(const contracts::HostId& host) const = 0;

    /// Priority recorded for a placed resource; higher means more important.
    /// The default (0) makes every resource non-preemptible by a higher priority.
    [[nodiscard]] virtual std::int32_t priorityOf(const contracts::ResourceId& resource) const {
        (void)resource;
        return 0;
    }

    /// Capacity reserved by a placed resource, used to size a preemption.
    /// The default (zero) fails closed: no preemption is possible.
    [[nodiscard]] virtual contracts::Capacity capacityOf(
        const contracts::ResourceId& resource) const {
        (void)resource;
        return {};
    }
};

}  // namespace nimbus::f3
