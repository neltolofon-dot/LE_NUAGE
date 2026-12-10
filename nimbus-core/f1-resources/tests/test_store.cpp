// Nimbus - F1 persistence tests: engine.sqlite store, prepared statements,
// polymorphic round-trip, tenant isolation and idempotent creation (owner: Steve).
#include <QtTest/QTest>

#include <QDir>
#include <QFile>
#include <QUuid>

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f1/EngineDatabase.hpp"
#include "nimbus/f1/ResourceStore.hpp"
#include "nimbus/f2/Cidr.hpp"

namespace {

using namespace nimbus::contracts;
using namespace nimbus::f1;

ResourceSpec specOf(ResourceKind kind, const std::string& name) {
    ResourceSpec spec;
    spec.kind = kind;
    spec.name = name;
    spec.image = "nimbus/debian:12";
    spec.templateName = "standard-1";
    spec.availabilityZone = "z1";
    spec.desired = DesiredState::Running;
    spec.requested = Capacity{1000, 1024, 10240};
    return spec;
}

/// QVERIFY2 evaluates its message even when the assertion succeeds, so the error
/// accessor must never be called on a successful Result. This helper is safe.
template <class T>
std::string failure(const nimbus::contracts::Result<T>& result) {
    return result.isOk() ? std::string("ok") : result.error().detail;
}

ResourceStatus observed(ObservedState state, const std::string& detail, Tick at) {
    ResourceStatus status;
    status.observed = state;
    status.detail = detail;
    status.since = at;
    return status;
}

}  // namespace

class TestStore : public QObject {
    Q_OBJECT

private:
    QString path_;
    std::unique_ptr<EngineDatabase> database_;
    std::unique_ptr<SeededIdGenerator> ids_;
    std::unique_ptr<ManualSimClock> clock_;
    std::unique_ptr<ResourceStore> store_;
    TenantId alpha_;
    TenantId beta_;
    ProjectId projectAlpha_;

private slots:
    void init() {
        path_ = QDir::tempPath() + QStringLiteral("/nimbus-f1-") +
                QUuid::createUuid().toString(QUuid::WithoutBraces) + QStringLiteral(".sqlite");
        QFile::remove(path_);
        auto opened = EngineDatabase::open(path_);
        QVERIFY2(opened.isOk(), failure(opened).c_str());
        database_ = std::make_unique<EngineDatabase>(std::move(opened.value()));
        ids_ = std::make_unique<SeededIdGenerator>(20261209U);
        clock_ = std::make_unique<ManualSimClock>(1000);
        store_ = std::make_unique<ResourceStore>(*database_, *ids_, *clock_);

        alpha_ = makeId<TenantId>(*ids_);
        beta_ = makeId<TenantId>(*ids_);
        projectAlpha_ = makeId<ProjectId>(*ids_);
        QVERIFY(store_->upsertTenant(alpha_, "alpha").isOk());
        QVERIFY(store_->upsertTenant(beta_, "beta").isOk());
        QVERIFY(store_->upsertProject(projectAlpha_, alpha_, "projet-alpha").isOk());
    }

    void cleanup() {
        store_.reset();
        database_.reset();
        QFile::remove(path_);
        QFile::remove(path_ + QStringLiteral("-wal"));
        QFile::remove(path_ + QStringLiteral("-shm"));
    }

