#include <QtTest/QTest>

#include <QByteArray>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <memory>
#include <QJsonObject>
#include <QTemporaryDir>

#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/iam/IamService.hpp"
#include "nimbus/core/secretvault/SecretVault.hpp"

using namespace nimbus::contracts;
using namespace nimbus::core;

namespace {

class MemoryAudit final : public IAuditLog {
public:
    std::vector<AuditEvent> events;
    Result<void> append(const AuditEvent& event) override {
        events.push_back(event);
        return Result<void>{};
    }
    Result<std::vector<AuditEvent>> query(const AuditQuery&) const override { return events; }
    Result<std::vector<Anomaly>> anomalies(const TenantId&) const override {
        return std::vector<Anomaly>{};
    }
    Result<std::size_t> verifyChain() const override { return std::size_t{0}; }
};

struct Fixture {
    QTemporaryDir dir;
    ManualSimClock clock{10000};
    iam::IamService iam{dir.path() + "/iam.sqlite", clock};
    std::unique_ptr<secrets::SecretStore> store = std::make_unique<secrets::SecretStore>(dir.path() + "/secrets.sqlite", QByteArray(32, 'm'), clock, iam);
    MemoryAudit audit;
    TenantId tenant, other;
    UserId admin, foreign;
    AuthContext ctx, foreignCtx;

    Fixture() {
        tenant = iam.bootstrapTenant("alpha").value();
        other = iam.bootstrapTenant("beta").value();
        PermissionBound bound;
        bound.maxActions = {"nimbus:secret:read", "nimbus:secret:write"};
        const auto role = iam.bootstrapRole(tenant, "vault-admin", bound).value();
        admin = iam.bootstrapUser(tenant, "alice", "ref").value();
        foreign = iam.bootstrapUser(other, "carol", "ref").value();
        const auto attached = iam.bootstrapAttachRole(tenant, admin, role);
        if (!attached) throw std::runtime_error("attach");

        QJsonObject statement;
        statement.insert("sid", "secrets");
        statement.insert("effect", "Allow");
        statement.insert("actions", QJsonArray{"nimbus:secret:read", "nimbus:secret:write"});
        statement.insert("resources", QJsonArray{QString::fromStdString("nimbus:tenant/" + tenant.toString() + "/*")});
        statement.insert("conditions", QJsonArray{});
        QJsonObject policy;
        policy.insert("version", "2026-10-01");
        policy.insert("name", "secrets");
        policy.insert("statements", QJsonArray{statement});
        policy.insert("attachedUsers", QJsonArray{QString::fromStdString(admin.toString())});
        policy.insert("attachedRoles", QJsonArray{});
        if (!iam.bootstrapPolicy(tenant, QJsonDocument(policy).toJson(QJsonDocument::Compact))) {
            throw std::runtime_error("policy");
        }
        const auto session = iam.issueSession(admin, true, 60000);
        if (!session) throw std::runtime_error("session");
        ctx = iam.contextForToken(session.value().token, Origin{"127.0.0.1", 1}).value();
        const auto otherSession = iam.issueSession(foreign, true, 60000);
        foreignCtx = iam.contextForToken(otherSession.value().token, Origin{"127.0.0.1", 2}).value();
        iam.sealBootstrap();
        store->setAuditSink(&audit);
    }
};

}  // namespace

class TestSecrets : public QObject {
    Q_OBJECT
private slots:
    void roundTripBinaryAndUnicode() {
        Fixture f;
        std::string secret("mot de passe \xC3\xA9\n");
        secret.push_back('\0');
        secret += std::string("fin", 3);
        const auto id = f.store->put(f.ctx, "db-password", secret);
        QVERIFY2(id, "put");
        const auto read = f.store->get(f.ctx, id.value());
        QVERIFY2(read, read ? "get" : ("get: " + read.error().detail).c_str());
        QCOMPARE(read.value(), secret);
        const auto listed = f.store->list(f.ctx);
        QVERIFY(listed);
        QCOMPARE(listed.value().size(), std::size_t{1});
        QCOMPARE(listed.value().front().currentVersion, std::uint32_t{1});
        QVERIFY(!f.audit.events.empty());
        for (const auto& event : f.audit.events) {
            QVERIFY(event.requestHash.size() == 64);
            QVERIFY(event.path.find(secret) == std::string::npos);
        }
    }

    void rotationKeepsOldVersionDecryptable() {
        Fixture f;
        const std::string secret = "cle-api-1";
        const auto id = f.store->put(f.ctx, "api-key", secret);
        QVERIFY(id);
        QVERIFY(f.store->rotate(f.ctx, id.value()));
        QCOMPARE(f.store->get(f.ctx, id.value()).value(), secret);
        QCOMPARE(f.store->get(f.ctx, id.value(), 1).value(), secret);
        const auto versions = f.store->versions(f.ctx, id.value());
        QVERIFY(versions);
        QCOMPARE(versions.value().size(), std::size_t{2});
        QVERIFY(!versions.value().at(0).active);
        QVERIFY(versions.value().at(1).active);
        const auto listed = f.store->list(f.ctx);
        QVERIFY(listed);
        QCOMPARE(listed.value().front().currentVersion, std::uint32_t{2});
    }

    void tenantIsolationAndPermissions() {
        Fixture f;
        const auto id = f.store->put(f.ctx, "private", "valeur");
        QVERIFY(id);
        const auto otherRead = f.store->get(f.foreignCtx, id.value());
        QVERIFY(!otherRead);
        QVERIFY(otherRead.code() == ErrorCode::NotFound);
        const auto otherVersions = f.store->versions(f.foreignCtx, id.value());
        QVERIFY(!otherVersions);
        QVERIFY(otherVersions.code() == ErrorCode::NotFound);
    }

    void tamperingIsRejected() {
        Fixture f;
        const auto id = f.store->put(f.ctx, "signed", "valeur");
        QVERIFY(id);
        const QString path = f.dir.path() + "/secrets.sqlite";
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "tamper-secrets");
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.prepare("UPDATE secret_versions SET ciphertext=? WHERE secret_id=? AND version=1"));
            query.addBindValue(QByteArray("AAAA").toBase64());
            query.addBindValue(QString::fromStdString(id.value().toString()));
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase("tamper-secrets");
        f.store->setAuditSink(nullptr);  // avoid audit growth from expected failure
        const auto read = f.store->get(f.ctx, id.value());
        QVERIFY(!read);
        QVERIFY(read.code() == ErrorCode::ValidationFailed);
    }

    void persistenceAndBounds() {
        Fixture f;
        const auto id = f.store->put(f.ctx, "persist", "sur-reprise");
        QVERIFY(id);
        f.store = std::make_unique<secrets::SecretStore>(f.dir.path() + "/secrets.sqlite",
                                                          QByteArray(32, 'm'), f.clock, f.iam);
        QCOMPARE(f.store->get(f.ctx, id.value()).value(), std::string("sur-reprise"));
        QVERIFY(!f.store->put(f.ctx, "", "x"));
        QVERIFY(!f.store->put(f.ctx, "trop-long", std::string(100000, 'a')));
        QVERIFY(!f.store->get(f.ctx, SecretId{}));
    }
};

QTEST_GUILESS_MAIN(TestSecrets)
#include "test_secrets.moc"
