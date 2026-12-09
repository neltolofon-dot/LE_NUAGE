// Nimbus - F1 resource model tests (owner: Steve). No database, no I/O.
#include <QtTest/QTest>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f1/EngineDatabase.hpp"
#include "nimbus/f1/ResourceModel.hpp"
#include "nimbus/f1/ResourceStore.hpp"

namespace {

using namespace nimbus::contracts;
using namespace nimbus::f1;

ResourceFields fieldsFor(ResourceKind kind, const std::string& name = "ressource") {
    ResourceFields fields;
    fields.id = makeId<ResourceId>(*std::make_unique<SeededIdGenerator>(1U));
    fields.tenant = makeId<TenantId>(*std::make_unique<SeededIdGenerator>(2U));
    fields.spec.kind = kind;
    fields.spec.name = name;
    fields.spec.desired = DesiredState::Running;
    fields.spec.requested = Capacity{1000, 1024, 10240};
    fields.spec.availabilityZone = "z1";
    fields.status.observed = ObservedState::Pending;
    return fields;
}

ResourceStatus status(ObservedState state, std::string detail, Tick since) {
    ResourceStatus value;
    value.observed = state;
    value.detail = std::move(detail);
    value.since = since;
    return value;
}

}  // namespace

class TestResources : public QObject {
    Q_OBJECT

private slots:
    void idBytesRoundTrip() {
        SeededIdGenerator ids(7U);
        const ResourceId original = makeId<ResourceId>(ids);
        const QByteArray bytes = nimbus::f1::idBytes(original);
        QCOMPARE(bytes.size(), 16);
        const ResourceId restored = nimbus::f1::idFromBytes<ResourceTag>(bytes);
        QVERIFY(restored == original);
        QVERIFY(nimbus::f1::optionalIdFromVariant<ResourceTag>(QVariant(bytes)).has_value());
        QVERIFY(!nimbus::f1::optionalIdFromVariant<ResourceTag>(QVariant()).has_value());
    }

    void factoryBuildsConcreteFamilies() {
        const std::vector<ResourceKind> kinds = {
            ResourceKind::Tenant,      ResourceKind::Project,  ResourceKind::Host,
            ResourceKind::VirtualMachine, ResourceKind::Container, ResourceKind::Volume,
            ResourceKind::Network,     ResourceKind::SecurityGroup,
            ResourceKind::PublicAddress, ResourceKind::Deployment};
        for (const ResourceKind kind : kinds) {
            ResourceExtras extras;
            extras.cidr = "10.0.0.0/24";
            extras.address = "203.0.113.5";
            extras.desiredInstances = 2;
            extras.healthyInstances = 1;
            const auto resource =
                nimbus::f1::makeResource(fieldsFor(kind), extras);
            QVERIFY2(resource != nullptr, toString(kind));
            QCOMPARE(resource->kind(), kind);
            QVERIFY(resource->id().isValid());
        }

        const auto host = nimbus::f1::makeResource(fieldsFor(ResourceKind::Host), {});
        QVERIFY(dynamic_cast<const IHost*>(host.get()) != nullptr);
        const auto network = nimbus::f1::makeResource(fieldsFor(ResourceKind::Network),
                                                      [] {
                                                          ResourceExtras extras;
                                                          extras.cidr = "10.0.0.0/24";
                                                          return extras;
                                                      }());
        QVERIFY(dynamic_cast<const INetwork*>(network.get()) != nullptr);
        const auto deployment =
            nimbus::f1::makeResource(fieldsFor(ResourceKind::Deployment), [] {
                ResourceExtras extras;
                extras.desiredInstances = 3;
                extras.healthyInstances = 2;
                return extras;
            }());
        const auto* typed = dynamic_cast<const IDeployment*>(deployment.get());
        QVERIFY(typed != nullptr);
        QCOMPARE(typed->desiredInstances(), std::size_t{3});
        QCOMPARE(typed->healthyInstances(), std::size_t{2});
    }

    void reconcileIsIdempotent() {
        const auto initial = fieldsFor(ResourceKind::VirtualMachine);
        auto resource = nimbus::f1::makeResource(initial);
        QCOMPARE(resource->status().observed, ObservedState::Pending);

        QVERIFY(resource->reconcile(status(ObservedState::Running, "démarré", 100)));
        QCOMPARE(resource->status().observed, ObservedState::Running);
        QCOMPARE(resource->status().history.size(), std::size_t{1});
        QCOMPARE(resource->status().history.front().from, ObservedState::Pending);
        QCOMPARE(resource->status().history.front().to, ObservedState::Running);

        QVERIFY(!resource->reconcile(status(ObservedState::Running, "démarré", 200)));
        QCOMPARE(resource->status().history.size(), std::size_t{1});

        QVERIFY(resource->reconcile(status(ObservedState::Failed, "panne", 300)));
        QCOMPARE(resource->status().history.size(), std::size_t{2});
        QCOMPARE(resource->status().detail, std::string("panne"));
    }

    void hostCapacityClampsToZero() {
        ResourceFields fields = fieldsFor(ResourceKind::Host);
        fields.spec.requested = Capacity{4000, 8192, 102400};
        const nimbus::f1::HostResource host(std::move(fields), Capacity{5000, 2048, 0});
        QCOMPARE(host.totalCapacity().cpuMilli, std::int64_t{4000});
        QCOMPARE(host.usedCapacity().cpuMilli, std::int64_t{5000});
        QCOMPARE(host.freeCapacity().cpuMilli, std::int64_t{0});
        QCOMPARE(host.freeCapacity().ramMiB, std::int64_t{6144});
        QCOMPARE(host.freeCapacity().storageMiB, std::int64_t{102400});
    }

    void networkOverlapUsesCidrArithmetic() {
        const auto build = [](const std::string& cidr) {
            nimbus::f1::ResourceExtras extras;
            extras.cidr = cidr;
            return nimbus::f1::makeResource(fieldsFor(ResourceKind::Network), extras);
        };
        const auto small = build("10.0.0.0/24");
        const auto inside = build("10.0.0.128/25");
        const auto adjacent = build("10.0.1.0/24");
        const auto* network = dynamic_cast<const INetwork*>(small.get());
        QVERIFY(network != nullptr);
        QVERIFY(network->overlaps(*dynamic_cast<const INetwork*>(inside.get())));
        QVERIFY(!network->overlaps(*dynamic_cast<const INetwork*>(adjacent.get())));
        QCOMPARE(network->cidr(), std::string("10.0.0.0/24"));
    }

    void fingerprintIsStableAndSensitive() {
        ResourceSpec spec;
        spec.kind = ResourceKind::VirtualMachine;
        spec.name = "web";
        spec.image = "nimbus/debian:12";
        spec.availabilityZone = "z1";
        spec.requested = Capacity{1000, 2048, 10240};
        spec.tags["nimbus/env"] = "dev";

        const std::string baseline = nimbus::f1::ResourceStore::fingerprint(spec);
        QCOMPARE(nimbus::f1::ResourceStore::fingerprint(spec), baseline);

        ResourceSpec renamed = spec;
        renamed.name = "web2";
        QVERIFY(nimbus::f1::ResourceStore::fingerprint(renamed) != baseline);

        ResourceSpec resized = spec;
        resized.requested.ramMiB += 1;
        QVERIFY(nimbus::f1::ResourceStore::fingerprint(resized) != baseline);
    }
};

QTEST_GUILESS_MAIN(TestResources)
#include "test_resources.moc"
