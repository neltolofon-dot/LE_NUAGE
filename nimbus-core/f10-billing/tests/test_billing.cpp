#include <QtTest/QTest>

#include <QDir>
#include <QFileInfo>
#include <QTemporaryDir>

#include <cstdint>
#include <string>
#include <vector>

#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/f10/BillingDatabase.hpp"
#include "nimbus/f10/BillingEngine.hpp"
#include "nimbus/f3/FirstFitStrategy.hpp"
#include "nimbus/f3/HostCatalog.hpp"
#include "nimbus/f3/Scheduler.hpp"

namespace {

using namespace nimbus::contracts;
using nimbus::f10::BillingDatabase;
using nimbus::f10::BillingEngine;

template <class Id>
Id makeId(std::uint64_t value) {
    typename Id::Storage storage{};
    for (std::size_t i = 0; i < storage.size() && i < 8; ++i) {
        storage[i] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    }
    return Id(storage);
}

UsageEvent makeEvent(const TenantId& tenant, const ResourceId& resource, Tick start, Tick end,
                     std::int64_t cpuSeconds, std::int64_t storageMiBSeconds,
                     std::int64_t trafficMiB, std::uint64_t seq = 0) {
    UsageEvent event;
    event.sequence = seq;
    event.periodStart = start;
    event.periodEnd = end;
    event.tenant = tenant;
    event.resource = resource;
    event.templateName = "standard-1";
    event.cpuSeconds = cpuSeconds;
    event.storageMiBSeconds = storageMiBSeconds;
    event.trafficMiB = trafficMiB;
    return event;
}

}  // namespace

class TestBilling : public QObject {
    Q_OBJECT

private slots:
    void recordAndQueryUsage() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        if (!db.isOk()) { QFAIL(db.error().detail.c_str()); }
        ManualSimClock clock(1000);
        SeededIdGenerator ids(42);
        BillingEngine engine(db.value(), ids, clock);