    void allTenantKindsRoundTrip() {
        struct Case {
            ResourceKind kind;
            Tags tags;
        };
        const std::vector<Case> cases = {
            {ResourceKind::VirtualMachine, {}},
            {ResourceKind::Container, {}},
            {ResourceKind::Volume, {}},
            {ResourceKind::Network, {{"nimbus/cidr", "10.10.0.0/24"}}},
            {ResourceKind::SecurityGroup, {}},
            {ResourceKind::PublicAddress, {{"nimbus/address", "203.0.113.7"}}},
            {ResourceKind::Deployment, {{"nimbus/deployment-template", "web"}}},
        };

        for (const Case& testCase : cases) {
            ResourceSpec spec = specOf(testCase.kind, "ressource");
            spec.tags = testCase.tags;
            const auto created =
                store_->create(alpha_, spec, std::string("key-") + toString(testCase.kind));
            QVERIFY2(created.isOk(), failure(created).c_str());
            QVERIFY(created.value().isValid());

            const auto loaded = store_->get(alpha_, created.value());
            QVERIFY2(loaded.isOk(), failure(loaded).c_str());
            QCOMPARE(loaded.value()->kind(), testCase.kind);
            QCOMPARE(loaded.value()->spec().name, std::string("ressource"));
            QCOMPARE(loaded.value()->tenantId(), alpha_);
            QCOMPARE(loaded.value()->status().observed, ObservedState::Pending);
        }
    }

    void largeIntegersRoundTripExactly() {
        // Odd integers above 2^53 cannot round-trip through a double.
        constexpr std::int64_t large = 9007199254740993LL;
        clock_->set(large);
        ResourceSpec spec = specOf(ResourceKind::Volume, "large-disk");
        spec.requested = Capacity{large, large + 2, large + 4};
        const auto created = store_->create(alpha_, spec, "large-integers");
        QVERIFY2(created.isOk(), failure(created).c_str());
        auto loaded = store_->get(alpha_, created.value());
        QVERIFY2(loaded.isOk(), failure(loaded).c_str());
        QCOMPARE(loaded.value()->spec().requested.cpuMilli, large);
        QCOMPARE(loaded.value()->spec().requested.ramMiB, large + 2);
        QCOMPARE(loaded.value()->spec().requested.storageMiB, large + 4);
        QCOMPARE(loaded.value()->status().since, large);

        const Tick later = large + 6;
        const auto updated = store_->updateStatus(
            alpha_, created.value(), observed(ObservedState::Running, "large-time", later));
        QVERIFY2(updated.isOk(), failure(updated).c_str());
        loaded = store_->get(alpha_, created.value());
        QVERIFY2(loaded.isOk(), failure(loaded).c_str());
        QCOMPARE(loaded.value()->status().since, later);
        QCOMPARE(loaded.value()->status().history.size(), std::size_t{1});
        QCOMPARE(loaded.value()->status().history.front().at, later);
    }

    void tagsProjectAndHistoryPersist() {
        ResourceSpec spec = specOf(ResourceKind::VirtualMachine, "web-1");
        spec.tags["env"] = "dev";
        spec.tags["nimbus/project"] = projectAlpha_.toString();
        const auto created = store_->create(alpha_, spec, "idem-1");
        QVERIFY2(created.isOk(), failure(created).c_str());
        const ResourceId id = created.value();

        const auto loaded = store_->get(alpha_, id);
        QVERIFY2(loaded.isOk(), failure(loaded).c_str());
        QVERIFY(loaded.value()->projectId().has_value());
        QCOMPARE(*loaded.value()->projectId(), projectAlpha_);
        QCOMPARE(loaded.value()->tags().at("env"), std::string("dev"));

        // First transition records Pending -> Running.
        QVERIFY(store_->updateStatus(alpha_, id, observed(ObservedState::Running, "démarré", 2000))
                    .isOk());
        auto after = store_->get(alpha_, id);
        QVERIFY2(after.isOk(), failure(after).c_str());
        QCOMPARE(after.value()->status().observed, ObservedState::Running);
        QCOMPARE(after.value()->status().history.size(), std::size_t{1});
        QCOMPARE(after.value()->status().history.front().from, ObservedState::Pending);
        QCOMPARE(after.value()->status().history.front().to, ObservedState::Running);

        // Re-applying the same observed status must not append history.
        QVERIFY(store_->updateStatus(alpha_, id, observed(ObservedState::Running, "démarré", 2500))
                    .isOk());
        after = store_->get(alpha_, id);
        QCOMPARE(after.value()->status().history.size(), std::size_t{1});

        QVERIFY(store_->updateStatus(alpha_, id, observed(ObservedState::Failed, "panne", 3000))
                    .isOk());
        after = store_->get(alpha_, id);
        QCOMPARE(after.value()->status().observed, ObservedState::Failed);
        QCOMPARE(after.value()->status().history.size(), std::size_t{2});
    }

