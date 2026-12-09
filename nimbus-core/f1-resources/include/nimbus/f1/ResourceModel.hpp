#pragma once

// Nimbus - polymorphic cloud resource model (owner: Steve, F1).
// Concrete resources derive from the shared contracts interfaces (IResource, IHost,
// IVirtualMachine, INetwork, IVolume, IDeployment) through ResourceImpl<Interface>,
// which implements every shared accessor and the idempotent reconcile() step.
//
// The objects are in-memory views loaded from engine.sqlite by ResourceStore; they
// never own the database. IDs, tenant and project are immutable once constructed.

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::f1 {

/// Complete persisted state of one resource row (plus its tags and history).
struct ResourceFields {
    contracts::ResourceId id;
    contracts::TenantId tenant;
    std::optional<contracts::ProjectId> project;
    std::optional<contracts::DeploymentId> deployment;  // parent deployment for instances
    contracts::ResourceSpec spec;
    contracts::ResourceStatus status;
    contracts::Tags tags;
    contracts::Tick createdAt = 0;
    contracts::Tick updatedAt = 0;
};

/// Extra columns that only some resource families need.
struct ResourceExtras {
    contracts::Capacity hostUsed;          // sum of the capacities placed on this host
    std::size_t desiredInstances = 0;      // deployments only
    std::size_t healthyInstances = 0;      // deployments only
    std::string cidr;                      // networks only
    std::string address;                   // public addresses only
};

/// Applies an observed status. Returns true only when the observed state, detail or
/// placement actually changed, which keeps reconciliation idempotent. The transition is
/// appended to the local history; observed.history is not adopted (the store owns history).
[[nodiscard]] bool applyObserved(ResourceFields& fields,
                                 const contracts::ResourceStatus& observed);

/// Generic home-made adapter shared by every concrete resource family.
template <class Interface>
class ResourceImpl : public Interface {
public:
    explicit ResourceImpl(ResourceFields fields) : fields_(std::move(fields)) {}

    [[nodiscard]] const contracts::ResourceId& id() const noexcept override { return fields_.id; }
    [[nodiscard]] contracts::TenantId tenantId() const noexcept override { return fields_.tenant; }
    [[nodiscard]] std::optional<contracts::ProjectId> projectId() const noexcept override {
        return fields_.project;
    }
    [[nodiscard]] const contracts::ResourceSpec& spec() const noexcept override {
        return fields_.spec;
    }
    [[nodiscard]] const contracts::ResourceStatus& status() const noexcept override {
        return fields_.status;
    }
    [[nodiscard]] const contracts::Tags& tags() const noexcept override { return fields_.tags; }
    bool reconcile(const contracts::ResourceStatus& observed) override {
        return applyObserved(fields_, observed);
    }

    [[nodiscard]] const ResourceFields& fields() const noexcept { return fields_; }
    [[nodiscard]] ResourceFields& mutableFields() noexcept { return fields_; }

private:
    ResourceFields fields_;
};

class TenantResource final : public ResourceImpl<contracts::IResource> {
public:
    using ResourceImpl::ResourceImpl;
    [[nodiscard]] contracts::ResourceKind kind() const noexcept override {
        return contracts::ResourceKind::Tenant;
    }
};

class ProjectResource final : public ResourceImpl<contracts::IResource> {
public:
    using ResourceImpl::ResourceImpl;
    [[nodiscard]] contracts::ResourceKind kind() const noexcept override {
        return contracts::ResourceKind::Project;
    }
};

/// Physical host, global infrastructure (not tenant-owned): tenantId() is invalid.
class HostResource final : public ResourceImpl<contracts::IHost> {
public:
    HostResource(ResourceFields fields, contracts::Capacity used);
    [[nodiscard]] contracts::Capacity totalCapacity() const noexcept override {
        return fields().spec.requested;
    }
    [[nodiscard]] contracts::Capacity freeCapacity() const noexcept override;
    [[nodiscard]] const std::string& zone() const noexcept override {
        return fields().spec.availabilityZone;
    }
    [[nodiscard]] contracts::Capacity usedCapacity() const noexcept;

private:
    contracts::Capacity used_;
};

class VmResource final : public ResourceImpl<contracts::IVirtualMachine> {
public:
    using ResourceImpl::ResourceImpl;
    [[nodiscard]] bool isContainer() const noexcept override {
        return fields().spec.kind == contracts::ResourceKind::Container;
    }
    [[nodiscard]] std::string image() const override { return fields().spec.image; }
};

class NetworkResource final : public ResourceImpl<contracts::INetwork> {
public:
    NetworkResource(ResourceFields fields, std::string cidr);
    [[nodiscard]] std::string cidr() const override { return cidr_; }
    [[nodiscard]] bool overlaps(const contracts::INetwork& other) const override;

private:
    std::string cidr_;
};

class SecurityGroupResource final : public ResourceImpl<contracts::IResource> {
public:
    using ResourceImpl::ResourceImpl;
    [[nodiscard]] contracts::ResourceKind kind() const noexcept override {
        return contracts::ResourceKind::SecurityGroup;
    }
};

class PublicAddressResource final : public ResourceImpl<contracts::IResource> {
public:
    PublicAddressResource(ResourceFields fields, std::string address);
    [[nodiscard]] contracts::ResourceKind kind() const noexcept override {
        return contracts::ResourceKind::PublicAddress;
    }
    [[nodiscard]] const std::string& address() const noexcept { return address_; }

private:
    std::string address_;
};

class VolumeResource final : public ResourceImpl<contracts::IVolume> {
public:
    using ResourceImpl::ResourceImpl;
    [[nodiscard]] contracts::Bytes sizeMiB() const noexcept override {
        return fields().spec.requested.storageMiB;
    }
};

class DeploymentResource final : public ResourceImpl<contracts::IDeployment> {
public:
    DeploymentResource(ResourceFields fields, std::size_t desired, std::size_t healthy);
    [[nodiscard]] std::size_t desiredInstances() const noexcept override { return desired_; }
    [[nodiscard]] std::size_t healthyInstances() const noexcept override { return healthy_; }

private:
    std::size_t desired_;
    std::size_t healthy_;
};

/// Builds the concrete polymorphic object for a persisted row.
[[nodiscard]] std::unique_ptr<contracts::IResource> makeResource(
    ResourceFields fields, const ResourceExtras& extras = {});

}  // namespace nimbus::f1
