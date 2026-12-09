#include "nimbus/f10/BillingEngine.hpp"

#include <QByteArray>
#include <QDateTime>
#include <QFileInfo>
#include <QMarginsF>
#include <QPageSize>
#include <QPainter>
#include <QPdfWriter>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cstdint>
#include <iomanip>
#include <limits>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/f1/EngineDatabase.hpp"  // for id helpers

namespace nimbus::f10 {
namespace {

using namespace nimbus::contracts;

Error invalid(std::string detail) { return Error(ErrorCode::InvalidArgument, std::move(detail)); }
Error storage(const QString& context, const QSqlError& error) {
    return Error(ErrorCode::StorageFailure, (context + ": " + error.text()).toStdString());
}
Error notFound(const std::string& what) { return Error(ErrorCode::NotFound, what); }

template <class Tag>
QByteArray idBytes(const StrongId<Tag>& id) {
    return QByteArray(reinterpret_cast<const char*>(id.raw().data()), 16);
}
template <class Tag>
QVariant idVar(const StrongId<Tag>& id) {
    return QVariant(idBytes(id));
}
template <class Tag>
StrongId<Tag> idFrom(const QByteArray& bytes) {
    typename StrongId<Tag>::Storage raw{};
    const int count = std::min<int>(bytes.size(), static_cast<int>(raw.size()));
    for (int i = 0; i < count; ++i) raw[static_cast<std::size_t>(i)] = static_cast<unsigned char>(bytes.at(i));
    return StrongId<Tag>(raw);
}

std::string hex64(std::uint64_t value) {
    std::ostringstream out;
    out << std::hex << std::setfill('0') << std::setw(16) << value;
    return out.str();
}

// Safe integer multiply then divide, truncating towards zero, with overflow detection.
// Computes (a * b) / d for d > 0, a*b may overflow int64 but we detect it.
Result<Money> mulDiv(std::int64_t a, std::int64_t b, std::int64_t d) {
    if (d <= 0) return invalid("tariff scale must be positive");
    if (a == 0 || b == 0) return Money{0};
    // Use __int128 when available (GCC/MinGW); fall back to checked 64-bit.
#if defined(__GNUC__)
    __int128 product = static_cast<__int128>(a) * static_cast<__int128>(b);
    __int128 q = product / static_cast<__int128>(d);  // truncates toward zero in C++17 for signed
    if (q > static_cast<__int128>(std::numeric_limits<std::int64_t>::max()) ||
        q < static_cast<__int128>(std::numeric_limits<std::int64_t>::min())) {
        return invalid("integer overflow during billing computation");
    }
    return static_cast<Money>(q);
#else
    // Conservative fallback: reject if multiplication would overflow 64-bit.
    // (MinGW/GCC on this project supports __int128.)
    if (a != 0 && (b > std::numeric_limits<std::int64_t>::max() / a ||
                   b < std::numeric_limits<std::int64_t>::min() / a)) {
        return invalid("integer overflow during billing computation");
    }
    return static_cast<Money>((a * b) / d);
#endif
}

Result<Money> addMoney(Money a, Money b) {
    if ((b > 0 && a > std::numeric_limits<Money>::max() - b) ||
        (b < 0 && a < std::numeric_limits<Money>::min() - b)) {
        return invalid("integer overflow during billing sum");
    }
    return a + b;
}

}  // namespace

PricingPolicy defaultPricingPolicy() {
    PricingPolicy policy;
    policy.currency = "XOF";
    policy.taxPermille = 0;
    policy.cpu.label = "CPU (core-secondes)";
    policy.cpu.tiers = {
        PriceTier{3600, 2, 1},                   // 2 / core-second up to 3600
        PriceTier{std::numeric_limits<std::int64_t>::max(), 1, 1},  // 1 / core-second after
    };
    policy.storage.label = "Stockage (MiB-heures)";
    policy.storage.tiers = {
        PriceTier{10240, 1, 1},                  // 1 / MiB-hour up to 10240
        PriceTier{std::numeric_limits<std::int64_t>::max(), 1, 2},  // 1 per 2 MiB-hours after
    };
    policy.traffic.label = "Trafic (MiB)";
    policy.traffic.tiers = {
        PriceTier{1024, 5, 1},                   // 5 / MiB up to 1024
        PriceTier{std::numeric_limits<std::int64_t>::max(), 3, 1},  // 3 / MiB after
    };
    return policy;
}

Result<InvoiceLine> priceTiered(const std::string& label, std::int64_t quantity,
                                const TieredRate& rate) {
    if (quantity < 0) return invalid("quantity must not be negative: " + label);
    if (rate.tiers.empty()) return invalid("no pricing tiers for: " + label);

    std::int64_t previousBound = 0;
    Money total = 0;
    std::int64_t remaining = quantity;
    bool covered = false;

    // Report quantity as the billed quantity; unitPrice shown as blended not meaningful for tiers,
    // so we expose the first tier's unit price and encode tiering in the label/amount.
    for (std::size_t i = 0; i < rate.tiers.size(); ++i) {
        const PriceTier& tier = rate.tiers[i];
        if (tier.unitScale <= 0) return invalid("tier scale must be positive: " + label);
        if (tier.unitPrice < 0) return invalid("tier price must not be negative: " + label);
        if (tier.upTo < previousBound) return invalid("tiers must be ordered: " + label);
        const std::int64_t tierCap =
            (tier.upTo == std::numeric_limits<std::int64_t>::max())
                ? remaining
                : std::max<std::int64_t>(0, tier.upTo - previousBound);
        const std::int64_t inTier = std::min<std::int64_t>(remaining, tierCap);
        if (inTier > 0) {
            const auto lineAmount = mulDiv(inTier, tier.unitPrice, tier.unitScale);
            if (!lineAmount) return Error(lineAmount.error());
            const auto sum = addMoney(total, lineAmount.value());
            if (!sum) return Error(sum.error());
            total = sum.value();
            remaining -= inTier;
        }
        previousBound = tier.upTo;
        if (quantity <= tier.upTo) {
            covered = true;
            break;
        }
    }
    if (!covered && remaining > 0) {
        return invalid("quantity exceeds last pricing tier: " + label);
    }

    InvoiceLine line;
    line.label = label;
    line.quantity = quantity;
    line.unitPrice = rate.tiers.front().unitPrice;  // indicative (first tier)
    line.amount = total;  // exact: sum of per-tier truncations
    return line;
}

UsageTotals sumUsage(const std::vector<UsageEvent>& events) {
    UsageTotals totals;
    for (const auto& event : events) {
        totals.cpuSeconds += event.cpuSeconds;
        totals.storageMiBSeconds += event.storageMiBSeconds;
        totals.trafficMiB += event.trafficMiB;
    }
    // Clamp negatives defensively (should not happen; validated on record).
    if (totals.cpuSeconds < 0) totals.cpuSeconds = 0;
    if (totals.storageMiBSeconds < 0) totals.storageMiBSeconds = 0;
    if (totals.trafficMiB < 0) totals.trafficMiB = 0;
    return totals;
}

std::string invoiceDigest(const Invoice& invoice) {
    std::string canonical;
    canonical += invoice.tenant.toString();
    canonical += "|";
    canonical += std::to_string(invoice.periodStart);
    canonical += "|";
    canonical += std::to_string(invoice.periodEnd);
    for (const auto& line : invoice.lines) {
        canonical += "|";
        canonical += line.label;
        canonical += ":";
        canonical += std::to_string(line.quantity);
        canonical += "@";
        canonical += std::to_string(line.unitPrice);
        canonical += "=";
        canonical += std::to_string(line.amount);
    }
    canonical += "|";
    canonical += std::to_string(invoice.subtotal);
    canonical += "|";
    canonical += std::to_string(invoice.tax);
    canonical += "|";
    canonical += std::to_string(invoice.total);
    return hex64(fnv1a64(canonical));
}

Result<Money> recomputeTotal(const std::vector<UsageEvent>& events, const PricingPolicy& policy) {
    const UsageTotals totals = sumUsage(events);
    const std::int64_t storageMiBHours = totals.storageMiBSeconds / 3600;  // truncate toward zero once

    const auto cpu = priceTiered(policy.cpu.label, totals.cpuSeconds, policy.cpu);
    if (!cpu) return Error(cpu.error());
    const auto storage = priceTiered(policy.storage.label, storageMiBHours, policy.storage);
    if (!storage) return Error(storage.error());
    const auto traffic = priceTiered(policy.traffic.label, totals.trafficMiB, policy.traffic);
    if (!traffic) return Error(traffic.error());

    auto subtotal = addMoney(cpu.value().amount, storage.value().amount);
    if (!subtotal) return Error(subtotal.error());
    subtotal = addMoney(subtotal.value(), traffic.value().amount);
    if (!subtotal) return Error(subtotal.error());

    if (policy.taxPermille < 0) return invalid("tax permille must not be negative");
    const auto tax = mulDiv(subtotal.value(), policy.taxPermille, 1000);
    if (!tax) return Error(tax.error());
    return addMoney(subtotal.value(), tax.value());
}

BillingEngine::BillingEngine(BillingDatabase& database, IIdGenerator& ids, ISimClock& clock,
                             PricingPolicy policy)
    : database_(database), ids_(ids), clock_(clock), policy_(std::move(policy)) {}
void BillingEngine::record(const UsageEvent& event) {
    (void)recordUsage(event);
}

Result<void> BillingEngine::recordUsage(const UsageEvent& event) {
    if (!event.tenant.isValid()) return invalid("usage event tenant is required");
    if (!event.resource.isValid()) return invalid("usage event resource is required");
    if (event.periodEnd < event.periodStart) return invalid("usage event period is invalid");
    if (event.cpuSeconds < 0 || event.storageMiBSeconds < 0 || event.trafficMiB < 0) {
        return invalid("usage values must not be negative");
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT OR IGNORE INTO usage_events (sequence, tenant_id, resource_id,"
                       " period_start, period_end, template_name, cpu_seconds, storage_mib_seconds,"
                       " traffic_mib, recorded_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    if (!prepared) return prepared.error();
    std::uint64_t seq = event.sequence;
    if (seq == 0) {
        const auto generated = ids_.next128();
        seq = fnv1a64(generated.toString());
        if (seq == 0) seq = 1;
    }
    query.addBindValue(static_cast<qint64>(seq));
    query.addBindValue(idVar(event.tenant));
    query.addBindValue(idVar(event.resource));
    query.addBindValue(static_cast<qint64>(event.periodStart));
    query.addBindValue(static_cast<qint64>(event.periodEnd));
    query.addBindValue(QString::fromStdString(event.templateName));
    query.addBindValue(static_cast<qint64>(event.cpuSeconds));
    query.addBindValue(static_cast<qint64>(event.storageMiBSeconds));
    query.addBindValue(static_cast<qint64>(event.trafficMiB));
    query.addBindValue(static_cast<qint64>(clock_.now()));
    if (!query.exec()) return storage("record usage event", query.lastError());
    return {};
}

std::vector<UsageEvent> BillingEngine::events(const TenantId& tenant, Tick from, Tick to) const {
    std::vector<UsageEvent> out;
    if (!tenant.isValid() || to < from) return out;
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("SELECT sequence, tenant_id, resource_id, period_start, period_end,"
                       " template_name, cpu_seconds, storage_mib_seconds, traffic_mib"
                       " FROM usage_events WHERE tenant_id = ? AND period_start >= ? AND period_end <= ?"
                       " ORDER BY period_start, sequence"));
    if (!prepared) return out;
    query.addBindValue(idVar(tenant));
    query.addBindValue(static_cast<qint64>(from));
    query.addBindValue(static_cast<qint64>(to));
    if (!query.exec()) return out;
    while (query.next()) {
        UsageEvent event;
        event.sequence = static_cast<std::uint64_t>(query.value(0).toLongLong());
        event.tenant = idFrom<TenantTag>(query.value(1).toByteArray());
        event.resource = idFrom<ResourceTag>(query.value(2).toByteArray());
        event.periodStart = static_cast<Tick>(query.value(3).toLongLong());
        event.periodEnd = static_cast<Tick>(query.value(4).toLongLong());
        event.templateName = query.value(5).toString().toStdString();
        event.cpuSeconds = query.value(6).toLongLong();
        event.storageMiBSeconds = query.value(7).toLongLong();
        event.trafficMiB = query.value(8).toLongLong();
        out.push_back(std::move(event));
    }
    return out;
}

Result<Invoice> BillingEngine::computeInvoice(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (to < from) return invalid("billing period is invalid");
    const std::vector<UsageEvent> usage = events(tenant, from, to);
    const UsageTotals totals = sumUsage(usage);
    const std::int64_t storageMiBHours = totals.storageMiBSeconds / 3600;

    Invoice invoice;
    invoice.tenant = tenant;
    invoice.periodStart = from;
    invoice.periodEnd = to;

    const auto cpu = priceTiered(policy_.cpu.label, totals.cpuSeconds, policy_.cpu);
    if (!cpu) return Error(cpu.error());
    const auto storage = priceTiered(policy_.storage.label, storageMiBHours, policy_.storage);
    if (!storage) return Error(storage.error());
    const auto traffic = priceTiered(policy_.traffic.label, totals.trafficMiB, policy_.traffic);
    if (!traffic) return Error(traffic.error());

    invoice.lines.push_back(cpu.value());
    invoice.lines.push_back(storage.value());
    invoice.lines.push_back(traffic.value());

    Money subtotal = 0;
    for (const auto& line : invoice.lines) {
        const auto sum = addMoney(subtotal, line.amount);
        if (!sum) return Error(sum.error());
        subtotal = sum.value();
    }
    if (policy_.taxPermille < 0) return invalid("tax permille must not be negative");
    const auto tax = mulDiv(subtotal, policy_.taxPermille, 1000);
    if (!tax) return Error(tax.error());
    const auto total = addMoney(subtotal, tax.value());
    if (!total) return Error(total.error());

    invoice.subtotal = subtotal;
    invoice.tax = tax.value();
    invoice.total = total.value();
    invoice.verificationDigest = invoiceDigest(invoice);
    return invoice;
}

Result<Invoice> BillingEngine::invoice(const TenantId& tenant, Tick from, Tick to) const {
    return computeInvoice(tenant, from, to);
}

Result<Money> BillingEngine::independentRecompute(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (to < from) return invalid("billing period is invalid");
    // Independent path: read raw events again, sum, price from scratch (no cached invoice).
    const std::vector<UsageEvent> usage = events(tenant, from, to);
    return recomputeTotal(usage, policy_);
}
Result<void> BillingEngine::setQuota(const TenantId& tenant, const Quota& quota) {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (quota.maxVms < 0 || quota.maxCpuMilli < 0 || quota.maxRamMiB < 0 || quota.maxStorageMiB < 0 ||
        quota.maxNetworks < 0) {
        return invalid("quota maxima must not be negative");
    }
    if (quota.softSpendLimit < 0 || quota.hardSpendLimit < 0) {
        return invalid("spend limits must not be negative");
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT INTO quotas (tenant_id, max_vms, max_cpu_milli, max_ram_mib,"
                       " max_storage_mib, max_networks, soft_spend_limit, hard_spend_limit, updated_at)"
                       " VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"
                       " ON CONFLICT(tenant_id) DO UPDATE SET max_vms=excluded.max_vms,"
                       " max_cpu_milli=excluded.max_cpu_milli, max_ram_mib=excluded.max_ram_mib,"
                       " max_storage_mib=excluded.max_storage_mib, max_networks=excluded.max_networks,"
                       " soft_spend_limit=excluded.soft_spend_limit, hard_spend_limit=excluded.hard_spend_limit,"
                       " updated_at=excluded.updated_at"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVar(tenant));
    query.addBindValue(quota.maxVms);
    query.addBindValue(static_cast<qint64>(quota.maxCpuMilli));
    query.addBindValue(static_cast<qint64>(quota.maxRamMiB));
    query.addBindValue(static_cast<qint64>(quota.maxStorageMiB));
    query.addBindValue(quota.maxNetworks);
    query.addBindValue(static_cast<qint64>(quota.softSpendLimit));
    query.addBindValue(static_cast<qint64>(quota.hardSpendLimit));
    query.addBindValue(static_cast<qint64>(clock_.now()));
    if (!query.exec()) return storage("set quota", query.lastError());
    return {};
}

Result<Quota> BillingEngine::quota(const TenantId& tenant) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("SELECT max_vms, max_cpu_milli, max_ram_mib, max_storage_mib,"
                              " max_networks, soft_spend_limit, hard_spend_limit FROM quotas"
                              " WHERE tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVar(tenant));
    if (!query.exec()) return storage("read quota", query.lastError());
    if (!query.next()) return notFound("quota not found for tenant");
    Quota q;
    q.maxVms = query.value(0).toInt();
    q.maxCpuMilli = query.value(1).toLongLong();
    q.maxRamMiB = query.value(2).toLongLong();
    q.maxStorageMiB = query.value(3).toLongLong();
    q.maxNetworks = query.value(4).toInt();
    q.softSpendLimit = static_cast<Money>(query.value(5).toLongLong());
    q.hardSpendLimit = static_cast<Money>(query.value(6).toLongLong());
    return q;
}

Result<void> BillingEngine::setUsage(const TenantId& tenant, const QuotaUsage& usage) {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (usage.vms < 0 || usage.cpuMilli < 0 || usage.ramMiB < 0 || usage.storageMiB < 0 ||
        usage.networks < 0) {
        return invalid("usage values must not be negative");
    }
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("INSERT INTO quota_usage (tenant_id, vms, cpu_milli, ram_mib, storage_mib,"
                       " networks, spent, updated_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?)"
                       " ON CONFLICT(tenant_id) DO UPDATE SET vms=excluded.vms, cpu_milli=excluded.cpu_milli,"
                       " ram_mib=excluded.ram_mib, storage_mib=excluded.storage_mib, networks=excluded.networks,"
                       " spent=excluded.spent, updated_at=excluded.updated_at"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVar(tenant));
    query.addBindValue(usage.vms);
    query.addBindValue(static_cast<qint64>(usage.cpuMilli));
    query.addBindValue(static_cast<qint64>(usage.ramMiB));
    query.addBindValue(static_cast<qint64>(usage.storageMiB));
    query.addBindValue(usage.networks);
    query.addBindValue(static_cast<qint64>(usage.spent));
    query.addBindValue(static_cast<qint64>(clock_.now()));
    if (!query.exec()) return storage("set usage", query.lastError());
    return {};
}

Result<QuotaUsage> BillingEngine::usage(const TenantId& tenant) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query, QStringLiteral("SELECT vms, cpu_milli, ram_mib, storage_mib, networks, spent"
                              " FROM quota_usage WHERE tenant_id = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVar(tenant));
    if (!query.exec()) return storage("read usage", query.lastError());
    if (!query.next()) return QuotaUsage{};  // no usage recorded yet = zero
    QuotaUsage u;
    u.vms = query.value(0).toInt();
    u.cpuMilli = query.value(1).toLongLong();
    u.ramMiB = query.value(2).toLongLong();
    u.storageMiB = query.value(3).toLongLong();
    u.networks = query.value(4).toInt();
    u.spent = static_cast<Money>(query.value(5).toLongLong());
    return u;
}

Result<QuotaUsage> BillingEngine::syncSpent(const TenantId& tenant, Tick from, Tick to) {
    auto current = usage(tenant);
    if (!current) return Error(current.error());
    const auto total = independentRecompute(tenant, from, to);
    if (!total) return Error(total.error());
    QuotaUsage updated = current.value();
    updated.spent = total.value();
    const auto saved = setUsage(tenant, updated);
    if (!saved) return Error(saved.error());
    return updated;
}

Result<QuotaDecision> BillingEngine::checkQuota(const TenantId& tenant,
                                                const Capacity& additional) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    if (additional.isNegative()) return invalid("additional capacity must not be negative");

    const auto q = quota(tenant);
    if (!q) {
        // No quota configured = no limit enforced (explicit, not silent): treat as Within.
        if (q.code() == ErrorCode::NotFound) {
            return QuotaDecision{QuotaDecisionKind::Within, "aucun quota configure pour ce locataire"};
        }
        return Error(q.error());
    }
    const auto u = usage(tenant);
    if (!u) return Error(u.error());
    const Quota& quotaValue = q.value();
    const QuotaUsage& used = u.value();

    const auto exceeds = [&](std::int64_t usedValue, std::int64_t add, std::int64_t maxValue) {
        if (maxValue <= 0) return false;  // 0 = unlimited for resource dimensions
        return (usedValue + add) > maxValue;
    };

    std::vector<std::string> hardReasons;
    std::vector<std::string> softReasons;

    if (exceeds(used.cpuMilli, additional.cpuMilli, quotaValue.maxCpuMilli))
        hardReasons.push_back("CPU");
    if (exceeds(used.ramMiB, additional.ramMiB, quotaValue.maxRamMiB))
        hardReasons.push_back("RAM");
    if (exceeds(used.storageMiB, additional.storageMiB, quotaValue.maxStorageMiB))
        hardReasons.push_back("stockage");

    // Spend limits are checked against current spent (additional capacity has no direct money value here;
    // money-based gating is done by the caller when it knows the cost). Hard spend limit blocks.
    if (quotaValue.hardSpendLimit > 0 && used.spent >= quotaValue.hardSpendLimit) {
        hardReasons.push_back("depense (plafond dur)");
    } else if (quotaValue.softSpendLimit > 0 && used.spent >= quotaValue.softSpendLimit) {
        softReasons.push_back("depense (plafond souple)");
    }

    if (!hardReasons.empty()) {
        std::string reason =  "quota dur depasse: ";
        for (std::size_t i = 0; i < hardReasons.size(); ++i) {
            if (i != 0) reason += ", ";
            reason += hardReasons[i];
        }
        return QuotaDecision{QuotaDecisionKind::HardLimit, reason};
    }
    if (!softReasons.empty()) {
        std::string reason =  "quota souple depasse: ";
        for (std::size_t i = 0; i < softReasons.size(); ++i) {
            if (i != 0) reason += ", ";
            reason += softReasons[i];
        }
        return QuotaDecision{QuotaDecisionKind::SoftLimit, reason};
    }
    return QuotaDecision{QuotaDecisionKind::Within, "dans le quota"};
}
Result<void> BillingEngine::persistInvoice(const Invoice& invoice) {
    if (!invoice.tenant.isValid()) return invalid("invoice tenant is required");
    if (invoice.periodEnd < invoice.periodStart) return invalid("invoice period is invalid");

    // Idempotent per (tenant, period): same digest = no-op; different digest = conflict.
    const auto existing = storedInvoice(invoice.tenant, invoice.periodStart, invoice.periodEnd);
    if (existing.isOk()) {
        if (existing.value().verificationDigest == invoice.verificationDigest) return {};
        return Error(ErrorCode::Conflict,
                     "an invoice already exists for this period with a different digest");
    }
    if (!existing.isOk() && existing.code() != ErrorCode::NotFound) {
        return Error(existing.error());
    }

    const ResourceId invoiceId = makeId<ResourceId>(ids_);
    BillingTransaction tx(database_);
    {
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO invoices (id, tenant_id, period_start, period_end, subtotal,"
                           " tax, total, digest, created_at) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        query.addBindValue(idVar(invoiceId));
        query.addBindValue(idVar(invoice.tenant));
        query.addBindValue(static_cast<qint64>(invoice.periodStart));
        query.addBindValue(static_cast<qint64>(invoice.periodEnd));
        query.addBindValue(static_cast<qint64>(invoice.subtotal));
        query.addBindValue(static_cast<qint64>(invoice.tax));
        query.addBindValue(static_cast<qint64>(invoice.total));
        query.addBindValue(QString::fromStdString(invoice.verificationDigest));
        query.addBindValue(static_cast<qint64>(clock_.now()));
        if (!query.exec()) return storage("persist invoice", query.lastError());
    }
    for (std::size_t i = 0; i < invoice.lines.size(); ++i) {
        const auto& line = invoice.lines[i];
        QSqlQuery query(database_.db());
        const auto prepared = database_.prepare(
            query,
            QStringLiteral("INSERT INTO invoice_lines (id, invoice_id, label, quantity, unit_price,"
                           " amount, line_order) VALUES (?, ?, ?, ?, ?, ?, ?)"));
        if (!prepared) return prepared.error();
        const ResourceId lineId = makeId<ResourceId>(ids_);
        query.addBindValue(idVar(lineId));
        query.addBindValue(idVar(invoiceId));
        query.addBindValue(QString::fromStdString(line.label));
        query.addBindValue(static_cast<qint64>(line.quantity));
        query.addBindValue(static_cast<qint64>(line.unitPrice));
        query.addBindValue(static_cast<qint64>(line.amount));
        query.addBindValue(static_cast<int>(i));
        if (!query.exec()) return storage("persist invoice line", query.lastError());
    }
    return tx.commit();
}

Result<Invoice> BillingEngine::storedInvoice(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid()) return invalid("tenant is required");
    QSqlQuery query(database_.db());
    const auto prepared = database_.prepare(
        query,
        QStringLiteral("SELECT id, subtotal, tax, total, digest FROM invoices"
                       " WHERE tenant_id = ? AND period_start = ? AND period_end = ?"));
    if (!prepared) return prepared.error();
    query.addBindValue(idVar(tenant));
    query.addBindValue(static_cast<qint64>(from));
    query.addBindValue(static_cast<qint64>(to));
    if (!query.exec()) return storage("read invoice", query.lastError());
    if (!query.next()) return notFound("invoice not found");
    const QByteArray invoiceIdBytes = query.value(0).toByteArray();
    Invoice invoice;
    invoice.tenant = tenant;
    invoice.periodStart = from;
    invoice.periodEnd = to;
    invoice.subtotal = static_cast<Money>(query.value(1).toLongLong());
    invoice.tax = static_cast<Money>(query.value(2).toLongLong());
    invoice.total = static_cast<Money>(query.value(3).toLongLong());
    invoice.verificationDigest = query.value(4).toString().toStdString();

    QSqlQuery lines(database_.db());
    const auto preparedLines = database_.prepare(
        lines, QStringLiteral("SELECT label, quantity, unit_price, amount FROM invoice_lines"
                              " WHERE invoice_id = ? ORDER BY line_order"));
    if (!preparedLines) return preparedLines.error();
    lines.addBindValue(QVariant(invoiceIdBytes));
    if (!lines.exec()) return storage("read invoice lines", lines.lastError());
    while (lines.next()) {
        InvoiceLine line;
        line.label = lines.value(0).toString().toStdString();
        line.quantity = lines.value(1).toLongLong();
        line.unitPrice = static_cast<Money>(lines.value(2).toLongLong());
        line.amount = static_cast<Money>(lines.value(3).toLongLong());
        invoice.lines.push_back(std::move(line));
    }
    return invoice;
}

Result<std::string> BillingEngine::renderInvoicePdf(const Invoice& invoice,
                                                    const std::string& outputPath) const {
    if (outputPath.empty()) return invalid("output path is required");
    if (!invoice.tenant.isValid()) return invalid("invoice tenant is required");

    QPdfWriter writer(QString::fromStdString(outputPath));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setPageMargins(QMarginsF(20, 20, 20, 20));
    writer.setTitle(QStringLiteral("Facture Nimbus"));
    writer.setCreator(QStringLiteral("Nimbus F10"));

    QPainter painter(&writer);
    if (!painter.isActive()) return Error(ErrorCode::StorageFailure, "cannot render PDF");

    QFont titleFont(QStringLiteral("Sans Serif"), 16);
    titleFont.setBold(true);
    QFont bodyFont(QStringLiteral("Sans Serif"), 10);
    QFont monoFont(QStringLiteral("Monospace"), 9);

    int y = 400;
    const int left = 300;
    const int lineH = 280;
    painter.setFont(titleFont);
    painter.drawText(left, y, QStringLiteral("FACTURE NIMBUS (simulation)"));
    y += lineH * 2;

    painter.setFont(bodyFont);
    painter.drawText(left, y, QStringLiteral("Locataire : %1").arg(QString::fromStdString(invoice.tenant.toString())));
    y += lineH;
    painter.drawText(left, y, QString::fromUtf8(u8"P\u00E9riode   : %1 ms -> %2 ms")
                                  .arg(static_cast<qlonglong>(invoice.periodStart))
                                  .arg(static_cast<qlonglong>(invoice.periodEnd)));
    y += lineH;
    painter.drawText(left, y, QString::fromUtf8(u8"Devise    : %1 (unit\u00E9 enti\u00E8re)")
                                  .arg(QString::fromStdString(policy_.currency)));
    y += lineH * 2;

    painter.setFont(titleFont);
    painter.drawText(left, y, QStringLiteral("Lignes"));
    y += lineH;
    painter.setFont(monoFont);
    painter.drawText(left, y, QString::fromUtf8(u8"Libell\u00E9                              Qt\u00E9        PU        Montant"));
    y += lineH;
    painter.drawText(left, y, QStringLiteral("---------------------------------------------------------------------"));
    y += lineH;
    for (const auto& line : invoice.lines) {
        const QString row = QStringLiteral("%1  %2  %3  %4")
                                .arg(QString::fromStdString(line.label), -35)
                                .arg(static_cast<qlonglong>(line.quantity), 8)
                                .arg(static_cast<qlonglong>(line.unitPrice), 8)
                                .arg(static_cast<qlonglong>(line.amount), 10);
        painter.drawText(left, y, row);
        y += lineH;
    }
    y += lineH / 2;
    painter.setFont(bodyFont);
    painter.drawText(left, y, QStringLiteral("Sous-total : %1").arg(static_cast<qlonglong>(invoice.subtotal)));
    y += lineH;
    painter.drawText(left, y, QStringLiteral("Taxe       : %1 (permille=%2)")
                                  .arg(static_cast<qlonglong>(invoice.tax))
                                  .arg(static_cast<qlonglong>(policy_.taxPermille)));
    y += lineH;
    painter.setFont(titleFont);
    painter.drawText(left, y, QStringLiteral("TOTAL      : %1").arg(static_cast<qlonglong>(invoice.total)));
    y += lineH * 2;
    painter.setFont(monoFont);
    painter.drawText(left, y, QString::fromUtf8(u8"Digest v\u00E9rification : %1")
                                  .arg(QString::fromStdString(invoice.verificationDigest)));
    y += lineH;
    painter.drawText(left, y, QString::fromUtf8(u8"Arrondi : somme exacte par ligne, troncature vers z\u00E9ro une fois par ligne."));
    painter.end();

    QFileInfo info(QString::fromStdString(outputPath));
    if (!info.exists() || info.size() <= 0) {
        return Error(ErrorCode::StorageFailure, "PDF file was not created");
    }
    return outputPath;
}

}  // namespace nimbus::f10
