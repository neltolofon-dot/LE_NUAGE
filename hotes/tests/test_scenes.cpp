// Nimbus - hotes scene tests: the four demonstration scenes self-check their
// acceptance criteria on the real engine components (owner: Steve).
#include <QtTest/QTest>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "nimbus/hotes/Scenes.hpp"

namespace {

std::string failureMessage(const nimbus::hotes::SceneReport& report) {
    std::string message;
    for (const auto& check : report.checks) {
        if (check.passed) continue;
        message += "\n- " + check.label;
        if (!check.detail.empty()) message += ": " + check.detail;
    }
    if (message.empty()) message = "aucun détail";
    return message;
}

void requireScenePasses(const nimbus::hotes::SceneReport& report) {
    if (report.checks.empty()) {
        QFAIL("la scène n'a exécuté aucun contrôle");
    }
    if (report.violations() != 0) {
        QFAIL(failureMessage(report).c_str());
    }
}

const std::vector<nimbus::hotes::SceneId> kScenes = {
    nimbus::hotes::SceneId::RegionOpening,
    nimbus::hotes::SceneId::FirstClients,
    nimbus::hotes::SceneId::Failure,
    nimbus::hotes::SceneId::LoadSpike,
};

}  // namespace

class TestScenes : public QObject {
    Q_OBJECT

private slots:
    void regionOpeningPasses() {
        const auto report = nimbus::hotes::runScene(nimbus::hotes::SceneId::RegionOpening,
                                                    20261209ULL);
        requireScenePasses(report);
        QVERIFY(report.checks.size() >= 20U);
        QVERIFY(!report.events.empty());
    }

    void firstClientsPasses() {
        const auto report = nimbus::hotes::runScene(nimbus::hotes::SceneId::FirstClients,
                                                    20261209ULL);
        requireScenePasses(report);
        QVERIFY(report.checks.size() >= 12U);
        QVERIFY(!report.events.empty());
    }

    void failurePasses() {
        const auto report = nimbus::hotes::runScene(nimbus::hotes::SceneId::Failure,
                                                    20261209ULL);
        requireScenePasses(report);
        QVERIFY(report.checks.size() >= 15U);
        QVERIFY(!report.events.empty());
    }

    void loadSpikePasses() {
        const auto report = nimbus::hotes::runScene(nimbus::hotes::SceneId::LoadSpike,
                                                    20261209ULL);
        requireScenePasses(report);
        QVERIFY(report.checks.size() >= 12U);
        QVERIFY(!report.events.empty());
    }

    void sameSeedReplaysIdentically() {
        for (const auto scene : kScenes) {
            const auto first = nimbus::hotes::runScene(scene, 4242ULL);
            const auto second = nimbus::hotes::runScene(scene, 4242ULL);
            requireScenePasses(first);
            requireScenePasses(second);
            QVERIFY2(first.fingerprint() == second.fingerprint(),
                     "deux exécutions de la même graine divergent");
        }
    }

    void chaosScenesDivergeWithAnotherSeed() {
        for (const auto scene : {nimbus::hotes::SceneId::Failure,
                                 nimbus::hotes::SceneId::LoadSpike}) {
            const auto first = nimbus::hotes::runScene(scene, 7ULL);
            const auto second = nimbus::hotes::runScene(scene, 8ULL);
            requireScenePasses(first);
            requireScenePasses(second);
            QVERIFY2(first.fingerprint() != second.fingerprint(),
                     "deux graines différentes produisent le même transcript");
        }
    }

    void sceneParsingIsStable() {
        QVERIFY(nimbus::hotes::sceneFromString("1").value() ==
                nimbus::hotes::SceneId::RegionOpening);
        QVERIFY(nimbus::hotes::sceneFromString("failure").value() ==
                nimbus::hotes::SceneId::Failure);
        QVERIFY(nimbus::hotes::sceneFromString("autoscaling").value() ==
                nimbus::hotes::SceneId::LoadSpike);
        QVERIFY(!nimbus::hotes::sceneFromString("inconnue").has_value());
    }
};

QTEST_GUILESS_MAIN(TestScenes)
#include "test_scenes.moc"
