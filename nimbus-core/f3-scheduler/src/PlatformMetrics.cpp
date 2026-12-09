#include "nimbus/f3/PlatformMetrics.hpp"

#include <algorithm>
#include <cstddef>

namespace nimbus::f3 {

namespace {

using namespace nimbus::contracts;

constexpr double kCpuWeight = 0.45;
constexpr double kRamWeight = 0.35;
constexpr double kStorageWeight = 0.20;

double clampUnit(double value) {
    return std::clamp(value, 0.0, 1.0);
}

double utilizationOf(std::int64_t allocated, std::int64_t total) {
    if (total <= 0) return 0.0;
    return clampUnit(static_cast<double>(allocated) / static_cast<double>(total));
}

/// Free share of each dimension for one host, clamped to [0, 1].
void freeShares(const IHost& host, double shares[3]) {
    const Capacity total = host.totalCapacity();
    const Capacity free = host.freeCapacity();
    shares[0] = utilizationOf(free.cpuMilli, total.cpuMilli);
    shares[1] = utilizationOf(free.ramMiB, total.ramMiB);
    shares[2] = utilizationOf(free.storageMiB, total.storageMiB);
}

double hostFragmentation(const IHost& host) {
    double shares[3] = {0.0, 0.0, 0.0};
    freeShares(host, shares);
    const double lowest = std::min({shares[0], shares[1], shares[2]});
    const double highest = std::max({shares[0], shares[1], shares[2]});
    if (highest <= 0.0) return 0.0;  // host full: nothing is stranded
    return clampUnit(1.0 - lowest / highest);
}

}  // namespace

PlatformUtilization utilization(const std::vector<IHost*>& hosts) noexcept {
    PlatformUtilization result;

    std::size_t counted = 0;
    double fragmentationSum = 0.0;

    for (const IHost* host : hosts) {
        if (host == nullptr) continue;
        const Capacity total = host->totalCapacity();
        const Capacity free = host->freeCapacity();
        result.total = result.total + total;
        result.allocated = result.allocated + (total - free);
        fragmentationSum += hostFragmentation(*host);
        ++counted;
    }

    const double cpu = utilizationOf(result.allocated.cpuMilli, result.total.cpuMilli);
    const double ram = utilizationOf(result.allocated.ramMiB, result.total.ramMiB);
    const double storage = utilizationOf(result.allocated.storageMiB, result.total.storageMiB);

    // Weights of dimensions without capacity are redistributed proportionally.
    double weighted = 0.0;
    double weightSum = 0.0;
    if (result.total.cpuMilli > 0) {
        weighted += kCpuWeight * cpu;
        weightSum += kCpuWeight;
    }
    if (result.total.ramMiB > 0) {
        weighted += kRamWeight * ram;
        weightSum += kRamWeight;
    }
    if (result.total.storageMiB > 0) {
        weighted += kStorageWeight * storage;
        weightSum += kStorageWeight;
    }

    result.fillRatio = weightSum > 0.0 ? clampUnit(weighted / weightSum) : 0.0;
    result.fragmentation = counted > 0 ? clampUnit(fragmentationSum / static_cast<double>(counted))
                                       : 0.0;
    return result;
}

}  // namespace nimbus::f3
