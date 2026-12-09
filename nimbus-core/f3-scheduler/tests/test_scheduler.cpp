// Nimbus - F3 scheduler orchestration tests: quota gate, preemption, recovery
// ordering and platform metrics (owner: Steve). Everything is simulated.
#include <QtTest/QTest>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Billing.hpp"
#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f3/FirstFitStrategy.hpp"
#include "nimbus/f3/HostCatalog.hpp"
#include "nimbus/f3/Scheduler.hpp"
#include "nimbus/f3/WeightedScoreStrategy.hpp"

namespace {

using namespace nimbus::contracts;

template <class Id>
Id makeId(std::uint64_t value) {
    typename Id::Storage storage{};
    for (std::size_t i = 0; i < storage.size() && i < 8; ++i) {
        storage[i] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    }
    return Id(storage);
}

class FakeHost final : public IHost {
public:
    FakeHost(const HostId& id, Capacity total, Capacity free, std::string zone,
             ObservedState observed = ObservedState::Running)
        : id_(ResourceId(id.raw())), total_(total), free_(free), zone_(std::move(zone)) {
        spec_.requested = total;
        spec_.availabilityZone = zone_;
        status_.observed = observed;
    }

    [[nodiscard]] const ResourceId& id() const noexcept override { return id_; }
    [[nodiscard]] TenantId tenantId() const noexcept override { return TenantId{}; }
    [[nodiscard]] std::optional<ProjectId> projectId() const noexcept override { return std::nullopt; }
    [[nodiscard]] const ResourceSpec& spec() const noexcept override { return spec_; }
    [[nodiscard]] const ResourceStatus& status() const noexcept override { return status_; }
    [[nodiscard]] const Tags& tags() const noexcept override { return tags_; }
    bool reconcile(const ResourceStatus&) override { return false; }

    [[nodiscard]] Capacity totalCapacity() const noexcept override { return total_; }
    [[nodiscard]] Capacity freeCapacity() const noexcept override { return free_; }
    [[nodiscard]] const std::string& zone() const noexcept override { return zone_; }

private:
    ResourceId id_;
    Capacity total_{};
    Capacity free_{};
    std::string zone_;
    ResourceSpec spec_{};
    ResourceStatus status_{};
    Tags tags_{};
};

class FakeCatalog final : public nimbus::f3::IHostCatalog {
public:
    FakeHost& addHost(const HostId& id, Capacity total, Capacity free, std::string zone,
                      ObservedState observed = ObservedState::Running) {
        auto host = std::make_unique<FakeHost>(id, total, free, std::move(zone), observed);
        FakeHost* raw = host.get();
        hosts_.push_back(std::move(host));
        return *raw;
    }

    void place(const ResourceId& resource, const HostId& host, std::int32_t priority,
               Capacity capacity) {
        placements_.push_back(Placement{resource, host, priority, capacity});
    }

    [[nodiscard]] std::vector<IHost*> hosts() const override {
        std::vector<IHost*> out;
        for (const auto& host : hosts_) out.push_back(host.get());
        return out;
    }

    [[nodiscard]] std::vector<ResourceId> resourcesOn(const HostId& host) const override {
        std::vector<ResourceId> out;
        for (const auto& placement : placements_) {
            if (placement.host == host) out.push_back(placement.resource);
        }
        return out;
    }

    [[nodiscard]] std::optional<HostId> hostOf(const ResourceId& resource) const override {
        for (const auto& placement : placements_) {
            if (placement.resource == resource) return placement.host;
        }
        return std::nullopt;
    }

    [[nodiscard]] Capacity usedCapacity(const HostId& host) const override {
        Capacity used{};
        for (const auto& placement : placements_) {
            if (placement.host == host) used = used + placement.capacity;
        }
        return used;
    }

    [[nodiscard]] std::int32_t priorityOf(const ResourceId& resource) const override {
        for (const auto& placement : placements_) {
            if (placement.resource == resource) return placement.priority;
        }
        return 0;
    }

    [[nodiscard]] Capacity capacityOf(const ResourceId& resource) const override {
        for (const auto& placement : placements_) {
            if (placement.resource == resource) return placement.capacity;
        }
        return {};
    }

private:
    struct Placement {
        ResourceId resource;
        HostId host;
        std::int32_t priority = 0;
        Capacity capacity;
    };

