#include <QtTest/QTest>
#include <QTemporaryDir>

#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/billing/Metering.hpp"

using namespace nimbus;
using namespace nimbus::contracts;

class TestRealEngine : public QObject {
    Q_OBJECT
private slots:
    void durableIsolationNetworkAndQuota() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ManualSimClock clock(1000);
        SeededIdGenerator ids(400);
        AuthContext a;
        a.tenant = makeId<TenantId>(ids);
        a.actor = makeId<UserId>(ids);
        a.level = AuthenticationLevel::Signed;
        AuthContext b = a;
        b.tenant = makeId<TenantId>(ids);
        core::billing::Meter meter(dir.filePath("meter.sqlite"), clock);
        core::billing::BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        ResourceId machine;
        {
            api::RealCloudEngine engine(dir.filePath("engine.sqlite"), clock, ids,
                                         &billing, &meter, nullptr);
            QVERIFY(engine.seedDemoTenant(a.tenant, "a"));
            QVERIFY(engine.seedDemoTenant(b.tenant, "b"));
            auto first = engine.listResources(a, {});
            QVERIFY(first);
            QCOMPARE(first.value().size(), std::size_t(3));
            QVERIFY(engine.seedDemoTenant(a.tenant, "a"));
            QCOMPARE(engine.listResources(a, {}).value().size(), std::size_t(3));
            ResourceId network;
            for (const auto& row : first.value()) {
                if (row.kind == ResourceKind::Network) network = row.id;
                else machine = row.id;
            }
            QVERIFY(machine.isValid());
            QCOMPARE(engine.getResource(b, machine).code(), ErrorCode::NotFound);
            QCOMPARE(engine.allocateAddress(b, network, machine).code(), ErrorCode::NotFound);
            auto ip = engine.allocateAddress(a, network, machine);
            QVERIFY(ip);
            QCOMPARE(engine.allocateAddress(a, network, machine).value(), ip.value());
            QCOMPARE(engine.configureNetwork(a, network, "10.90.0.0/24").code(), ErrorCode::Conflict);
            ResourceSpec spec;
            spec.kind = ResourceKind::VirtualMachine;
            spec.desired = DesiredState::Running;
            spec.name = "quota";
            spec.image = "v1";
            spec.requested = Capacity{1000, 256, 0};
            Quota quota;
            quota.maxVms = 3;
            billing.setQuota(a.tenant, quota);
            auto created = engine.createResource(a, spec, "one");
            QVERIFY(created);
            QCOMPARE(engine.createResource(a, spec, "one").value(), created.value());
            QCOMPARE(engine.createResource(a, spec, "two").code(), ErrorCode::QuotaExceeded);
            QVERIFY(engine.setDesiredState(a, created.value(), DesiredState::Absent));
            auto replacement = engine.createResource(a, spec, "replacement");
            QVERIFY(replacement);
            QCOMPARE(engine.setDesiredState(a, created.value(), DesiredState::Running).code(),
                     ErrorCode::QuotaExceeded);
            auto absent = engine.getResource(a, created.value());
            QVERIFY(absent);
            QCOMPARE(absent.value().desired, DesiredState::Absent);
            QCOMPARE(absent.value().observed, ObservedState::Absent);
            QVERIFY(!absent.value().host);
            QVERIFY(engine.setDesiredState(a, replacement.value(), DesiredState::Stopped));
            QVERIFY(engine.setDesiredState(a, replacement.value(), DesiredState::Running));
            QVERIFY(engine.setDesiredState(a, network, DesiredState::Present));
            QVERIFY(!engine.getResource(a, network).value().host);
            clock.advance(60000);
            const auto target = engine.getResource(a, replacement.value());
            QVERIFY(target);
            QVERIFY(target.value().host);
            SimulationEvent failure;
            failure.type = "host.failed";
            failure.subject = target.value().host->toString();
            QVERIFY(engine.applySimulationEvent(failure));
            const auto measured = meter.events(a.tenant, 0, clock.now());
            std::int64_t cpu = 0;
            for (const auto& event : measured)
                if (event.resource == replacement.value()) cpu += event.cpuSeconds;
            QCOMPARE(cpu, std::int64_t(60));
            failure.type = "host.recovered";
            QVERIFY(engine.applySimulationEvent(failure));
            clock.advance(2000);
            QVERIFY(engine.tick(a));
            const auto before = meter.events(a.tenant, 0, clock.now());
            QVERIFY(!before.empty());
            QVERIFY(engine.tick(a));
            QCOMPARE(meter.events(a.tenant, 0, clock.now()).size(), before.size());
            SimulationEvent zone;
            zone.type = "zone.failed";
            zone.subject = "harmattan-b"; // the zone's host has no placements
            QVERIFY(engine.applySimulationEvent(zone));
            SimulationEvent load;
            load.type = "load.spike";
            load.subject = makeId<HostId>(ids).toString();
            QCOMPARE(engine.applySimulationEvent(load).code(), ErrorCode::NotFound);
        }
        {
            api::RealCloudEngine engine(dir.filePath("engine.sqlite"), clock, ids,
                                         &billing, &meter, nullptr);
            QVERIFY(engine.getResource(a, machine));
            QVERIFY(engine.getResource(a, machine).value().host.has_value());
            QCOMPARE(engine.getResource(b, machine).code(), ErrorCode::NotFound);
            QVERIFY(engine.seedDemoTenant(a.tenant, "a"));
            QCOMPARE(engine.listResources(a, {}).value().size(), std::size_t(5));
            PlacementRequest request;
            request.tenant = b.tenant;
            request.preferredZone = "harmattan-b";
            request.required = Capacity{1, 1, 1};
            auto unavailable = engine.previewPlacement(b, request);
            QVERIFY(unavailable);
            QVERIFY(!unavailable.value().placed);
            SimulationEvent recovered;
            recovered.type = "zone.recovered";
            recovered.subject = "harmattan-b";
            QVERIFY(engine.applySimulationEvent(recovered));
            auto available = engine.previewPlacement(b, request);
            QVERIFY(available);
            QVERIFY(available.value().placed);
        }
    }

    void realControllerAutoscaleRolloutAndRestart() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ManualSimClock clock(1000);
        SeededIdGenerator ids(1234);
        AuthContext ctx;
        ctx.tenant = makeId<TenantId>(ids);
        ctx.actor = makeId<UserId>(ids);
        ctx.level = AuthenticationLevel::Signed;
        ResourceId deployment;
        core::billing::Meter meter(dir.filePath("meter.sqlite"), clock);
        core::billing::BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        {
            api::RealCloudEngine engine(dir.filePath("engine.sqlite"), clock, ids,
                                         &billing, &meter, nullptr);
            QVERIFY(engine.seedDemoTenant(ctx.tenant, "test"));
            ResourceSpec invalid;
            invalid.kind = ResourceKind::Deployment;
            invalid.desired = DesiredState::Running;
            invalid.name = "invalid";
            invalid.tags = {{"min", "5"}, {"max", "2"}};
            const auto beforeInvalid = engine.listResources(ctx, {}).value().size();
            QCOMPARE(engine.createResource(ctx, invalid, "invalid-deployment").code(),
                     ErrorCode::InvalidArgument);
            QCOMPARE(engine.createResource(ctx, invalid, "invalid-deployment").code(),
                     ErrorCode::InvalidArgument);
            QCOMPARE(engine.listResources(ctx, {}).value().size(), beforeInvalid);
            QVERIFY(engine.tick(ctx));
            Quota quota;
            quota.maxVms = 3;
            billing.setQuota(ctx.tenant, quota);
            f4::DeploymentConfig config;
            config.tenant = ctx.tenant;
            config.name = "deployment";
            config.capacityPerReplica = Capacity{100, 64, 0};
            config.cooldownMs = 0;
            config.creationDelayMs = 1;
            auto created = engine.createDeployment(ctx, config, "deployment");
            QVERIFY(created);
            deployment = created.value();
            QVERIFY(engine.tick(ctx));
            clock.advance(1);
            QVERIFY(engine.tick(ctx));
            auto view = engine.deploymentSnapshot(ctx, deployment);
            QVERIFY(view);
            QCOMPARE(view.value().phase, f4::DeploymentPhase::Converged);
            const auto oldReplica = view.value().replicas.front().id;
            QVERIFY(engine.setReplicaHealth(ctx, deployment, oldReplica, false));
            QVERIFY(engine.tick(ctx)); // replacement must fit at the exact VM quota
            clock.advance(1);
            QVERIFY(engine.tick(ctx));
            view = engine.deploymentSnapshot(ctx, deployment);
            QVERIFY(view);
            QCOMPARE(view.value().phase, f4::DeploymentPhase::Converged);
            QVERIFY(view.value().replicas.front().id != oldReplica);
            quota.maxVms = 10;
            billing.setQuota(ctx.tenant, quota);
            const auto count = engine.listResources(ctx, {}).value().size();
            QVERIFY(engine.tick(ctx));
            QCOMPARE(engine.listResources(ctx, {}).value().size(), count);
            QVERIFY(engine.observeLoad(ctx, deployment, 95));
            QVERIFY(engine.tick(ctx));
            clock.advance(1);
            QVERIFY(engine.tick(ctx));
            QCOMPARE(engine.deploymentSnapshot(ctx, deployment).value().desiredInstances,
                     std::size_t(2));
            QVERIFY(engine.requestRevision(ctx, deployment, "v2"));
            QVERIFY(engine.tick(ctx));
            view = engine.deploymentSnapshot(ctx, deployment);
            QVERIFY(view);
            bool marked = false;
            for (const auto& replica : view.value().replicas) {
                if (replica.revision == "v2") {
                    QVERIFY(engine.setReplicaHealth(ctx, deployment, replica.id, false));
                    marked = true;
                    break;
                }
            }
            QVERIFY(marked);
            clock.advance(1);
            QVERIFY(engine.tick(ctx));
            view = engine.deploymentSnapshot(ctx, deployment);
            QVERIFY(view);
            QCOMPARE(view.value().currentRevision, std::string("v1"));
            QVERIFY(view.value().metrics.rollbacks > 0);
        }
        ManualSimClock restartedClock(0);
        api::RealCloudEngine reopened(dir.filePath("engine.sqlite"), restartedClock, ids,
                                        nullptr, nullptr, nullptr);
        auto restored = reopened.deploymentSnapshot(ctx, deployment);
        QVERIFY2(restored, restored ? "" : restored.error().detail.c_str());
        QCOMPARE(restored.value().currentRevision, std::string("v1"));
        QCOMPARE(restored.value().desiredInstances, std::size_t(2));
        QCOMPARE(restored.value().metrics.rollbacks, std::uint64_t(1));
        const auto count = reopened.listResources(ctx, {}).value().size();
        QVERIFY(reopened.tick(ctx));
        QCOMPARE(reopened.listResources(ctx, {}).value().size(), count);
    }
};

QTEST_GUILESS_MAIN(TestRealEngine)
#include "test_real_engine.moc"
