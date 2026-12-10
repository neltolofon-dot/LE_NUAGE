#include "nimbus/core/billing/Metering.hpp"

#include <QBuffer>
#include <QFont>
#include <QPdfWriter>
#include <QPainter>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <openssl/evp.h>

#include <atomic>
#include <limits>
#include <map>

namespace nimbus::core::billing {
using namespace contracts;

namespace {
std::atomic<int> gCounter{0};
class BillingOverflow final : public NimbusException {
public:
    BillingOverflow() : NimbusException("billing overflow") {}
    ErrorCode code() const noexcept override { return ErrorCode::QuotaExceeded; }
};

Money checkedAdd(Money a, Money b) {
    if (a < 0 || b < 0 || a > std::numeric_limits<Money>::max() - b)
        throw BillingOverflow{};
    return a + b;
}

Money checkedProduct(Money a, Money b) {
    if (a < 0 || b < 0 || (b != 0 && a > std::numeric_limits<Money>::max() / b))
        throw BillingOverflow{};
    return a * b;
}

const char* const kSchema[] = {
    "CREATE TABLE IF NOT EXISTS usage_events (sequence INTEGER PRIMARY KEY AUTOINCREMENT, "
    "tenant_id TEXT NOT NULL, resource_id TEXT NOT NULL, template_name TEXT NOT NULL, "
    "period_start INTEGER NOT NULL, period_end INTEGER NOT NULL, cpu_seconds INTEGER NOT NULL "
    "CHECK(cpu_seconds >= 0), storage_mib_seconds INTEGER NOT NULL CHECK(storage_mib_seconds >= 0), "
    "traffic_mib INTEGER NOT NULL CHECK(traffic_mib >= 0))",
    "CREATE INDEX IF NOT EXISTS idx_usage_tenant_period ON usage_events(tenant_id, period_start, period_end)",
    "CREATE TABLE IF NOT EXISTS usage_keys (tenant_id TEXT NOT NULL, key TEXT NOT NULL, "
    "payload BLOB NOT NULL, PRIMARY KEY(tenant_id,key))",
    "CREATE TABLE IF NOT EXISTS quotas (tenant_id TEXT PRIMARY KEY, max_vms INTEGER NOT NULL DEFAULT 0, "
    "max_cpu_milli INTEGER NOT NULL DEFAULT 0, max_ram_mib INTEGER NOT NULL DEFAULT 0, "
    "max_storage_mib INTEGER NOT NULL DEFAULT 0, max_networks INTEGER NOT NULL DEFAULT 0, "
    "soft_spend INTEGER NOT NULL DEFAULT 0, hard_spend INTEGER NOT NULL DEFAULT 0)",
    "CREATE TABLE IF NOT EXISTS invoices (id INTEGER PRIMARY KEY AUTOINCREMENT, tenant_id TEXT NOT NULL, "
    "period_start INTEGER NOT NULL, period_end INTEGER NOT NULL, subtotal INTEGER NOT NULL, "
    "tax INTEGER NOT NULL, total INTEGER NOT NULL, digest TEXT NOT NULL, "
    "UNIQUE(tenant_id, period_start, period_end))",
    "CREATE TABLE IF NOT EXISTS invoice_lines (invoice_id INTEGER NOT NULL REFERENCES invoices(id), "
    "ordinal INTEGER NOT NULL, label TEXT NOT NULL, quantity INTEGER NOT NULL, "
    "unit_price INTEGER NOT NULL, amount INTEGER NOT NULL, PRIMARY KEY(invoice_id, ordinal))",
};

bool validEvent(const UsageEvent& event) {
    return event.tenant.isValid() && event.resource.isValid() && event.periodStart >= 0 &&
           event.periodEnd >= event.periodStart && event.cpuSeconds >= 0 &&
           event.storageMiBSeconds >= 0 && event.trafficMiB >= 0;
}

bool opened(const QString& path, QSqlDatabase& db, const QString& connection) {
    db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db.setDatabaseName(path);
    if (!db.open()) return false;
    QSqlQuery query(db);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    query.exec(QStringLiteral("PRAGMA busy_timeout=2000"));
    for (const char* sql : kSchema) {
        if (!query.exec(QString::fromUtf8(sql))) return false;
    }
    return true;
}

QByteArray digestOf(const Invoice& invoice) {
    QByteArray data = QByteArray::fromStdString(invoice.tenant.toString()) + '|' + QByteArray::number(invoice.periodStart) +
                      '|' + QByteArray::number(invoice.periodEnd);
    for (const auto& line : invoice.lines) {
        data += '|' + QByteArray::fromStdString(line.label) + ':' + QByteArray::number(line.quantity) +
                '@' + QByteArray::number(line.unitPrice) + '=' + QByteArray::number(line.amount);
    }
    data += '|' + QByteArray::number(invoice.subtotal) + '|' + QByteArray::number(invoice.tax) +
            '|' + QByteArray::number(invoice.total);
    unsigned char out[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (!EVP_Digest(data.constData(), static_cast<std::size_t>(data.size()), out, &length,
                    EVP_sha256(), nullptr)) {
        return {};
    }
    return QByteArray(reinterpret_cast<const char*>(out), static_cast<int>(length)).toHex();
}

}  // namespace

Meter::Meter(const QString& path, const ISimClock& clock) : clock_(clock) {
    connection_ = QStringLiteral("nimbus-billing-%1").arg(gCounter.fetch_add(1));
    if (!opened(path, db_, connection_)) throw StorageException("billing database");
}

Meter::~Meter() {
    const QString name = connection_;
    db_.close();
    db_ = QSqlDatabase{};
    QSqlDatabase::removeDatabase(name);
}

void Meter::record(const UsageEvent& event) {
    if (!validEvent(event)) return;  // hostile/invalid input: silently refuse, no exception
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("INSERT INTO usage_events(tenant_id,resource_id,template_name,"
                                      "period_start,period_end,cpu_seconds,storage_mib_seconds,traffic_mib) "
                                      "VALUES(?,?,?,?,?,?,?,?)"))) {
        throw StorageException("billing write");
    }
    query.addBindValue(QString::fromStdString(event.tenant.toString()));
    query.addBindValue(QString::fromStdString(event.resource.toString()));
    query.addBindValue(QString::fromStdString(event.templateName));
    query.addBindValue(static_cast<qlonglong>(event.periodStart));
    query.addBindValue(static_cast<qlonglong>(event.periodEnd));
    query.addBindValue(static_cast<qlonglong>(event.cpuSeconds));
    query.addBindValue(static_cast<qlonglong>(event.storageMiBSeconds));
    query.addBindValue(static_cast<qlonglong>(event.trafficMiB));
    if(!query.exec()) throw StorageException("billing write");
}

