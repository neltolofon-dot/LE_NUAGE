#include <QtTest>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSettings>
#include <QTemporaryDir>
#include <QThread>
#include <QTimer>
#include <QElapsedTimer>
#include <QDir>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QTableWidget>
#include <QTreeView>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>

#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/api/Server.hpp"
#include "nimbus/console/MainWindow.hpp"
#include "nimbus/core/audit/AuditLog.hpp"
#include "nimbus/core/billing/Metering.hpp"
#include "nimbus/core/iam/SecureToken.hpp"
#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"
#include "nimbus/core/secretvault/SecretVault.hpp"

namespace {
using namespace nimbus::contracts;
using namespace nimbus::core;
using namespace nimbus::core::iam;

// All SQLite owners, the server and the authentication timer live and die
// inside this worker event loop. GUI tests never inspect their databases.
struct Services final : QObject {
    QTemporaryDir directory;
    ManualSimClock simulationClock{0};
    ManualSimClock authenticationClock{QDateTime::currentMSecsSinceEpoch()};
    SeededIdGenerator ids{42};
    IamService iam{directory.filePath("iam.sqlite"), authenticationClock};
    audit::AuditLog audit{directory.filePath("audit.sqlite"),
                         QByteArray::fromHex(nimbus::api::randomNonce()), authenticationClock};
    billing::Meter meter{directory.filePath("meter.sqlite"), simulationClock};
    billing::BillingEngine billing{directory.filePath("billing.sqlite"), meter};
    secrets::SecretStore secrets{directory.filePath("secrets.sqlite"),
                                QByteArray::fromHex(nimbus::api::randomNonce()), simulationClock, iam};
    privileges::PrivilegeAnalyzer privileges{iam.store()};
    QByteArray credential = QByteArray::fromHex(nimbus::api::randomNonce());
    TenantId tenant;
    UserId user;
    std::unique_ptr<nimbus::api::RealCloudEngine> engine;
    std::unique_ptr<nimbus::api::Server> server;
    QTimer authenticationTimer;

    Services() {
        if (!directory.isValid())
            throw std::runtime_error("workflow temporary directory unavailable");
        tenant = iam.bootstrapTenant("alpha").value();
        user = iam.bootstrapUser(tenant, "workflow-operator", "fictional-password").value();
        const QJsonObject statement{
            {"effect", "Allow"},
            {"actions", QJsonArray{"nimbus:resource:*", "nimbus:iam:*",
                                  "nimbus:billing:*", "nimbus:audit:*", "nimbus:secret:*",
                                  "nimbus:simulation:inject", "nimbus:platform:read"}},
            {"resources", QJsonArray{QString::fromStdString(
                "nimbus:tenant/" + tenant.toString() + "/*")}}};
        const QJsonObject policy{
            {"version", "2026-10-01"}, {"name", "workflow-explicit-namespaces"},
            {"statements", QJsonArray{statement}},
            {"attachedUsers", QJsonArray{QString::fromStdString(user.toString())}}};
        if (!iam.bootstrapPolicy(tenant, QJsonDocument(policy).toJson(QJsonDocument::Compact)))
            throw std::runtime_error("workflow bootstrap policy failed");
        Quota quota;
        quota.maxVms = 100;
        quota.maxNetworks = 100;
        quota.maxCpuMilli = 100000;
        quota.maxRamMiB = 100000;
        quota.maxStorageMiB = 1000000;
        billing.setQuota(tenant, quota);
        iam.sealBootstrap();
        secrets.setAuditSink(&audit);
        engine = std::make_unique<nimbus::api::RealCloudEngine>(
            directory.filePath("engine.sqlite"), simulationClock, ids, &billing, &meter, &audit);
        if (!engine->seedDemoTenant(tenant, "alpha"))
            throw std::runtime_error("workflow real engine seed failed");
        server = std::make_unique<nimbus::api::Server>(
            iam, authenticationClock, engine.get(), &audit, directory.filePath("api.sqlite"),
            std::map<QByteArray, nimbus::api::Credential>{{"workflow", {user, credential}}});
        if (!server->setApplicationServices({&secrets, &privileges, &billing, user})
            || !server->listen())
            throw std::runtime_error("workflow real TCP server failed");
        QObject::connect(&authenticationTimer, &QTimer::timeout, this, [this] {
            authenticationClock.set(QDateTime::currentMSecsSinceEpoch());
        });
        authenticationTimer.start(100);
    }
};

struct ServiceWorker final : QThread {
    std::promise<Services*> ready;
    void run() override {
        try {
            Services services;
            ready.set_value(&services);
            exec();
        } catch (...) {
            ready.set_exception(std::current_exception());
        }
    }
    ~ServiceWorker() override { quit(); wait(); }
};

struct Fixture {
    ServiceWorker worker;
    quint16 port = 0;
    QByteArray secretHex;
    Fixture() {
        auto ready = worker.ready.get_future();
        worker.start();
        auto* services = ready.get();
        QMetaObject::invokeMethod(services, [&] {
            port = services->server->port();
            secretHex = services->credential.toHex();
        }, Qt::BlockingQueuedConnection);
    }
};
} // namespace

