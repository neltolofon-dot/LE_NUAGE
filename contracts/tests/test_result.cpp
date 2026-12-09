#include <QtTest/QTest>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/TestDoubles.hpp"

using namespace nimbus::contracts;

class TestResult : public QObject {
    Q_OBJECT
private slots:
    void okAndError() {
        Result<int> ok(5);
        QVERIFY(ok.isOk());
        QCOMPARE(ok.value(), 5);
        QCOMPARE(ok.code(), ErrorCode::Ok);

        Result<int> bad(Error{ErrorCode::Forbidden, "secret detail"});
        QVERIFY(!bad.isOk());
        QCOMPARE(bad.code(), ErrorCode::Forbidden);
        QCOMPARE(QString::fromStdString(publicMessage(ErrorCode::NotFound)),
                 QString("Resource not found."));
        QVERIFY(publicMessage(ErrorCode::Forbidden) != publicMessage(ErrorCode::NotFound));
    }

    void voidResult() {
        Result<void> ok;
        QVERIFY(ok.isOk());
        QCOMPARE(ok.code(), ErrorCode::Ok);
        Result<void> bad(Error{ErrorCode::StorageFailure, "disk"});
        QVERIFY(!bad.isOk());
    }

    void errorCodesStable() {
        QCOMPARE(static_cast<std::int32_t>(ErrorCode::NotFound), std::int32_t{4});
        QCOMPARE(QString::fromStdString(toString(ErrorCode::NotFound)), QString("NOT_FOUND"));
        QCOMPARE(errorCodeFromString("FORBIDDEN"), ErrorCode::Forbidden);
    }

    void exceptionHierarchy() {
        const ValidationException e("bad");
        QCOMPARE(codeOf(e), ErrorCode::ValidationFailed);
        QCOMPARE(e.code(), ErrorCode::ValidationFailed);
    }

    void fakeEngineIsTenantFiltered() {
        FakeCloudEngine engine(0xC0FFEE);
        SeededIdGenerator ids(77);
        AuthContext ctx;
        ctx.tenant = engine.fixture().alpha;
        ctx.actor = makeId<UserId>(ids);
        ctx.level = AuthenticationLevel::Signed;

        auto list = engine.listResources(ctx, ResourceFilter{});
        QVERIFY(list.isOk());
        QVERIFY(!list.value().empty());
        for (const auto& r : list.value()) QVERIFY(r.tenant == ctx.tenant);

        // A foreign tenant's id and a random id must be indistinguishable (S3).
        ResourceId alphaId = list.value().front().id;
        ctx.tenant = engine.fixture().beta;
        QCOMPARE(engine.getResource(ctx, alphaId).code(), ErrorCode::NotFound);
    }
};

QTEST_APPLESS_MAIN(TestResult)
#include "test_result.moc"