std::vector<UsageEvent> Meter::events(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid() || from < 0 || to < from) return {};
    QSqlQuery boundary(db_);
    if(!boundary.prepare("SELECT 1 FROM usage_events WHERE tenant_id=? AND "
                         "((period_start<? AND period_end>?) OR "
                         "(period_start<? AND period_end>?)) LIMIT 1"))
        throw StorageException("billing boundary");
    boundary.addBindValue(QString::fromStdString(tenant.toString()));
    boundary.addBindValue(qlonglong(from)); boundary.addBindValue(qlonglong(from));
    boundary.addBindValue(qlonglong(to)); boundary.addBindValue(qlonglong(to));
    if(!boundary.exec()) throw StorageException("billing boundary");
    if(boundary.next()) throw ValidationException("billing period splits a measured interval");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT sequence,tenant_id,resource_id,template_name,"
                                      "period_start,period_end,cpu_seconds,storage_mib_seconds,traffic_mib "
                                      "FROM usage_events WHERE tenant_id=? AND period_start>=? AND period_end<=? "
                                       "ORDER BY sequence LIMIT 10001"))) {
        throw StorageException("billing read");
    }
    query.addBindValue(QString::fromStdString(tenant.toString()));
    query.addBindValue(static_cast<qlonglong>(from));
    query.addBindValue(static_cast<qlonglong>(to));
    if (!query.exec()) throw StorageException("billing read");
    std::vector<UsageEvent> out;
    while (query.next()) {
        UsageEvent event;
        event.sequence = static_cast<std::uint64_t>(query.value(0).toULongLong());
        event.tenant = TenantId::fromString(query.value(1).toString().toStdString());
        event.resource = ResourceId::fromString(query.value(2).toString().toStdString());
        event.templateName = query.value(3).toString().toStdString();
        event.periodStart = static_cast<Tick>(query.value(4).toLongLong());
        event.periodEnd = static_cast<Tick>(query.value(5).toLongLong());
        event.cpuSeconds = query.value(6).toLongLong();
        event.storageMiBSeconds = query.value(7).toLongLong();
        event.trafficMiB = query.value(8).toLongLong();
        out.push_back(std::move(event));
        if (out.size() > 10000) throw StorageException("billing event bound");
    }
    return out;
}

