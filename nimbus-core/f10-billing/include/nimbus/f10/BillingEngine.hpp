#pragma once

// Nimbus - F10 metering, quotas and billing (owner: Steve).
// All monetary arithmetic is integer-only (contracts::Money = int64_t).
// Rounding: sum exact integer units per line, then truncate towards zero once
// per line via integer division. No floating point anywhere in billing.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f10/BillingDatabase.hpp"

namespace nimbus::f10 {

/// Unit prices in the smallest monetary unit (centime).
/// 1 cpu-second = 1 milli-core-second / 1000; we store cpu_milli_seconds
/// internally to avoid losing precision, but the metered input is cpuSeconds
/// (whole core-seconds) as defined by Billing.hpp.
struct PricingCatalog {
    // Price per 1000 core-seconds (i.e. per 1 core-second * 1000 units) to keep
    // integer precision at the tier boundary. Amount = (quantity * unitPrice) / unitScale,
    // truncated towards zero once per line.
    contracts::Money cpuPerCoreSecond = 2;            // 0.02 / core-second  (scaled by 100)
    contracts::Money storagePerMiBHour = 1;           // 0.01 / MiB-hour       (scaled by 100)
    contracts::Money trafficPerMiB = 5;               // 0.05 / MiB            (scaled by 100)
    contracts::Money scale = 100;                     // amounts are in centimes * scale/scale
    contracts::Money taxPerMille = 0;                 // 0 = no tax; 200 = 20.0%
};

/// A single tariff tier: up to `upTo` units at `unitPrice` (per `unitScale`).
/// The last tier may have upTo = INT64_MAX (open-ended).
struct PriceTier {
    std::int64_t upTo = 0;             // inclusive upper bound of cumulative quantity
    contracts::Money unitPrice = 0;    // price per `unitScale` units
    std::int64_t unitScale = 1;        // denominator (> 0)
};

struct TieredRate {
    std::string label;
    std::vector<PriceTier> tiers;
};

struct PricingPolicy {
    TieredRate cpu;       // quantity = core-seconds
    TieredRate storage;   // quantity = MiB-hours (from MiB-seconds / 3600)
    TieredRate traffic;   // quantity = MiB
    std::int64_t taxPermille = 0;  // e.g. 200 = 20.0%, applied once on subtotal
    std::string currency = "XOF";  // informational only, amounts are integer minor units
};

/// Default policy: simple flat tiers with documented integer units.
/// - CPU:     2 centimes / core-second for first 3600s, then 1 centime / core-second
/// - Storage: 1 centime / MiB-hour for first 10240 MiB-hours, then 1 centime / 2 MiB-hours
/// - Traffic: 5 centimes / MiB for first 1024 MiB, then 3 centimes / MiB
/// No tax by default.
[[nodiscard]] PricingPolicy defaultPricingPolicy();

/// Computes one invoice line with tiered pricing. Sums exact integer units per
/// tier, then truncates towards zero once per line: amount = sum(trunc(q_i * price / scale)).
/// Returns InvalidArgument on bad tiers (non-positive scale, negative quantity/price, unordered).
[[nodiscard]] contracts::Result<contracts::InvoiceLine> priceTiered(
    const std::string& label, std::int64_t quantity, const TieredRate& rate);

/// Independent recomputation: re-sums usage events and re-applies the same
/// pricing policy. Used by verification.
[[nodiscard]] contracts::Result<contracts::Money> recomputeTotal(
    const std::vector<contracts::UsageEvent>& events, const PricingPolicy& policy);

/// Deterministic digest over invoice content (FNV-1a hex). Not a cryptographic MAC;
/// it proves the in-memory invoice was not mutated between compute and verify steps.
[[nodiscard]] std::string invoiceDigest(const contracts::Invoice& invoice);

/// Aggregated usage for a tenant over a period.
struct UsageTotals {
    std::int64_t cpuSeconds = 0;
    std::int64_t storageMiBSeconds = 0;
    std::int64_t trafficMiB = 0;
};

[[nodiscard]] UsageTotals sumUsage(const std::vector<contracts::UsageEvent>& events);

class BillingEngine final : public contracts::IMeter, public contracts::IBillingEngine {
public:
    BillingEngine(BillingDatabase& database, contracts::IIdGenerator& ids, contracts::ISimClock& clock,
                  PricingPolicy policy = defaultPricingPolicy());

    // --- IMeter ---------------------------------------------------------------
    void record(const contracts::UsageEvent& event) override;
    [[nodiscard]] std::vector<contracts::UsageEvent> events(const contracts::TenantId& tenant,
                                                            contracts::Tick from,
                                                            contracts::Tick to) const override;

    /// Records and persists a usage event (Result-returning variant; record() logs
    /// nothing on failure because IMeter is void but we keep the error path available).
    [[nodiscard]] contracts::Result<void> recordUsage(const contracts::UsageEvent& event);

    // --- IBillingEngine -------------------------------------------------------
    [[nodiscard]] contracts::Result<contracts::Invoice> invoice(const contracts::TenantId& tenant,
                                                                contracts::Tick from,
                                                                contracts::Tick to) const override;
    [[nodiscard]] contracts::Result<contracts::Money> independentRecompute(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const override;
    [[nodiscard]] contracts::Result<contracts::QuotaDecision> checkQuota(
        const contracts::TenantId& tenant, const contracts::Capacity& additional) const override;

    // --- Quota management -----------------------------------------------------
    [[nodiscard]] contracts::Result<void> setQuota(const contracts::TenantId& tenant,
                                                   const contracts::Quota& quota);
    [[nodiscard]] contracts::Result<contracts::Quota> quota(const contracts::TenantId& tenant) const;
    [[nodiscard]] contracts::Result<void> setUsage(const contracts::TenantId& tenant,
                                                   const contracts::QuotaUsage& usage);
    [[nodiscard]] contracts::Result<contracts::QuotaUsage> usage(
        const contracts::TenantId& tenant) const;

    /// Recomputes the 'spent' field from persisted usage events for [from,to) and stores it.
    [[nodiscard]] contracts::Result<contracts::QuotaUsage> syncSpent(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to);

    // --- Invoice persistence / PDF -------------------------------------------
    /// Persists an invoice (idempotent per tenant/period: same digest = ok, different = conflict).
    [[nodiscard]] contracts::Result<void> persistInvoice(const contracts::Invoice& invoice);
    [[nodiscard]] contracts::Result<contracts::Invoice> storedInvoice(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const;

    /// Renders an invoice to a PDF file. Pure rendering from the Invoice value;
    /// does not read the database. Returns the output path on success.
    [[nodiscard]] contracts::Result<std::string> renderInvoicePdf(
        const contracts::Invoice& invoice, const std::string& outputPath) const;

    [[nodiscard]] const PricingPolicy& policy() const noexcept { return policy_; }

private:
    [[nodiscard]] contracts::Result<contracts::Invoice> computeInvoice(
        const contracts::TenantId& tenant, contracts::Tick from, contracts::Tick to) const;

    BillingDatabase& database_;
    contracts::IIdGenerator& ids_;
    contracts::ISimClock& clock_;
    PricingPolicy policy_;
};

}  // namespace nimbus::f10