    void tenantIsolationIsUniformNotFound() {
        const auto created = store_->create(alpha_, specOf(ResourceKind::VirtualMachine, "secret"),
                                            "iso-1");
        QVERIFY2(created.isOk(), failure(created).c_str());
        const ResourceId id = created.value();

        // A foreign tenant sees exactly NotFound, never the resource.
        QCOMPARE(store_->get(beta_, id).code(), ErrorCode::NotFound);
        QCOMPARE(store_->setDesired(beta_, id, DesiredState::Stopped).code(), ErrorCode::NotFound);
        QCOMPARE(store_->updateStatus(beta_, id, observed(ObservedState::Stopped, "x", 1)).code(),
                 ErrorCode::NotFound);
        QCOMPARE(store_->remove(beta_, id).code(), ErrorCode::NotFound);

        const auto listed = store_->list(beta_, ResourceFilter{});
        QVERIFY2(listed.isOk(), failure(listed).c_str());
        QVERIFY(listed.value().empty());

        // The owner still sees it: the foreign attempt had no effect.
        QVERIFY(store_->get(alpha_, id).isOk());
    }

    void idempotentCreation() {
        const ResourceSpec spec = specOf(ResourceKind::VirtualMachine, "idem");

        const auto first = store_->create(alpha_, spec, "same-key");
        const auto replay = store_->create(alpha_, spec, "same-key");
        QVERIFY(first.isOk() && replay.isOk());
        QCOMPARE(replay.value(), first.value());

        const auto otherKey = store_->create(alpha_, spec, "other-key");
        QVERIFY2(otherKey.isOk(), failure(otherKey).c_str());
        QVERIFY(otherKey.value() != first.value());

        ResourceSpec different = spec;
        different.requested.ramMiB += 512;
        QCOMPARE(store_->create(alpha_, different, "same-key").code(), ErrorCode::Conflict);
    }

    void listFiltersByKindDesiredAndTags() {
        ResourceSpec web = specOf(ResourceKind::VirtualMachine, "web");
        web.tags["role"] = "front";
        QVERIFY(store_->create(alpha_, web, "l1").isOk());

        ResourceSpec disk = specOf(ResourceKind::Volume, "disk");
        QVERIFY(store_->create(alpha_, disk, "l2").isOk());

        ResourceFilter byKind;
        byKind.kind = ResourceKind::VirtualMachine;
        auto vmOnly = store_->list(alpha_, byKind);
        QVERIFY2(vmOnly.isOk(), failure(vmOnly).c_str());
        QCOMPARE(vmOnly.value().size(), std::size_t{1});

        ResourceFilter byTag;
        byTag.tags["role"] = "front";
        auto tagged = store_->list(alpha_, byTag);
        QVERIFY2(tagged.isOk(), failure(tagged).c_str());
        QCOMPARE(tagged.value().size(), std::size_t{1});

        ResourceFilter byDesired;
        byDesired.desired = DesiredState::Stopped;
        auto stopped = store_->list(alpha_, byDesired);
        QVERIFY2(stopped.isOk(), failure(stopped).c_str());
        QVERIFY(stopped.value().empty());

        ResourceFilter limited;
        limited.limit = 1;
        auto capped = store_->list(alpha_, limited);
        QVERIFY2(capped.isOk(), failure(capped).c_str());
        QCOMPARE(capped.value().size(), std::size_t{1});
    }

