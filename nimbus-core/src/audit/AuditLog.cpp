#include "nimbus/core/audit/AuditLog.hpp"

#include <QDataStream>
#include <QIODevice>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QRegularExpression>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>
#include <QUuid>
#include <QVariant>
#include <openssl/crypto.h>
#include <openssl/hmac.h>
#include <algorithm>
#include <limits>

namespace nimbus::core::audit {
using namespace contracts;
namespace {
Error storage() { return {ErrorCode::StorageFailure, "Audit storage unavailable"}; }
Error invalid() { return {ErrorCode::InvalidArgument, "Invalid audit input"}; }
void require(bool ok) { if (!ok) throw StorageException("Audit storage unavailable"); }
QString text(const std::string& s) { return QString::fromUtf8(s.data(), static_cast<int>(s.size())); }
std::string str(const QVariant& v) { return v.toString().toUtf8().toStdString(); }
template<class T> QString id(const std::optional<T>& value) {
    return value ? text(value->toString()) : QStringLiteral("");
}
bool utf8(const std::string& s, std::size_t max, bool empty = true) {
    return s.size() <= max && (empty || !s.empty()) &&
        s.find('\0') == std::string::npos && text(s).toUtf8().toStdString() == s;
}
bool hex(const std::string& s, bool empty = false) {
    return (empty && s.empty()) || QRegularExpression(QStringLiteral("^[0-9a-f]{64}$")).match(text(s)).hasMatch();
}
bool valid(const AuditEvent& e) {
    const auto result = static_cast<int>(e.result);
    return e.at >= 0 && (!e.tenant || e.tenant->isValid()) && (!e.actor || e.actor->isValid()) &&
        utf8(e.method, 64, false) && utf8(e.path, 2048, false) &&
        QRegularExpression(QStringLiteral("^[A-Z][A-Z0-9_.:-]{0,63}$")).match(text(e.method)).hasMatch() &&
        utf8(e.policyId, 128) && utf8(e.origin.host, 253, false) &&
        QRegularExpression(QStringLiteral("^[A-Za-z0-9:.%-]+$")).match(text(e.origin.host)).hasMatch() &&
        result >= 0 && result <= 16 && hex(e.requestHash, true);
}
QByteArray canonical(const AuditEvent& e) {
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::BigEndian);
    auto field = [&out](const std::string& value) {
        out << quint32(value.size());
        out.writeRawData(value.data(), static_cast<int>(value.size()));
    };
    out << quint64(e.sequence) << qint64(e.at);
    out << quint8(e.tenant.has_value()); if (e.tenant) field(e.tenant->toString());
    out << quint8(e.actor.has_value()); if (e.actor) field(e.actor->toString());
    field(e.method); field(e.path); field(e.origin.host); out << quint16(e.origin.port);
    out << qint32(e.result); field(e.policyId); field(e.requestHash); field(e.previousHash);
    return bytes;
}
QByteArray mac(const QByteArray& key, const QByteArray& data) {
    unsigned char output[EVP_MAX_MD_SIZE];
    unsigned int length = 0;
    if (!HMAC(EVP_sha256(), key.constData(), static_cast<int>(key.size()),
              reinterpret_cast<const unsigned char*>(data.constData()),
              static_cast<std::size_t>(data.size()), output, &length))
        throw StorageException("Audit cryptography unavailable");
    return QByteArray(reinterpret_cast<const char*>(output), static_cast<int>(length)).toHex();
}
bool equal(const QByteArray& a, const QByteArray& b) {
    return a.size() == b.size() && CRYPTO_memcmp(a.constData(), b.constData(),
                                              static_cast<std::size_t>(a.size())) == 0;
}
QByteArray checkpoint(const QByteArray& key, qint64 count, const QByteArray& hash, const QByteArray& auxiliary) {
    QByteArray data("nimbus.audit.head.v1\0", 21);
    QDataStream out(&data, QIODevice::Append);
    out << count << quint32(hash.size());
    out.writeRawData(hash.constData(), static_cast<int>(hash.size()));
    out << quint32(auxiliary.size());
    out.writeRawData(auxiliary.constData(), static_cast<int>(auxiliary.size()));
    return mac(key, data);
}
const QString columns = QStringLiteral("sequence,at,tenant,actor,method,path,host,port,result,policyId,requestHash,previousHash,hash");
// Qt replaces invalid SQLite UTF-8 with U+FFFD; compare raw TEXT bytes as well
// so a malformed value cannot normalize to a previously signed valid string.
const QString projection = columns + QStringLiteral(",CAST(tenant AS BLOB),CAST(actor AS BLOB),CAST(method AS BLOB),CAST(path AS BLOB),CAST(host AS BLOB),CAST(policyId AS BLOB),CAST(requestHash AS BLOB),CAST(previousHash AS BLOB),CAST(hash AS BLOB)");
bool integer(const QVariant& value) {
    return !value.isNull() && (value.metaType().id() == QMetaType::LongLong ||
                              value.metaType().id() == QMetaType::Int);
}
bool stringValue(const QVariant& value) {
    return !value.isNull() && value.metaType().id() == QMetaType::QString;
}
AuditEvent row(const QSqlQuery& q) {
    AuditEvent e;
    for (int i=0; i<13; ++i) {
        const bool numeric = i==0 || i==1 || i==7 || i==8;
        require(numeric ? integer(q.value(i)) : stringValue(q.value(i)));
    }
    int rawColumn = 13;
    for (const int i : {2,3,4,5,6,9,10,11,12})
        require(q.value(i).toString().toUtf8() == q.value(rawColumn++).toByteArray());
    bool ok = false;
    const auto sequence = q.value(0).toLongLong(&ok);
    require(ok && sequence > 0); e.sequence = static_cast<std::uint64_t>(sequence);
    e.at = q.value(1).toLongLong(&ok); require(ok);
    if (!q.value(2).toString().isEmpty()) {
        e.tenant = TenantId::fromString(str(q.value(2)));
        require(id(e.tenant) == q.value(2).toString() && e.tenant->isValid());
    }
    if (!q.value(3).toString().isEmpty()) {
        e.actor = UserId::fromString(str(q.value(3)));
        require(id(e.actor) == q.value(3).toString() && e.actor->isValid());
    }
    e.method = str(q.value(4)); e.path = str(q.value(5)); e.origin.host = str(q.value(6));
    auto port = q.value(7).toLongLong(&ok); require(ok && port >= 0 && port <= 65535);
    e.origin.port = static_cast<std::uint16_t>(port);
    auto result = q.value(8).toLongLong(&ok); require(ok && result >= 0 && result <= 16);
    e.result = static_cast<ErrorCode>(result);
    e.policyId = str(q.value(9)); e.requestHash = str(q.value(10));
    e.previousHash = str(q.value(11)); e.hash = str(q.value(12));
    require(valid(e) && hex(e.hash) && hex(e.previousHash));
    return e;
}
QByteArray csvText(const std::string& value) {
    // Prefix ALL textual cells: includes leading whitespace/control formula bypasses.
    QByteArray cell = "'" + QByteArray::fromStdString(value);
    cell.replace("\"", "\"\"");
    return "\"" + cell + "\"";
}
}

