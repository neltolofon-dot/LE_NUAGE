#include <QtTest/QTest>

#include "iam_fixture.hpp"

using namespace nimbus::test;
using namespace nimbus::contracts;

class TestIamSessions : public QObject {
    Q_OBJECT
private slots:
    void repeatedResolutionsReuseCapability() {
        IamFixture f;
        for (int i = 0; i < 5001; ++i) {
            Origin origin;
            origin.host = "trusted-transport";
            const auto context = f.service->contextForToken(f.adminToken, origin);
            QVERIFY(context);
            QCOMPARE(context.value().requestNonce, f.adminCtx.requestNonce);
            QCOMPARE(context.value().origin.host, origin.host);
        }
    }

    void capabilitiesRecycleAndEvictedHandlesFailClosed() {
        IamFixture f;
        const auto oldest = f.adminCtx;
        auto revokedSession = f.service->issueSession(f.reader, false, 60000);
        QVERIFY(revokedSession);
        const auto revoked = f.service->contextForToken(revokedSession.value().token, Origin{});
        QVERIFY(revoked);
        QVERIFY(f.service->revokeSession(f.adminCtx, revoked.value().session));
        for (int i = 0; i < 5001; ++i) {
            const auto session = f.service->issueSession(f.reader, false, 60000);
            QVERIFY(session);
            QVERIFY(f.service->contextForToken(session.value().token, Origin{}));
        }
        QVERIFY(!f.service->can(oldest, "nimbus:resource:read", f.resource).allowed);
        const auto renewed = f.service->contextForToken(f.adminToken, Origin{});
        QVERIFY(renewed);
        QVERIFY(renewed.value().requestNonce != oldest.requestNonce);
        QVERIFY(f.service->can(renewed.value(), "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->can(oldest, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->contextForToken(revokedSession.value().token, Origin{}));
        QVERIFY(!f.service->can(revoked.value(), "nimbus:resource:read", f.resource).allowed);
    }

    void contextsAreAuthoritativeAndRevocationImmediate() {
        IamFixture f;
        QVERIFY(f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        auto forged = f.readerCtx;
        forged.actor = f.admin;
        QVERIFY(!f.service->can(forged, "nimbus:resource:read", f.resource).allowed);
        forged = f.readerCtx;
        forged.tenant = f.other;
        QVERIFY(!f.service->can(forged, "nimbus:resource:read", f.resource).allowed);
        forged = f.readerCtx;
        forged.mfaVerified = true;
        QVERIFY(!f.service->can(forged, "nimbus:resource:read", f.resource).allowed);
        forged = f.readerCtx;
        forged.assumedRole = f.adminRole;
        QVERIFY(!f.service->can(forged, "nimbus:resource:read", f.resource).allowed);
        forged = f.adminCtx;
        forged.requestNonce.clear();
        QVERIFY(!f.service->can(forged, "nimbus:resource:read", f.resource).allowed);
        QCOMPARE(f.service->revokeSession(f.readerCtx, f.adminCtx.session).code(),
                 ErrorCode::Forbidden);
        QVERIFY(f.service->revokeSession(f.adminCtx, f.adminCtx.session));
        QVERIFY(!f.service->can(f.adminCtx, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->assumeRole(f.adminCtx, f.readerRole, 1000));
        QVERIFY(!f.service->revokeSession(f.adminCtx, f.readerCtx.session));
    }
    void tokenExpiration() {
        IamFixture f;
        auto session = f.service->issueSession(f.reader, true, 100);
        QVERIFY(session);
        QVERIFY(f.service->contextForToken(session.value().token, Origin{}));
        QCOMPARE(session.value().token.size(), std::size_t{64});
        f.clock.advance(200);  // now = 1200 > issuedAt + 100
        const auto expired = f.service->contextForToken(session.value().token, Origin{});
        QVERIFY(!expired);
        QCOMPARE(expired.code(), ErrorCode::Unauthenticated);
    }

    void sessionRevocation() {
        IamFixture f;
        auto session = f.service->issueSession(f.reader, true, 60000);
        QVERIFY(session);
        QVERIFY(f.service->contextForToken(session.value().token, Origin{}));
        QVERIFY(f.service->revokeSession(f.adminCtx, session.value().id));
        const auto revoked = f.service->contextForToken(session.value().token, Origin{});
        QVERIFY(!revoked);
        QCOMPARE(revoked.code(), ErrorCode::Unauthenticated);
        // Cross-tenant revocation must be indistinguishable from a missing session.
        QCOMPARE(f.service->revokeSession(f.foreignCtx, session.value().id).code(),
                 ErrorCode::NotFound);
    }

    void assumedRoleNeverWidensPrivileges() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray roles;
        roles.append(QString::fromStdString(f.readerRole.toString()));
        auto grant = f.service->installPolicy(
            f.adminCtx,
            makePolicyJson(QStringLiteral("reader-grant"), QStringLiteral("Allow"),
                           QStringList{"nimbus:resource:read"}, QStringList{urn}, QJsonArray{},
                           QJsonArray{}, roles));
        QVERIFY(grant);

        auto assumed = f.service->assumeRole(f.adminCtx, f.readerRole, 5000);
        QVERIFY2(assumed, "admin may assume reader role");
        QVERIFY(assumed.value().assumedRole);
        QCOMPARE(*assumed.value().assumedRole, f.readerRole);
        QCOMPARE(assumed.value().roles.size(), std::size_t{1});
        QCOMPARE(assumed.value().roles.front(), f.readerRole);

        const auto context = f.service->contextForToken(assumed.value().token, Origin{});
        QVERIFY(context);
        QCOMPARE(context.value().level, AuthenticationLevel::AssumedRole);
        QVERIFY(f.service->can(context.value(), "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->can(context.value(), "nimbus:iam:policy:write", f.resource).allowed);
        QVERIFY(!f.service->can(context.value(), "nimbus:vm:start", f.resource).allowed);

        // Revocation of the underlying grant invalidates the temporary token.
        QVERIFY(f.service->revokeAssumption(f.adminCtx, assumed.value().assumptionNonce));
        QVERIFY(!f.service->can(context.value(), "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->contextForToken(assumed.value().token, Origin{}));
        // Original admin session remains valid.
        QVERIFY(f.service->contextForToken(f.adminToken, Origin{}));
    }

    void tokensAreUnguessableAndBounded() {
        IamFixture f;
        const auto first = f.service->issueSession(f.admin, true, 60000);
        const auto second = f.service->issueSession(f.admin, true, 60000);
        QVERIFY(first);
        QVERIFY(second);
        QVERIFY(first.value().token != second.value().token);
        QVERIFY(first.value().id != second.value().id);
        QVERIFY(!f.service->contextForToken("", Origin{}));
        QVERIFY(!f.service->contextForToken(std::string(200, 'a'), Origin{}));
        QCOMPARE(f.service->issueSession(f.admin, true, 0).code(), ErrorCode::InvalidArgument);
    }
};

QTEST_GUILESS_MAIN(TestIamSessions)
#include "test_iam_sessions.moc"
