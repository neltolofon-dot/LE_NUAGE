#pragma once

// Nimbus F10 — integer-only metering, tiered billing, quotas and PDF invoices.
// Owner: TOLOFON Nelkaël. No floating-point money anywhere in this module.

#include <QByteArray>
#include <QSqlDatabase>
#include <QString>

#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Clock.hpp"

namespace nimbus::core::billing {

class Meter final : public contracts::IMeter {
public:
    Meter(const QString& databasePath, const contracts::ISimClock& clock);
    ~Meter() override;
    Meter(const Meter&) = delete;
    Meter& operator=(const Meter&) = delete;

    void record(const contracts::UsageEvent& event) override;
    /// Durable interval deduplication, for engine checkpoint/retry across bases.
    [[nodiscard]] contracts::Result<void> recordOnce(
        const std::string& key, const contracts::UsageEvent& event);
    [[nodiscard]] std::vector<contracts::UsageEvent> events(const contracts::TenantId& tenant,
                                                            contracts::Tick from,
                                                            contracts::Tick to) const override;

private:
    QString connection_;
    QSqlDatabase db_;
    const contracts::ISimClock& clock_;
};

class BillingEngine final : public contracts::IBillingEngine {
public:
    BillingEngine(const QString& databasePath, const Meter& meter);
    ~BillingEngine() override;

    void setQuota(const contracts::TenantId& tenant, const contracts::Quota& quota);
    [[nodiscard]] contracts::Result<contracts::Quota> getQuota(
        const contracts::TenantId& tenant) const;
    [[nodiscard]] contracts::Result<std::vector<contracts::UsageEvent>> usageEvents(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const;
    [[nodiscard]] contracts::Result<contracts::Invoice> invoice(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const override;
    [[nodiscard]] contracts::Result<contracts::Money> independentRecompute(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const override;
    [[nodiscard]] contracts::Result<contracts::QuotaDecision> checkQuota(
        const contracts::TenantId& tenant, const contracts::Capacity& additional) const override;
    /// Admission against complete projected tenant consumption, not a delta.
    /// The caller derives counts/capacity from durable engine state and spent
    /// from actual metered usage. Zero configured maxima mean unlimited.
    [[nodiscard]] contracts::Result<contracts::QuotaDecision> checkUsageQuota(
        const contracts::TenantId& tenant, const contracts::QuotaUsage& projected) const;

    /// Render a PDF into memory. Never throws on bad input; returns empty on failure.
    [[nodiscard]] QByteArray renderPdf(const contracts::Invoice& invoice) const;

private:
    const Meter& meter_;
    QString connection_;
    QSqlDatabase db_;
};

/// Public reference rates, in smallest monetary unit. All quantities are integers.
struct Rates {
    static constexpr contracts::Money cpuUnitPrice = 5;       // per 60 cpu-seconds
    static constexpr contracts::Money cpuTierPrice = 8;       // above cpuTierSeconds
    static constexpr std::int64_t cpuTierSeconds = 3600;
    static constexpr contracts::Money storageUnitPrice = 2;   // per 3600 MiB-seconds
    static constexpr contracts::Money storageTierPrice = 3;
    static constexpr std::int64_t storageTierSeconds = 3600;
    static constexpr contracts::Money trafficUnitPrice = 1;   // per 10 MiB
    static constexpr contracts::Money trafficTierPrice = 2;
    static constexpr std::int64_t trafficTierMiB = 100;
    static constexpr contracts::Money taxPercent = 20;
};

/// Exact integer amount for one tiered quantity (documented truncation rule).
[[nodiscard]] contracts::Money tieredAmount(std::int64_t quantity, std::int64_t threshold,
                                            contracts::Money basePrice,
                                            contracts::Money tierPrice);

}  // namespace nimbus::core::billing