    std::vector<std::unique_ptr<FakeHost>> hosts_;
    std::vector<Placement> placements_;
};

class FakeQuota final : public IBillingEngine {
public:
    void allow() { decision_ = QuotaDecision{QuotaDecisionKind::Within, "dans le quota"}; }
    void soft(const std::string& reason) {
        decision_ = QuotaDecision{QuotaDecisionKind::SoftLimit, reason};
    }
    void hard(const std::string& reason) {
        decision_ = QuotaDecision{QuotaDecisionKind::HardLimit, reason};
    }
    void fail() { error_ = Error(ErrorCode::Internal, "quota indisponible"); }
    [[nodiscard]] Result<Invoice> invoice(const TenantId&, Tick, Tick) const override {
        return Error(ErrorCode::Internal, "non implémenté");
    }
    [[nodiscard]] Result<Money> independentRecompute(const TenantId&, Tick, Tick) const override {
        return Error(ErrorCode::Internal, "non implémenté");
    }
    [[nodiscard]] Result<QuotaDecision> checkQuota(const TenantId&,
                                                   const Capacity&) const override {
        if (error_.has_value()) return *error_;
        return decision_;
    }

private:
    QuotaDecision decision_{QuotaDecisionKind::Within, "dans le quota"};
    std::optional<Error> error_;
};

const Capacity kHostTotal{4000, 8192, 102400};
const Capacity kSmall{500, 1000, 1000};

PlacementRequest requestOf(const ResourceId& resource, Capacity required, std::int32_t priority,
                           bool allowPreemption = false) {
    PlacementRequest request;
    request.resource = resource;
    request.required = required;
    request.priority = priority;
    request.allowPreemption = allowPreemption;
    return request;
}

}  // namespace

