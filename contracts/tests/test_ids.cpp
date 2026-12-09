#include <QtTest/QTest>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Types.hpp"

using namespace nimbus::contracts;

class TestIds : public QObject {
    Q_OBJECT
private slots:
    void roundTrip() {
        SeededIdGenerator gen(42);
        const auto tenant = makeId<TenantId>(gen);
        QVERIFY(tenant.isValid());
        QCOMPARE(QString::fromStdString(TenantId::fromString(tenant.toString()).toString()),
                 QString::fromStdString(tenant.toString()));
    }

    void distinctTagsDoNotCompare() {
        SeededIdGenerator gen(7);
        const auto a = makeId<TenantId>(gen);
        const auto b = makeId<ResourceId>(gen);
        QVERIFY(a.toString() != b.toString());
    }

    void deterministic() {
        SeededIdGenerator a(1234);
        SeededIdGenerator b(1234);
        QCOMPARE(QString::fromStdString(makeId<TenantId>(a).toString()),
                 QString::fromStdString(makeId<TenantId>(b).toString()));
    }

    void invalidId() {
        QVERIFY(!TenantId::fromString("not-a-hex-id").isValid());
        QVERIFY(!TenantId{}.isValid());
    }
};

QTEST_APPLESS_MAIN(TestIds)
#include "test_ids.moc"
