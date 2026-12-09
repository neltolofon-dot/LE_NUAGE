#include "nimbus/f3/Constraints.hpp"

#include <string>

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

std::string capacityMessage(const char* dimension, std::int64_t requested, std::int64_t free,
                            const char* unit) {
    return std::string(dimension) + " (demandé " + std::to_string(requested) + " " + unit +
           " > libre " + std::to_string(free) + " " + unit + ")";
}

}  // namespace

HostId hostIdOf(const IHost& host) {
    return HostId(host.id().raw());
}

bool isCapacityShortage(RejectionCode code) noexcept {
    return code == RejectionCode::Cpu || code == RejectionCode::Ram ||
           code == RejectionCode::Storage;
}

Eligibility evaluateHost(const IHost& host, const PlacementRequest& request,
                         const IHostCatalog* catalog) {
    const std::string hostName = host.id().toString();
    const std::string prefix = "hôte " + hostName + ": ";

    const ObservedState observed = host.status().observed;
    if (observed != ObservedState::Running) {
        return {RejectionCode::NotRunning, prefix + "état observé " + toString(observed)};
    }

    if (!request.preferredZone.empty() && host.zone() != request.preferredZone) {
        return {RejectionCode::Zone, prefix + "zone " + host.zone() + " refusée (zone demandée " +
                                         request.preferredZone + ")"};
    }

    const Capacity free = host.freeCapacity();
    const Capacity& need = request.required;
    if (need.cpuMilli > free.cpuMilli) {
        return {RejectionCode::Cpu,
                prefix + capacityMessage("processeur insuffisant", need.cpuMilli, free.cpuMilli, "mCPU")};
    }
    if (need.ramMiB > free.ramMiB) {
        return {RejectionCode::Ram,
                prefix + capacityMessage("mémoire insuffisante", need.ramMiB, free.ramMiB, "MiB")};
    }
    if (need.storageMiB > free.storageMiB) {
        return {RejectionCode::Storage,
                prefix + capacityMessage("stockage insuffisant", need.storageMiB, free.storageMiB, "MiB")};
    }

    if (catalog != nullptr) {
        const HostId self = hostIdOf(host);
        for (const ResourceId& resource : request.antiAffinity) {
            if (catalog->hostOf(resource) == self) {
                return {RejectionCode::AntiAffinity,
                        prefix + "anti-affinité (ressource " + resource.toString() +
                            " déjà placée sur cet hôte)"};
            }
        }
        for (const ResourceId& resource : request.affinity) {
            if (catalog->hostOf(resource) != self) {
                return {RejectionCode::Affinity,
                        prefix + "affinité non satisfaite (ressource " + resource.toString() +
                            " absente de cet hôte)"};
            }
        }
    }

    return {};
}

}  // namespace nimbus::f3
