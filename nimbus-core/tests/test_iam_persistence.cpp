#include <QtTest/QTest>

#include <algorithm>
#include <QCryptographicHash>
#include <QSqlQuery>

#include "iam_fixture.hpp"

using namespace nimbus::test;
using namespace nimbus::contracts;

class TestIamPersistence : public QObject {
    Q_OBJECT
private slots:
    void inactiveTenantInvalidatesCachedContexts() {
        IamFixture f;
        QVERIFY(f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "test-iam-inactive-tenant");
            db.setDatabaseName(f.service->store().path());
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.prepare("UPDATE tenants SET active=0 WHERE id=?"));
            q.addBindValue(QString::fromStdString(f.tenant.toString()));
            QVERIFY(q.exec());
            QCOMPARE(q.numRowsAffected(), 1);
        }
        QSqlDatabase::removeDatabase("test-iam-inactive-tenant");
        QVERIFY(!f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->contextForToken(f.adminToken, Origin{}));
        QVERIFY(!f.service->assumeRole(f.adminCtx, f.readerRole, 1000));
        QVERIFY(!f.service->revokeSession(f.adminCtx, f.readerCtx.session));
        QVERIFY(!f.service->store().userById(f.admin));
        const auto users = f.service->store().users();
        QVERIFY(users);
        QCOMPARE(users.value().size(), std::size_t{1}); // active beta tenant only
        const auto simulated = f.service->simulateCan(f.tenant, f.admin,
            "nimbus:resource:read", f.resource);
        QCOMPARE(QString::fromStdString(simulated.answer), QString("refusé"));
    }
    void corruptPolicyReloadFailsClosed() {
        IamFixture f;
        QVERIFY(f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "test-iam-corrupt");
            db.setDatabaseName(f.service->store().path());
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.exec("UPDATE policies SET document='{}'"));
        }
        QSqlDatabase::removeDatabase("test-iam-corrupt");
        QVERIFY(!f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->store().policies());
    }
    void attachmentsAreTenantScopedAndTokensHashed() {
        IamFixture f;
        const auto group = f.service->bootstrapGroup(f.other, "foreign-group");
        QVERIFY(group);
        QVERIFY(!f.service->bootstrapAttachRole(f.tenant, f.foreign, f.readerRole));
        QVERIFY(!f.service->bootstrapAddToGroup(f.tenant, f.reader, group.value()));
        QVERIFY(!f.service->bootstrapAttachRoleToGroup(f.tenant, group.value(), f.readerRole));
        const auto role = f.service->store().roleById(f.readerRole);
        QVERIFY(role);
        QCOMPARE(role.value().bound.maxResources.storageMiB, 10000);
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "test-iam-inspection");
            db.setDatabaseName(f.service->store().path());
            QVERIFY(db.open());
            QSqlQuery q(db);
            QVERIFY(q.prepare("SELECT token FROM sessions WHERE id=?"));
            q.addBindValue(QString::fromStdString(f.readerCtx.session.toString()));
            QVERIFY(q.exec());
            QVERIFY(q.next());
            QVERIFY(q.value(0).toString() != QString::fromStdString(f.readerToken));
            QCOMPARE(q.value(0).toString(), QString::fromLatin1(QCryptographicHash::hash(
                QByteArray::fromStdString(f.readerToken), QCryptographicHash::Sha256).toHex()));
        }
        QSqlDatabase::removeDatabase("test-iam-inspection");
        f.service->sealBootstrap();
        QVERIFY(!f.service->bootstrapTenant("sealed"));
        QVERIFY(!f.service->issueSession(f.admin, true, 1000));
    }
    void policiesAndSessionsSurviveRestart() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));
        auto policy = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(policy);

        const auto group = f.service->bootstrapGroup(f.tenant, "ops");
        QVERIFY(group);
        QVERIFY(f.service->bootstrapAddToGroup(f.tenant, f.reader, group.value()));
        QVERIFY(f.service->bootstrapAttachRoleToGroup(f.tenant, group.value(), f.readerRole));

        const std::string token = f.readerToken;
        const QString dbPath = f.dir.path() + QStringLiteral("/iam.sqlite");

        f.service.reset();  // ferme la connexion SQLite

        IamService restarted(dbPath, f.clock);
        const auto context = restarted.contextForToken(token, Origin{"127.0.0.1", 99});
        QVERIFY2(context, "session persisted");
        QVERIFY(restarted.can(context.value(), "nimbus:resource:read", f.resource).allowed);

        const auto persistedRoles = restarted.store().roles();
        QVERIFY(persistedRoles);
        QCOMPARE(persistedRoles.value().size(), std::size_t{2});

        const auto persistedPolicies = restarted.store().policies();
        QVERIFY(persistedPolicies);
        QVERIFY(std::any_of(persistedPolicies.value().begin(), persistedPolicies.value().end(),
                            [&](const PolicyDocument& item) { return item.id == policy.value(); }));
    }

    void schemaIsIdempotentOnReopen() {
        IamFixture f;
        const QString dbPath = f.dir.path() + QStringLiteral("/iam.sqlite");
        f.service.reset();
        IamService reopened(dbPath, f.clock);
        const auto users = reopened.store().users();
        QVERIFY(users);
        QCOMPARE(users.value().size(), std::size_t{4});
    }
};

QTEST_GUILESS_MAIN(TestIamPersistence)
#include "test_iam_persistence.moc"