Result<void> Meter::recordOnce(const std::string& key, const UsageEvent& event) {
    if (key.empty() || key.size() > 256 || !validEvent(event))
        return Error{ErrorCode::InvalidArgument, "mesure invalide"};
    // Full metadata comparison, not a secret-bearing payload.
    const auto payload = QByteArray::fromStdString(event.resource.toString()) + '|' +
        QByteArray::fromStdString(event.templateName) + '|' +
        QByteArray::number(qlonglong(event.periodStart)) + '|' +
        QByteArray::number(qlonglong(event.periodEnd)) + '|' +
        QByteArray::number(qlonglong(event.cpuSeconds)) + '|' +
        QByteArray::number(qlonglong(event.storageMiBSeconds)) + '|' +
        QByteArray::number(qlonglong(event.trafficMiB));
    if (!db_.transaction()) return Error{ErrorCode::StorageFailure, "mesure"};
    QSqlQuery q(db_);
    q.prepare("SELECT payload FROM usage_keys WHERE tenant_id=? AND key=?");
    q.addBindValue(QString::fromStdString(event.tenant.toString()));
    q.addBindValue(QString::fromStdString(key));
    if (!q.exec()) { db_.rollback(); return Error{ErrorCode::StorageFailure, "mesure"}; }
    if (q.next()) {
        const bool same = q.value(0).toByteArray() == payload;
        db_.rollback();
        return same ? Result<void>{} : Result<void>{Error{ErrorCode::Conflict, "mesure"}};
    }
    q.prepare("INSERT INTO usage_keys VALUES(?,?,?)");
    q.addBindValue(QString::fromStdString(event.tenant.toString()));
    q.addBindValue(QString::fromStdString(key));
    q.addBindValue(payload);
    if (!q.exec()) { db_.rollback(); return Error{ErrorCode::StorageFailure, "mesure"}; }
    q.prepare("INSERT INTO usage_events(tenant_id,resource_id,template_name,period_start,period_end,"
              "cpu_seconds,storage_mib_seconds,traffic_mib) VALUES(?,?,?,?,?,?,?,?)");
    q.addBindValue(QString::fromStdString(event.tenant.toString()));
    q.addBindValue(QString::fromStdString(event.resource.toString()));
    q.addBindValue(QString::fromStdString(event.templateName));
    q.addBindValue(qlonglong(event.periodStart)); q.addBindValue(qlonglong(event.periodEnd));
    q.addBindValue(qlonglong(event.cpuSeconds)); q.addBindValue(qlonglong(event.storageMiBSeconds));
    q.addBindValue(qlonglong(event.trafficMiB));
    if (!q.exec() || !db_.commit()) {
        db_.rollback(); return Error{ErrorCode::StorageFailure, "mesure"};
    }
    return {};
}

