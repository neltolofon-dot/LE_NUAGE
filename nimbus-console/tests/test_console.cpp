#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QtTest>
#include "nimbus/console/MainWindow.hpp"

class ConsolePreviewTest final : public QObject {
    Q_OBJECT
private slots:
    void overviewStatesAreHonest() {
        nimbus::console::MainWindow window;
        const auto labels = window.findChildren<QLabel*>();
        bool f9Pending = false;
        bool f12Pending = false;
        QString allText;
        for (const auto* label : labels) allText += label->text() + QLatin1Char('\n');
        f9Pending = allText.contains(QStringLiteral("F9 · Journal d’audit")) &&
            allText.contains(QStringLiteral("intégration"));
        f12Pending = allText.contains(QStringLiteral("F12 · Console complète")) &&
            allText.contains(QStringLiteral("À réaliser"));
        QVERIFY(f9Pending);
        QVERIFY(f12Pending);
        QCOMPARE(window.findChild<QTableWidget*>(QStringLiteral("auditTable"))->rowCount(), 0);
        QVERIFY(!window.findChild<QPushButton*>(QStringLiteral("refreshButton"))->isEnabled());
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
};

QTEST_MAIN(ConsolePreviewTest)
#include "test_console.moc"