class ConsoleWorkflowsTest final : public QObject {
    Q_OBJECT
    QTemporaryDir settingsDirectory;
    QString previousOrganization;
    QString previousApplication;
private slots:
    void initTestCase() {
        QVERIFY(settingsDirectory.isValid());
        previousOrganization = QCoreApplication::organizationName();
        previousApplication = QCoreApplication::applicationName();
        QCoreApplication::setOrganizationName(QStringLiteral("NimbusWorkflowTests"));
        QCoreApplication::setApplicationName(QStringLiteral("IsolatedConsole"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory.path());
        QSettings::setPath(QSettings::IniFormat, QSettings::SystemScope, settingsDirectory.path());
        QVERIFY(QDir().mkpath(QStringLiteral("/tmp/opencode/f12-captures")));
    }
    void cleanupTestCase() {
        QCoreApplication::setOrganizationName(previousOrganization);
        QCoreApplication::setApplicationName(previousApplication);
    }
    void loginAndDashboard() {
        Fixture f;
        nimbus::console::MainWindow window({}, f.secretHex, nullptr, f.port);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* port = window.findChild<QLineEdit*>(QStringLiteral("portInput"));
        auto* key = window.findChild<QLineEdit*>(QStringLiteral("keyInput"));
        auto* secret = window.findChild<QLineEdit*>(QStringLiteral("secretInput"));
        auto* connect = window.findChild<QPushButton*>(QStringLiteral("connectButton"));
        auto* connection = window.findChild<QLabel*>(QStringLiteral("connectionLabel"));
        QVERIFY(port && key && secret && connect && connection);
        port->setText(QString::number(f.port));
        key->setText(QStringLiteral("workflow"));
        secret->setText(QString::fromLatin1(f.secretHex));
        QTest::mouseClick(connect, Qt::LeftButton);
        QVERIFY(waitFor([&] { return connection->text().contains(QStringLiteral("active")); }, 8000));
        QVERIFY(secret->text().isEmpty()); // the signing secret is never kept visible
        QVERIFY(waitFor([&] {
            const auto* message = window.findChild<QLabel*>(QStringLiteral("messageLabel"));
            return message && message->text().contains(QStringLiteral("vénement"));
        }, 12000));
        auto* dashboard = window.findChild<QPushButton*>(QStringLiteral("dashboardButton"));
        auto* summary = window.findChild<QLabel*>(QStringLiteral("dashboardSummary"));
        QVERIFY(dashboard && summary);
        QTest::mouseClick(dashboard, Qt::LeftButton);
        QVERIFY(waitFor([&] { return summary->text().contains(QStringLiteral("Portée")); }, 12000));
        QVERIFY2(summary->text().contains(QStringLiteral("platform")),
                 qPrintable(summary->text()));
        capture(&window, QStringLiteral("dashboard"));
    }

    void resourcesAndAudit() {
        Fixture f;
        nimbus::console::MainWindow window({}, f.secretHex, nullptr, f.port);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        login(&window, f.port, f.secretHex);
        auto* view = window.findChild<QTreeView*>(QStringLiteral("resourceView"));
        auto* audit = window.findChild<QTableWidget*>(QStringLiteral("auditTable"));
        auto* filter = window.findChild<QLineEdit*>(QStringLiteral("resourceFilter"));
        auto* topology = window.findChild<nimbus::console::TopologyWidget*>(QStringLiteral("topologyView"));
        QVERIFY(view && audit && filter && topology);
        QVERIFY(waitFor([&] { return view->model()->rowCount() > 0; }, 8000));
        QVERIFY(waitFor([&] { return audit->rowCount() > 0; }, 8000));
        filter->setText(QStringLiteral("vm-demo"));
        QVERIFY(view->model()->rowCount() <= 2);
        filter->clear();
        capture(&window, QStringLiteral("resources"));
    }

    void policyEditorAndActions() {
        Fixture f;
        nimbus::console::MainWindow window({}, f.secretHex, nullptr, f.port);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        login(&window, f.port, f.secretHex);
        auto* editor = window.findChild<QPlainTextEdit*>(QStringLiteral("policyEditor"));
        auto* status = window.findChild<QLabel*>(QStringLiteral("policyStatus"));
        QVERIFY(editor && status);
        editor->setPlainText(QStringLiteral("{ invalid"));
        QVERIFY(waitFor([&] { return status->text().contains(QStringLiteral("invalide")); }, 3000));
        editor->setPlainText(QStringLiteral("{}"));
        QVERIFY(waitFor([&] { return status->text().contains(QStringLiteral("valide")); }, 3000));
        const auto buttons = window.findChildren<QPushButton*>();
        QPushButton* policies = nullptr;
        QPushButton* identities = nullptr;
        for (auto* button : buttons) {
            if (button->text() == QStringLiteral("Lister les politiques")) policies = button;
            if (button->text() == QStringLiteral("Lister les identités")) identities = button;
        }
        QVERIFY(policies && identities);
        QTest::mouseClick(policies, Qt::LeftButton);
        QVERIFY(waitFor([&] {
            return !window.findChild<QLabel*>(QStringLiteral("messageLabel"))->text()
                .contains(QStringLiteral("Refusée"));
        }, 8000));
        QTest::mouseClick(identities, Qt::LeftButton);
        QVERIFY(waitFor([&] {
            return window.findChild<QLabel*>(QStringLiteral("messageLabel"))->text()
                .contains(QStringLiteral("requête")) == false;
        }, 8000));
        capture(&window, QStringLiteral("policies"));
    }

private:
    static bool waitFor(const std::function<bool()>& predicate, int milliseconds) {
        QElapsedTimer timer; timer.start();
        while (!predicate() && timer.elapsed() < milliseconds) QTest::qWait(40);
        return predicate();
    }
    static void login(nimbus::console::MainWindow* window, quint16 port, const QByteArray& secretHex) {
        window->findChild<QLineEdit*>(QStringLiteral("portInput"))->setText(QString::number(port));
        window->findChild<QLineEdit*>(QStringLiteral("keyInput"))->setText(QStringLiteral("workflow"));
        window->findChild<QLineEdit*>(QStringLiteral("secretInput"))->setText(
            QString::fromLatin1(secretHex));
        QTest::mouseClick(window->findChild<QPushButton*>(QStringLiteral("connectButton")), Qt::LeftButton);
        auto* connection = window->findChild<QLabel*>(QStringLiteral("connectionLabel"));
        QVERIFY(waitFor([&] { return connection->text().contains(QStringLiteral("active")); }, 8000));
    }
    static void capture(QWidget* window, const QString& name) {
        const QSize sizes[] = {{1280,720},{1366,768},{1920,1080}};
        for (const auto& size : sizes) {
            window->resize(size);
            QTest::qWait(120);
            const QString path = QStringLiteral("/tmp/opencode/f12-captures/%1-%2x%3.png")
                .arg(name).arg(size.width()).arg(size.height());
            QVERIFY2(window->grab().save(path), qPrintable(path));
        }
        window->resize(1120, 760);
    }
};

QTEST_MAIN(ConsoleWorkflowsTest)
#include "test_workflows.moc"