Money tieredAmount(std::int64_t quantity, std::int64_t threshold, Money basePrice, Money tierPrice) {
    if (quantity <= 0 || basePrice <= 0 || tierPrice <= 0 || threshold <= 0) return 0;
    const auto first = quantity < threshold ? quantity : threshold;
    const auto rest = quantity > threshold ? quantity - threshold : 0;
    // Chaque palier est multiplié entièrement, sans virgule flottante.
    if (first > std::numeric_limits<Money>::max() / basePrice ||
        rest > std::numeric_limits<Money>::max() / tierPrice) {
        throw BillingOverflow{};
    }
    const Money a = first * basePrice;
    const Money b = rest * tierPrice;
    if (a > std::numeric_limits<Money>::max() - b) throw BillingOverflow{};
    return a + b;
}

BillingEngine::BillingEngine(const QString& path, const Meter& meter) : meter_(meter) {
    connection_ = QStringLiteral("nimbus-invoices-%1").arg(gCounter.fetch_add(1));
    if (!opened(path, db_, connection_)) throw StorageException("billing database");
}

BillingEngine::~BillingEngine() {
    const QString name = connection_;
    db_.close(); db_ = QSqlDatabase{};
    QSqlDatabase::removeDatabase(name);
}

void BillingEngine::setQuota(const TenantId& tenant, const Quota& quota) {
    if (!tenant.isValid() || quota.maxVms<0 || quota.maxNetworks<0 ||
        quota.maxCpuMilli<0 || quota.maxRamMiB<0 || quota.maxStorageMiB<0 ||
        quota.softSpendLimit<0 || quota.hardSpendLimit<0 ||
        (quota.hardSpendLimit>0 && quota.softSpendLimit>quota.hardSpendLimit))
        throw ValidationException("quota invalide");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("INSERT OR REPLACE INTO quotas VALUES(?,?,?,?,?,?,?,?)")))
        throw StorageException("quota write");
    query.addBindValue(QString::fromStdString(tenant.toString()));
    query.addBindValue(quota.maxVms);
    query.addBindValue(static_cast<qlonglong>(quota.maxCpuMilli));
    query.addBindValue(static_cast<qlonglong>(quota.maxRamMiB));
    query.addBindValue(static_cast<qlonglong>(quota.maxStorageMiB));
    query.addBindValue(quota.maxNetworks);
    query.addBindValue(static_cast<qlonglong>(quota.softSpendLimit));
    query.addBindValue(static_cast<qlonglong>(quota.hardSpendLimit));
    if(!query.exec()) throw StorageException("quota write");
}

Result<Quota> BillingEngine::getQuota(const TenantId& tenant) const {
    if (!tenant.isValid()) return Error{ErrorCode::InvalidArgument, "quota"};
    QSqlQuery query(db_);
    if (!query.prepare("SELECT max_vms,max_cpu_milli,max_ram_mib,max_storage_mib,"
                       "max_networks,soft_spend,hard_spend FROM quotas WHERE tenant_id=?"))
        return Error{ErrorCode::StorageFailure, "quota"};
    query.addBindValue(QString::fromStdString(tenant.toString()));
    if (!query.exec()) return Error{ErrorCode::StorageFailure, "quota"};
    if (!query.next()) return Quota{};
    for (int column=0; column<7; ++column) {
        const auto type=query.value(column).typeId();
        if (type!=QMetaType::LongLong && type!=QMetaType::Int)
            return Error{ErrorCode::StorageFailure, "quota"};
        if (query.value(column).toLongLong() < 0)
            return Error{ErrorCode::StorageFailure, "quota"};
    }
    if (query.value(0).toLongLong()>std::numeric_limits<std::int32_t>::max() ||
        query.value(4).toLongLong()>std::numeric_limits<std::int32_t>::max())
        return Error{ErrorCode::StorageFailure, "quota"};
    Quota quota;
    quota.maxVms = query.value(0).toInt();
    quota.maxCpuMilli = query.value(1).toLongLong();
    quota.maxRamMiB = query.value(2).toLongLong();
    quota.maxStorageMiB = query.value(3).toLongLong();
    quota.maxNetworks = query.value(4).toInt();
    quota.softSpendLimit = query.value(5).toLongLong();
    quota.hardSpendLimit = query.value(6).toLongLong();
    if (quota.maxVms < 0 || quota.maxCpuMilli < 0 || quota.maxRamMiB < 0 ||
        quota.maxStorageMiB < 0 || quota.maxNetworks < 0 || quota.softSpendLimit < 0 ||
        quota.hardSpendLimit < 0 ||
        (quota.hardSpendLimit > 0 && quota.softSpendLimit > quota.hardSpendLimit))
        return Error{ErrorCode::StorageFailure, "quota"};
    return quota;
}

