#include <QtTest/QTest>
#include <QTemporaryDir>
#include <QSqlQuery>

#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/core/billing/Metering.hpp"

using namespace nimbus;
using namespace nimbus::contracts;

class TestControllerRestart : public QObject {
    Q_OBJECT
private:
    static void same(const f4::DeploymentSnapshot& a, const f4::DeploymentSnapshot& b) {
        QCOMPARE(a.id, b.id);
        QCOMPARE(a.tenant, b.tenant);
        QCOMPARE(a.phase, b.phase);
        QCOMPARE(a.currentRevision, b.currentRevision);
        QCOMPARE(a.targetRevision, b.targetRevision);
        QCOMPARE(a.desiredInstances, b.desiredInstances);
        QCOMPARE(a.metrics.reconciliations, b.metrics.reconciliations);
        QCOMPARE(a.metrics.healthChecks, b.metrics.healthChecks);
        QCOMPARE(a.metrics.creationRequests, b.metrics.creationRequests);
        QCOMPARE(a.metrics.deletions, b.metrics.deletions);
        QCOMPARE(a.metrics.replacements, b.metrics.replacements);
        QCOMPARE(a.metrics.autoscaleEvents, b.metrics.autoscaleEvents);
        QCOMPARE(a.metrics.rolloutEvents, b.metrics.rolloutEvents);
        QCOMPARE(a.metrics.rollbacks, b.metrics.rollbacks);
        QCOMPARE(a.metrics.lastChangeAt, b.metrics.lastChangeAt);
        QCOMPARE(a.rollout.wave, b.rollout.wave);
        QCOMPARE(a.rollout.replaced, b.rollout.replaced);
        QCOMPARE(a.replicas.size(), b.replicas.size());
        for (std::size_t i = 0; i < a.replicas.size(); ++i) {
            QCOMPARE(a.replicas[i].id, b.replicas[i].id);
            QCOMPARE(a.replicas[i].revision, b.replicas[i].revision);
            QCOMPARE(a.replicas[i].healthy, b.replicas[i].healthy);
            QCOMPARE(a.replicas[i].observed, b.replicas[i].observed);
            QCOMPARE(a.replicas[i].createdAt, b.replicas[i].createdAt);
            QCOMPARE(a.replicas[i].readyAt, b.replicas[i].readyAt);
        }
    }

private slots:
    void exactReplayAcrossEveryBoundary() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        SeededIdGenerator ids(8891);
        AuthContext ctx;
        ctx.tenant = makeId<TenantId>(ids);
        ctx.actor = makeId<UserId>(ids);
        ctx.level = AuthenticationLevel::Signed;
        auto clock = std::make_unique<ManualSimClock>(1000);
        core::billing::Meter meter(dir.filePath("meter.sqlite"), *clock);
        core::billing::BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        auto engine = std::make_unique<api::RealCloudEngine>(
            dir.filePath("engine.sqlite"), *clock, ids, &billing, &meter, nullptr);
        QVERIFY(engine->seedDemoTenant(ctx.tenant, "restart"));
        f4::DeploymentConfig config;
        config.tenant = ctx.tenant;
        config.name = "replay";
        config.capacityPerReplica = Capacity{100, 64, 0};
        config.cooldownMs = 10000;
        config.creationDelayMs = 100;
        config.desiredInstances = 2;
        auto created = engine->createDeployment(ctx, config, "replay");
        QVERIFY(created);
        const auto deployment = created.value();
        // The meter keeps the original clock reference alive. Each engine
        // restart nevertheless receives a genuinely new clock initially at zero.
        std::vector<std::unique_ptr<ManualSimClock>> clocks;
        auto reopen = [&]() {
            const auto before = engine->deploymentSnapshot(ctx, deployment);
            QVERIFY(before);
            const auto resources = engine->listResources(ctx, {}).value().size();
            const auto events = meter.events(ctx.tenant, 0, clock->now()).size();
            const auto at = clock->now();
            engine.reset();
            clocks.push_back(std::move(clock));
            clock = std::make_unique<ManualSimClock>(0);
            engine = std::make_unique<api::RealCloudEngine>(
                dir.filePath("engine.sqlite"), *clock, ids, &billing, &meter, nullptr);
            const auto after = engine->deploymentSnapshot(ctx, deployment);
            QVERIFY2(after, after ? "" : after.error().detail.c_str());
            same(before.value(), after.value());
            QVERIFY(clock->now() >= at);
            QCOMPARE(engine->listResources(ctx, {}).value().size(), resources);
            QCOMPARE(meter.events(ctx.tenant, 0, clock->now()).size(), events);
        };
        reopen(); // initial desired input, before first reconcile
        QVERIFY(engine->tick(ctx));
        reopen(); // scaling, replicas Creating
        clock->advance(100);
        QVERIFY(engine->tick(ctx));
        QVERIFY(engine->tick(ctx)); // a no-op still increments counters
        reopen();
        clock->advance(10000);
        QVERIFY(engine->observeLoad(ctx, deployment, 95));
        reopen(); // autoscale input before tick; cooldown is not reset
        const auto scaled = engine->deploymentSnapshot(ctx, deployment).value().desiredInstances;
        QVERIFY(engine->observeLoad(ctx, deployment, 95));
        QCOMPARE(engine->deploymentSnapshot(ctx, deployment).value().desiredInstances, scaled);
        QVERIFY(engine->tick(ctx));
        reopen();
        clock->advance(100);
        QVERIFY(engine->tick(ctx));
        QVERIFY(engine->requestRevision(ctx, deployment, "v2"));
        QVERIFY(engine->tick(ctx));
        reopen(); // new rollout wave Creating
        clock->advance(100);
        QVERIFY(engine->tick(ctx)); // completed wave, before the next
        reopen();
        QVERIFY(engine->tick(ctx)); // next wave
        auto view = engine->deploymentSnapshot(ctx, deployment).value();
        bool marked = false;
        for (const auto& replica : view.replicas)
            if (replica.revision == "v2") {
                QVERIFY(engine->setReplicaHealth(ctx, deployment, replica.id, false));
                marked = true;
                break;
            }
        QVERIFY(marked);
        reopen(); // negative health is a durable input
        clock->advance(100);
        QVERIFY(engine->tick(ctx));
        QVERIFY(engine->deploymentSnapshot(ctx, deployment).value().metrics.rollbacks > 0);
        reopen(); // rollback state and counters
        QVERIFY(engine->tick(ctx));
        clock->advance(100);
        QVERIFY(engine->tick(ctx));
        reopen();
        const auto count = engine->listResources(ctx, {}).value().size();
        QVERIFY(engine->tick(ctx));
        QCOMPARE(engine->listResources(ctx, {}).value().size(), count);
        AuthContext foreign = ctx;
        foreign.tenant = makeId<TenantId>(ids);
        QCOMPARE(engine->deploymentSnapshot(foreign, deployment).code(), ErrorCode::NotFound);
    }

    void quotaPendingProjectionResumesWithoutDuplicate() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        ManualSimClock original(1000);
        SeededIdGenerator ids(665);
        AuthContext ctx;
        ctx.tenant = makeId<TenantId>(ids);
        ctx.actor = makeId<UserId>(ids);
        ctx.level = AuthenticationLevel::Signed;
        core::billing::Meter meter(dir.filePath("meter.sqlite"), original);
        core::billing::BillingEngine billing(dir.filePath("billing.sqlite"), meter);
        ResourceId deployment;
        f4::DeploymentSnapshot before;
        {
            api::RealCloudEngine engine(dir.filePath("engine.sqlite"), original, ids,
                                        &billing, &meter, nullptr);
            QVERIFY(engine.seedDemoTenant(ctx.tenant, "quota"));
            Quota quota;
            quota.maxVms = 3; // demo has two, so only the first child fits
            billing.setQuota(ctx.tenant, quota);
            f4::DeploymentConfig config;
            config.tenant = ctx.tenant;
            config.name = "pending";
            config.desiredInstances = 2;
            config.creationDelayMs = 100;
            config.capacityPerReplica = Capacity{100, 64, 0};
            auto created = engine.createDeployment(ctx, config, "pending");
            QVERIFY(created);
            deployment = created.value();
            QCOMPARE(engine.tick(ctx).code(), ErrorCode::QuotaExceeded);
            before = engine.deploymentSnapshot(ctx, deployment).value();
            QCOMPARE(before.replicas.size(), std::size_t(2));
            QCOMPARE(engine.quotaUsage(ctx).value().vms, std::int64_t(3));
        }
        ManualSimClock restarted(0);
        api::RealCloudEngine engine(dir.filePath("engine.sqlite"), restarted, ids,
                                    &billing, &meter, nullptr);
        auto restored = engine.deploymentSnapshot(ctx, deployment);
        QVERIFY2(restored, restored ? "" : restored.error().detail.c_str());
        same(before, restored.value());
        QCOMPARE(engine.tick(ctx).code(), ErrorCode::QuotaExceeded);
        same(before, engine.deploymentSnapshot(ctx, deployment).value());
        Quota quota;
        quota.maxVms = 4;
        billing.setQuota(ctx.tenant, quota);
        QVERIFY(engine.tick(ctx));
        QCOMPARE(engine.quotaUsage(ctx).value().vms, std::int64_t(4));
        const auto count = engine.listResources(ctx, {}).value().size();
        restarted.advance(100);
        QVERIFY(engine.tick(ctx));
        QCOMPARE(engine.listResources(ctx, {}).value().size(), count);
        QVERIFY(engine.tick(ctx));
        QCOMPARE(engine.listResources(ctx, {}).value().size(), count);
    }
};

QTEST_GUILESS_MAIN(TestControllerRestart)
#include "test_controller_restart.moc"