        const TenantId tenant = makeId<TenantId>(1);
        const TenantId other = makeId<TenantId>(2);
        const ResourceId vm = makeId<ResourceId>(10);

        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 0, 1000, 120, 2048, 50, 1)).isOk());
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 1000, 2000, 60, 1024, 10, 2)).isOk());
        QVERIFY(engine.recordUsage(makeEvent(other, vm, 0, 1000, 999, 999, 999, 3)).isOk());

        const auto listed = engine.events(tenant, 0, 2000);
        QCOMPARE(static_cast<int>(listed.size()), 2);
        QCOMPARE(static_cast<qlonglong>(listed[0].cpuSeconds), 120LL);
        QCOMPARE(static_cast<qlonglong>(listed[1].cpuSeconds), 60LL);

        const auto none = engine.events(tenant, 5000, 6000);
        QVERIFY(none.empty());
    }

    void deduplicatesSamePeriod() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(1);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);
        const ResourceId vm = makeId<ResourceId>(10);

        // Same tenant/resource/period => ignored (INSERT OR IGNORE on unique index).
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 0, 1000, 10, 10, 10, 100)).isOk());
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 0, 1000, 999, 999, 999, 101)).isOk());
        const auto listed = engine.events(tenant, 0, 1000);
        QCOMPARE(static_cast<int>(listed.size()), 1);
        QCOMPARE(static_cast<qlonglong>(listed[0].cpuSeconds), 10LL);
    }

    void rejectsInvalidUsage() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(1);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);
        const ResourceId vm = makeId<ResourceId>(10);

        auto badPeriod = makeEvent(tenant, vm, 2000, 1000, 1, 1, 1, 1);
        QVERIFY(!engine.recordUsage(badPeriod).isOk());
        auto negative = makeEvent(tenant, vm, 0, 1000, -1, 0, 0, 2);
        QVERIFY(!engine.recordUsage(negative).isOk());
    }

    void tieredPricingIsIntegerAndTruncatedOncePerLine() {
        // Default policy: CPU 2/second up to 3600, then 1/second.
        // 3700 seconds => 3600*2 + 100*1 = 7300.
        nimbus::f10::PricingPolicy policy = nimbus::f10::defaultPricingPolicy();
        const auto line = nimbus::f10::priceTiered("CPU", 3700, policy.cpu);
        if (!line.isOk()) { QFAIL(line.error().detail.c_str()); }
        QCOMPARE(static_cast<qlonglong>(line.value().amount), 7300LL);

        // Storage: quantity is MiB-hours. 12000 MiB-hours => 10240*1 + 1760/2 = 10240 + 880 = 11120.
        const auto storage = nimbus::f10::priceTiered("Stockage", 12000, policy.storage);
        QVERIFY(storage.isOk());
        QCOMPARE(static_cast<qlonglong>(storage.value().amount), 11120LL);

        // Traffic: 2000 MiB => 1024*5 + 976*3 = 5120 + 2928 = 8048.
        const auto traffic = nimbus::f10::priceTiered("Trafic", 2000, policy.traffic);
        QVERIFY(traffic.isOk());
        QCOMPARE(static_cast<qlonglong>(traffic.value().amount), 8048LL);

        // Truncation: 1 unit at price 1/3 => 0 (truncated toward zero once).
        nimbus::f10::TieredRate frac;
        frac.label = "frac";
        frac.tiers = {nimbus::f10::PriceTier{100, 1, 3}};
        const auto small = nimbus::f10::priceTiered("frac", 1, frac);
        QVERIFY(small.isOk());
        QCOMPARE(static_cast<qlonglong>(small.value().amount), 0LL);
        const auto two = nimbus::f10::priceTiered("frac", 2, frac);
        QVERIFY(two.isOk());
        QCOMPARE(static_cast<qlonglong>(two.value().amount), 0LL); // 2/3 truncates to 0
        const auto three = nimbus::f10::priceTiered("frac", 3, frac);
        QVERIFY(three.isOk());
        QCOMPARE(static_cast<qlonglong>(three.value().amount), 1LL);
    }

    void invoiceAndIndependentRecomputeMatch() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(7);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);
        const ResourceId vm = makeId<ResourceId>(10);

        // 2 hours CPU, 7200 MiB-seconds storage (=2 MiB-hours), 500 MiB traffic.
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 0, 3600, 3600, 3600, 100, 1)).isOk());
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 3600, 7200, 3600, 3600, 400, 2)).isOk());

        const auto inv = engine.invoice(tenant, 0, 7200);
        if (!inv.isOk()) { QFAIL(inv.error().detail.c_str()); }
        const auto recomputed = engine.independentRecompute(tenant, 0, 7200);
        if (!recomputed.isOk()) { QFAIL(recomputed.error().detail.c_str()); }
        QCOMPARE(static_cast<qlonglong>(inv.value().total), static_cast<qlonglong>(recomputed.value()));
        QVERIFY(!inv.value().verificationDigest.empty());

        // Manual check: cpu 7200s => 3600*2 + 3600*1 = 10800. storage 2 MiB-hours => 2. traffic 500 => 2500. total 13302.
        QCOMPARE(static_cast<qlonglong>(inv.value().total), 13302LL);
    }

    void quotaHardAndSoft() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(9);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);

        Quota q;
        q.maxCpuMilli = 2000;
        q.maxRamMiB = 4096;
        q.maxStorageMiB = 10000;
        q.softSpendLimit = 100;
        q.hardSpendLimit = 500;
        QVERIFY(engine.setQuota(tenant, q).isOk());

        QuotaUsage u;
        u.cpuMilli = 1500;
        u.ramMiB = 2048;
        u.storageMiB = 1000;
        u.spent = 0;
        QVERIFY(engine.setUsage(tenant, u).isOk());

        const auto within = engine.checkQuota(tenant, Capacity{200, 256, 100});
        QVERIFY(within.isOk());
        QCOMPARE(static_cast<int>(within.value().kind), static_cast<int>(QuotaDecisionKind::Within));

        const auto hard = engine.checkQuota(tenant, Capacity{600, 0, 0}); // cpu would be 2100 > 2000
        QVERIFY(hard.isOk());
        QCOMPARE(static_cast<int>(hard.value().kind), static_cast<int>(QuotaDecisionKind::HardLimit));

        u.spent = 150;
        QVERIFY(engine.setUsage(tenant, u).isOk());
        const auto soft = engine.checkQuota(tenant, Capacity{100, 100, 100});
        QVERIFY(soft.isOk());
        QCOMPARE(static_cast<int>(soft.value().kind), static_cast<int>(QuotaDecisionKind::SoftLimit));

        u.spent = 500;
        QVERIFY(engine.setUsage(tenant, u).isOk());
        const auto hardSpend = engine.checkQuota(tenant, Capacity{0, 0, 0});
        QVERIFY(hardSpend.isOk());
        QCOMPARE(static_cast<int>(hardSpend.value().kind), static_cast<int>(QuotaDecisionKind::HardLimit));
    }

    void renderPdfProducesFile() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(11);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);
        const ResourceId vm = makeId<ResourceId>(10);
        QVERIFY(engine.recordUsage(makeEvent(tenant, vm, 0, 3600, 3600, 0, 100, 1)).isOk());
        const auto inv = engine.invoice(tenant, 0, 3600);
        QVERIFY(inv.isOk());
        const std::string path = QDir(dir.path()).filePath(QStringLiteral("facture.pdf")).toStdString();
        const auto pdf = engine.renderInvoicePdf(inv.value(), path);
        if (!pdf.isOk()) { QFAIL(pdf.error().detail.c_str()); }
        QFileInfo info(QString::fromStdString(path));
        QVERIFY(info.exists());
        QVERIFY(info.size() > 500);
    }

    void schedulerQuotaGateUsesRealBillingEngine() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        auto db = BillingDatabase::open(QDir(dir.path()).filePath(QStringLiteral("billing.sqlite")));
        QVERIFY(db.isOk());
        ManualSimClock clock(0);
        SeededIdGenerator ids(99);
        BillingEngine engine(db.value(), ids, clock);
        const TenantId tenant = makeId<TenantId>(1);

        Quota q; q.maxCpuMilli = 1000; q.maxRamMiB = 2048; q.maxStorageMiB = 4096;
        QVERIFY(engine.setQuota(tenant, q).isOk());
        QuotaUsage u; u.cpuMilli = 800; u.ramMiB = 1024; u.storageMiB = 1024;
        QVERIFY(engine.setUsage(tenant, u).isOk());

        class Host final : public IHost {
        public:
            explicit Host(HostId hid) : id_(ResourceId(hid.raw())) {
                spec_.availabilityZone = "zone-a"; spec_.requested = Capacity{4000, 8192, 10000};
                status_.observed = ObservedState::Running;
            }
            [[nodiscard]] const ResourceId& id() const noexcept override { return id_; }
            [[nodiscard]] TenantId tenantId() const noexcept override { return TenantId{}; }
            [[nodiscard]] std::optional<ProjectId> projectId() const noexcept override { return std::nullopt; }
            [[nodiscard]] const ResourceSpec& spec() const noexcept override { return spec_; }
            [[nodiscard]] const ResourceStatus& status() const noexcept override { return status_; }
            [[nodiscard]] const Tags& tags() const noexcept override { return tags_; }
            bool reconcile(const ResourceStatus&) override { return false; }
            [[nodiscard]] Capacity totalCapacity() const noexcept override { return spec_.requested; }
            [[nodiscard]] Capacity freeCapacity() const noexcept override { return spec_.requested; }
            [[nodiscard]] const std::string& zone() const noexcept override { return spec_.availabilityZone; }
        private:
            ResourceId id_; ResourceSpec spec_{}; ResourceStatus status_{}; Tags tags_{};
        };
        class Catalog final : public nimbus::f3::IHostCatalog {
        public:
            explicit Catalog(std::vector<IHost*> h) : h_(std::move(h)) {}
            [[nodiscard]] std::vector<IHost*> hosts() const override { return h_; }
            [[nodiscard]] std::vector<ResourceId> resourcesOn(const HostId&) const override { return {}; }
            [[nodiscard]] std::optional<HostId> hostOf(const ResourceId&) const override { return std::nullopt; }
            [[nodiscard]] Capacity usedCapacity(const HostId&) const override { return {}; }
            [[nodiscard]] std::int32_t priorityOf(const ResourceId&) const override { return 0; }
            [[nodiscard]] Capacity capacityOf(const ResourceId&) const override { return {}; }
        private:
            std::vector<IHost*> h_;
        };

        Host host(makeId<HostId>(77)); Catalog catalog({&host});
        nimbus::f3::FirstFitStrategy strategy; nimbus::f3::Scheduler scheduler(strategy, catalog, &engine);
        PlacementRequest req; req.tenant = tenant; req.resource = makeId<ResourceId>(5);
        req.required = Capacity{300, 256, 128}; req.priority = 1; req.at = clock.now();
        const auto decision = scheduler.place(req, catalog.hosts());
        QVERIFY2(decision.isOk(), decision.isOk() ? "" : decision.error().detail.c_str());
        QVERIFY(!decision.value().placed);
        QVERIFY(decision.value().explanation.find("quota") != std::string::npos);
    }
};

QTEST_MAIN(TestBilling)
#include "test_billing.moc"