#include <QtTest>
#include <QTemporaryDir>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QUuid>
#include <openssl/rand.h>
#include "nimbus/core/audit/AuditLog.hpp"

using namespace nimbus::contracts;
using namespace nimbus::core::audit;
namespace {
QByteArray key() {
    QByteArray value(32, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(value.data()), 32) != 1)
        throw std::runtime_error("Test RNG unavailable");
    return value;
}
AuditEvent sampleEvent(Tick at = 100) {
    AuditEvent e; e.at = at; e.method = "GET"; e.path = "/resources";
    e.tenant = TenantId::fromString("11111111111111111111111111111111");
    e.actor = UserId::fromString("22222222222222222222222222222222");
    e.policyId = "policy"; e.origin.port = 1234;
    return e;
}
bool sql(const QString& path, const QString& statement) {
    const auto name = QUuid::createUuid().toString();
    bool ok = false;
    {
        auto db = QSqlDatabase::addDatabase("QSQLITE", name);
        db.setDatabaseName(path);
        if (db.open()) { QSqlQuery q(db); ok = q.exec(statement); }
        db.close();
    }
    QSqlDatabase::removeDatabase(name); return ok;
}
}
class AuditTests : public QObject {
    Q_OBJECT
private slots:
    void durableDeterministic() {
        QTemporaryDir dir; const auto k = key(); ManualSimClock clock(100);
        const auto path = dir.filePath("audit.sqlite");
        std::string digest;
        {
            AuditLog log(path, k, clock); QVERIFY(log.ready());
            auto e = sampleEvent(); e.sequence = 999; e.hash = "untrusted"; e.previousHash = "ignored";
            QVERIFY(log.append(e)); QVERIFY(log.append(sampleEvent()));
            QCOMPARE(log.verifyChain().value(), std::size_t(0));
            auto entries = log.query({}); QVERIFY(entries); QCOMPARE(entries.value().size(), std::size_t(2));
            QCOMPARE(entries.value()[0].sequence, std::uint64_t(1));
            digest = entries.value()[0].hash;
        }
        AuditLog reopened(path, k, clock); QVERIFY(reopened.ready());
        QCOMPARE(reopened.verifyChain().value(), std::size_t(0));
        AuditLog duplicate(dir.filePath("same.sqlite"), k, clock);
        QVERIFY(duplicate.append(sampleEvent()));
        QCOMPARE(duplicate.query({}).value()[0].hash, digest);
        AuditLog wrong(path, key(), clock); QVERIFY(!wrong.ready());
        QCOMPARE(wrong.verifyChain().value(), std::size_t(1));
        QVERIFY(!wrong.append(sampleEvent())); QVERIFY(!wrong.query({}));
    }
    void tamper_data() {
        QTest::addColumn<QString>("mutation"); QTest::addColumn<int>("bad");
        const QStringList changes = {
            "at=99", "tenant='33333333333333333333333333333333'",
            "actor='33333333333333333333333333333333'", "method='POST'", "path='/other'",
            "host='localhost'", "port=5555", "result=3", "policyId='other'",
            "requestHash='" + QString(64,'a') + "'", "previousHash='" + QString(64,'a') + "'",
            "hash='" + QString(64,'a') + "'", "method=NULL", "port='invalid'", "at='100junk'",
            "port=-64302", "port=66770", "at=100.5", "tenant=x'00'", "result=4294967296",
            "method=CAST(x'ff' AS TEXT)"
        };
        int n = 0;
        for (const auto& change : changes)
            QTest::newRow(qPrintable(QString::number(n++))) << ("UPDATE audit_events SET " + change + " WHERE sequence=2") << 2;
        QTest::newRow("delete-middle") << QString("DELETE FROM audit_events WHERE sequence=2") << 2;
        QTest::newRow("delete-tail") << QString("DELETE FROM audit_events WHERE sequence=3") << 3;
        QTest::newRow("delete-all") << QString("DELETE FROM audit_events") << 1;
        QTest::newRow("reorder") << QString("UPDATE audit_events SET sequence=4 WHERE sequence=2") << 2;
        QTest::newRow("head-count") << QString("UPDATE audit_head SET count=2") << 4;
        QTest::newRow("head-hash") << QString("UPDATE audit_head SET lastHash='bad'") << 4;
        QTest::newRow("head-signature") << QString("UPDATE audit_head SET signature='bad'") << 4;
        QTest::newRow("head-missing") << QString("DELETE FROM audit_head") << 4;
    }
    void tamper() {
        QFETCH(QString, mutation); QFETCH(int, bad);
        QTemporaryDir dir; const auto path = dir.filePath("a.sqlite"); const auto k = key();
        ManualSimClock clock(100);
        AuditLog log(path, k, clock);
        for (int i = 0; i < 3; ++i) QVERIFY(log.append(sampleEvent()));
        if (mutation.contains("NULL")) {
            // Constraint rejection is itself fail-safe; force a malformed non-NULL row instead.
            QVERIFY(!sql(path, mutation)); mutation = "UPDATE audit_events SET method='' WHERE sequence=2";
        }
        QVERIFY(sql(path, mutation));
        // append must inspect same-connection database contents, not only data_version/head.
        QVERIFY(!log.append(sampleEvent()));
        const auto verified = log.verifyChain(); QVERIFY(verified);
        QCOMPARE(verified.value(), static_cast<std::size_t>(bad));
        QVERIFY(!log.ready()); QVERIFY(!log.query({})); QVERIFY(!log.exportCsv({}));
        AuditLog reopened(path, k, clock); QVERIFY(!reopened.ready());
        QCOMPARE(reopened.verifyChain().value(), static_cast<std::size_t>(bad));
    }
    void noSilentGenesis() {
        QTemporaryDir dir; auto path = dir.filePath("a.sqlite"); auto k = key(); ManualSimClock clock(100);
        { AuditLog log(path,k,clock); QVERIFY(log.append(sampleEvent())); }
        QVERIFY(sql(path, "DELETE FROM audit_events")); QVERIFY(sql(path, "DELETE FROM audit_head"));
        AuditLog log(path,k,clock); QVERIFY(!log.ready()); QCOMPARE(log.verifyChain().value(),std::size_t(1));
        QVERIFY(!log.append(sampleEvent()));
    }
    void delayedCompletion() {
        QTemporaryDir dir; ManualSimClock clock(100);
        AuditLog log(dir.filePath("a.sqlite"),key(),clock);
        QVERIFY(log.append(sampleEvent(100)));
        clock.set(200); QVERIFY(log.append(sampleEvent(200)));
        QVERIFY(log.append(sampleEvent(150)));
        QVERIFY(!log.append(sampleEvent(201)));
        auto entries=log.query({}); QVERIFY(entries);
        QCOMPARE(entries.value().size(),std::size_t(3));
        QCOMPARE(entries.value()[2].at,Tick(150));
        QCOMPARE(entries.value()[2].sequence,std::uint64_t(3));
        QCOMPARE(log.verifyChain().value(),std::size_t(0));
    }
    void existingDatabaseNeverReinitialized() {
        QTemporaryDir dir; ManualSimClock clock(100); const auto k=key();
        const auto path=dir.filePath("a.sqlite");
        { AuditLog log(path,k,clock); QVERIFY(log.append(sampleEvent())); }
        QVERIFY(sql(path,"DROP TABLE audit_events"));
        QVERIFY(sql(path,"DROP TABLE audit_head"));
        QVERIFY(sql(path,"DROP TABLE audit_anomalies"));
        QVERIFY_EXCEPTION_THROWN(AuditLog(path,k,clock),StorageException);
        const auto empty=dir.filePath("empty.sqlite");
        QVERIFY(sql(empty,"PRAGMA user_version=0"));
        QVERIFY_EXCEPTION_THROWN(AuditLog(empty,k,clock),StorageException);
        const auto unrelated=dir.filePath("unrelated.sqlite");
        QVERIFY(sql(unrelated,"CREATE TABLE unrelated(value INTEGER)"));
        QVERIFY_EXCEPTION_THROWN(AuditLog(unrelated,k,clock),StorageException);
        AuditLog memory(":memory:",k,clock); QVERIFY(memory.ready());
        QVERIFY(memory.append(sampleEvent()));
    }
    void sameConnectionAndNumericAliases() {
        QTemporaryDir dir; ManualSimClock clock(100); const auto k=key();
        for (const auto& assignment : {QString("at='0junk'"), QString("port=-1")}) {
            const auto path=dir.filePath(QUuid::createUuid().toString()+".sqlite");
            AuditLog log(path,k,clock); auto e=sampleEvent(0); e.origin.port=65535;
            QVERIFY(log.append(e));
            bool updated=false;
            for (const auto& name : QSqlDatabase::connectionNames()) {
                auto db=QSqlDatabase::database(name);
                if (db.databaseName()!=path) continue;
                QSqlQuery q(db);
                QVERIFY(q.exec("UPDATE audit_events SET "+assignment+" WHERE sequence=1"));
                updated=true;
            }
            QVERIFY(updated); QVERIFY(!log.append(e));
            QCOMPARE(log.verifyChain().value(),std::size_t(1));
        }
    }
    void detection() {
        QTemporaryDir dir; auto path = dir.filePath("a.sqlite"); auto k = key(); ManualSimClock clock(100);
        DetectionConfig cfg; cfg.windowMs=10; cfg.burstThreshold=3; cfg.enumerationThreshold=2; cfg.denialThreshold=2;
        const auto tenant = *sampleEvent().tenant;
        std::size_t count = 0;
        {
            AuditLog log(path,k,clock,cfg);
            auto e=sampleEvent(); QVERIFY(log.append(e));
            e.result=ErrorCode::NotFound; QVERIFY(log.append(e)); QVERIFY(log.append(e));
            auto alerts=log.anomalies(tenant); QVERIFY(alerts); QCOMPARE(alerts.value().size(),std::size_t(2));
            QVERIFY(log.append(e)); QCOMPARE(log.anomalies(tenant).value().size(),std::size_t(2));
            e.result=ErrorCode::Forbidden; QVERIFY(log.append(e)); QVERIFY(log.append(e));
            e.result=ErrorCode::ReplayDetected; QVERIFY(log.append(e));
            e.origin.host="10.0.0.1"; QVERIFY(log.append(e));
            auto all=log.anomalies(tenant); QVERIFY(all);
            bool unusual=false, replay=false, denial=false;
            for (const auto& a:all.value()) { unusual |= a.kind==AnomalyKind::UnusualOrigin; replay |= a.kind==AnomalyKind::ReplayAttempt; denial |= a.kind==AnomalyKind::RepeatedDenials; }
            QVERIFY(unusual && replay && denial);
            const auto other=TenantId::fromString("33333333333333333333333333333333");
            QVERIFY(log.anomalies(other).value().empty());
            AuditQuery filter; filter.tenant=other; QVERIFY(log.query(filter).value().empty());
            count=all.value().size();
            clock.set(111); e=sampleEvent(111); e.result=ErrorCode::NotFound;
            QVERIFY(log.append(e)); QCOMPARE(log.anomalies(tenant).value().size(),count);
            QVERIFY(log.append(e)); QCOMPARE(log.anomalies(tenant).value().size(),count+1);
            QVERIFY(log.append(e)); QCOMPARE(log.anomalies(tenant).value().size(),count+2);
            count+=2;
        }
        AuditLog reopened(path,k,clock,cfg);
        QCOMPARE(reopened.anomalies(tenant).value().size(),count);
        auto e=sampleEvent(111); e.result=ErrorCode::NotFound; QVERIFY(reopened.append(e));
        QCOMPARE(reopened.anomalies(tenant).value().size(),count);
    }
    void baseline() {
        QTemporaryDir dir; ManualSimClock clock(100); AuditLog log(dir.filePath("a.sqlite"),key(),clock);
        auto e=sampleEvent(); e.result=ErrorCode::Unauthenticated;
        QVERIFY(log.append(e)); e.origin.host="10.0.0.1"; QVERIFY(log.append(e));
        QVERIFY(log.anomalies(*e.tenant).value().empty());
        e.result=ErrorCode::Ok; QVERIFY(log.append(e)); e.origin.host="127.0.0.1";
        QVERIFY(log.append(e));
        QVERIFY(log.anomalies(*e.tenant).value()[0].kind == AnomalyKind::UnusualOrigin);
    }
    void crossActorAndAuxiliaryTamper() {
        QTemporaryDir dir; ManualSimClock clock(100); const auto path=dir.filePath("a.sqlite");
        DetectionConfig cfg; cfg.denialThreshold=2;
        AuditLog log(path,key(),clock,cfg);
        auto e=sampleEvent(); e.result=ErrorCode::Forbidden; QVERIFY(log.append(e));
        e.actor=UserId::fromString("33333333333333333333333333333333"); QVERIFY(log.append(e));
        auto alerts=log.anomalies(*e.tenant); QVERIFY(alerts);
        QCOMPARE(alerts.value().size(),std::size_t(1));
        QVERIFY(alerts.value()[0].kind == AnomalyKind::RepeatedDenials);
        QVERIFY(sql(path,"DELETE FROM audit_anomalies"));
        QVERIFY(!log.query({})); QVERIFY(!log.append(e));
        QCOMPARE(log.verifyChain().value(),std::size_t(3));
    }
    void outputBound() {
        QTemporaryDir dir; ManualSimClock clock(100); DetectionConfig cfg; cfg.burstThreshold=1000;
        AuditLog log(dir.filePath("a.sqlite"),key(),clock,cfg);
        auto e=sampleEvent(); e.path=std::string(2048,'"');
        for (int i=0;i<100;++i) QVERIFY(log.append(e));
        QVERIFY(!log.query({})); QVERIFY(!log.exportCsv({}));
        AuditQuery q; q.limit=20; QVERIFY(log.query(q)); QVERIFY(log.exportCsv(q));
    }
    void csvAndValidation() {
        QTemporaryDir dir; ManualSimClock clock(100); AuditLog log(dir.filePath("a.sqlite"),key(),clock);
        for (const std::string prefix: {"=1","+1","-1","@X"," \t=1","\r\n@X"}) {
            auto e=sampleEvent(); e.path=prefix+"\"quoted\"\nline"; QVERIFY(log.append(e));
        }
        auto csv=log.exportCsv({}); QVERIFY(csv);
        QVERIFY(csv.value().contains("\"' \t=1\"\"quoted\"\"\nline\""));
        QVERIFY(csv.value().contains("\"'\r\n@X\"\"quoted\"\"\nline\""));
        auto bad=sampleEvent(); bad.path=std::string(2049,'x'); QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.method=""; QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.policyId=std::string(129,'x'); QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.origin.host="bad host"; QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.requestHash="not hex"; QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.tenant=TenantId{}; QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.actor=UserId{}; QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.result=static_cast<ErrorCode>(100); QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.at=-1; QVERIFY(!log.append(bad));
        bad=sampleEvent(101); QVERIFY(!log.append(bad));
        bad=sampleEvent(); bad.method=std::string("\xff",1); QVERIFY(!log.append(bad));
        AuditQuery q; q.limit=201; QVERIFY(!log.query(q)); QVERIFY(!log.exportCsv(q));
        q={}; q.from=-1; QVERIFY(!log.query(q));
        q={}; q.to=-1; QVERIFY(!log.query(q));
    }
    void capacityAndFailures() {
        QTemporaryDir dir; ManualSimClock clock(100); const auto k=key();
        QVERIFY_EXCEPTION_THROWN(AuditLog(dir.filePath("missing/a.sqlite"),k,clock),StorageException);
        QVERIFY_EXCEPTION_THROWN(AuditLog(dir.filePath("bad.sqlite"),QByteArray(1,'x'),clock),ValidationException);
        DetectionConfig cfg; cfg.maxEntries=1;
        AuditLog log(dir.filePath("a.sqlite"),k,clock,cfg);
        QVERIFY(log.append(sampleEvent())); QCOMPARE(log.append(sampleEvent()).code(),ErrorCode::QuotaExceeded);
        QCOMPARE(log.query({}).value().size(),std::size_t(1)); QCOMPARE(log.verifyChain().value(),std::size_t(0));
        cfg.maxAnomalies=1; cfg.maxEntries=100; cfg.burstThreshold=1;
        AuditLog alerts(dir.filePath("b.sqlite"),k,clock,cfg);
        QVERIFY(alerts.append(sampleEvent()));
        clock.set(60101); QVERIFY(!alerts.append(sampleEvent(60101)));
        QCOMPARE(alerts.query({}).value().size(),std::size_t(1));
        QCOMPARE(alerts.verifyChain().value(),std::size_t(0));
    }
};
QTEST_GUILESS_MAIN(AuditTests)
#include "test_audit.moc"