    void desiredStateAndRemoval() {
        const auto created = store_->create(alpha_, specOf(ResourceKind::VirtualMachine, "ctl"),
                                            "d1");
        QVERIFY2(created.isOk(), failure(created).c_str());
        const ResourceId id = created.value();

        QVERIFY(store_->setDesired(alpha_, id, DesiredState::Stopped).isOk());
        auto loaded = store_->get(alpha_, id);
        QVERIFY2(loaded.isOk(), failure(loaded).c_str());
        QCOMPARE(loaded.value()->spec().desired, DesiredState::Stopped);

        QVERIFY(store_->remove(alpha_, id).isOk());
        QCOMPARE(store_->get(alpha_, id).code(), ErrorCode::NotFound);
        auto remaining = store_->list(alpha_, ResourceFilter{});
        QVERIFY2(remaining.isOk(), failure(remaining).c_str());
        QVERIFY(remaining.value().empty());
    }

    void hostLifecycle() {
        HostDefinition definition;
        definition.name = "host-1";
        definition.zone = "us-east-1a";
        definition.total = Capacity{4000, 8192, 102400};
        const auto created = store_->createHost(definition);
        QVERIFY2(created.isOk(), failure(created).c_str());
        const HostId id = created.value();

        auto hosts = store_->hosts();
        QVERIFY2(hosts.isOk(), failure(hosts).c_str());
        QCOMPARE(hosts.value().size(), std::size_t{1});
        QCOMPARE(hosts.value().front()->totalCapacity(), definition.total);
        QCOMPARE(hosts.value().front()->zone(), definition.zone);

        QVERIFY(store_->setHostState(id, ObservedState::Degraded, "pression").isOk());
        const auto host = store_->host(id);
        QVERIFY2(host.isOk(), failure(host).c_str());
        QCOMPARE(host.value()->status().observed, ObservedState::Degraded);
    }

    void networkAllocationIsTenantScoped() {
        ResourceSpec networkSpec = specOf(ResourceKind::Network, "net");
        networkSpec.tags["nimbus/cidr"] = "10.20.0.0/24";
        const auto network = store_->create(alpha_, networkSpec, "net-1");
        QVERIFY2(network.isOk(), failure(network).c_str());

        const auto owner = store_->create(alpha_, specOf(ResourceKind::VirtualMachine, "vm"), "vm-1");
        QVERIFY2(owner.isOk(), failure(owner).c_str());

        const auto first = store_->allocateAddress(alpha_, network.value(), owner.value());
        QVERIFY2(first.isOk(), failure(first).c_str());
        const auto second = store_->allocateAddress(alpha_, network.value(), owner.value());
        QVERIFY2(second.isOk(), failure(second).c_str());
        QVERIFY(first.value() != second.value());

        const auto pool = nimbus::f2::Cidr::parse("10.20.0.0/24");
        QVERIFY2(pool.isOk(), failure(pool).c_str());
        const auto parsed = nimbus::f2::IPv4Address::parse(first.value());
        QVERIFY2(parsed.isOk(), failure(parsed).c_str());
        QVERIFY(pool.value().contains(parsed.value()));

        const auto addresses = store_->addresses(alpha_, network.value());
        QVERIFY2(addresses.isOk(), failure(addresses).c_str());
        QCOMPARE(addresses.value().size(), std::size_t{2});
        QCOMPARE(addresses.value().front().owner.value_or(ResourceId{}), owner.value());

        // Foreign tenant cannot allocate from this network.
        QCOMPARE(store_->allocateAddress(beta_, network.value(), owner.value()).code(),
                 ErrorCode::NotFound);
    }

