#include <QtTest/QTest>

#include <QTemporaryDir>
#include <QSqlQuery>

#include "nimbus/contracts/Contracts.hpp"
#include "nimbus/core/billing/Metering.hpp"

using namespace nimbus::contracts;
using namespace nimbus::core::billing;

class TestBilling : public QObject {
    Q_OBJECT
private slots:
    void maximumAndCumulativeOverflow() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.filePath("billing.sqlite"), clock);
        BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        SeededIdGenerator ids(101);
        UsageEvent event;
        event.tenant = makeId<TenantId>(ids);
        event.resource = makeId<ResourceId>(ids);
        event.periodEnd = 100;
        const auto maximum = std::numeric_limits<std::int64_t>::max();
        event.cpuSeconds = maximum;
        event.storageMiBSeconds = maximum;
        event.trafficMiB = maximum;
        meter.record(event);
        const Money subtotal = (maximum / 60) * 8 - 180 +
                               (maximum / 3600) * 3 - 1 +
                               (maximum / 10) * 2 - 10;
        const auto verified = billing.independentRecompute(event.tenant, 0, 100);
        QVERIFY(verified);
        QCOMPARE(verified.value(), subtotal + subtotal / 5);
        const auto billed = billing.invoice(event.tenant, 0, 100);
        QVERIFY(billed);
        QCOMPARE(billed.value().total, verified.value());
        for (int dimension = 0; dimension < 3; ++dimension) {
            auto extra = event;
            extra.cpuSeconds = dimension == 0 ? 1 : 0;
            extra.storageMiBSeconds = dimension == 1 ? 1 : 0;
            extra.trafficMiB = dimension == 2 ? 1 : 0;
            // Different tenants isolate each accumulated overflow dimension.
            extra.tenant = makeId<TenantId>(ids);
            auto initial = event;
            initial.tenant = extra.tenant;
            meter.record(initial);
            meter.record(extra);
            QCOMPARE(billing.independentRecompute(extra.tenant, 0, 100).code(), ErrorCode::QuotaExceeded);
            QCOMPARE(billing.invoice(extra.tenant, 0, 100).code(), ErrorCode::QuotaExceeded);
        }
        QCOMPARE(billing.independentRecompute(event.tenant, 1, 100).code(), ErrorCode::ValidationFailed);
        QCOMPARE(billing.independentRecompute(event.tenant, 0, 366LL*24*3600*1000+1).code(),
                 ErrorCode::InvalidArgument);
    }

    void tierBoundariesAndAggregateRounding() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.filePath("billing.sqlite"), clock);
        BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        SeededIdGenerator ids(102);
        for (const auto delta : {-1, 0, 1, 59, 60}) {
            UsageEvent event;
            event.tenant = makeId<TenantId>(ids);
            event.resource = makeId<ResourceId>(ids);
            event.periodEnd = 100;
            // Split into individually truncated fragments: round only after sum.
            event.cpuSeconds = 1;
            event.storageMiBSeconds = 1;
            event.trafficMiB = 1;
            meter.record(event);
            event.cpuSeconds = 3599 + delta;
            event.storageMiBSeconds = 3599 + delta;
            event.trafficMiB = 99 + delta;
            meter.record(event);
            const Money cpu = delta < 0 ? 295 : (delta < 60 ? 300 : 308);
            const Money storage = delta < 0 ? 0 : 2;
            const Money traffic = delta < 0 ? 9 : 10 + 2 * (delta / 10);
            const Money subtotal = cpu + storage + traffic;
            const auto verified = billing.independentRecompute(event.tenant, 0, 100);
            QVERIFY(verified);
            QCOMPARE(verified.value(), subtotal + subtotal / 5);
            QCOMPARE(billing.invoice(event.tenant, 0, 100).value().total, verified.value());
        }
    }

    void verifierDoesNotNeedInvoiceTablesAndQuotaCorruptionFailsClosed() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        const auto path = dir.filePath("billing.sqlite");
        Meter meter(path, clock);
        BillingEngine billing(path, meter);
        SeededIdGenerator ids(103);
        const auto tenant = makeId<TenantId>(ids);
        const auto connection = QStringLiteral("billing-corruption-test");
        {
            auto db = QSqlDatabase::addDatabase("QSQLITE", connection);
            db.setDatabaseName(path);
            QVERIFY(db.open());
            QSqlQuery query(db);
            QVERIFY(query.exec("DROP TABLE invoice_lines"));
            QVERIFY(query.exec("DROP TABLE invoices"));
            QCOMPARE(billing.independentRecompute(tenant, 0, 100).value(), Money{0});
            const QStringList corruptions = {
                "max_cpu_milli='invalid'", "max_ram_mib=1.5", "max_storage_mib=-1",
                "max_vms=2147483648", "max_networks=-2147483649",
                "soft_spend=2,hard_spend=1"
            };
            for (const auto& corruption : corruptions) {
                billing.setQuota(tenant, Quota{});
                QVERIFY(query.prepare("UPDATE quotas SET " + corruption + " WHERE tenant_id=?"));
                query.addBindValue(QString::fromStdString(tenant.toString()));
                QVERIFY(query.exec());
                QCOMPARE(billing.getQuota(tenant).code(), ErrorCode::StorageFailure);
                QCOMPARE(billing.checkUsageQuota(tenant, QuotaUsage{}).code(), ErrorCode::StorageFailure);
            }
        }
        QSqlDatabase::removeDatabase(connection);
    }

    void tieredIntegerAmounts() {
        QCOMPARE(tieredAmount(60, 60, 5, 8), Money{300});
        QCOMPARE(tieredAmount(61, 60, 5, 8), Money{308});
        QCOMPARE(tieredAmount(0, 60, 5, 8), Money{0});
        QCOMPARE(tieredAmount(1, 1, std::numeric_limits<Money>::max(), 1),
                 std::numeric_limits<Money>::max());
        QVERIFY_EXCEPTION_THROWN(
            (void)tieredAmount(2, 1, std::numeric_limits<Money>::max(), 1), NimbusException);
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

    void invoiceGroupsByTemplateWithoutChangingTotals() {
        QTemporaryDir dir;
        ManualSimClock clock(100);
        Meter meter(dir.path() + "/billing.sqlite", clock);
        BillingEngine billing(dir.path() + "/billing.sqlite", meter);
        SeededIdGenerator ids(77);
        const auto tenant = makeId<TenantId>(ids);
        UsageEvent e1;
        e1.tenant = tenant; e1.resource = makeId<ResourceId>(ids);
        e1.templateName = "alpha-flavor";
        e1.periodStart = 0; e1.periodEnd = 1000;
        e1.cpuSeconds = 1800; e1.storageMiBSeconds = 3600; e1.trafficMiB = 25;
        UsageEvent e2 = e1;
        e2.resource = makeId<ResourceId>(ids); e2.templateName = "beta-flavor";
        e2.cpuSeconds = 1800; e2.storageMiBSeconds = 1800;
        meter.record(e1); meter.record(e2);

        const auto invoice = billing.invoice(tenant, 0, 1000);
        QVERIFY(invoice);
        // cpu: 30+30 units at the base rate = 300 ; storage: 1 unit = 2 ;
        // traffic: floor(2.5)+floor(2.5)=4 units plus one deterministic rounding
        // unit = 5, at the base rate = 5. subtotal 307, tax 61, total 368.
        QCOMPARE(invoice.value().subtotal, Money{307});
        QCOMPARE(invoice.value().tax, Money{61});
        QCOMPARE(invoice.value().total, Money{368});
        QCOMPARE(billing.independentRecompute(tenant, 0, 1000).value(), Money{368});

        const auto line = [&](const char* flavor, const char* metric) -> const InvoiceLine* {
            for (const auto& candidate : invoice.value().lines)
                if (candidate.label.find(flavor) != std::string::npos &&
                    candidate.label.find(metric) != std::string::npos)
                    return &candidate;
            return nullptr;
        };
        const auto* alphaCpu = line("alpha-flavor", "cpu-seconds/60");
        const auto* betaCpu = line("beta-flavor", "cpu-seconds/60");
        QVERIFY(alphaCpu != nullptr); QVERIFY(betaCpu != nullptr);
        QCOMPARE(alphaCpu->quantity, std::int64_t{30});
        QCOMPARE(betaCpu->quantity, std::int64_t{30});
        const auto* alphaStorage = line("alpha-flavor", "stockage-MiB-h");
        QVERIFY(alphaStorage != nullptr);
        QCOMPARE(alphaStorage->quantity, std::int64_t{1});
        const auto* alphaTraffic = line("alpha-flavor", "trafic-MiB/10");
        const auto* betaTraffic = line("beta-flavor", "trafic-MiB/10");
        QVERIFY(alphaTraffic != nullptr); QVERIFY(betaTraffic != nullptr);
        QCOMPARE(alphaTraffic->quantity + betaTraffic->quantity, std::int64_t{5});
        QCOMPARE(alphaTraffic->quantity, std::int64_t{3});
        const auto repeated = billing.invoice(tenant, 0, 1000);
        QVERIFY(repeated);
        QCOMPARE(repeated.value().lines.size(), invoice.value().lines.size());
        for (std::size_t index = 0; index < repeated.value().lines.size(); ++index) {
            QCOMPARE(repeated.value().lines.at(index).label, invoice.value().lines.at(index).label);
            QCOMPARE(repeated.value().lines.at(index).quantity, invoice.value().lines.at(index).quantity);
        }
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
        QVERIFY_EXCEPTION_THROWN(
            (void)tieredAmount(std::numeric_limits<std::int64_t>::max(), 60, 5, 8), NimbusException);
    }
};

QTEST_MAIN(TestBilling)
#include "test_billing.moc"
