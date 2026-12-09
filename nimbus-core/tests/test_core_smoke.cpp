#include <QtTest/QTest>

#include <string>

#include "nimbus/core/core_version.hpp"

class TestCoreSmoke : public QObject {
    Q_OBJECT
private slots:
    void versionIsReported() {
        QVERIFY(!QString::fromStdString(std::string(nimbus::core::version())).isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestCoreSmoke)
#include "test_core_smoke.moc"