class AuditLog::Impl {
public:
    QString name = QStringLiteral("nimbus-audit-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlDatabase db;
    QByteArray key;
    const ISimClock& clock;
    DetectionConfig config;
    QThread* owner = QThread::currentThread();
    mutable bool compromised = false;
    mutable std::size_t firstBad = 0;
    Impl(QByteArray k, const ISimClock& c, DetectionConfig cfg) : key(std::move(k)), clock(c), config(cfg) {}
    ~Impl() {
        if (db.isValid()) { db.close(); db = QSqlDatabase(); QSqlDatabase::removeDatabase(name); }
        if (!key.isEmpty()) OPENSSL_cleanse(key.data(), static_cast<std::size_t>(key.size()));
    }
    bool thread() const { return QThread::currentThread() == owner; }
    void exec(const QString& sql) const { QSqlQuery q(db); require(q.exec(sql)); }
    QByteArray auxiliaryHash() const {
        QCryptographicHash digest(QCryptographicHash::Sha256);
        QSqlQuery q(db);
        require(q.exec(QStringLiteral("SELECT eventSequence,kind,at,tenant,host,port,detail,confidence FROM audit_anomalies ORDER BY eventSequence,kind,rowid")));
        std::size_t count = 0;
        while (q.next()) {
            require(++count <= config.maxAnomalies);
            QByteArray data;
            QDataStream out(&data, QIODevice::WriteOnly);
            out.setVersion(QDataStream::Qt_6_0);
            // Hash exact SQLite values, including type and NULL marker.
            for (int i=0; i<8; ++i) out << q.value(i);
            digest.addData(data);
        }
        require(!q.lastError().isValid());
        return digest.result().toHex();
    }
    std::size_t verify() const {
        if (compromised) return firstBad;
        QSqlQuery q(db);
        require(q.exec(QStringLiteral("SELECT ") + projection + QStringLiteral(" FROM audit_events ORDER BY sequence")));
        std::size_t expected = 1;
        QByteArray previous(64, '0');
        auto broken = [&](std::size_t at) { compromised = true; firstBad = at; return at; };
        while (q.next()) {
            if (expected > config.maxEntries) return broken(expected);
            AuditEvent e;
            try { e = row(q); } catch (const StorageException&) { return broken(expected); }
            if (e.sequence != expected || !equal(QByteArray::fromStdString(e.previousHash), previous) ||
                !equal(QByteArray::fromStdString(e.hash), mac(key, QByteArray("nimbus.audit.event.v1\0", 22) + canonical(e))))
                return broken(expected);
            previous = QByteArray::fromStdString(e.hash);
            ++expected;
        }
        require(!q.lastError().isValid());
        QSqlQuery head(db);
        require(head.exec(QStringLiteral("SELECT count,lastHash,signature FROM audit_head WHERE singleton=1")));
        if (!head.next()) return broken(expected);
        if (!integer(head.value(0)) || !stringValue(head.value(1)) || !stringValue(head.value(2)))
            return broken(expected);
        bool ok = false;
        const auto count = head.value(0).toLongLong(&ok);
        const auto last = head.value(1).toByteArray(), signature = head.value(2).toByteArray();
        QByteArray auxiliary;
        try { auxiliary = auxiliaryHash(); } catch (...) { return broken(expected); }
        if (!ok || count < 0 || count != static_cast<qint64>(expected - 1) ||
            !equal(last, previous) || !equal(signature, checkpoint(key, count, last, auxiliary)))
            return broken(expected);
        if (head.next()) return broken(expected);
        return 0;
    }
    void detect(const AuditEvent& e) {
        QSqlQuery total(db);
        require(total.exec(QStringLiteral("SELECT count(*) FROM audit_anomalies")) && total.next());
        auto anomalyCount = total.value(0).toULongLong();
        const auto lower = std::max<Tick>(0, e.at - config.windowMs);
        auto count = [&](const QString& extra) {
            QSqlQuery q(db);
            require(q.prepare(QStringLiteral("SELECT count(*) FROM audit_events WHERE tenant=? AND host=? AND at>=? AND at<=? ") + extra));
            q.addBindValue(id(e.tenant)); q.addBindValue(text(e.origin.host));
            q.addBindValue(qlonglong(lower)); q.addBindValue(qlonglong(e.at));
            require(q.exec() && q.next());
            return q.value(0).toULongLong();
        };
        auto add = [&](AnomalyKind kind) {
            QSqlQuery duplicate(db);
            require(duplicate.prepare(QStringLiteral("SELECT 1 FROM audit_anomalies a WHERE a.kind=? AND a.tenant=? AND a.host=? AND a.at>=? AND a.at<=? LIMIT 1")));
            duplicate.addBindValue(static_cast<int>(kind)); duplicate.addBindValue(id(e.tenant));
            duplicate.addBindValue(text(e.origin.host));
            duplicate.addBindValue(qlonglong(lower)); duplicate.addBindValue(qlonglong(e.at));
            require(duplicate.exec());
            if (duplicate.next()) return;
            require(anomalyCount < config.maxAnomalies);
            QSqlQuery q(db);
            require(q.prepare(QStringLiteral("INSERT INTO audit_anomalies(eventSequence,kind,at,tenant,host,port,detail,confidence) VALUES(?,?,?,?,?,?,?,?)")));
            q.addBindValue(qulonglong(e.sequence)); q.addBindValue(static_cast<int>(kind));
            q.addBindValue(qlonglong(e.at)); q.addBindValue(id(e.tenant));
            q.addBindValue(text(e.origin.host)); q.addBindValue(e.origin.port);
            q.addBindValue(QStringLiteral("Audit detection threshold reached")); q.addBindValue(90);
            require(q.exec()); ++anomalyCount;
        };
        if (count({}) >= config.burstThreshold) add(AnomalyKind::Burst);
        if (e.result == ErrorCode::NotFound && count(QStringLiteral("AND result=4")) >= config.enumerationThreshold)
            add(AnomalyKind::Enumeration);
        if ((e.result == ErrorCode::Forbidden || e.result == ErrorCode::Unauthenticated) &&
            count(QStringLiteral("AND result IN (2,3)")) >= config.denialThreshold) add(AnomalyKind::RepeatedDenials);
        if (e.result == ErrorCode::ReplayDetected && count(QStringLiteral("AND result=9")) >= config.replayThreshold)
            add(AnomalyKind::ReplayAttempt);
        // Only success by an identified tenant/actor establishes trust. Failed
        // anonymous calls never poison that baseline; an unknown actor has none.
        if (e.tenant && e.actor) {
            QSqlQuery q(db);
            require(q.prepare(QStringLiteral("SELECT host FROM audit_events WHERE tenant=? AND actor=? AND result=0 AND sequence<? GROUP BY host LIMIT ?")));
            q.addBindValue(id(e.tenant)); q.addBindValue(id(e.actor));
            q.addBindValue(qulonglong(e.sequence)); q.addBindValue(qulonglong(config.maxEntries));
            require(q.exec());
            bool baseline = false, known = false;
            while (q.next()) { baseline = true; known = known || q.value(0).toString() == text(e.origin.host); }
            if (baseline && !known) add(AnomalyKind::UnusualOrigin);
        }
    }
};

AuditLog::AuditLog(const QString& path, QByteArray key, const ISimClock& clock, DetectionConfig config)
    : d_(std::make_unique<Impl>(std::move(key), clock, config)) {
    constexpr std::size_t ceiling = 10000000;
    if (d_->key.size() < 32 || d_->key.size() > 4096 || path.isEmpty() ||
        config.windowMs <= 0 || config.maxEntries == 0 || config.maxEntries > ceiling ||
        config.maxAnomalies == 0 || config.maxAnomalies > ceiling ||
        !config.burstThreshold || !config.enumerationThreshold || !config.denialThreshold || !config.replayThreshold)
        throw ValidationException("Invalid audit configuration");
    const bool freshPath = path == QStringLiteral(":memory:") || !QFileInfo::exists(path);
    d_->db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), d_->name);
    d_->db.setDatabaseName(path);
    require(d_->db.open());
    d_->exec(QStringLiteral("PRAGMA busy_timeout=5000"));
    QSqlQuery wal(d_->db);
    require(wal.exec(QStringLiteral("PRAGMA journal_mode=WAL")) && wal.next() &&
            (wal.value(0).toString() == QStringLiteral("wal") || path == QStringLiteral(":memory:")));
    wal.finish();
    d_->exec(QStringLiteral("PRAGMA synchronous=FULL"));
    // Never initialize an existing partial journal or silently recreate deleted
    // tables. New database only when none of our tables exists.
    QSqlQuery tables(d_->db);
    require(tables.exec(QStringLiteral("SELECT count(*) FROM sqlite_master WHERE type='table' AND name IN ('audit_events','audit_head','audit_anomalies')")) && tables.next());
    const int found = tables.value(0).toInt(); tables.finish();
    if (found == 0) {
        require(freshPath);
        require(d_->db.transaction());
        try {
            d_->exec(QStringLiteral("CREATE TABLE audit_events(sequence INTEGER PRIMARY KEY,at INTEGER NOT NULL,tenant TEXT NOT NULL,actor TEXT NOT NULL,method TEXT NOT NULL,path TEXT NOT NULL,host TEXT NOT NULL,port INTEGER NOT NULL,result INTEGER NOT NULL,policyId TEXT NOT NULL,requestHash TEXT NOT NULL,previousHash TEXT NOT NULL,hash TEXT NOT NULL)"));
            d_->exec(QStringLiteral("CREATE INDEX audit_detection ON audit_events(tenant,host,at,result)"));
            d_->exec(QStringLiteral("CREATE INDEX audit_query ON audit_events(tenant,at,sequence)"));
            d_->exec(QStringLiteral("CREATE TABLE audit_head(singleton INTEGER PRIMARY KEY CHECK(singleton=1),count INTEGER NOT NULL,lastHash TEXT NOT NULL,signature TEXT NOT NULL)"));
            d_->exec(QStringLiteral("CREATE TABLE audit_anomalies(eventSequence INTEGER NOT NULL,kind INTEGER NOT NULL,at INTEGER NOT NULL,tenant TEXT NOT NULL,host TEXT NOT NULL,port INTEGER NOT NULL,detail TEXT NOT NULL,confidence INTEGER NOT NULL)"));
            d_->exec(QStringLiteral("CREATE INDEX audit_anomaly_tenant ON audit_anomalies(tenant,eventSequence)"));
            QSqlQuery head(d_->db);
            require(head.prepare(QStringLiteral("INSERT INTO audit_head VALUES(1,0,?,?)")));
            const QByteArray genesis(64, '0');
            head.addBindValue(QString::fromLatin1(genesis));
            head.addBindValue(QString::fromLatin1(checkpoint(d_->key, 0, genesis, d_->auxiliaryHash())));
            require(head.exec() && d_->db.commit());
        } catch (...) { d_->db.rollback(); throw; }
    } else require(found == 3);
    require(d_->db.transaction());
    try { d_->verify(); require(d_->db.commit()); }
    catch (...) { d_->db.rollback(); throw; }
}
AuditLog::~AuditLog() = default;
bool AuditLog::ready() const noexcept { return d_->thread() && d_->db.isOpen() && !d_->compromised; }

