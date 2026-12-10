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

    void topologyRendersServerNodesLinksAndFlows() {
        using namespace nimbus::console;
        ResourceRow vm;
        vm.id = QStringLiteral("vm-1"); vm.name = QStringLiteral("web");
        vm.kind = QStringLiteral("VirtualMachine"); vm.observed = QStringLiteral("2");
        vm.zone = QStringLiteral("harmattan-a"); vm.host = QStringLiteral("host-1");
        vm.securityGroup = QStringLiteral("sg-1");
        ResourceRow group;
        group.id = QStringLiteral("sg-1"); group.name = QStringLiteral("web-sg");
        group.kind = QStringLiteral("SecurityGroup"); group.observed = QStringLiteral("2");
        group.zone = QStringLiteral("harmattan-a");
        TopologyNode host;
        host.id = QStringLiteral("host-1"); host.label = QStringLiteral("compute-1");
        host.kind = QStringLiteral("Host"); host.zone = QStringLiteral("harmattan-a");
        host.state = 2;
        TopologyLink placement{QStringLiteral("vm-1"), QStringLiteral("host-1"),
                               QStringLiteral("placement"), false};
        TopologyLink attachment{QStringLiteral("vm-1"), QStringLiteral("sg-1"),
                                QStringLiteral("security-group"), false};
        TopologyFlow flow;
        flow.at = 10; flow.resource = QStringLiteral("vm-1"); flow.subject = QStringLiteral("sg-1");
        flow.protocol = QStringLiteral("tcp"); flow.port = 443;
        flow.remote = QStringLiteral("10.99.0.2"); flow.ingress = true; flow.allowed = true;
        TopologyWidget topology;
        topology.resize(800, 420);
        topology.setTopology({vm, group}, {host}, {placement, attachment}, {flow});
        QCOMPARE(topology.nodeLabel(QStringLiteral("host-1")), QStringLiteral("compute-1"));
        QCOMPARE(topology.nodeKind(QStringLiteral("sg-1")), QStringLiteral("SecurityGroup"));
        QCOMPARE(topology.nodeZone(QStringLiteral("vm-1")), QStringLiteral("harmattan-a"));
        QCOMPARE(topology.nodeState(QStringLiteral("host-1")), 2);
        topology.show();
        QVERIFY(QTest::qWaitForWindowExposed(&topology));
        QImage image(topology.size(), QImage::Format_ARGB32);
        topology.render(&image);
        QVERIFY(!image.isNull());
        QTest::keyClick(&topology, Qt::Key_Right);
        QVERIFY(!topology.selectedId().isEmpty());
        topology.setTopology({}, {}, {}, {});
        topology.render(&image);
        QVERIFY(!image.isNull());
    }
};

QTEST_MAIN(ConsolePreviewTest)
#include "test_console.moc"
