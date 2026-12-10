#include <QtTest/QTest>

#include <QTemporaryDir>

#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/billing/Metering.hpp"

using namespace nimbus::contracts;
using namespace nimbus::core::billing;

class TestBilling : public QObject {
    Q_OBJECT
private slots:
    void tieredIntegerAmounts() {
        QCOMPARE(tieredAmount(60, 60, 5, 8), Money{300});
        QCOMPARE(tieredAmount(61, 60, 5, 8), Money{308});
        QCOMPARE(tieredAmount(0, 60, 5, 8), Money{0});
    }

    void invoiceIsExactAndIndependentlyVerified() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.path() + "/billing.sqlite", clock);
        BillingEngine billing(dir.path() + "/billing.sqlite", meter);
        SeededIdGenerator ids(1);
        const auto tenant = makeId<TenantId>(ids);
        const auto resource = makeId<ResourceId>(ids);
        UsageEvent e1;
        e1.tenant = tenant; e1.resource = resource; e1.templateName = "vm-small";
        e1.periodStart = 0; e1.periodEnd = 1000; e1.cpuSeconds = 3600;
        e1.storageMiBSeconds = 7200; e1.trafficMiB = 25;
        UsageEvent e2 = e1; e2.resource = makeId<ResourceId>(ids);
        e2.cpuSeconds = 120; e2.trafficMiB = 10;
        meter.record(e1); meter.record(e2);

        const auto invoice = billing.invoice(tenant, 0, 1000);
        QVERIFY(invoice);
        // cpuUnits=62 => 60*5 + 2*8 = 316 ; storageUnits=4 => 1*2 + 3*3 = 11 ;
        // trafficUnits=3 => 3*1 = 3. subtotal=330, tax=330*20/100=66, total=396.
        QCOMPARE(invoice.value().subtotal, Money{330});
        QCOMPARE(invoice.value().tax, Money{66});
        QCOMPARE(invoice.value().total, Money{396});
        QCOMPARE(invoice.value().verificationDigest.size(), std::size_t{64});
        const auto checked = billing.independentRecompute(tenant, 0, 1000);
        QVERIFY(checked);
        QCOMPARE(checked.value(), invoice.value().total);
        const auto pdf = billing.renderPdf(invoice.value());
        QVERIFY2(pdf.startsWith("%PDF"), "facture PDF valide");
    }

    void tenantIsolationAndMalformedInput() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.path() + "/billing.sqlite", clock);
        BillingEngine billing(dir.path() + "/billing.sqlite", meter);
        SeededIdGenerator ids(9);
        const auto a = makeId<TenantId>(ids);
        const auto b = makeId<TenantId>(ids);
        const auto r = makeId<ResourceId>(ids);
        UsageEvent event;
        event.tenant = a; event.resource = r; event.periodStart = 0; event.periodEnd = 100;
        event.cpuSeconds = 60;
        meter.record(event);
        QVERIFY(billing.invoice(b, 0, 100).value().total == 0);
        QVERIFY(!billing.invoice(a, 100, 0));
        UsageEvent bad = event; bad.cpuSeconds = -1;
        meter.record(bad);
        QCOMPARE(meter.events(a, 0, 100).size(), std::size_t{1});
    }

    void quotasSoftAndHard() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.path() + "/billing.sqlite", clock);
        BillingEngine billing(dir.path() + "/billing.sqlite", meter);
        SeededIdGenerator ids(11);
        const auto tenant = makeId<TenantId>(ids);
        Quota quota;
        quota.maxCpuMilli = 4000; quota.maxRamMiB = 8192; quota.maxStorageMiB = 1000;
        quota.softSpendLimit = 100; quota.hardSpendLimit = 500;
        billing.setQuota(tenant, quota);
        const auto storedQuota = billing.getQuota(tenant);
        QVERIFY(storedQuota);
        QCOMPARE(storedQuota.value().maxCpuMilli, quota.maxCpuMilli);
        QCOMPARE(storedQuota.value().hardSpendLimit, quota.hardSpendLimit);
        const auto foreignTenant = makeId<TenantId>(ids);
        QVERIFY(billing.getQuota(foreignTenant));
        QCOMPARE(billing.getQuota(foreignTenant).value().maxCpuMilli, std::int64_t{0});
        QCOMPARE(billing.checkQuota(tenant, Capacity{2000, 1024, 10}).value().kind,
                 QuotaDecisionKind::Within);
        QCOMPARE(billing.checkQuota(tenant, Capacity{5000, 1024, 10}).value().kind,
                 QuotaDecisionKind::HardLimit);
        QCOMPARE(billing.checkQuota(tenant, Capacity{1000, 1024, 60}).value().kind,
                 QuotaDecisionKind::Within); // storage is not fictitious spend
        QCOMPARE(billing.checkQuota(tenant, Capacity{1000, 1024, 300}).value().kind,
                 QuotaDecisionKind::Within);
        QuotaUsage projected;
        projected.spent = 101;
        QCOMPARE(billing.checkUsageQuota(tenant, projected).value().kind, QuotaDecisionKind::SoftLimit);
        projected.spent = 501;
        QCOMPARE(billing.checkUsageQuota(tenant, projected).value().kind, QuotaDecisionKind::HardLimit);
        quota.maxVms = 2; quota.maxNetworks = 1;
        billing.setQuota(tenant, quota);
        projected = {}; projected.vms = 3;
        QCOMPARE(billing.checkUsageQuota(tenant, projected).value().kind, QuotaDecisionKind::HardLimit);
        projected = {}; projected.networks = 2;
        QCOMPARE(billing.checkUsageQuota(tenant, projected).value().kind, QuotaDecisionKind::HardLimit);
        QVERIFY(!billing.checkQuota(tenant, Capacity{-1, 0, 0}));
    }

    void durableIntervalDeduplication() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        SeededIdGenerator ids(14);
        UsageEvent event;
        event.tenant=makeId<TenantId>(ids); event.resource=makeId<ResourceId>(ids);
        event.periodStart=0; event.periodEnd=100; event.cpuSeconds=1;
        {
            Meter meter(dir.filePath("billing.sqlite"),clock);
            QVERIFY(meter.recordOnce("interval-1",event));
            QVERIFY(meter.recordOnce("interval-1",event));
        }
        Meter meter(dir.filePath("billing.sqlite"),clock);
        QVERIFY(meter.recordOnce("interval-1",event));
        QCOMPARE(meter.events(event.tenant,0,100).size(),std::size_t{1});
        BillingEngine billing(dir.filePath("billing.sqlite"),meter);
        QCOMPARE(billing.invoice(event.tenant,1,100).code(),ErrorCode::ValidationFailed);
        QVERIFY(billing.usageEvents(event.tenant,0,100));
        QCOMPARE(billing.usageEvents(event.tenant,0,100).value().size(),std::size_t{1});
        QCOMPARE(billing.usageEvents(event.tenant,1,100).code(),ErrorCode::ValidationFailed);
        QCOMPARE(billing.usageEvents(event.tenant,100,0).code(),ErrorCode::InvalidArgument);
        ++event.cpuSeconds;
        QCOMPARE(meter.recordOnce("interval-1",event).code(),ErrorCode::Conflict);
    }

    void persistenceAndOverflow() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        SeededIdGenerator ids(13);
        const auto tenant = makeId<TenantId>(ids);
        const auto resource = makeId<ResourceId>(ids);
        {
            Meter meter(dir.path() + "/billing.sqlite", clock);
            UsageEvent event;
            event.tenant = tenant; event.resource = resource; event.periodStart = 0;
            event.periodEnd = 10; event.cpuSeconds = 120;
            meter.record(event);
        }
        Meter again(dir.path() + "/billing.sqlite", clock);
        QCOMPARE(again.events(tenant, 0, 10).size(), std::size_t{1});
        BillingEngine billing(dir.path() + "/billing.sqlite", again);
        QVERIFY(!billing.invoice(tenant, 0, 366LL * 24 * 3600 * 1000 + 1));
        QCOMPARE(tieredAmount(std::numeric_limits<std::int64_t>::max(), 60, 5, 8),
                 std::numeric_limits<Money>::max());
    }
};

QTEST_MAIN(TestBilling)
#include "test_billing.moc"
