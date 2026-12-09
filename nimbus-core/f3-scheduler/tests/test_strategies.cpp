#include <QtTest/QTest>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Placement.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f3/FirstFitStrategy.hpp"
#include "nimbus/f3/HostCatalog.hpp"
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
             ObservedState observed)
        : id_(ResourceId(id.raw())) {
        // Reuse the HostId bits as the underlying resource identifier: the
        // catalog bridges back with HostId(host.id().raw()).
        total_ = total;
        free_ = free;
        zone_ = std::move(zone);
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

    void place(const ResourceId& resource, const HostId& host) {
        placements_.emplace_back(resource, host);
    }

    [[nodiscard]] std::vector<IHost*> hosts() const override {
        std::vector<IHost*> out;
        out.reserve(hosts_.size());
        for (const auto& host : hosts_) {
            out.push_back(host.get());
        }
        return out;
    }

    [[nodiscard]] std::vector<ResourceId> resourcesOn(const HostId& host) const override {
        std::vector<ResourceId> out;
        for (const auto& placement : placements_) {
            if (placement.second == host) {
                out.push_back(placement.first);
            }
        }
        return out;
    }

    [[nodiscard]] std::optional<HostId> hostOf(const ResourceId& resource) const override {
        for (const auto& placement : placements_) {
            if (placement.first == resource) {
                return placement.second;
            }
        }
        return std::nullopt;
    }

    [[nodiscard]] Capacity usedCapacity(const HostId&) const override { return Capacity{}; }

private:
    std::vector<std::unique_ptr<FakeHost>> hosts_;
    std::vector<std::pair<ResourceId, HostId>> placements_;
};

const Capacity kTotal{4000, 8192, 102400};

PlacementRequest smallRequest() {
    PlacementRequest request;
    request.required = Capacity{500, 1000, 1000};
    return request;
}

std::vector<IPlacementStrategy*> bothStrategies(nimbus::f3::FirstFitStrategy& first,
                                                nimbus::f3::WeightedScoreStrategy& weighted) {
    return {&first, &weighted};
}

}  // namespace

class TestStrategies : public QObject {
    Q_OBJECT

private slots:
    void namesAreStable() {
        nimbus::f3::FirstFitStrategy first;
        nimbus::f3::WeightedScoreStrategy weighted;
        QVERIFY(first.name() == "first-fit");
        QVERIFY(weighted.name() == "weighted-score");
    }

    void strategiesPickDifferentButValidHosts() {
        FakeCatalog catalog;
        const HostId a = makeId<HostId>(1);
        const HostId b = makeId<HostId>(2);
        const HostId c = makeId<HostId>(3);
        catalog.addHost(a, kTotal, Capacity{1000, 4096, 10240}, "z1");
        catalog.addHost(b, kTotal, Capacity{3000, 7000, 90000}, "z1");
        catalog.addHost(c, kTotal, Capacity{2000, 8000, 100000}, "z1");

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);
        const std::vector<IHost*> hosts = catalog.hosts();
        const PlacementRequest request = smallRequest();

        std::vector<IPlacementStrategy*> strategies = bothStrategies(first, weighted);

        const PlacementDecision firstDecision = strategies[0]->decide(request, hosts);
        const PlacementDecision weightedDecision = strategies[1]->decide(request, hosts);

        QVERIFY(firstDecision.placed);
        QVERIFY(firstDecision.host.has_value());
        QVERIFY(*firstDecision.host == a);
        QVERIFY(firstDecision.strategy == "first-fit");
        QVERIFY(!firstDecision.explanation.empty());
        QVERIFY(firstDecision.rejections.empty());

        QVERIFY(weightedDecision.placed);
        QVERIFY(weightedDecision.host.has_value());
        QVERIFY(*weightedDecision.host == b);
        QVERIFY(weightedDecision.strategy == "weighted-score");
        QVERIFY(!weightedDecision.explanation.empty());
        QVERIFY(weightedDecision.explanation.find("score") != std::string::npos);
        QVERIFY(weightedDecision.rejections.empty());