    void deploymentPersistenceAndInstances() {
        ResourceSpec deploymentSpec = specOf(ResourceKind::Deployment, "fleet");
        deploymentSpec.templateName = "web";
        const auto deploymentResource = store_->create(alpha_, deploymentSpec, "dep-1");
        QVERIFY2(deploymentResource.isOk(), failure(deploymentResource).c_str());
        const DeploymentId deploymentId(deploymentResource.value().raw());

        auto record = store_->deployment(alpha_, deploymentId);
        QVERIFY2(record.isOk(), failure(record).c_str());
        QCOMPARE(record.value().templateName, std::string("web"));

        DeploymentRecord updated = record.value();
        updated.desiredInstances = 3;
        updated.minInstances = 2;
        updated.maxInstances = 5;
        updated.cooldownMs = 30000;
        updated.version = "v2";
        updated.previousVersion = "v1";
        QVERIFY(store_->saveDeployment(updated).isOk());
        const auto reloaded = store_->deployment(alpha_, deploymentId);
        QVERIFY2(reloaded.isOk(), failure(reloaded).c_str());
        QCOMPARE(reloaded.value().desiredInstances, 3);
        QCOMPARE(reloaded.value().maxInstances, 5);

        ResourceSpec instance = specOf(ResourceKind::VirtualMachine, "fleet-0");
        instance.tags["nimbus/deployment"] = deploymentId.toString();
        QVERIFY(store_->create(alpha_, instance, "inst-1").isOk());

        const auto instances = store_->instances(alpha_, deploymentId);
        QVERIFY2(instances.isOk(), failure(instances).c_str());
        QCOMPARE(instances.value().size(), std::size_t{1});
        auto foreign = store_->instances(beta_, deploymentId);
        QVERIFY2(foreign.isOk(), failure(foreign).c_str());
        QVERIFY(foreign.value().empty());
    }

    void chaosJournalIsOrdered() {
        SimulationEvent first;
        first.sequence = 2;
        first.at = 500;
        first.type = "host.failed";
        first.subject = "host-1";
        first.detail = "{\"seed\":1}";
        SimulationEvent second = first;
        second.sequence = 1;
        second.at = 100;
        second.type = "host.recovered";

        QVERIFY(store_->appendEvent(first, 7U).isOk());
        QVERIFY(store_->appendEvent(second, 7U).isOk());

        const auto events = store_->events();
        QVERIFY2(events.isOk(), failure(events).c_str());
        QCOMPARE(events.value().size(), std::size_t{2});
        QCOMPARE(events.value().front().sequence, std::uint64_t{1});
        QCOMPARE(events.value().back().sequence, std::uint64_t{2});
    }

    void invalidInputsAreRejected() {
        ResourceSpec noName = specOf(ResourceKind::VirtualMachine, "");
        QCOMPARE(store_->create(alpha_, noName, "x").code(), ErrorCode::InvalidArgument);

        ResourceSpec negative = specOf(ResourceKind::VirtualMachine, "neg");
        negative.requested.ramMiB = -1;
        QCOMPARE(store_->create(alpha_, negative, "x").code(), ErrorCode::InvalidArgument);

        QCOMPARE(store_->create(alpha_, specOf(ResourceKind::Host, "host"), "x").code(),
                 ErrorCode::InvalidArgument);

        ResourceSpec badCidr = specOf(ResourceKind::Network, "net");
        badCidr.tags["nimbus/cidr"] = "10.0.0.0/99";
        QCOMPARE(store_->create(alpha_, badCidr, "x").code(), ErrorCode::InvalidArgument);

        ResourceSpec badAddress = specOf(ResourceKind::PublicAddress, "ip");
        badAddress.tags["nimbus/address"] = "999.1.1.1";
        QCOMPARE(store_->create(alpha_, badAddress, "x").code(), ErrorCode::InvalidArgument);

        // Invalid tenant is refused before touching the database.
        QCOMPARE(store_->create(TenantId{}, specOf(ResourceKind::VirtualMachine, "t"), "x").code(),
                 ErrorCode::InvalidArgument);
    }
};

QTEST_GUILESS_MAIN(TestStore)
#include "test_store.moc"
