#pragma once

// Nimbus — metering, quotas, integer-only billing (owner: Nel, F10).
// Money is Money = int64_t. Rounding rule: truncate towards zero per line,
// after summing the exact integer units; documented in docs/DATABASE.md.

#include <cstdint>
#include <string>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct UsageEvent {
    std::uint64_t sequence = 0;
    Tick periodStart{};
    Tick periodEnd{};
    TenantId tenant;
    ResourceId resource;
    std::string templateName;
    std::int64_t cpuSeconds = 0;
    std::int64_t storageMiBSeconds = 0;
    std::int64_t trafficMiB = 0;
};

struct Quota {
    std::int32_t maxVms = 0;
    std::int64_t maxCpuMilli = 0;
    std::int64_t maxRamMiB = 0;
    std::int64_t maxStorageMiB = 0;
    std::int32_t maxNetworks = 0;
    Money softSpendLimit = 0;
    Money hardSpendLimit = 0;
};

struct QuotaUsage {
    std::int32_t vms = 0;
    std::int64_t cpuMilli = 0;
    std::int64_t ramMiB = 0;
    std::int64_t storageMiB = 0;
    std::int32_t networks = 0;
    Money spent = 0;
};

enum class QuotaDecisionKind : std::int32_t { Within, SoftLimit, HardLimit };

struct QuotaDecision {
    QuotaDecisionKind kind = QuotaDecisionKind::Within;
    std::string explanation;
};

struct InvoiceLine {
    std::string label;
    std::int64_t quantity = 0;
    Money unitPrice = 0;
    Money amount = 0;  // quantity * unitPrice, exact integer
};

struct Invoice {
    TenantId tenant;
    Tick periodStart{};
    Tick periodEnd{};
    std::vector<InvoiceLine> lines;
    Money subtotal = 0;
    Money tax = 0;
    Money total = 0;
    std::string verificationDigest;
};

class IMeter {
public:
    virtual ~IMeter() = default;
    virtual void record(const UsageEvent& event) = 0;
    [[nodiscard]] virtual std::vector<UsageEvent> events(const TenantId& tenant,
                                                         Tick from, Tick to) const = 0;
};

class IBillingEngine {
public:
    virtual ~IBillingEngine() = default;
    [[nodiscard]] virtual Result<Invoice> invoice(const TenantId& tenant, Tick from, Tick to) const = 0;
    [[nodiscard]] virtual Result<Money> independentRecompute(const TenantId& tenant,
                                                             Tick from, Tick to) const = 0;
    [[nodiscard]] virtual Result<QuotaDecision> checkQuota(const TenantId& tenant,
                                                           const Capacity& additional) const = 0;
};

}  // namespace nimbus::contracts
