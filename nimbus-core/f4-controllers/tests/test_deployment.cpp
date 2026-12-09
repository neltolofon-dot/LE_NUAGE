// Nimbus - F4 deployment controller tests: convergence, transitions, repeated
// events, autoscaling, rolling updates and automatic rollback (owner: Steve).
#include <QtTest/QTest>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f4/DeploymentController.hpp"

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

class RecordingSink final : public IEventSink {
public:
    void publish(const SimulationEvent& event) override { events.push_back(event); }
    std::vector<SimulationEvent> events;
};

std::size_t countEvents(const RecordingSink& sink, const std::string& type) {
    std::size_t count = 0;
    for (const SimulationEvent& event : sink.events) {
        if (event.type == type) ++count;
    }
    return count;
}

nimbus::f4::DeploymentConfig configOf(std::size_t desired, std::size_t batch = 1,
                                      std::size_t minInstances = 1,
                                      std::size_t maxInstances = 6) {
    nimbus::f4::DeploymentConfig config;
    config.tenant = makeId<TenantId>(1);
    config.project = makeId<ProjectId>(2);
    config.name = "web";
    config.templateName = "vm-small";
    config.zone = "z1";
    config.revision = "v1";
    config.desiredInstances = desired;
    config.minInstances = minInstances;
    config.maxInstances = maxInstances;
    config.upThresholdPercent = 70;
    config.downThresholdPercent = 30;
    config.cooldownMs = 10000;
    config.creationDelayMs = 1000;
    config.healthTimeoutMs = 5000;
    config.rolloutBatchSize = batch;
    config.capacityPerReplica = Capacity{500, 1000, 10000};
    return config;
}

class Harness {
public:
    explicit Harness(nimbus::f4::DeploymentConfig config)
        : controller(ids, clock, &sink, std::move(config)) {}

    ManualSimClock clock{0};
    SeededIdGenerator ids{1234};
    RecordingSink sink;
    nimbus::f4::DeploymentController controller;
};

/// Creates the initial replicas and lets them become Running.
void converge(Harness& harness) {
    harness.controller.reconcile();
    harness.clock.advance(1000);
    harness.controller.reconcile();
}

}  // namespace
class TestDeployment : public QObject {
    Q_OBJECT

private slots:
    void convergesFromEmpty() {
        Harness harness(configOf(2));
        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{2});

