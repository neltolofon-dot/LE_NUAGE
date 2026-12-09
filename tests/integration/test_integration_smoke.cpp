#include <QtTest/QTest>

#include <string>

#include "nimbus/api/api_version.hpp"
#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/core_version.hpp"

using namespace nimbus::contracts;

class TestIntegrationSmoke : public QObject {
    Q_OBJECT
private slots:
    void componentsAreLinkable() {
        QVERIFY(!QString::fromStdString(std::string(nimbus::core::version())).isEmpty());
        QVERIFY(!QString::fromStdString(std::string(nimbus::api::version())).isEmpty());
    }

    void fakeEngineSupportsConsoleSnapshot() {
        FakeCloudEngine engine(0xC0FFEE);
        SeededIdGenerator ids(9);
        AuthContext ctx;
        ctx.tenant = engine.fixture().alpha;
        ctx.actor = makeId<UserId>(ids);
        ctx.level = AuthenticationLevel::Signed;
        auto snapshot = engine.snapshot(ctx);
        QVERIFY(snapshot.isOk());
        QVERIFY(!snapshot.value().resources.empty());
        QVERIFY(!snapshot.value().nodes.empty());
    }

    void backendIsRejectedWithoutIdentity() {
        FakeCloudEngine engine(0xC0FFEE);
        AuthContext ctx;  // no tenant, no actor
        QCOMPARE(engine.listResources(ctx, ResourceFilter{}).code(),
                 ErrorCode::Unauthenticated);
    }
};

QTEST_APPLESS_MAIN(TestIntegrationSmoke)
#include "test_integration_smoke.moc"
