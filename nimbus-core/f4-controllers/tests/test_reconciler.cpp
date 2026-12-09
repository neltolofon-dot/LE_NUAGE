// Nimbus - F4 desired/observed comparison tests (owner: Steve).
#include <QtTest/QTest>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nimbus/contracts/Types.hpp"
#include "nimbus/f4/Reconciler.hpp"

namespace {

using namespace nimbus::contracts;
using namespace nimbus::f4;

template <class Id>
Id makeId(std::uint64_t value) {
    typename Id::Storage storage{};
    for (std::size_t i = 0; i < storage.size() && i < 8; ++i) {
        storage[i] = static_cast<unsigned char>((value >> (8 * i)) & 0xFF);
    }
    return Id(storage);
}

Replica replicaOf(std::uint64_t id, ObservedState observed, bool healthy = true) {
    Replica replica;
    replica.id = makeId<ResourceId>(id);
    replica.revision = "v1";
    replica.observed = observed;
    replica.healthy = healthy;
    return replica;
}

DesiredDeployment desiredOf(std::size_t instances,
                            DesiredState state = DesiredState::Running) {
    DesiredDeployment desired;
    desired.instances = instances;
    desired.state = state;
    desired.revision = "v1";
    return desired;
}

}  // namespace

class TestReconciler : public QObject {
    Q_OBJECT

private slots:
    void emptyDeploymentNeedsEveryInstance() {
        const Drift drift = compareDeployment(desiredOf(3), {});
        QCOMPARE(drift.toCreate, std::size_t{3});
        QVERIFY(drift.toDelete.empty());
        QVERIFY(drift.toReplace.empty());
        QVERIFY(!drift.converged());
        QVERIFY(drift.explanation.find("créer 3") != std::string::npos);
    }

    void convergedDeploymentHasNoDrift() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Running)};
        const Drift drift = compareDeployment(desiredOf(2), replicas);
        QVERIFY(drift.converged());
        QVERIFY(drift.explanation.find("aucun écart") != std::string::npos);
    }

    void provisioningInstancesOccupyTheirSlot() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Creating)};
        const Drift drift = compareDeployment(desiredOf(2), replicas);
        QVERIFY(drift.converged());
    }

    void pendingInstancesOccupyTheirSlot() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Pending),
                                            replicaOf(2, ObservedState::Pending)};
        QVERIFY(compareDeployment(desiredOf(2), replicas).converged());
    }

    void unhealthyInstanceIsReplacedAndCounted() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Running),
                                            replicaOf(3, ObservedState::Running, false)};
        const Drift drift = compareDeployment(desiredOf(3), replicas);
        QCOMPARE(drift.toReplace.size(), std::size_t{1});
        QCOMPARE(drift.toReplace.front(), makeId<ResourceId>(3));
        QCOMPARE(drift.toCreate, std::size_t{1});
        QVERIFY(drift.toDelete.empty());
        QVERIFY(!drift.converged());
    }

    void failedInstanceIsRecreated() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Failed)};
        const Drift drift = compareDeployment(desiredOf(2), replicas);
        QCOMPARE(drift.toCreate, std::size_t{1});
        QVERIFY(drift.toReplace.empty());
    }

    void surplusIsDeletedPreferringProvisioningReplicas() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Running),
                                            replicaOf(3, ObservedState::Creating)};
        const Drift drift = compareDeployment(desiredOf(2), replicas);
        QCOMPARE(drift.toCreate, std::size_t{0});
        QCOMPARE(drift.toDelete.size(), std::size_t{1});
        QCOMPARE(drift.toDelete.front(), makeId<ResourceId>(3));
    }

    void surplusHealthyReplicaIsDeletedDeterministically() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Running),
                                            replicaOf(3, ObservedState::Running)};
        const Drift first = compareDeployment(desiredOf(2), replicas);
        const Drift second = compareDeployment(desiredOf(2), replicas);
        QCOMPARE(first.toDelete.size(), std::size_t{1});
        QCOMPARE(first.toDelete, second.toDelete);
    }

    void stoppedDeploymentDeletesEverything() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running),
                                            replicaOf(2, ObservedState::Creating)};
        const Drift drift = compareDeployment(desiredOf(0, DesiredState::Stopped), replicas);
        QCOMPARE(drift.toDelete.size(), std::size_t{2});
        QCOMPARE(drift.toCreate, std::size_t{0});
        QVERIFY(drift.explanation.find("supprimer") != std::string::npos);
    }

    void stoppedDeploymentAlreadyEmptyIsConverged() {
        const Drift drift = compareDeployment(desiredOf(0, DesiredState::Stopped), {});
        QVERIFY(drift.converged());
        QVERIFY(drift.explanation.find("déjà tout supprimé") != std::string::npos);
    }

    void zeroDesiredRunningDeletesEverything() {
        const std::vector<Replica> replicas{replicaOf(1, ObservedState::Running)};
        const Drift drift = compareDeployment(desiredOf(0), replicas);
        QCOMPARE(drift.toDelete.size(), std::size_t{1});
        QCOMPARE(drift.toCreate, std::size_t{0});
    }

    void explanationAlwaysPresent() {
        QVERIFY(!compareDeployment(desiredOf(0), {}).explanation.empty());
        QVERIFY(!compareDeployment(desiredOf(2), {}).explanation.empty());
        QVERIFY(!compareDeployment(desiredOf(1, DesiredState::Absent), {}).explanation.empty());
    }
};

QTEST_GUILESS_MAIN(TestReconciler)
#include "test_reconciler.moc"
