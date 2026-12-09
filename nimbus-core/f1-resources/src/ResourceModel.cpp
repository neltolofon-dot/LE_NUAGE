#include "nimbus/f1/ResourceModel.hpp"

#include <algorithm>
#include <utility>

#include "nimbus/f2/Cidr.hpp"

namespace nimbus::f1 {
namespace {

contracts::Capacity clampNonNegative(const contracts::Capacity& capacity) noexcept {
    return contracts::Capacity{std::max<std::int64_t>(0, capacity.cpuMilli),
                               std::max<std::int64_t>(0, capacity.ramMiB),
                               std::max<std::int64_t>(0, capacity.storageMiB)};
}

}  // namespace

bool applyObserved(ResourceFields& fields, const contracts::ResourceStatus& observed) {
    const bool unchanged = fields.status.observed == observed.observed &&
                           fields.status.detail == observed.detail &&
                           fields.status.placedOn == observed.placedOn;
    if (unchanged) return false;

    contracts::StateTransition transition;
    transition.at = observed.since;
    transition.from = fields.status.observed;
    transition.to = observed.observed;
    transition.reason = observed.detail;

    fields.status.observed = observed.observed;
    fields.status.since = observed.since;
    fields.status.detail = observed.detail;
    fields.status.placedOn = observed.placedOn;
    fields.status.history.push_back(std::move(transition));
    return true;
}

HostResource::HostResource(ResourceFields fields, contracts::Capacity used)
    : ResourceImpl<contracts::IHost>(std::move(fields)), used_(used) {}

contracts::Capacity HostResource::freeCapacity() const noexcept {
    return clampNonNegative(totalCapacity() - used_);
}

contracts::Capacity HostResource::usedCapacity() const noexcept { return used_; }

NetworkResource::NetworkResource(ResourceFields fields, std::string cidr)
    : ResourceImpl<contracts::INetwork>(std::move(fields)), cidr_(std::move(cidr)) {}

bool NetworkResource::overlaps(const contracts::INetwork& other) const {
    const auto mine = f2::Cidr::parse(cidr_);
    const auto theirs = f2::Cidr::parse(other.cidr());
    if (!mine || !theirs) return false;
    return mine.value().overlaps(theirs.value());
}

PublicAddressResource::PublicAddressResource(ResourceFields fields, std::string address)
    : ResourceImpl<contracts::IResource>(std::move(fields)), address_(std::move(address)) {}

DeploymentResource::DeploymentResource(ResourceFields fields, std::size_t desired,
                                       std::size_t healthy)
    : ResourceImpl<contracts::IDeployment>(std::move(fields)),
      desired_(desired),
      healthy_(healthy) {}

std::unique_ptr<contracts::IResource> makeResource(ResourceFields fields,
                                                  const ResourceExtras& extras) {
    switch (fields.spec.kind) {
        case contracts::ResourceKind::Tenant:
            return std::make_unique<TenantResource>(std::move(fields));
        case contracts::ResourceKind::Project:
            return std::make_unique<ProjectResource>(std::move(fields));
        case contracts::ResourceKind::Host:
            return std::make_unique<HostResource>(std::move(fields), extras.hostUsed);
        case contracts::ResourceKind::VirtualMachine:
        case contracts::ResourceKind::Container:
            return std::make_unique<VmResource>(std::move(fields));
        case contracts::ResourceKind::Volume:
            return std::make_unique<VolumeResource>(std::move(fields));
        case contracts::ResourceKind::Network:
            return std::make_unique<NetworkResource>(std::move(fields), extras.cidr);
        case contracts::ResourceKind::SecurityGroup:
            return std::make_unique<SecurityGroupResource>(std::move(fields));
        case contracts::ResourceKind::PublicAddress:
            return std::make_unique<PublicAddressResource>(std::move(fields), extras.address);
        case contracts::ResourceKind::Deployment:
            return std::make_unique<DeploymentResource>(std::move(fields), extras.desiredInstances,
                                                        extras.healthyInstances);
    }
    return nullptr;
}

}  // namespace nimbus::f1
