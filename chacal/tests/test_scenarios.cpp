#include <QtTest/QTest>

#include <QByteArray>
#include <QJsonDocument>

#include "nimbus/chacal/Scenarios.hpp"

using namespace nimbus::chacal;

class TestChacal : public QObject {
    Q_OBJECT
private slots:
    void scenarioNamesAreStable() {
        const auto names = availableScenarios();
        QVERIFY(names.size() >= 4);
        QVERIFY(std::find(names.begin(), names.end(), "auth") != names.end());
        QVERIFY(std::find(names.begin(), names.end(), "isolation") != names.end());
    }

    void reportIsSanitized() {
        Attempt attempt;
        attempt.scenario = "auth";
        attempt.label = "signature falsifiée";
        attempt.status = 401;
        attempt.requestId = std::string(64, 'a');
        const auto report = reportJson({attempt});
        const auto doc = QJsonDocument::fromJson(report);
        QVERIFY(doc.isArray());
        QVERIFY(report.contains("signature falsifi"));
        QVERIFY(!report.contains("secretHex"));
        QVERIFY(!report.contains("sessionToken"));
    }

    void missingCredentialsRunNothing() {
        Config config;
        QVERIFY(run(config, {"all"}).empty());
    }
};

QTEST_GUILESS_MAIN(TestChacal)
#include "test_scenarios.moc"