Result<std::size_t> AuditLog::verifyChain() const {
    if (!d_->thread()) return storage();
    if (d_->compromised) return d_->firstBad;
    try {
        require(d_->db.transaction());
        auto result = d_->verify();
        require(d_->db.commit()); return result;
    } catch (...) { d_->db.rollback(); return storage(); }
}
Result<void> AuditLog::append(const AuditEvent& input) {
    if (!d_->thread() || d_->compromised) return storage();
    if (!valid(input) || input.at > d_->clock.now()) return invalid();
    try {
        d_->exec(QStringLiteral("BEGIN IMMEDIATE"));
        if (d_->verify()) { d_->db.rollback(); return storage(); }
        QSqlQuery head(d_->db);
        require(head.exec(QStringLiteral("SELECT count,lastHash FROM audit_head WHERE singleton=1")) && head.next());
        const auto count = head.value(0).toULongLong();
        if (count >= d_->config.maxEntries) { d_->db.rollback(); return Error{ErrorCode::QuotaExceeded,"Audit capacity reached"}; }
        AuditEvent e = input;
        e.sequence = count + 1; e.previousHash = str(head.value(1)); head.finish();
        // Sequence is append order, not occurrence-time order. Durable API
        // recovery may deliver an older completion after newer audited calls.
        e.hash = mac(d_->key, QByteArray("nimbus.audit.event.v1\0", 22) + canonical(e)).toStdString();
        QSqlQuery q(d_->db);
        require(q.prepare(QStringLiteral("INSERT INTO audit_events(") + columns + QStringLiteral(") VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?)")));
        q.addBindValue(qulonglong(e.sequence)); q.addBindValue(qlonglong(e.at));
        q.addBindValue(id(e.tenant)); q.addBindValue(id(e.actor));
        q.addBindValue(text(e.method)); q.addBindValue(text(e.path)); q.addBindValue(text(e.origin.host));
        q.addBindValue(e.origin.port); q.addBindValue(static_cast<int>(e.result));
        q.addBindValue(text(e.policyId)); q.addBindValue(text(e.requestHash));
        q.addBindValue(text(e.previousHash)); q.addBindValue(text(e.hash)); require(q.exec());
        d_->detect(e);
        QSqlQuery update(d_->db);
        require(update.prepare(QStringLiteral("UPDATE audit_head SET count=?,lastHash=?,signature=? WHERE singleton=1")));
        update.addBindValue(qulonglong(e.sequence)); update.addBindValue(text(e.hash));
        update.addBindValue(QString::fromLatin1(checkpoint(d_->key, static_cast<qint64>(e.sequence), QByteArray::fromStdString(e.hash), d_->auxiliaryHash())));
        require(update.exec() && update.numRowsAffected() == 1 && d_->db.commit());
        return {};
    } catch (...) { d_->db.rollback(); return storage(); }
}
Result<std::vector<AuditEvent>> AuditLog::query(const AuditQuery& query) const {
    if (!d_->thread() || d_->compromised) return storage();
    if (!query.limit || query.limit > 200 || query.from < 0 || query.to < query.from ||
        (query.tenant && !query.tenant->isValid())) return invalid();
    try {
        require(d_->db.transaction());
        if (d_->verify()) { d_->db.rollback(); return storage(); }
        QSqlQuery q(d_->db);
        require(q.prepare(QStringLiteral("SELECT ") + projection +
            QStringLiteral(" FROM audit_events WHERE at>=? AND at<=? ") +
            (query.tenant ? QStringLiteral("AND tenant=? ") : QString()) +
            QStringLiteral("ORDER BY sequence LIMIT ?")));
        q.addBindValue(qlonglong(query.from)); q.addBindValue(qlonglong(query.to));
        if (query.tenant) q.addBindValue(id(query.tenant));
        q.addBindValue(qulonglong(query.limit)); require(q.exec());
        std::vector<AuditEvent> result;
        std::size_t bytes = 0;
        while (q.next()) {
            auto e = row(q);
            bytes += static_cast<std::size_t>(canonical(e).size()) + e.hash.size();
            if (bytes > 128 * 1024) {
                q.finish(); d_->db.rollback();
                return Error{ErrorCode::QuotaExceeded,"Audit output capacity reached"};
            }
            result.push_back(std::move(e));
        }
        require(!q.lastError().isValid()); q.finish();
        require(d_->db.commit()); return result;
    } catch (...) { d_->db.rollback(); return storage(); }
}
Result<std::vector<Anomaly>> AuditLog::anomalies(const TenantId& tenant) const {
    if (!d_->thread() || d_->compromised) return storage();
    if (!tenant.isValid()) return invalid();
    try {
        require(d_->db.transaction());
        if (d_->verify()) { d_->db.rollback(); return storage(); }
        QSqlQuery q(d_->db);
        require(q.prepare(QStringLiteral("SELECT kind,at,host,port,detail,confidence FROM audit_anomalies WHERE tenant=? ORDER BY eventSequence DESC,kind LIMIT 200")));
        q.addBindValue(text(tenant.toString())); require(q.exec());
        std::vector<Anomaly> result;
        while (q.next()) {
            const auto kind = q.value(0).toInt();
            require(kind >= 0 && kind <= 4);
            Anomaly a; a.kind = static_cast<AnomalyKind>(kind); a.at = q.value(1).toLongLong();
            a.tenant = tenant; a.origin.host = str(q.value(2)); a.origin.port = static_cast<std::uint16_t>(q.value(3).toUInt());
            a.detail = str(q.value(4)); a.confidence = q.value(5).toInt(); result.push_back(a);
        }
        require(!q.lastError().isValid()); q.finish();
        require(d_->db.commit()); return result;
    } catch (...) { d_->db.rollback(); return storage(); }
}
Result<QByteArray> AuditLog::exportCsv(const AuditQuery& filter) const {
    auto events = query(filter);
    if (!events) return events.error();
    QByteArray bytes("sequence,at,tenant,actor,method,path,host,port,result,policyId,requestHash,previousHash,hash\r\n");
    for (const auto& e : events.value()) {
        bytes += QByteArray::number(e.sequence) + "," + QByteArray::number(e.at) + ",";
        bytes += csvText(e.tenant ? e.tenant->toString() : "") + "," + csvText(e.actor ? e.actor->toString() : "") + ",";
        bytes += csvText(e.method) + "," + csvText(e.path) + "," + csvText(e.origin.host) + ",";
        bytes += QByteArray::number(e.origin.port) + "," + QByteArray::number(static_cast<int>(e.result)) + ",";
        bytes += csvText(e.policyId) + "," + csvText(e.requestHash) + "," + csvText(e.previousHash) + "," + csvText(e.hash) + "\r\n";
        if (bytes.size() > 256 * 1024) return Error{ErrorCode::QuotaExceeded,"Audit output capacity reached"};
    }
    return bytes;
}
} // namespace nimbus::core::audit