        QVERIFY(firstDecision.host != weightedDecision.host);
    }

    void insufficientCapacityIsReportedPerDimension() {
        struct Case {
            Capacity free;
            const char* expected;
        };
        const Case cases[] = {
            {Capacity{100, 8192, 102400}, "processeur"},
            {Capacity{4000, 512, 102400}, "insuffisante"},
            {Capacity{4000, 8192, 100}, "stockage"},
        };

        for (const Case& testCase : cases) {
            FakeCatalog catalog;
            const HostId host = makeId<HostId>(42);
            catalog.addHost(host, kTotal, testCase.free, "z1");

            nimbus::f3::FirstFitStrategy first(&catalog);
            nimbus::f3::WeightedScoreStrategy weighted(&catalog);
            const PlacementRequest request = smallRequest();

            for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
                const PlacementDecision decision = strategy->decide(request, catalog.hosts());
                QVERIFY(!decision.placed);
                QVERIFY(!decision.host.has_value());
                QVERIFY(!decision.explanation.empty());
                QVERIFY(decision.explanation.find("aucun hôte") != std::string::npos);
                QVERIFY(decision.rejections.size() == 1);
                QVERIFY(decision.rejections[0].host == host);
                QVERIFY(decision.rejections[0].reason.find(testCase.expected) !=
                        std::string::npos);
            }
        }
    }

    void zoneIsAHardConstraint() {
        FakeCatalog catalog;
        const HostId wrong = makeId<HostId>(1);
        const HostId right = makeId<HostId>(2);
        catalog.addHost(wrong, kTotal, Capacity{3000, 7000, 90000}, "us-east-1b");
        catalog.addHost(right, kTotal, Capacity{3000, 7000, 90000}, "us-east-1a");

        PlacementRequest request = smallRequest();
        request.preferredZone = "us-east-1a";

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(decision.placed);
            QVERIFY(decision.host.has_value());
            QVERIFY(*decision.host == right);
            QVERIFY(decision.rejections.size() == 1);
            QVERIFY(decision.rejections[0].host == wrong);
            QVERIFY(decision.rejections[0].reason.find("zone") != std::string::npos);
            QVERIFY(decision.rejections[0].reason.find("refusée") != std::string::npos);
        }
    }

    void antiAffinityExcludesHostingHost() {
        FakeCatalog catalog;
        const HostId occupied = makeId<HostId>(1);
        const HostId freeHost = makeId<HostId>(2);
        catalog.addHost(occupied, kTotal, Capacity{3000, 7000, 90000}, "z1");
        catalog.addHost(freeHost, kTotal, Capacity{3000, 7000, 90000}, "z1");
        const ResourceId sibling = makeId<ResourceId>(900);
        catalog.place(sibling, occupied);

        PlacementRequest request = smallRequest();
        request.antiAffinity = {sibling};

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(decision.placed);
            QVERIFY(decision.host.has_value());
            QVERIFY(*decision.host == freeHost);
            QVERIFY(decision.rejections.size() == 1);
            QVERIFY(decision.rejections[0].host == occupied);
            QVERIFY(decision.rejections[0].reason.find("anti-affinit") != std::string::npos);
        }
    }

    void affinityRequiresEveryReferencedResource() {
        FakeCatalog catalog;
        const HostId wrong = makeId<HostId>(1);
        const HostId right = makeId<HostId>(2);
        catalog.addHost(wrong, kTotal, Capacity{3000, 7000, 90000}, "z1");
        catalog.addHost(right, kTotal, Capacity{3000, 7000, 90000}, "z1");
        const ResourceId partner = makeId<ResourceId>(901);
        catalog.place(partner, right);

        PlacementRequest request = smallRequest();
        request.affinity = {partner};

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(decision.placed);
            QVERIFY(decision.host.has_value());
            QVERIFY(*decision.host == right);
            QVERIFY(decision.rejections.size() == 1);
            QVERIFY(decision.rejections[0].host == wrong);
            QVERIFY(decision.rejections[0].reason.find("affinit") != std::string::npos);
        }
    }

    void degradedHostIsExcluded() {
        FakeCatalog catalog;
        const HostId degraded = makeId<HostId>(1);
        const HostId healthy = makeId<HostId>(2);
        catalog.addHost(degraded, kTotal, Capacity{3000, 7000, 90000}, "z1",
                        ObservedState::Degraded);
        catalog.addHost(healthy, kTotal, Capacity{3000, 7000, 90000}, "z1");

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);
        const PlacementRequest request = smallRequest();

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(decision.placed);
            QVERIFY(decision.host.has_value());
            QVERIFY(*decision.host == healthy);
            QVERIFY(decision.rejections.size() == 1);
            QVERIFY(decision.rejections[0].host == degraded);
            QVERIFY(decision.rejections[0].reason.find("degraded") != std::string::npos);
        }
    }

    void emptyHostListRefusesCleanly() {
        nimbus::f3::FirstFitStrategy first;
        nimbus::f3::WeightedScoreStrategy weighted;
        const PlacementRequest request = smallRequest();

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, {});
            QVERIFY(!decision.placed);
            QVERIFY(!decision.host.has_value());
            QVERIFY(!decision.explanation.empty());
            QVERIFY(decision.explanation.find("0 examinés") != std::string::npos);
            QVERIFY(decision.rejections.empty());
        }
    }

    void nullCatalogIgnoresAffinity() {
        FakeCatalog catalog;
        const HostId host = makeId<HostId>(1);
        catalog.addHost(host, kTotal, Capacity{3000, 7000, 90000}, "z1");
        const ResourceId other = makeId<ResourceId>(902);

        PlacementRequest request = smallRequest();
        request.affinity = {other};
        request.antiAffinity = {other};

        nimbus::f3::FirstFitStrategy first(nullptr);
        nimbus::f3::WeightedScoreStrategy weighted(nullptr);

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(decision.placed);
            QVERIFY(decision.host.has_value());
            QVERIFY(*decision.host == host);
            QVERIFY(!decision.explanation.empty());
        }
    }

    void negativeCapacityIsRejected() {
        FakeCatalog catalog;
        catalog.addHost(makeId<HostId>(1), kTotal, Capacity{3000, 7000, 90000}, "z1");

        PlacementRequest request = smallRequest();
        request.required = Capacity{-1, 0, 0};

        nimbus::f3::FirstFitStrategy first(&catalog);
        nimbus::f3::WeightedScoreStrategy weighted(&catalog);

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, catalog.hosts());
            QVERIFY(!decision.placed);
            QVERIFY(!decision.host.has_value());
            QVERIFY(decision.explanation.find("invalide") != std::string::npos);
            QVERIFY(decision.rejections.empty());
        }
    }

    void refusalMentionsSchedulerPreemptionDecision() {
        nimbus::f3::FirstFitStrategy first;
        nimbus::f3::WeightedScoreStrategy weighted;
        PlacementRequest request = smallRequest();
        request.allowPreemption = true;

        for (IPlacementStrategy* strategy : bothStrategies(first, weighted)) {
            const PlacementDecision decision = strategy->decide(request, {});
            QVERIFY(!decision.placed);
            QVERIFY(decision.explanation.find("préemption") != std::string::npos);
        }
    }

    void weightedScoreTieBreakIsDeterministic() {
        FakeCatalog catalog;
        const HostId firstId = makeId<HostId>(7);
        const HostId secondId = makeId<HostId>(9);
        catalog.addHost(firstId, kTotal, Capacity{3000, 7000, 90000}, "z1");
        catalog.addHost(secondId, kTotal, Capacity{3000, 7000, 90000}, "z1");

        const std::string expectedKey =
            std::min(firstId.toString(), secondId.toString());

        nimbus::f3::WeightedScoreStrategy weighted(&catalog);
        const PlacementRequest request = smallRequest();
        const std::vector<IHost*> hosts = catalog.hosts();

        const PlacementDecision first = weighted.decide(request, hosts);
        const PlacementDecision again = weighted.decide(request, hosts);

        QVERIFY(first.placed);
        QVERIFY(first.host.has_value());
        QVERIFY(first.host->toString() == expectedKey);
        QVERIFY(again.host.has_value());
        QVERIFY(*again.host == *first.host);
        QVERIFY(again.explanation == first.explanation);
    }

    void weightedScoreIsOrderIndependent() {
        const HostId low = makeId<HostId>(3);
        const HostId high = makeId<HostId>(5);
        const std::string expectedKey = std::min(low.toString(), high.toString());

        FakeCatalog forward;
        forward.addHost(low, kTotal, Capacity{3000, 7000, 90000}, "z1");
        forward.addHost(high, kTotal, Capacity{3000, 7000, 90000}, "z1");

        FakeCatalog backward;
        backward.addHost(high, kTotal, Capacity{3000, 7000, 90000}, "z1");
        backward.addHost(low, kTotal, Capacity{3000, 7000, 90000}, "z1");

        nimbus::f3::WeightedScoreStrategy weightForward(&forward);
        nimbus::f3::WeightedScoreStrategy weightBackward(&backward);
        const PlacementRequest request = smallRequest();

        const PlacementDecision a = weightForward.decide(request, forward.hosts());
        const PlacementDecision b = weightBackward.decide(request, backward.hosts());

        QVERIFY(a.host.has_value());
        QVERIFY(b.host.has_value());
        QVERIFY(a.host->toString() == expectedKey);
        QVERIFY(*a.host == *b.host);
    }
};

QTEST_APPLESS_MAIN(TestStrategies)
#include "test_strategies.moc"
