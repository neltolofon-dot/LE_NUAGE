#include <QtTest/QTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/iam/IamService.hpp"
#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"

using namespace nimbus::contracts;
using namespace nimbus::core;

class TestPrivileges : public QObject {
    Q_OBJECT
private slots:
    void detectsAndRemovesEscalationPaths() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        iam::IamService iam(dir.path() + "/iam.sqlite", clock);
        const auto tenant = iam.bootstrapTenant("alpha").value();
        const auto user = iam.bootstrapUser(tenant, "bob", "ref").value();
        PermissionBound adminBound;
        adminBound.maxActions = {"nimbus:iam:*", "nimbus:resource:*"};
        const auto adminRole = iam.bootstrapRole(tenant, "admin", adminBound).value();
        const auto superRole = iam.bootstrapRole(tenant, "super-admin", adminBound).value();
        PermissionBound readerBound;
        readerBound.maxActions = {"nimbus:resource:read"};
        const auto readerRole = iam.bootstrapRole(tenant, "reader", readerBound).value();
        Q_UNUSED(readerRole);
        Q_UNUSED(superRole);
        QVERIFY(iam.bootstrapAttachRole(tenant, user, adminRole));

        QJsonObject statement;
        statement.insert("sid", "too-broad");
        statement.insert("effect", "Allow");
        statement.insert("actions", QJsonArray{"nimbus:iam:policy:write",
                                                "nimbus:iam:role:assume",
                                                "nimbus:resource:create"});
        statement.insert("resources", QJsonArray{
            QString::fromStdString("nimbus:tenant/" + tenant.toString() + "/*")});
        statement.insert("conditions", QJsonArray{});
        QJsonObject policy;
        policy.insert("version", "2026-10-01");
        policy.insert("name", "faulty");
        policy.insert("statements", QJsonArray{statement});
        policy.insert("attachedUsers", QJsonArray{QString::fromStdString(user.toString())});
        policy.insert("attachedRoles", QJsonArray{});
        QVERIFY(iam.bootstrapPolicy(tenant, QJsonDocument(policy).toJson(QJsonDocument::Compact)));

        privileges::PrivilegeAnalyzer analyzer(iam.store());
        const auto paths = analyzer.findEscalationPaths(tenant);
        QVERIFY2(paths.size() >= 3, "au moins trois chemins attendus");
        QVERIFY(std::any_of(paths.begin(), paths.end(), [](const PrivilegePath& path) {
            return path.kind == PrivilegePath::Kind::SelfPolicyEdit;
        }));
        QVERIFY(std::any_of(paths.begin(), paths.end(), [](const PrivilegePath& path) {
            return path.kind == PrivilegePath::Kind::RoleTransfer;
        }));
        for (const auto& path : paths) {
            QVERIFY(!path.explanation.empty());
            QVERIFY(!path.minimalFix.empty());
            QVERIFY(!path.policies.empty());
        }

        // Correction minimale : retirer l'attachement utilisateur de la politique fautive.
        const auto name = QString::fromLatin1("patch-escalation");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", name);
            db.setDatabaseName(dir.path() + "/iam.sqlite");
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("SELECT id,document FROM policies"));
            while (query.next()) {
                auto doc = QJsonDocument::fromJson(query.value(1).toString().toUtf8());
                auto object = doc.object();
                object.insert("attachedUsers", QJsonArray{});
                object.insert("attachedRoles", QJsonArray{});
                QSqlQuery update(db);
                QVERIFY(update.prepare("UPDATE policies SET document=? WHERE id=?"));
                update.addBindValue(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact)));
                update.addBindValue(query.value(0));
                QVERIFY(update.exec());
            }
            db.close();
        }
        QSqlDatabase::removeDatabase(name);
        QVERIFY(analyzer.findEscalationPaths(tenant).empty());
    }

    void findingsForInactiveAccountsAndUnusedRoles() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        iam::IamService iam(dir.path() + "/iam.sqlite", clock);
        const auto tenant = iam.bootstrapTenant("alpha").value();
        const auto role = iam.bootstrapRole(tenant, "used-role", {}).value();
        const auto unusedRole = iam.bootstrapRole(tenant, "never-used", {}).value();
        Q_UNUSED(unusedRole);
        PermissionBound bound;
        bound.maxActions = {"nimbus:resource:read"};
        const auto used = iam.bootstrapRole(tenant, "used", bound).value();
        Q_UNUSED(used);
        const auto active = iam.bootstrapUser(tenant, "active", "ref").value();
        const auto inactive = iam.bootstrapUser(tenant, "inactive", "ref").value();
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", "deactivate-user");
            db.setDatabaseName(dir.path() + "/iam.sqlite");
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.prepare("UPDATE users SET active=0 WHERE id=?"));
            query.addBindValue(QString::fromStdString(inactive.toString()));
            QVERIFY(query.exec());
            db.close();
        }
        QSqlDatabase::removeDatabase("deactivate-user");
        QVERIFY(iam.bootstrapAttachRole(tenant, active, role));

        privileges::PrivilegeAnalyzer analyzer(iam.store());
        QString text;
        for (const auto& item : analyzer.findings(tenant)) text += QString::fromStdString(item) + '\n';
        QVERIFY(text.contains(QStringLiteral("never-used")));
        QVERIFY(text.contains(QStringLiteral("inactif")));
    }
};

QTEST_GUILESS_MAIN(TestPrivileges)
#include "test_privileges.moc"