        // Still creating: the second tick must not create duplicates.
        QVERIFY(!harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.replica.created"), std::size_t{2});

        harness.clock.advance(1000);
        QVERIFY(harness.controller.reconcile());
        const auto snapshot = harness.controller.snapshot();
        QCOMPARE(snapshot.phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(snapshot.observed, ObservedState::Running);
        QCOMPARE(snapshot.healthyInstances, std::size_t{2});
        QVERIFY(snapshot.metrics.convergence == 1.0);
        QCOMPARE(countEvents(harness.sink, "deployment.replica.running"), std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.converged"), std::size_t{1});

        std::uint64_t previous = 0;
        for (const SimulationEvent& event : harness.sink.events) {
            QVERIFY(!event.type.empty());
            QVERIFY(!event.subject.empty());
            QVERIFY(event.sequence > previous);
            previous = event.sequence;
        }
    }

    void repeatedTicksAreIdempotentOnceConverged() {
        Harness harness(configOf(2));
        converge(harness);
        const std::size_t eventsBefore = harness.sink.events.size();
        const std::uint64_t creations = harness.controller.snapshot().metrics.creationRequests;

        QVERIFY(!harness.controller.reconcile());
        QVERIFY(!harness.controller.reconcile());
        QCOMPARE(harness.sink.events.size(), eventsBefore);
        QCOMPARE(harness.controller.snapshot().metrics.creationRequests, creations);
        QCOMPARE(harness.controller.replicas().size(), std::size_t{2});
    }

    void lostReplicaIsReplaced() {
        Harness harness(configOf(2));
        converge(harness);
        const ResourceId lost = harness.controller.replicas().front().id;

        harness.controller.markReplicaLost(lost);
        QCOMPARE(harness.controller.replicas().size(), std::size_t{1});
        QCOMPARE(countEvents(harness.sink, "deployment.replica.lost"), std::size_t{1});

        // Repeating the loss of the same replica is a no-op.
        harness.controller.markReplicaLost(lost);
        QCOMPARE(countEvents(harness.sink, "deployment.replica.lost"), std::size_t{1});

        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{2});
        harness.clock.advance(1000);
        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.snapshot().phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(harness.controller.snapshot().healthyInstances, std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.replica.created"), std::size_t{3});
        QCOMPARE(harness.controller.snapshot().metrics.replacements, std::uint64_t{1});
    }

    void unhealthyReplicaIsReplaced() {
        Harness harness(configOf(2));
        converge(harness);
        const ResourceId broken = harness.controller.replicas().front().id;

        harness.controller.markReplicaUnhealthy(broken);
        QCOMPARE(countEvents(harness.sink, "deployment.replica.unhealthy"), std::size_t{1});
        harness.controller.markReplicaUnhealthy(broken);  // repeated: no new event
        QCOMPARE(countEvents(harness.sink, "deployment.replica.unhealthy"), std::size_t{1});
        harness.controller.reconcile();
        QCOMPARE(harness.controller.snapshot().metrics.replacements, std::uint64_t{1});

        harness.clock.advance(1000);
        harness.controller.reconcile();
        const auto snapshot = harness.controller.snapshot();
        QCOMPARE(snapshot.phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(snapshot.healthyInstances, std::size_t{2});
        for (const auto& replica : snapshot.replicas) QVERIFY(replica.id != broken);
    }

    void autoscalingGrowsAndConverges() {
        Harness harness(configOf(1, 1, 1, 4));
        converge(harness);

        harness.controller.observeLoad(85);
        QCOMPARE(countEvents(harness.sink, "deployment.autoscaled"), std::size_t{1});
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});

        harness.clock.advance(1000);
        harness.controller.reconcile();
        harness.clock.advance(1000);
        harness.controller.reconcile();
        const auto snapshot = harness.controller.snapshot();
        QCOMPARE(snapshot.phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(snapshot.replicas.size(), std::size_t{2});
        QCOMPARE(snapshot.metrics.autoscaleEvents, std::uint64_t{1});
    }

    void autoscalingRespectsCooldown() {
        Harness harness(configOf(1, 1, 1, 4));
        converge(harness);
        harness.controller.observeLoad(85);
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});

        harness.controller.observeLoad(95);
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.autoscaled"), std::size_t{1});

        harness.clock.advance(10000);
        harness.controller.observeLoad(95);
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{3});
        QCOMPARE(countEvents(harness.sink, "deployment.autoscaled"), std::size_t{2});
    }

    void autoscalingShrinksDownToMinimum() {
        Harness harness(configOf(3, 1, 2, 6));
        converge(harness);

        harness.controller.observeLoad(10);
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});
        harness.controller.reconcile();
        QCOMPARE(harness.controller.replicas().size(), std::size_t{2});

        harness.clock.advance(10000);
        harness.controller.observeLoad(5);  // already at the floor
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.autoscaled"), std::size_t{1});
    }

    void loadInsideDeadBandChangesNothing() {
        Harness harness(configOf(2, 1, 1, 6));
        converge(harness);
        const std::size_t eventsBefore = harness.sink.events.size();
        for (const int load : {40, 50, 69, 31}) {
            harness.controller.observeLoad(load);
        }
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{2});
        QCOMPARE(harness.sink.events.size(), eventsBefore);
    }

    void manualDesiredCountIsBounded() {
        Harness harness(configOf(2, 1, 1, 4));
        converge(harness);
        QVERIFY(!harness.controller.setDesiredInstances(9).isOk());
        QVERIFY(!harness.controller.setDesiredInstances(0).isOk());
        QVERIFY(harness.controller.setDesiredInstances(3).isOk());
        QCOMPARE(harness.controller.snapshot().desiredInstances, std::size_t{3});
        harness.controller.reconcile();
        QCOMPARE(harness.controller.replicas().size(), std::size_t{3});
    }

    void rolloutProceedsByWaves() {
        Harness harness(configOf(4, 2));
        converge(harness);
        const auto before = harness.controller.snapshot();
        QCOMPARE(before.replicas.size(), std::size_t{4});

        QVERIFY(harness.controller.requestRevision("v2").isOk());
        QVERIFY(harness.controller.reconcile());  // wave 1: two new replicas
        QCOMPARE(harness.controller.replicas().size(), std::size_t{6});
        QCOMPARE(harness.controller.snapshot().rollout.wave, std::size_t{1});

        harness.clock.advance(1000);
        QVERIFY(harness.controller.reconcile());  // wave 1 healthy: two old removed
        QCOMPARE(harness.controller.replicas().size(), std::size_t{4});
        QCOMPARE(harness.controller.snapshot().rollout.replaced, std::size_t{2});
        QCOMPARE(harness.controller.snapshot().currentRevision, std::string("v1"));

        QVERIFY(harness.controller.reconcile());  // wave 2: two new replicas
        harness.clock.advance(1000);
        QVERIFY(harness.controller.reconcile());  // wave 2 healthy: rollout complete

        const auto snapshot = harness.controller.snapshot();
        QCOMPARE(snapshot.currentRevision, std::string("v2"));
        QVERIFY(snapshot.targetRevision.empty());
        QCOMPARE(snapshot.phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(snapshot.replicas.size(), std::size_t{4});
        for (const auto& replica : snapshot.replicas) {
            QCOMPARE(replica.revision, std::string("v2"));
            QCOMPARE(replica.observed, ObservedState::Running);
        }
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.started"), std::size_t{1});
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.wave"), std::size_t{2});
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.completed"), std::size_t{1});
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.failed"), std::size_t{0});
    }

    void rolloutRollsBackOnUnhealthyReplica() {
        Harness harness(configOf(2, 1));
        converge(harness);
        QVERIFY(harness.controller.requestRevision("v2").isOk());

        harness.controller.reconcile();
        QCOMPARE(harness.controller.replicas().size(), std::size_t{3});
        ResourceId fresh;
        for (const auto& replica : harness.controller.replicas()) {
            if (replica.revision == "v2") fresh = replica.id;
        }
        QVERIFY(fresh.isValid());

        harness.clock.advance(1000);
        harness.controller.markReplicaUnhealthy(fresh);
        QVERIFY(harness.controller.reconcile());

        const auto rolledBack = harness.controller.snapshot();
        QCOMPARE(rolledBack.phase, nimbus::f4::DeploymentPhase::RollingBack);
        QCOMPARE(rolledBack.currentRevision, std::string("v1"));
        QVERIFY(rolledBack.targetRevision.empty());
        QCOMPARE(rolledBack.replicas.size(), std::size_t{2});
        for (const auto& replica : rolledBack.replicas) {
            QCOMPARE(replica.revision, std::string("v1"));
        }
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.failed"), std::size_t{1});
        QCOMPARE(countEvents(harness.sink, "deployment.rollback.completed"), std::size_t{1});
        QCOMPARE(rolledBack.metrics.rollbacks, std::uint64_t{1});

        harness.controller.reconcile();
        const auto settled = harness.controller.snapshot();
        QCOMPARE(settled.phase, nimbus::f4::DeploymentPhase::Converged);
        QCOMPARE(settled.healthyInstances, std::size_t{2});
        QCOMPARE(settled.currentRevision, std::string("v1"));
    }

    void lostReplicaDuringRolloutRollsBack() {
        Harness harness(configOf(2, 1));
        converge(harness);
        QVERIFY(harness.controller.requestRevision("v2").isOk());
        harness.controller.reconcile();

        ResourceId fresh;
        for (const auto& replica : harness.controller.replicas()) {
            if (replica.revision == "v2") fresh = replica.id;
        }
        QVERIFY(fresh.isValid());
        harness.controller.markReplicaLost(fresh);

        // The console sees the loss immediately, before any reconciliation.
        const auto afterLoss = harness.controller.snapshot();
        QCOMPARE(afterLoss.observedInstances, std::size_t{2});
        QCOMPARE(afterLoss.healthyInstances, std::size_t{2});
        QCOMPARE(afterLoss.metrics.healthyInstances, std::size_t{2});

        harness.controller.reconcile();

        const auto snapshot = harness.controller.snapshot();
        QCOMPARE(snapshot.currentRevision, std::string("v1"));
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.failed"), std::size_t{1});
        QCOMPARE(snapshot.metrics.rollbacks, std::uint64_t{1});
    }

    void stoppingDuringRolloutAbortsIt() {
        Harness harness(configOf(2, 1));
        converge(harness);
        QVERIFY(harness.controller.requestRevision("v2").isOk());
        harness.controller.reconcile();
        QCOMPARE(harness.controller.replicas().size(), std::size_t{3});

        QVERIFY(harness.controller.setDesiredState(DesiredState::Stopped).isOk());
        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{0});
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.failed"), std::size_t{1});
        QCOMPARE(countEvents(harness.sink, "deployment.rollback.completed"), std::size_t{1});

        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.snapshot().phase, nimbus::f4::DeploymentPhase::Stopped);
        QCOMPARE(harness.controller.replicas().size(), std::size_t{0});
    }

    void revisionRequestsAreValidated() {
        Harness harness(configOf(2, 1));
        converge(harness);
        QVERIFY(!harness.controller.requestRevision("").isOk());
        QVERIFY(!harness.controller.requestRevision("v1").isOk());
        QVERIFY(harness.controller.requestRevision("v2").isOk());
        const auto concurrent = harness.controller.requestRevision("v3");
        QVERIFY(!concurrent.isOk());
        QCOMPARE(concurrent.code(), ErrorCode::Conflict);
        QCOMPARE(countEvents(harness.sink, "deployment.rollout.started"), std::size_t{1});
    }

    void stoppedDeploymentRemovesEveryReplica() {
        Harness harness(configOf(2));
        converge(harness);
        QVERIFY(harness.controller.setDesiredState(DesiredState::Stopped).isOk());
        QVERIFY(harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{0});
        QCOMPARE(harness.controller.snapshot().phase, nimbus::f4::DeploymentPhase::Stopped);

        QVERIFY(!harness.controller.reconcile());
        QCOMPARE(harness.controller.replicas().size(), std::size_t{0});
        QCOMPARE(harness.controller.snapshot().observed, ObservedState::Stopped);

        const auto refused = harness.controller.requestRevision("v2");
        QVERIFY(!refused.isOk());
        QCOMPARE(refused.code(), ErrorCode::PreconditionFailed);
    }

    void snapshotCarriesConsoleMetrics() {
        Harness harness(configOf(2));
        converge(harness);
        const auto snapshot = harness.controller.snapshot();
        QVERIFY(snapshot.id.isValid());
        QCOMPARE(snapshot.name, std::string("web"));
        QCOMPARE(snapshot.zone, std::string("z1"));
        QCOMPARE(snapshot.desired, DesiredState::Running);
        QCOMPARE(snapshot.observed, ObservedState::Running);
        QCOMPARE(snapshot.desiredInstances, std::size_t{2});
        QCOMPARE(snapshot.observedInstances, std::size_t{2});
        QCOMPARE(snapshot.metrics.provisionedCapacity.cpuMilli, std::int64_t{1000});
        QCOMPARE(snapshot.metrics.provisionedCapacity.ramMiB, std::int64_t{2000});
        QVERIFY(snapshot.metrics.reconciliations >= std::uint64_t{2});
        QVERIFY(snapshot.metrics.healthChecks >= std::uint64_t{2});
        QCOMPARE(snapshot.metrics.publishedEvents,
                 static_cast<std::uint64_t>(harness.sink.events.size()));
        QVERIFY(!harness.controller.lastExplanation().empty());
    }
};

QTEST_GUILESS_MAIN(TestDeployment)
#include "test_deployment.moc"
