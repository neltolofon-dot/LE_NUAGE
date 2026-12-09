#include <QtTest/QTest>

#include <string>

#include "nimbus/api/api_version.hpp"

class TestApiSmoke : public QObject {
    Q_OBJECT
private slots:
    void versionIsReported() {
        QVERIFY(!QString::fromStdString(std::string(nimbus::api::version())).isEmpty());
    }
};

QTEST_APPLESS_MAIN(TestApiSmoke)
#include "test_api_smoke.moc"