class TestScheduler : public QObject {
    Q_OBJECT

private slots:
    void quotaHardLimitRefuses() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, kHostTotal, "z1");
        FakeQuota quota;
        quota.hard("12 machines autorisées, 12 utilisées");
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog, &quota);

        const auto decision = scheduler.place(requestOf(makeId<ResourceId>(7), kSmall, 0),
                                              catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(!decision.value().placed);
        QVERIFY(!decision.value().host.has_value());
        QVERIFY(decision.value().explanation.find("quota") != std::string::npos);
    }

    void quotaSoftLimitPlacesWithNote() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, kHostTotal, "z1");
        FakeQuota quota;
        quota.soft("plafond souple de dépense atteint");
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog, &quota);

        const auto decision = scheduler.place(requestOf(makeId<ResourceId>(7), kSmall, 0),
                                              catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(decision.value().placed);
        QVERIFY(decision.value().host == host);
        QVERIFY(decision.value().explanation.find("souple") != std::string::npos);
    }

    void quotaFailurePropagates() {
        FakeCatalog catalog;
        catalog.addHost(makeId<HostId>(1), kHostTotal, kHostTotal, "z1");
        FakeQuota quota;
        quota.fail();
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog, &quota);

        const auto decision = scheduler.place(requestOf(makeId<ResourceId>(7), kSmall, 0),
                                              catalog.hosts());
        QVERIFY(!decision.isOk());
        QCOMPARE(decision.code(), ErrorCode::Internal);
    }

    void noQuotaSourcePlacesNormally() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, kHostTotal, "z1");
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);
        nimbus::f3::Scheduler scheduler(weighted, catalog);

        const auto decision = scheduler.place(requestOf(makeId<ResourceId>(7), kSmall, 0),
                                              catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(decision.value().placed);
        QVERIFY(decision.value().host == host);
        QVERIFY(!decision.value().preempted);
    }

    void preemptionRequiresExplicitPermission() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        const Capacity free{500, 1000, 1000};
        catalog.addHost(host, kHostTotal, free, "z1");
        const ResourceId victim = makeId<ResourceId>(9);
        catalog.place(victim, host, 1, Capacity{3500, 7192, 101400});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        const auto decision = scheduler.place(
            requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, false),
            catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(!decision.value().placed);
        QVERIFY(!decision.value().preempted);
        QVERIFY(decision.value().preemptedVictims.empty());
    }

    void preemptionEvictsLowerPriority() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, Capacity{500, 1000, 1000}, "z1");
        const ResourceId victim = makeId<ResourceId>(9);
        catalog.place(victim, host, 1, Capacity{3500, 7192, 101400});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        const auto decision = scheduler.place(
            requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, true),
            catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(decision.value().placed);
        QVERIFY(decision.value().preempted);
        QVERIFY(decision.value().host == host);
        QCOMPARE(decision.value().preemptedVictims.size(), std::size_t{1});
        QCOMPARE(decision.value().preemptedVictims.front(), victim);
        QVERIFY(decision.value().explanation.find("préemption") != std::string::npos);
    }

    void preemptionRefusesEqualPriority() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, Capacity{500, 1000, 1000}, "z1");
        catalog.place(makeId<ResourceId>(9), host, 10, Capacity{3500, 7192, 101400});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        const auto decision = scheduler.place(
            requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, true),
            catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(!decision.value().placed);
        QVERIFY(decision.value().preemptedVictims.empty());
    }

    void preemptionNeedsEnoughFreedCapacity() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, Capacity{500, 1000, 1000}, "z1");
        // A single low priority victim that is far too small.
        catalog.place(makeId<ResourceId>(9), host, 1, Capacity{100, 100, 100});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        const auto decision = scheduler.place(
            requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, true),
            catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(!decision.value().placed);
        QVERIFY(decision.value().explanation.find("préemption") != std::string::npos);
    }

    void preemptionCannotFixZoneOrState() {
        FakeCatalog catalog;
        const HostId other = makeId<HostId>(2);
        catalog.addHost(other, kHostTotal, Capacity{500, 1000, 1000}, "z2");
        catalog.place(makeId<ResourceId>(9), other, 1, Capacity{3500, 7192, 101400});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        PlacementRequest request =
            requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, true);
        request.preferredZone = "z1";
        const auto decision = scheduler.place(request, catalog.hosts());
        QVERIFY(decision.isOk());
        QVERIFY(!decision.value().placed);
        QVERIFY(!decision.value().preempted);
    }

    void replanOrdersByPriority() {
        FakeCatalog catalog;
        const HostId firstHost = makeId<HostId>(1);
        const HostId secondHost = makeId<HostId>(2);
        catalog.addHost(firstHost, Capacity{2000, 4096, 51200}, Capacity{2000, 4096, 51200}, "z1");
        catalog.addHost(secondHost, Capacity{2000, 4096, 51200}, Capacity{2000, 4096, 51200}, "z1");
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        std::vector<PlacementRequest> pending;
        pending.push_back(requestOf(makeId<ResourceId>(1), Capacity{2000, 4096, 51200}, 1));
        pending.push_back(requestOf(makeId<ResourceId>(2), Capacity{2000, 4096, 51200}, 9));
        pending.push_back(requestOf(makeId<ResourceId>(3), Capacity{2000, 4096, 51200}, 5));

        const auto outcomes = scheduler.replan(pending, catalog.hosts());
        QCOMPARE(outcomes.size(), std::size_t{3});
        // Highest priority first, then decreasing priority, then the refusal.
        QCOMPARE(outcomes[0].priority, 9);
        QVERIFY(outcomes[0].placed);
        QCOMPARE(outcomes[1].priority, 5);
        QVERIFY(outcomes[1].placed);
        QVERIFY(outcomes[0].host != outcomes[1].host);
        QCOMPARE(outcomes[2].priority, 1);
        QVERIFY(!outcomes[2].placed);
        QVERIFY(!outcomes[2].explanation.empty());
    }

    void replanIsDeterministic() {
        FakeCatalog catalog;
        catalog.addHost(makeId<HostId>(1), kHostTotal, kHostTotal, "z1");
        catalog.addHost(makeId<HostId>(2), kHostTotal, kHostTotal, "z1");
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);
        nimbus::f3::Scheduler scheduler(weighted, catalog);

        std::vector<PlacementRequest> pending;
        pending.push_back(requestOf(makeId<ResourceId>(1), kSmall, 3));
        pending.push_back(requestOf(makeId<ResourceId>(2), kSmall, 7));

        const auto firstRun = scheduler.replan(pending, catalog.hosts());
        const auto secondRun = scheduler.replan(pending, catalog.hosts());
        QCOMPARE(firstRun.size(), secondRun.size());
        for (std::size_t i = 0; i < firstRun.size(); ++i) {
            QCOMPARE(firstRun[i].placed, secondRun[i].placed);
            QCOMPARE(firstRun[i].host, secondRun[i].host);
            QCOMPARE(firstRun[i].resource, secondRun[i].resource);
        }
    }

    void replanCanPreemptForHigherPriority() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, Capacity{500, 1000, 1000}, "z1");
        catalog.place(makeId<ResourceId>(99), host, 1, Capacity{3500, 7192, 101400});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        std::vector<PlacementRequest> pending;
        pending.push_back(requestOf(makeId<ResourceId>(1), Capacity{1000, 2000, 2000}, 9, true));
        pending.push_back(requestOf(makeId<ResourceId>(2), kSmall, 5, false));

        const auto outcomes = scheduler.replan(pending, catalog.hosts());
        QCOMPARE(outcomes.size(), std::size_t{2});
        QVERIFY(outcomes[0].placed);
        QVERIFY(outcomes[0].explanation.find("préemption") != std::string::npos);
        // The evicted capacity is accounted for: the small request still fits.
        QVERIFY(outcomes[1].placed);
        QVERIFY(outcomes[1].host == host);
    }

    void preemptionNeverEvictsTheSameVictimTwice() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kHostTotal, Capacity{0, 0, 0}, "z1");
        const ResourceId low = makeId<ResourceId>(11);
        const ResourceId middle = makeId<ResourceId>(12);
        const ResourceId high = makeId<ResourceId>(13);
        catalog.place(low, host, 1, Capacity{1000, 2000, 20000});
        catalog.place(middle, host, 2, Capacity{1000, 2000, 20000});
        catalog.place(high, host, 3, Capacity{1000, 2000, 20000});
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        // First request evicts the two lowest priorities; the second one needs a
        // bit more and must evict the remaining victim, never repeat an eviction.
        std::vector<PlacementRequest> pending;
        pending.push_back(requestOf(makeId<ResourceId>(1), Capacity{1500, 2500, 25000}, 10, true));
        pending.push_back(requestOf(makeId<ResourceId>(2), Capacity{600, 1600, 16000}, 10, true));

        const auto outcomes = scheduler.replan(pending, catalog.hosts());
        QCOMPARE(outcomes.size(), std::size_t{2});
        QVERIFY(outcomes[0].placed);
        QCOMPARE(outcomes[0].preemptedVictims.size(), std::size_t{2});
        QVERIFY(outcomes[1].placed);
        QVERIFY(outcomes[1].host == host);
        QCOMPARE(outcomes[1].preemptedVictims.size(), std::size_t{1});
        QCOMPARE(outcomes[1].preemptedVictims.front(), high);
        for (const ResourceId& victim : outcomes[1].preemptedVictims) {
            QVERIFY(victim != low);
            QVERIFY(victim != middle);
        }
    }


    void bothStrategiesShareOrchestration() {
        for (int variant = 0; variant < 2; ++variant) {
            FakeCatalog catalog;
            const HostId host = makeId<HostId>(1);
            catalog.addHost(host, kHostTotal, Capacity{500, 1000, 1000}, "z1");
            catalog.place(makeId<ResourceId>(9), host, 1, Capacity{3500, 7192, 101400});

            std::unique_ptr<IPlacementStrategy> strategy;
            if (variant == 0) {
                strategy = std::make_unique<nimbus::f3::FirstFitStrategy>(&catalog);
            } else {
                strategy = std::make_unique<nimbus::f3::WeightedScoreStrategy>(&catalog);
            }
            nimbus::f3::Scheduler scheduler(*strategy, catalog);

            const auto decision = scheduler.place(
                requestOf(makeId<ResourceId>(7), Capacity{1000, 2000, 2000}, 10, true),
                catalog.hosts());
            QVERIFY(decision.isOk());
            QVERIFY(decision.value().placed);
            QVERIFY(decision.value().preempted);
            QVERIFY(decision.value().host == host);
        }
    }

    void utilizationMeasuresFillAndFragmentation() {
        FakeCatalog catalog;
        catalog.addHost(makeId<HostId>(1), Capacity{1000, 1000, 1000}, Capacity{1000, 1000, 1000},
                        "z1");
        catalog.addHost(makeId<HostId>(2), Capacity{1000, 1000, 1000}, Capacity{500, 1000, 1000},
                        "z1");
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);

        const PlatformUtilization used = scheduler.utilization(catalog.hosts());
        QCOMPARE(used.total.cpuMilli, std::int64_t{2000});
        QCOMPARE(used.allocated.cpuMilli, std::int64_t{500});
        // cpu 0.25, ram 0, storage 0 weighted 0.45/0.35/0.20 -> 0.1125
        QVERIFY(std::abs(used.fillRatio - 0.1125) < 1e-9);
        // Host 1 balanced (0), host 2 half of cpu free -> 0.5 each, mean 0.25
        QVERIFY(std::abs(used.fragmentation - 0.25) < 1e-9);
    }

    void utilizationHandlesEmptyFleet() {
        FakeCatalog catalog;
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);
        const PlatformUtilization used = scheduler.utilization(catalog.hosts());
        QCOMPARE(used.fillRatio, 0.0);
        QCOMPARE(used.fragmentation, 0.0);
        QCOMPARE(used.total.cpuMilli, std::int64_t{0});
    }

    void fullHostHasNoFragmentation() {
        FakeCatalog catalog;
        catalog.addHost(makeId<HostId>(1), Capacity{1000, 1000, 1000}, Capacity{0, 0, 0}, "z1");
        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::Scheduler scheduler(first, catalog);
        const PlatformUtilization used = scheduler.utilization(catalog.hosts());
        QCOMPARE(used.fragmentation, 0.0);
        QVERIFY(std::abs(used.fillRatio - 1.0) < 1e-9);
    }
};

QTEST_GUILESS_MAIN(TestScheduler)
#include "test_scheduler.moc"