Result<std::vector<UsageEvent>> BillingEngine::usageEvents(
    const TenantId& tenant, Tick from, Tick to) const try {
    if (!tenant.isValid() || from < 0 || to < from || to - from > 366LL * 24 * 3600 * 1000)
        return Error{ErrorCode::InvalidArgument, "période invalide"};
    return meter_.events(tenant, from, to);
} catch (const NimbusException& e) {
    return Error{e.code(), "mesures indisponibles"};
}

Result<Invoice> BillingEngine::invoice(const TenantId& tenant, Tick from, Tick to) const try {
    if (!tenant.isValid() || from < 0 || to < from || to - from > 366LL * 24 * 3600 * 1000) {
        return Error{ErrorCode::InvalidArgument, "période invalide"};
    }
    const auto events = meter_.events(tenant, from, to);
    std::int64_t cpu = 0, storage = 0, traffic = 0;
    for (const auto& event : events) {
        if (event.tenant != tenant) continue;  // filtrage locataire avant agrégation
        if (!validEvent(event)) throw StorageException("invalid billing event");
        if (event.cpuSeconds > std::numeric_limits<std::int64_t>::max() - cpu ||
            event.storageMiBSeconds > std::numeric_limits<std::int64_t>::max() - storage ||
            event.trafficMiB > std::numeric_limits<std::int64_t>::max() - traffic) {
            return Error{ErrorCode::QuotaExceeded, "débordement de mesure"};
        }
        cpu += event.cpuSeconds;
        storage += event.storageMiBSeconds;
        traffic += event.trafficMiB;
    }

    Invoice result;
    result.tenant = tenant;
    result.periodStart = from;
    result.periodEnd = to;
    struct TemplateUsage {
        std::int64_t cpu = 0;
        std::int64_t storage = 0;
        std::int64_t traffic = 0;
    };
    std::map<std::string, TemplateUsage> templates;
    for (const auto& event : events) {
        if (event.tenant != tenant) continue;
        const auto name = event.templateName.empty() ? std::string("default") : event.templateName;
        auto& usage = templates[name];
        usage.cpu += event.cpuSeconds;
        usage.storage += event.storageMiBSeconds;
        usage.traffic += event.trafficMiB;
    }
    // The tier thresholds stay global. Units are claimed per template from its
    // own exact integer total, then assigned in lexicographic template order so
    // the invoice is deterministic while totals remain identical to the former
    // aggregate calculation. Rounding remainder units are assigned in the same
    // stable order to templates that actually contributed usage.
    const auto appendMetric = [&result](const std::map<std::string, TemplateUsage>& usageRows,
                                        std::int64_t TemplateUsage::*member, std::int64_t divisor,
                                        std::int64_t threshold, Money basePrice, Money tierPrice,
                                        const char* metric) {
        std::int64_t rawTotal = 0;
        for (const auto& entry : usageRows) rawTotal += entry.second.*member;
        const std::int64_t totalUnits = rawTotal / divisor;
        std::map<std::string, std::int64_t> units;
        std::int64_t claimed = 0;
        for (const auto& entry : usageRows) {
            const auto value = entry.second.*member / divisor;
            units[entry.first] = value;
            claimed += value;
        }
        std::int64_t remainder = totalUnits - claimed;
        for (auto& [name, value] : units) {
            if (remainder <= 0) break;
            if (usageRows.at(name).*member == 0) continue;
            ++value;
            --remainder;
        }
        std::int64_t remainingBase = threshold;
        for (const auto& [name, value] : units) {
            if (value <= 0) continue;
            const auto baseQuantity = std::min(value, remainingBase);
            remainingBase -= baseQuantity;
            const auto tierQuantity = value - baseQuantity;
            const auto label = [&](int tier) {
                QString pattern = QStringLiteral("gabarit %1 · %2 palier %3");
                return pattern.arg(QString::fromStdString(name), QString::fromLatin1(metric))
                    .arg(tier).toStdString();
            };
            if (baseQuantity > 0)
                result.lines.push_back({label(1), baseQuantity, basePrice,
                                        checkedProduct(baseQuantity, basePrice)});
            if (tierQuantity > 0)
                result.lines.push_back({label(2), tierQuantity, tierPrice,
                                        checkedProduct(tierQuantity, tierPrice)});
        }
    };
    appendMetric(templates, &TemplateUsage::cpu, 60, 60, Rates::cpuUnitPrice,
                 Rates::cpuTierPrice, "cpu-seconds/60");
    appendMetric(templates, &TemplateUsage::storage, 3600, 1, Rates::storageUnitPrice,
                 Rates::storageTierPrice, "stockage-MiB-h");
    appendMetric(templates, &TemplateUsage::traffic, 10, 10, Rates::trafficUnitPrice,
                 Rates::trafficTierPrice, "trafic-MiB/10");
    for (const auto& line : result.lines)
        result.subtotal = checkedAdd(result.subtotal, line.amount);
    result.tax = checkedAdd(checkedProduct(result.subtotal / 100, Rates::taxPercent),
                            checkedProduct(result.subtotal % 100, Rates::taxPercent) / 100);
    result.total = checkedAdd(result.subtotal, result.tax);
    result.verificationDigest = digestOf(result).toStdString();
    return result;
} catch(const NimbusException& e) {
    return Error{e.code(), "facture indisponible"};
}

