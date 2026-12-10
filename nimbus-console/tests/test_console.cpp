#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QPlainTextEdit>
#include <QtTest>
#include "nimbus/console/MainWindow.hpp"
#include "nimbus/console/ResourceModel.hpp"

class ConsolePreviewTest final : public QObject {
    Q_OBJECT
private slots:
    void overviewStatesAreHonest() {
        nimbus::console::MainWindow window;
        const auto labels = window.findChildren<QLabel*>();
        QString allText;
        for (const auto* label : labels) allText += label->text() + QLatin1Char('\n');
        QVERIFY(allText.contains(QStringLiteral("Session")));
        QVERIFY(!allText.contains(QStringLiteral("F12 · Console complète")));
        QCOMPARE(window.findChild<QTableWidget*>(QStringLiteral("auditTable"))->rowCount(), 0);
        QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("refreshButton"))->isEnabled());
        QVERIFY(window.findChild<QPushButton*>(QStringLiteral("createResourceButton")));
        QVERIFY(window.findChild<QPlainTextEdit*>(QStringLiteral("policyEditor")));
    }

    void rejectsInvalidCredentialsWithoutNetworkWork() {
        nimbus::console::MainWindow window;
        auto* connect = window.findChild<QPushButton*>(QStringLiteral("connectButton"));
        auto* message = window.findChild<QLabel*>(QStringLiteral("messageLabel"));
        QVERIFY(connect);
        QVERIFY(message);
        QTest::mouseClick(connect, Qt::LeftButton);
        QVERIFY(message->text().contains(QStringLiteral("secret hexadécimal")));
        QCOMPARE(window.findChild<QTableWidget*>(QStringLiteral("auditTable"))->rowCount(), 0);
    }

    void constructorUsesRequestedPort() {
        nimbus::console::MainWindow window({}, {}, nullptr, 5278);
        QCOMPARE(window.findChild<QLineEdit*>(QStringLiteral("portInput"))->text(), QStringLiteral("5278"));
    }

    void resourceModelFiltersAndTopologyStaysHonest() {
        using namespace nimbus::console;
        ResourceModel model;
        model.setRows({{QStringLiteral("vm-1"), QStringLiteral("web"), QStringLiteral("VM"),
                        QStringLiteral("Present"), QStringLiteral("Ready"), QStringLiteral("tier=front")},
                       {QStringLiteral("vm-2"), QStringLiteral("db"), QStringLiteral("VM"),
                        QStringLiteral("Present"), QStringLiteral("Failed"), QStringLiteral("tier=data")}});
        ResourceFilter filter;
        filter.setSourceModel(&model);
        filter.setStateFilter(QStringLiteral("Failed"));
        QCOMPARE(filter.rowCount(), 1);
        QCOMPARE(filter.index(0, 0).data().toString(), QStringLiteral("db"));
        filter.setStateFilter(QStringLiteral("Tous"));
        filter.setTextFilter(QStringLiteral("tier=front"));
        QCOMPARE(filter.rowCount(), 1);
        QCOMPARE(filter.index(0, 0).data().toString(), QStringLiteral("web"));
        TopologyWidget topology;
        topology.resize(600, 220);
        topology.show();
        QVERIFY(QTest::qWaitForWindowExposed(&topology));
        QImage image(topology.size(), QImage::Format_ARGB32);
        topology.render(&image);
        QVERIFY(!image.isNull());
        topology.setResources({});
        topology.render(&image);
        QVERIFY(!image.isNull());
    }
};

QTEST_MAIN(ConsolePreviewTest)
#include "test_console.moc"
