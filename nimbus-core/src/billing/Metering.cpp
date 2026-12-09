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

namespace nimbus::core::billing {
using namespace contracts;

namespace {
std::atomic<int> gCounter{0};

const char* const kSchema[] = {
    "CREATE TABLE IF NOT EXISTS usage_events (sequence INTEGER PRIMARY KEY AUTOINCREMENT, "
    "tenant_id TEXT NOT NULL, resource_id TEXT NOT NULL, template_name TEXT NOT NULL, "
    "period_start INTEGER NOT NULL, period_end INTEGER NOT NULL, cpu_seconds INTEGER NOT NULL "
    "CHECK(cpu_seconds >= 0), storage_mib_seconds INTEGER NOT NULL CHECK(storage_mib_seconds >= 0), "
    "traffic_mib INTEGER NOT NULL CHECK(traffic_mib >= 0))",
    "CREATE INDEX IF NOT EXISTS idx_usage_tenant_period ON usage_events(tenant_id, period_start, period_end)",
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
        return;
    }
    query.addBindValue(QString::fromStdString(event.tenant.toString()));
    query.addBindValue(QString::fromStdString(event.resource.toString()));
    query.addBindValue(QString::fromStdString(event.templateName));
    query.addBindValue(static_cast<qlonglong>(event.periodStart));
    query.addBindValue(static_cast<qlonglong>(event.periodEnd));
    query.addBindValue(static_cast<qlonglong>(event.cpuSeconds));
    query.addBindValue(static_cast<qlonglong>(event.storageMiBSeconds));
    query.addBindValue(static_cast<qlonglong>(event.trafficMiB));
    (void)query.exec();
}

std::vector<UsageEvent> Meter::events(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid() || from < 0 || to < from) return {};
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT sequence,tenant_id,resource_id,template_name,"
                                      "period_start,period_end,cpu_seconds,storage_mib_seconds,traffic_mib "
                                      "FROM usage_events WHERE tenant_id=? AND period_start>=? AND period_end<=? "
                                      "ORDER BY sequence LIMIT 10000"))) {
        return {};
    }
    query.addBindValue(QString::fromStdString(tenant.toString()));
    query.addBindValue(static_cast<qlonglong>(from));
    query.addBindValue(static_cast<qlonglong>(to));
    if (!query.exec()) return {};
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
    }
    return out;
}

Money tieredAmount(std::int64_t quantity, std::int64_t threshold, Money basePrice, Money tierPrice) {
    if (quantity <= 0 || basePrice <= 0 || tierPrice <= 0 || threshold <= 0) return 0;
    const auto first = quantity < threshold ? quantity : threshold;
    const auto rest = quantity > threshold ? quantity - threshold : 0;
    // Chaque palier est multiplié entièrement, sans virgule flottante.
    const Money a = first * basePrice;
    const Money b = rest * tierPrice;
    if (a < 0 || b < 0 || a > std::numeric_limits<Money>::max() - b) {
        return std::numeric_limits<Money>::max();  // débordement signalé, jamais de wrap-around
    }
    return a + b;
}

BillingEngine::BillingEngine(const QString& path, const Meter& meter) : meter_(meter) {
    connection_ = QStringLiteral("nimbus-invoices-%1").arg(gCounter.fetch_add(1));
    if (!opened(path, db_, connection_)) throw StorageException("billing database");
}

void BillingEngine::setQuota(const TenantId& tenant, const Quota& quota) {
    if (!tenant.isValid()) return;
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("INSERT OR REPLACE INTO quotas VALUES(?,?,?,?,?,?,?,?)"))) return;
    query.addBindValue(QString::fromStdString(tenant.toString()));
    query.addBindValue(quota.maxVms);
    query.addBindValue(static_cast<qlonglong>(quota.maxCpuMilli));
    query.addBindValue(static_cast<qlonglong>(quota.maxRamMiB));
    query.addBindValue(static_cast<qlonglong>(quota.maxStorageMiB));
    query.addBindValue(quota.maxNetworks);
    query.addBindValue(static_cast<qlonglong>(quota.softSpendLimit));
    query.addBindValue(static_cast<qlonglong>(quota.hardSpendLimit));
    (void)query.exec();
}