Result<Money> BillingEngine::independentRecompute(const TenantId& tenant, Tick from, Tick to) const try {
    // Independent of invoice construction, persistence and digest generation.
    if (!tenant.isValid() || from < 0 || to < from || to - from > 366LL * 24 * 3600 * 1000) {
        return Error{ErrorCode::InvalidArgument, "période invalide"};
    }
    const auto events = meter_.events(tenant, from, to);
    std::int64_t cpu = 0, storage = 0, traffic = 0;
    for (const auto& event : events) {
        if (event.tenant != tenant) continue;
        if (!validEvent(event)) throw StorageException("invalid billing event");
        cpu = checkedAdd(cpu, event.cpuSeconds);
        storage = checkedAdd(storage, event.storageMiBSeconds);
        traffic = checkedAdd(traffic, event.trafficMiB);
    }
    const std::int64_t cpuUnits = cpu / 60;
    const std::int64_t storageUnits = storage / 3600;
    const std::int64_t trafficUnits = traffic / 10;
    Money subtotal = 0;
    // Reference path prices all units at the upper rate, then subtracts the
    // first-tier discount, unlike invoice's separate tier lines.
    const auto reference = [](Money units, Money threshold, Money base, Money upper) {
        return checkedProduct(units, upper) -
               checkedProduct(std::min(units, threshold), upper - base);
    };
    subtotal = checkedAdd(subtotal, reference(cpuUnits, 60, Rates::cpuUnitPrice, Rates::cpuTierPrice));
    subtotal = checkedAdd(subtotal, reference(storageUnits, 1, Rates::storageUnitPrice, Rates::storageTierPrice));
    subtotal = checkedAdd(subtotal, reference(trafficUnits, 10, Rates::trafficUnitPrice, Rates::trafficTierPrice));
    // 20% = 1/5: truncation occurs once on the complete subtotal.
    static_assert(Rates::taxPercent == 20);
    return checkedAdd(subtotal, subtotal / 5);
} catch(const NimbusException& e) {
    return Error{e.code(), "recalcul indisponible"};
}

