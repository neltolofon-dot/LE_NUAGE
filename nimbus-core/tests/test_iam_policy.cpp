#include <QtTest/QTest>

#include <algorithm>

#include "iam_fixture.hpp"
#include "nimbus/core/iam/PolicyJson.hpp"

using namespace nimbus::test;
using namespace nimbus::contracts;

class TestIamPolicy : public QObject {
    Q_OBJECT
private slots:
    void malformedConditionsAndFieldsAreRejected() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        for (const auto& condition : QJsonArray{
            iamCondition("sourceAddress", "origin", "999.0.0.0/8"),
            iamCondition("sourceAddress", "origin", "10.0.0.0/8junk"),
            iamCondition("sourceAddress", "origin", "10.0.0.0/0008"),
            iamCondition("sourceAddress", "origin", "10.0.0.0/032"),
            iamCondition("sourceAddress", "origin", "10.0.0.0/08"),
            iamCondition("timeWindow", "between", "1000:2000junk"),
            iamCondition("timeWindow", "between", "-1:2000"),
            iamCondition("maxResources", "maximum", "1junk")}) {
            QVERIFY(!parsePolicyJson(makePolicyJson("invalid", "Allow",
                {"nimbus:resource:read"}, {urn}, QJsonArray{condition}),
                f.tenant, makeSecureId<PolicyId>()));
        }
        auto root = QJsonDocument::fromJson(makePolicyJson("invalid", "Allow",
            {"nimbus:resource:read"}, {urn})).object();
        root.insert("attachedUsers", "not-an-array");
        QVERIFY(!parsePolicyJson(QJsonDocument(root).toJson(), f.tenant, makeSecureId<PolicyId>()));
        root.remove("attachedUsers");
        root.insert("unknown", true);
        QVERIFY(!parsePolicyJson(QJsonDocument(root).toJson(), f.tenant, makeSecureId<PolicyId>()));
        QVERIFY(!matchesPattern("nimbus:tenant/abc/*", "nimbus:tenant/abcdef/resource/r"));
        PermissionBound globalWildcard;
        globalWildcard.maxActions = {"*"};
        QVERIFY(!validPermissionBound(globalWildcard));
    }
    void conditionalCidrDenyOverridesAllow() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        const QJsonArray users{QString::fromStdString(f.reader.toString())};
        QVERIFY(f.service->installPolicy(f.adminCtx,
            makePolicyJson("allow", "Allow", {"nimbus:resource:read"}, {urn}, {}, users)));
        auto context = f.readerCtx;
        context.origin.host = "10.1.2.3";
        QVERIFY(f.service->can(context, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(f.service->installPolicy(f.adminCtx,
            makePolicyJson("deny-cidr", "Deny", {"nimbus:resource:read"}, {urn},
                QJsonArray{iamCondition("sourceAddress", "origin", "10.0.0.0/8")}, users)));
        const auto denied = f.service->can(context, "nimbus:resource:read", f.resource);
        QVERIFY(!denied.allowed);
        QVERIFY(QString::fromStdString(denied.reason).contains("refus explicite"));
        context.origin.host = "192.0.2.1";
        QVERIFY(f.service->can(context, "nimbus:resource:read", f.resource).allowed);
        for (const QString& cidr : QStringList{"10.0.0.0/0008", "10.0.0.0/032"}) {
            QVERIFY(!f.service->installPolicy(f.adminCtx,
                makePolicyJson("invalid-deny", "Deny", {"nimbus:resource:read"}, {urn},
                    QJsonArray{iamCondition("sourceAddress", "origin", cidr)}, users)));
        }
    }
    void originAllowAndUserCeilings() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        const auto policy = f.service->installPolicy(f.adminCtx,
            makePolicyJson("origin-allow", "Allow", {"nimbus:resource:read"}, {urn},
                QJsonArray{iamCondition("sourceAddress", "origin", "10.0.0.0/8")},
                QJsonArray{QString::fromStdString(f.reader.toString())}));
        QVERIFY(policy);
        auto origin = f.readerCtx;
        origin.origin.host = "10.1.2.3";
        QVERIFY(f.service->can(origin, "nimbus:resource:read", f.resource).allowed);
        origin.origin.host = "127.0.0.1";
        QVERIFY(!f.service->can(origin, "nimbus:resource:read", f.resource).allowed);
        origin.origin.host = "10.1.2.3";
        PermissionBound bound;
        bound.maxActions = {"nimbus:resource:read"};
        bound.maxResources = Capacity{500, 1000, 100};
        QVERIFY(f.service->bootstrapUserBound(f.tenant, f.reader, bound));
        QVERIFY(f.service->can(origin, "nimbus:resource:read", f.resource, "resource", {},
                               Capacity{500, 1000, 100}).allowed);
        QVERIFY(!f.service->can(origin, "nimbus:resource:read", f.resource, "resource", {},
                                Capacity{500, 1000, 101}).allowed);
    }
    void explicitDenyBeatsExplicitAllow() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));

        auto allow = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY2(allow, "install allow policy");
        auto deny = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("deny-read"), QStringLiteral("Deny"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY2(deny, "install deny policy");

        const auto decision = f.service->can(f.readerCtx, "nimbus:resource:read", f.resource);
        QVERIFY(!decision.allowed);
        QCOMPARE(decision.effect, Effect::Deny);
        QVERIFY(QString::fromStdString(decision.reason).contains("refus explicite"));
    }

    void implicitDenyThenExplicitAllow() {
        IamFixture f;
        QVERIFY(!f.service->can(f.readerCtx, "nimbus:resource:read", f.resource).allowed);
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));
        auto allow = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(allow);
        QVERIFY(f.service->can(f.readerCtx, "nimbus:resource:read", f.resource).allowed);
        QVERIFY(!f.service->can(f.readerCtx, "nimbus:vm:stop", f.resource).allowed);
        QVERIFY(f.service->can(f.adminCtx, "nimbus:vm:start", f.resource, "vm", {},
                               Capacity{1000, 1024, 5000}).allowed);
    }

    void wildcardsAreControlled() {
        IamFixture f;
        const auto id = makeSecureId<PolicyId>();
        const auto valid = makePolicyJson(
            QStringLiteral("ok"), QStringLiteral("Allow"),
            QStringList{"nimbus:resource:*"},
            QStringList{QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*")});
        QVERIFY2(parsePolicyJson(valid, f.tenant, id), "namespace wildcard accepted");

        QVERIFY(!parsePolicyJson(
            makePolicyJson(QStringLiteral("bad"), QStringLiteral("Allow"), QStringList{"*"},
                           QStringList{QString::fromStdString("nimbus:tenant/" +
                                                              f.tenant.toString() + "/*")}),
            f.tenant, id));
        QVERIFY(!parsePolicyJson(
            makePolicyJson(QStringLiteral("bad"), QStringLiteral("Allow"),
                           QStringList{"nimbus:iam:*:read"},
                           QStringList{QString::fromStdString("nimbus:tenant/" +
                                                              f.tenant.toString() + "/*")}),
            f.tenant, id));
        QVERIFY(!parsePolicyJson(
            makePolicyJson(QStringLiteral("bad"), QStringLiteral("Allow"),
                           QStringList{"nimbus:unknown:action"},
                           QStringList{QString::fromStdString("nimbus:tenant/" +
                                                              f.tenant.toString() + "/*")}),
            f.tenant, id));
        QVERIFY(!parsePolicyJson(
            makePolicyJson(QStringLiteral("bad"), QStringLiteral("Allow"),
                           QStringList{"nimbus:resource:read"}, QStringList{"nimbus:tenant/*/x"}),
            f.tenant, id));
        QVERIFY(!parsePolicyJson(QByteArray("{"), f.tenant, id));
        QVERIFY(!parsePolicyJson(QByteArray(70000, 'x'), f.tenant, id));
    }

    void conditionsAreEvaluated() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));

        QJsonArray conditions;
        conditions.append(iamCondition(QStringLiteral("sourceAddress"), QStringLiteral("origin"),
                                       QStringLiteral("10.0.0.0/8")));
        auto policy = f.service->installPolicy(
            f.adminCtx,
            makePolicyJson(QStringLiteral("origin"), QStringLiteral("Deny"),
                           QStringList{"nimbus:resource:read"}, QStringList{urn}, conditions, users));
        QVERIFY(policy);
        // Sans politique d'autorisation, le refus reste implicite même si la
        // condition de refus ne s'applique pas : refus par défaut.
        QVERIFY(!f.service->can(f.readerCtx, "nimbus:resource:read", f.resource).allowed);
        // Une autorisation sans condition lève le refus implicite ; la condition
        // de refus ne s'applique qu'à l'origine 10/8.
        auto allow = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("origin-allow"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(allow);
        auto allowedOrigin = f.readerCtx;
        allowedOrigin.origin.host = "127.0.0.2";
        QVERIFY2(f.service->can(allowedOrigin, "nimbus:resource:read", f.resource).allowed,
                 "allow hors 10/8 doit lever le refus implicite");
        auto deniedOrigin = f.readerCtx;
        deniedOrigin.origin.host = "10.1.2.3";
        QVERIFY(!f.service->can(deniedOrigin, "nimbus:resource:read", f.resource).allowed);

        // Time window uses the injected simulated clock.
        IamFixture timeFixture;
        const QString timeUrn =
            QString::fromStdString("nimbus:tenant/" + timeFixture.tenant.toString() + "/*");
        QJsonArray timeUsers;
        timeUsers.append(QString::fromStdString(timeFixture.reader.toString()));
        QJsonArray timeConditions;
        timeConditions.append(iamCondition(QStringLiteral("timeWindow"), QStringLiteral("between"),
                                           QStringLiteral("1000:2000")));
        auto timePolicy = timeFixture.service->installPolicy(
            timeFixture.adminCtx,
            makePolicyJson(QStringLiteral("time"), QStringLiteral("Allow"),
                           QStringList{"nimbus:resource:read"}, QStringList{timeUrn},
                           timeConditions, timeUsers));
        QVERIFY(timePolicy);
        QVERIFY(timeFixture.service->can(timeFixture.readerCtx, "nimbus:resource:read",
                                         timeFixture.resource).allowed);
        timeFixture.clock.advance(1500);  // now = 2500
        QVERIFY(!timeFixture.service->can(timeFixture.readerCtx, "nimbus:resource:read",
                                          timeFixture.resource).allowed);

        // Resource tag and MFA conditions.
        IamFixture tagged;
        const QString taggedUrn =
            QString::fromStdString("nimbus:tenant/" + tagged.tenant.toString() + "/*");
        QJsonArray taggedUsers;
        taggedUsers.append(QString::fromStdString(tagged.mfaUser.toString()));
        QJsonArray taggedConditions;
        taggedConditions.append(
            iamCondition(QStringLiteral("resourceTag"), QStringLiteral("env"), QStringLiteral("prod")));
        taggedConditions.append(iamCondition(QStringLiteral("mfaRequired"), QStringLiteral("mfa"),
                                             QStringLiteral("true")));
        auto taggedPolicy = tagged.service->installPolicy(
            tagged.adminCtx,
            makePolicyJson(QStringLiteral("tagged"), QStringLiteral("Allow"),
                           QStringList{"nimbus:resource:read"}, QStringList{taggedUrn},
                           taggedConditions, taggedUsers));
        QVERIFY(taggedPolicy);
        Tags prod{{"env", "prod"}};
        const auto nonMfaSession = tagged.service->issueSession(tagged.mfaUser, false, 60000);
        QVERIFY(nonMfaSession);
        const auto nonMfa = tagged.service->contextForToken(nonMfaSession.value().token,
                                                          Origin{"127.0.0.1", 1237});
        QVERIFY(nonMfa);
        QVERIFY(!tagged.service->can(nonMfa.value(), "nimbus:resource:read", tagged.resource,
                                     "resource", prod).allowed);
        Tags staging{{"env", "staging"}};
        QVERIFY(!tagged.service->can(tagged.mfaCtx, "nimbus:resource:read", tagged.resource,
                                     "resource", staging).allowed);
        QVERIFY(tagged.service->can(tagged.mfaCtx, "nimbus:resource:read", tagged.resource,
                                    "resource", prod).allowed);
    }

    void permissionBoundsAreEnforced() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));
        auto policy = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(policy);
        auto fresh = IamFixture{};
        // Une politique "Allow" attachée à l'utilisateur est nécessaire : le
        // rôles seul ne suffit pas (refus implicite par défaut).
        QVERIFY(!fresh.service->can(fresh.readerCtx, "nimbus:vm:stop", fresh.resource).allowed);
        auto allow = fresh.service->installPolicy(
            fresh.adminCtx, makePolicyJson(QStringLiteral("allow-vm"), QStringLiteral("Allow"),
                                            QStringList{"nimbus:resource:read"},
                                            QStringList{QString::fromStdString(
                                                "nimbus:tenant/" + fresh.tenant.toString() + "/*")},
                                            QJsonArray{}, QJsonArray{},
                                            QJsonArray{QString::fromStdString(
                                                fresh.readerRole.toString())}));
        QVERIFY(allow);
        QVERIFY(fresh.service->can(fresh.readerCtx, "nimbus:resource:read", fresh.resource,
                                  "resource", {}, Capacity{1000, 1024, 5000}).allowed);
        const auto over = fresh.service->can(
            fresh.readerCtx, "nimbus:resource:read", fresh.resource, "resource", {},
            Capacity{4000, 1024, 5000});
        QVERIFY(!over.allowed);
        QVERIFY(QString::fromStdString(over.reason).contains("plafond"));
    }

    void simulatorAndWhoCanAccess() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));
        auto policy = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(policy);
        const auto answer = f.service->simulateCan(f.tenant, f.reader, "nimbus:resource:read",
                                                   f.resource);
        QCOMPARE(QString::fromStdString(answer.answer), QString("autorisé"));
        const auto who = f.service->whoCanAccess(f.adminCtx, f.resource);
        QVERIFY(std::any_of(who.begin(), who.end(), [](const std::string& item) {
            return item.find("bob") != std::string::npos;
        }));
        const auto adminAnswer =
            f.service->simulatePrivilegeQuestion(f.tenant, "qui peut devenir administrateur ?");
        QVERIFY(std::any_of(adminAnswer.explanations.begin(), adminAnswer.explanations.end(),
                            [](const std::string& item) {
                                return item.find("alice") != std::string::npos;
                            }));
    }

    void tenantIsolation() {
        IamFixture f;
        const QString urn = QString::fromStdString("nimbus:tenant/" + f.tenant.toString() + "/*");
        QJsonArray users;
        users.append(QString::fromStdString(f.reader.toString()));
        auto policy = f.service->installPolicy(
            f.adminCtx, makePolicyJson(QStringLiteral("allow-read"), QStringLiteral("Allow"),
                                        QStringList{"nimbus:resource:read"}, QStringList{urn},
                                        QJsonArray{}, users));
        QVERIFY(policy);
        QVERIFY(!f.service->can(f.foreignCtx, "nimbus:resource:read", f.resource).allowed);
        const auto foreignPolicy = f.service->installPolicy(
            f.foreignCtx, makePolicyJson(QStringLiteral("foreign"), QStringLiteral("Allow"),
                                          QStringList{"nimbus:resource:read"}, QStringList{urn}));
        QVERIFY(!foreignPolicy);
        QCOMPARE(foreignPolicy.code(), ErrorCode::Forbidden);
        const auto who = f.service->whoCanAccess(f.foreignCtx, f.resource);
        QVERIFY(std::none_of(who.begin(), who.end(), [](const std::string& item) {
            return item.find("bob") != std::string::npos;
        }));
    }
};

QTEST_GUILESS_MAIN(TestIamPolicy)
#include "test_iam_policy.moc"