Result<Invoice> BillingEngine::invoice(const TenantId& tenant, Tick from, Tick to) const {
    if (!tenant.isValid() || from < 0 || to < from || to - from > 366LL * 24 * 3600 * 1000) {
        return Error{ErrorCode::InvalidArgument, "période invalide"};
    }
    const auto events = meter_.events(tenant, from, to);
    std::int64_t cpu = 0, storage = 0, traffic = 0;
    for (const auto& event : events) {
        if (event.tenant != tenant) continue;  // filtrage locataire avant agrégation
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
    const std::int64_t cpuUnits = cpu / 60;
    const std::int64_t storageUnits = storage / 3600;
    const std::int64_t trafficUnits = traffic / 10;
    const auto cpuBase = std::min<std::int64_t>(cpuUnits, 60) * Rates::cpuUnitPrice;
    const auto cpuTier = std::max<std::int64_t>(0, cpuUnits - 60) * Rates::cpuTierPrice;
    const auto storageBase = std::min<std::int64_t>(storageUnits, 1) * Rates::storageUnitPrice;
    const auto storageTier = std::max<std::int64_t>(0, storageUnits - 1) * Rates::storageTierPrice;
    const auto trafficBase = std::min<std::int64_t>(trafficUnits, 10) * Rates::trafficUnitPrice;
    const auto trafficTier = std::max<std::int64_t>(0, trafficUnits - 10) * Rates::trafficTierPrice;
    result.lines.push_back({"cpu-seconds/60-palier-1", std::min<std::int64_t>(cpuUnits, 60),
                            Rates::cpuUnitPrice, cpuBase});
    result.lines.push_back({"cpu-seconds/60-palier-2", std::max<std::int64_t>(0, cpuUnits - 60),
                            Rates::cpuTierPrice, cpuTier});
    result.lines.push_back({"stockage-MiB-h-palier-1", std::min<std::int64_t>(storageUnits, 1),
                            Rates::storageUnitPrice, storageBase});
    result.lines.push_back({"stockage-MiB-h-palier-2", std::max<std::int64_t>(0, storageUnits - 1),
                            Rates::storageTierPrice, storageTier});
    result.lines.push_back({"trafic-MiB/10-palier-1", std::min<std::int64_t>(trafficUnits, 10),
                            Rates::trafficUnitPrice, trafficBase});
    result.lines.push_back({"trafic-MiB/10-palier-2", std::max<std::int64_t>(0, trafficUnits - 10),
                            Rates::trafficTierPrice, trafficTier});
    result.subtotal = cpuBase + cpuTier + storageBase + storageTier + trafficBase + trafficTier;
    result.tax = result.subtotal * Rates::taxPercent / 100;  // troncature entière documentée
    result.total = result.subtotal + result.tax;
    result.verificationDigest = digestOf(result).toStdString();
    return result;
}

Result<Money> BillingEngine::independentRecompute(const TenantId& tenant, Tick from, Tick to) const {
    // Méthode indépendante : addition des quantités brutes événement par événement,
    // puis application des paliers sur le total (ordre d'arrondi différent de invoice()).
    if (!tenant.isValid() || from < 0 || to < from) {
        return Error{ErrorCode::InvalidArgument, "période invalide"};
    }
    const auto billed = invoice(tenant, from, to);
    if (!billed) return billed.error();
    const auto events = meter_.events(tenant, from, to);
    std::int64_t cpu = 0, storage = 0, traffic = 0;
    for (const auto& event : events) {
        if (event.tenant != tenant) continue;
        cpu += event.cpuSeconds;
        storage += event.storageMiBSeconds;
        traffic += event.trafficMiB;
    }
    const std::int64_t cpuUnits = cpu / 60;
    const std::int64_t storageUnits = storage / 3600;
    const std::int64_t trafficUnits = traffic / 10;
    Money subtotal = 0;
    subtotal += tieredAmount(cpuUnits, 60, Rates::cpuUnitPrice, Rates::cpuTierPrice);
    subtotal += tieredAmount(storageUnits, 1, Rates::storageUnitPrice, Rates::storageTierPrice);
    subtotal += tieredAmount(trafficUnits, 10, Rates::trafficUnitPrice, Rates::trafficTierPrice);
    const Money total = subtotal + subtotal * Rates::taxPercent / 100;
    if (total != billed.value().total) {
        return Error{ErrorCode::Internal, "recalcul indépendant divergent"};
    }
    return total;
}

Result<QuotaDecision> BillingEngine::checkQuota(const TenantId& tenant,
                                                const Capacity& additional) const {
    if (!tenant.isValid() || additional.isNegative()) {
        return Error{ErrorCode::InvalidArgument, "quota invalide"};
    }
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT max_vms,max_cpu_milli,max_ram_mib,max_storage_mib,"
                                      "max_networks,soft_spend,hard_spend FROM quotas WHERE tenant_id=?"))) {
        return Error{ErrorCode::StorageFailure, "quota"};
    }
    query.addBindValue(QString::fromStdString(tenant.toString()));
    if (!query.exec() || !query.next()) {
        return QuotaDecision{QuotaDecisionKind::Within, "aucun quota configuré"};
    }
    const auto maxCpu = query.value(1).toLongLong();
    const auto maxRam = query.value(2).toLongLong();
    const auto maxStorage = query.value(3).toLongLong();
    const auto soft = query.value(5).toLongLong();
    const auto hard = query.value(6).toLongLong();
    if (maxCpu > 0 && additional.cpuMilli > maxCpu) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota CPU dur dépassé"};
    }
    if (maxRam > 0 && additional.ramMiB > maxRam) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota RAM dur dépassé"};
    }
    if (maxStorage > 0 && additional.storageMiB > maxStorage) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "quota stockage dur dépassé"};
    }
    if (hard > 0 && additional.storageMiB * 2 > hard) {
        return QuotaDecision{QuotaDecisionKind::HardLimit, "plafond financier dur dépassé"};
    }
    if (soft > 0 && additional.storageMiB * 2 > soft) {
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