Result<QuotaDecision> BillingEngine::checkQuota(const TenantId& tenant,
                                                 const Capacity& additional) const {
    if (additional.isNegative()) {
        return Error{ErrorCode::InvalidArgument, "quota invalide"};
    }
    QuotaUsage projected;
    projected.cpuMilli = additional.cpuMilli;
    projected.ramMiB = additional.ramMiB;
    projected.storageMiB = additional.storageMiB;
    // The shared scheduler interface supplies capacity only. Full admission
    // (counts and actual metered spend) uses checkUsageQuota in the adapter.
    return checkUsageQuota(tenant, projected);
}

Result<QuotaDecision> BillingEngine::checkUsageQuota(const TenantId& tenant,
                                                     const QuotaUsage& projected) const {
    if (!tenant.isValid() || projected.vms < 0 || projected.networks < 0 ||
        projected.cpuMilli < 0 || projected.ramMiB < 0 ||
        projected.storageMiB < 0 || projected.spent < 0) {
        return Error{ErrorCode::InvalidArgument, "quota invalide"};
    }
    const auto stored = getQuota(tenant);
    if (!stored) return stored.error();
    const auto& quota = stored.value();
    const auto maxCpu = quota.maxCpuMilli;
    const auto maxRam = quota.maxRamMiB;
    const auto maxStorage = quota.maxStorageMiB;
    const auto soft = quota.softSpendLimit;
    const auto hard = quota.hardSpendLimit;
    if ((quota.maxVms > 0 && projected.vms > quota.maxVms) ||
        (quota.maxNetworks > 0 && projected.networks > quota.maxNetworks)) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota de ressources dépassé"};
    }
    if (maxCpu > 0 && projected.cpuMilli > maxCpu) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota CPU dur dépassé"};
    }
    if (maxRam > 0 && projected.ramMiB > maxRam) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota RAM dur dépassé"};
    }
    if (maxStorage > 0 && projected.storageMiB > maxStorage) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota stockage dur dépassé"};
    }
    if (hard > 0 && projected.spent > hard) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "plafond financier dur dépassé"};
    }
    if (soft > 0 && projected.spent > soft) {
        return QuotaDecision{QuotaDecisionKind::SoftLimit, "plafond financier souple atteint"};
    }
    return QuotaDecision{QuotaDecisionKind::Within, "dans les quotas"};
}

QByteArray BillingEngine::renderPdf(const Invoice& invoice) const {
    QByteArray bytes;
    QBuffer buffer(&bytes);
    if (!buffer.open(QIODevice::WriteOnly)) return {};
    QPdfWriter writer(&buffer);
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setTitle(QStringLiteral("Facture Nimbus"));
    QPainter painter(&writer);
    if (!painter.isActive()) return {};
    QFont font = painter.font();
    font.setPointSize(11);
    painter.setFont(font);
    int y = 40;
    painter.drawText(50, y, QStringLiteral("Nimbus - facture de la region Harmattan"));
    y += 30;
    painter.drawText(50, y, QString::fromStdString(invoice.tenant.toString()));
    y += 20;
    painter.drawText(50, y, QStringLiteral("Periode: %1 - %2")
                                .arg(invoice.periodStart)
                                .arg(invoice.periodEnd));
    y += 30;
    for (const auto& line : invoice.lines) {
        painter.drawText(50, y, QString::fromStdString(line.label) + QStringLiteral(" : ") +
                                    QString::number(line.quantity) + QStringLiteral(" x ") +
                                    QString::number(line.unitPrice) + QStringLiteral(" = ") +
                                    QString::number(line.amount));
        y += 20;
    }
    y += 10;
    painter.drawText(50, y, QStringLiteral("Total: %1").arg(invoice.total));
    painter.end();
    buffer.close();
    return bytes;
}

}  // namespace nimbus::core::billing
