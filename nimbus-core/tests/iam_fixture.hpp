#pragma once

// Test-only fixture for IAM tests. Owner: TOLOFON Nelkaël.

#include <memory>
#include <stdexcept>
#include <string>

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/iam/IamService.hpp"
#include "nimbus/core/iam/PolicyJson.hpp"
#include "nimbus/core/iam/SecureToken.hpp"

namespace nimbus::test {

using namespace nimbus::contracts;
using namespace nimbus::core::iam;

inline QJsonObject iamCondition(const QString& kind, const QString& key,
                                const QString& value) {
    QJsonObject condition;
    condition.insert(QStringLiteral("kind"), kind);
    condition.insert(QStringLiteral("key"), key);
    condition.insert(QStringLiteral("value"), value);
    return condition;
}

inline QByteArray makePolicyJson(const QString& name, const QString& effect,
                                 const QStringList& actions, const QStringList& resources,
                                 const QJsonArray& conditions = QJsonArray{},
                                 const QJsonArray& attachedUsers = QJsonArray{},
                                 const QJsonArray& attachedRoles = QJsonArray{}) {
    QJsonObject statement;
    statement.insert(QStringLiteral("sid"), name + QStringLiteral("-stmt"));
    statement.insert(QStringLiteral("effect"), effect);
    statement.insert(QStringLiteral("actions"), QJsonArray::fromStringList(actions));
    statement.insert(QStringLiteral("resources"), QJsonArray::fromStringList(resources));
    statement.insert(QStringLiteral("conditions"), conditions);

    QJsonArray statements;
    statements.append(statement);
    QJsonObject root;
    root.insert(QStringLiteral("version"), QStringLiteral("2026-10-01"));
    root.insert(QStringLiteral("name"), name);
    root.insert(QStringLiteral("statements"), statements);
    root.insert(QStringLiteral("attachedUsers"), attachedUsers);
    root.insert(QStringLiteral("attachedRoles"), attachedRoles);
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

struct IamFixture {
    QTemporaryDir dir;
    ManualSimClock clock{1000};
    std::unique_ptr<IamService> service;
    TenantId tenant;
    TenantId other;
    UserId admin;
    UserId reader;
    UserId foreign;
    UserId mfaUser;
    RoleId adminRole;
    RoleId readerRole;
    ResourceId resource = makeSecureId<ResourceId>();
    AuthContext adminCtx;
    AuthContext readerCtx;
    AuthContext foreignCtx;
    AuthContext mfaCtx;
    std::string adminToken;
    std::string readerToken;

    IamFixture() {
        service = std::make_unique<IamService>(dir.path() + QStringLiteral("/iam.sqlite"), clock);
        tenant = service->bootstrapTenant("alpha").value();
        other = service->bootstrapTenant("beta").value();

        PermissionBound adminBound;
        adminBound.maxActions = {"nimbus:iam:*", "nimbus:resource:*", "nimbus:vm:*"};
        adminBound.maxResources = Capacity{4000, 8192, 100000};
        adminRole = service->bootstrapRole(tenant, "admin", adminBound).value();

        PermissionBound readerBound;
        readerBound.maxActions = {"nimbus:resource:read"};
        readerBound.maxResources = Capacity{1000, 2048, 10000};
        readerRole = service->bootstrapRole(tenant, "reader", readerBound).value();

        admin = service->bootstrapUser(tenant, "alice", "ref-alice").value();
        reader = service->bootstrapUser(tenant, "bob", "ref-bob").value();
        mfaUser = service->bootstrapUser(tenant, "dora", "ref-dora").value();
        foreign = service->bootstrapUser(other, "carol", "ref-carol").value();
        auto attachAdmin = service->bootstrapAttachRole(tenant, admin, adminRole);
        if (!attachAdmin) throw std::runtime_error("attach admin role failed");
        auto attachReader = service->bootstrapAttachRole(tenant, reader, readerRole);
        if (!attachReader) throw std::runtime_error("attach reader role failed");

        const QString urn = QString::fromStdString("nimbus:tenant/" + tenant.toString() + "/*");
        QJsonArray roles;
        roles.append(QString::fromStdString(adminRole.toString()));
        const auto bootstrap = makePolicyJson(
            QStringLiteral("bootstrap-admin"), QStringLiteral("Allow"),
            QStringList{"nimbus:iam:policy:write", "nimbus:iam:role:assume",
                        "nimbus:iam:session:revoke", "nimbus:resource:read",
                        "nimbus:resource:create", "nimbus:resource:delete",
                        "nimbus:vm:start", "nimbus:vm:stop"},
            QStringList{urn}, QJsonArray{}, QJsonArray{}, roles);
        const auto installed = service->bootstrapPolicy(tenant, bootstrap);
        if (!installed) {
            // Diagnostic: parse the same document independently to explain the failure.
            const auto parsedForDiagnostics =
                nimbus::core::iam::parsePolicyJson(bootstrap, tenant, makeSecureId<PolicyId>());
            std::string detail = installed.error().detail;
            if (parsedForDiagnostics.isOk()) {
                for (const auto& issue : nimbus::core::iam::validatePolicy(parsedForDiagnostics.value())) {
                    detail += " | " + issue.path + ": " + issue.message;
                }
            }
            throw std::runtime_error("bootstrap policy failed: code=" +
                                     std::to_string(static_cast<int>(installed.code())) + " detail=" +
                                     detail);
        }

        auto adminSession = service->issueSession(admin, true, 60000);
        if (!adminSession) throw std::runtime_error("admin session failed");
        adminToken = adminSession.value().token;
        adminCtx = service->contextForToken(adminToken, Origin{"127.0.0.1", 1234}).value();

        auto readerSession = service->issueSession(reader, false, 60000);
        if (!readerSession) throw std::runtime_error("reader session failed");
        readerToken = readerSession.value().token;
        readerCtx = service->contextForToken(readerToken, Origin{"127.0.0.1", 1235}).value();

        auto mfaSession = service->issueSession(mfaUser, true, 60000);
        if (!mfaSession) throw std::runtime_error("mfa user session failed");
        mfaCtx = service->contextForToken(mfaSession.value().token, Origin{"127.0.0.1", 1237}).value();

        auto foreignSession = service->issueSession(foreign, true, 60000);
        if (!foreignSession) throw std::runtime_error("foreign session failed");
        foreignCtx = service->contextForToken(foreignSession.value().token,
                                               Origin{"127.0.0.1", 1236}).value();
    }
};

}  // namespace nimbus::test
