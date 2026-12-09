// Nimbus - F4 autoscaling policy tests: hysteresis, cooldown and bounds.
#include <QtTest/QTest>

#include <cstddef>
#include <cstdint>

#include "nimbus/f4/Autoscaler.hpp"

namespace {

using namespace nimbus::contracts;

nimbus::f4::AutoscalerPolicy policyOf(std::size_t minReplicas = 1,
                                      std::size_t maxReplicas = 6) {
    nimbus::f4::AutoscalerPolicy policy;
    policy.minReplicas = minReplicas;
    policy.maxReplicas = maxReplicas;
    policy.upThresholdPercent = 70;
    policy.downThresholdPercent = 30;
    policy.cooldownMs = 10000;
    policy.upStep = 1;
    policy.downStep = 1;
    return policy;
}

}  // namespace

class TestAutoscaler : public QObject {
    Q_OBJECT

private slots:
    void scalesUpAboveThreshold() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 2, 0);
        const auto decision = autoscaler.observe(85, 0);
        QVERIFY(decision.changed);
        QCOMPARE(decision.before, std::size_t{2});
        QCOMPARE(decision.after, std::size_t{3});
        QCOMPARE(autoscaler.desired(), std::size_t{3});
        QVERIFY(decision.explanation.find("montée") != std::string::npos);
    }

    void deadBandHoldsSteady() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 3, 0);
        for (const int load : {31, 50, 69}) {
            const auto decision = autoscaler.observe(load, 100000);
            QVERIFY(!decision.changed);
            QVERIFY(decision.explanation.find("bande morte") != std::string::npos);
        }
        QCOMPARE(autoscaler.desired(), std::size_t{3});
    }

    void cooldownBlocksRapidChanges() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 3, 0);
        QVERIFY(autoscaler.observe(90, 0).changed);
        const auto blocked = autoscaler.observe(95, 5000);
        QVERIFY(!blocked.changed);
        QVERIFY(blocked.cooling);
        QCOMPARE(autoscaler.desired(), std::size_t{4});

        const auto allowed = autoscaler.observe(95, 10000);
        QVERIFY(allowed.changed);
        QCOMPARE(autoscaler.desired(), std::size_t{5});
    }

    void cooldownAlsoBlocksScaleDown() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 4, 0);
        QVERIFY(autoscaler.observe(10, 0).changed);
        QCOMPARE(autoscaler.desired(), std::size_t{3});
        QVERIFY(!autoscaler.observe(5, 1000).changed);
        QVERIFY(autoscaler.observe(5, 10000).changed);
        QCOMPARE(autoscaler.desired(), std::size_t{2});
    }

    void boundsStopTheGrowth() {
        nimbus::f4::Autoscaler autoscaler(policyOf(1, 2), 1, 0);
        QVERIFY(autoscaler.observe(99, 0).changed);
        QCOMPARE(autoscaler.desired(), std::size_t{2});
        const auto blocked = autoscaler.observe(99, 20000);
        QVERIFY(!blocked.changed);
        QVERIFY(blocked.explanation.find("plafond") != std::string::npos);
    }

    void boundsStopTheShrinkage() {
        nimbus::f4::Autoscaler autoscaler(policyOf(2, 4), 2, 0);
        const auto blocked = autoscaler.observe(1, 0);
        QVERIFY(!blocked.changed);
        QVERIFY(blocked.explanation.find("plancher") != std::string::npos);
    }

    void invalidLoadIsRejected() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 2, 0);
        for (const int load : {-1, 101}) {
            const auto decision = autoscaler.observe(load, 0);
            QVERIFY(!decision.changed);
            QVERIFY(decision.explanation.find("invalide") != std::string::npos);
        }
    }

    void resetAllowsImmediateAction() {
        nimbus::f4::Autoscaler autoscaler(policyOf(), 3, 0);
        QVERIFY(autoscaler.observe(90, 0).changed);
        QVERIFY(!autoscaler.observe(90, 1000).changed);
        autoscaler.reset(2, 1000);
        QCOMPARE(autoscaler.desired(), std::size_t{2});
        QVERIFY(autoscaler.observe(95, 1000).changed);
        QCOMPARE(autoscaler.desired(), std::size_t{3});
    }

    void invertedBoundsAndZeroStepsAreNormalised() {
        nimbus::f4::AutoscalerPolicy policy = policyOf(5, 2);
        policy.upStep = 0;
        policy.downStep = 0;
        nimbus::f4::Autoscaler autoscaler(policy, 1, 0);
        QCOMPARE(autoscaler.policy().maxReplicas, std::size_t{5});
        QCOMPARE(autoscaler.desired(), std::size_t{5});
        const auto decision = autoscaler.observe(99, 0);
        QVERIFY(!decision.changed);  // already at the plafond
    }
};

QTEST_GUILESS_MAIN(TestAutoscaler)
#include "test_autoscaler.moc"
