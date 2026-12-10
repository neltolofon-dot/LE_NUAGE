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
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QPushButton>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QScrollArea>
#include <QScrollBar>
#include <QTableWidget>
#include <QTreeView>
#include <functional>
#include <future>
#include <memory>
#include <stdexcept>

#include "nimbus/api/RealCloudEngine.hpp"
#include "nimbus/api/Server.hpp"
#include "nimbus/console/Components.hpp"
#include "nimbus/console/MainWindow.hpp"
#include "nimbus/console/Pages.hpp"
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
        // Services published these values before fulfilling the ready promise;
        // std::future supplies the happens-before edge for the reads below.
        port = services->server->port();
        secretHex = services->credential.toHex();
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
        QDir captures(QStringLiteral("/tmp/opencode/f12-captures"));
        for (const auto& name : captures.entryList({QStringLiteral("*.png")}, QDir::Files))
            captures.remove(name);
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
        auto* tree = window.findChild<QTreeView*>(QStringLiteral("resourceTree"));
        auto* mode = window.findChild<QComboBox*>(QStringLiteral("resourceViewMode"));
        auto* audit = window.findChild<QTableWidget*>(QStringLiteral("auditTable"));
        auto* filter = window.findChild<QLineEdit*>(QStringLiteral("resourceFilter"));
        auto* topology = window.findChild<nimbus::console::TopologyWidget*>(QStringLiteral("topologyView"));
        QVERIFY(view && tree && mode && audit && filter && topology);
        QVERIFY(waitFor([&] { return view->model()->rowCount() > 0; }, 8000));
        QVERIFY(waitFor([&] { return tree->model()->rowCount() > 0; }, 8000));
        QVERIFY(waitFor([&] { return audit->rowCount() > 0; }, 8000));
        auto* navResources = window.findChild<QPushButton*>(QStringLiteral("navResources"));
        QVERIFY(navResources);
        QTest::mouseClick(navResources, Qt::LeftButton);
        QVERIFY(waitFor([&] { return tree->isVisible(); }, 3000));
        mode->setCurrentIndex(1);
        QVERIFY(waitFor([&] { return view->isVisible() && !tree->isVisible(); }, 3000));
        mode->setCurrentIndex(0);
        QVERIFY(waitFor([&] { return tree->isVisible() && !view->isVisible(); }, 3000));
        filter->setText(QStringLiteral("vm-demo"));
        QVERIFY(view->model()->rowCount() <= 2);
        filter->clear();
        capture(&window, QStringLiteral("resources"));
    }


    void premiumNavigationAndScreens() {
        Fixture f;
        nimbus::console::MainWindow window({}, f.secretHex, nullptr, f.port);
        window.resize(1280, 720);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        captureSizes(&window, QStringLiteral("login"));

        login(&window, f.port, f.secretHex);
        auto* view = window.findChild<QTreeView*>(QStringLiteral("resourceView"));
        QVERIFY(view);
        QVERIFY(waitFor([&] { return view->model()->rowCount() > 0; }, 10000));

        const auto page = [&](const char* name) {
            return static_cast<QWidget*>(window.findChild<QWidget*>(QString::fromLatin1(name)));
        };
        const auto open = [&](const char* navName, const char* pageName) {
            auto* button = window.findChild<QPushButton*>(QString::fromLatin1(navName));
            QVERIFY2(button != nullptr, navName);
            QTest::mouseClick(button, Qt::LeftButton);
            auto* target = page(pageName);
            QVERIFY2(target != nullptr, pageName);
            QVERIFY2(waitFor([&] { return target->isVisible(); }, 3000), pageName);
            QTest::qWait(160);
        };

        open("navOverview", "overviewPage");
        auto* summary = window.findChild<QLabel*>(QStringLiteral("dashboardSummary"));
        QVERIFY(summary);
        QVERIFY(waitFor([&] { return summary->text().contains(QStringLiteral("Portée")); }, 10000));
        captureSizes(&window, QStringLiteral("overview"));

        open("navResources", "resourcesPage");
        auto* filter = window.findChild<QLineEdit*>(QStringLiteral("resourceFilter"));
        QVERIFY(filter);
        QVERIFY(waitFor([&] { return view->model()->rowCount() > 0; }, 8000));
        filter->setText(QStringLiteral("vm-demo"));
        QVERIFY(waitFor([&] { return view->model()->rowCount() <= 2 && view->model()->rowCount() > 0; }, 3000));
        if (view->model()->rowCount() > 0) view->setCurrentIndex(view->model()->index(0, 0));
        QTest::qWait(120);
        captureSizes(&window, QStringLiteral("resources"));

        auto* createResource = window.findChild<QPushButton*>(QStringLiteral("createResourceButton"));
        QVERIFY(createResource);
        QTest::mouseClick(createResource, Qt::LeftButton);
        auto* resourceDialog = window.findChild<QDialog*>(QStringLiteral("createResourceDialog"));
        QVERIFY(resourceDialog && resourceDialog->isVisible());
        captureWidget(resourceDialog, QStringLiteral("dialog-create-resource"));
        resourceDialog->reject();
        filter->clear();

        open("navTopology", "topologyPage");
        QTest::qWait(400);
        captureSizes(&window, QStringLiteral("topology"));

        open("navIdentity", "identityPage");
        auto* users = window.findChild<QTableWidget*>(QStringLiteral("identityUsers"));
        QVERIFY(users);
        QVERIFY(waitFor([&] { return users->rowCount() > 0; }, 10000));
        captureSizes(&window, QStringLiteral("identity"));

        open("navSecurity", "securityPage");
        auto* audit = window.findChild<QTableWidget*>(QStringLiteral("auditTable"));
        QVERIFY(audit);
        QVERIFY(waitFor([&] { return audit->rowCount() > 0; }, 10000));
        captureSizes(&window, QStringLiteral("security"));

        open("navSecrets", "secretsPage");
        auto* secrets = window.findChild<QTableWidget*>(QStringLiteral("secretsTable"));
        auto* createSecret = window.findChild<QPushButton*>(QStringLiteral("createSecretButton"));
        QVERIFY(secrets && createSecret);
        QVERIFY(waitFor([&] {
            auto* message = window.findChild<QLabel*>(QStringLiteral("messageLabel"));
            return message && message->text().contains(QStringLiteral("secret(s) listé(s)"));
        }, 8000));
        QTest::mouseClick(createSecret, Qt::LeftButton);
        auto* secretDialog = window.findChild<QDialog*>(QStringLiteral("createSecretDialog"));
        QVERIFY(secretDialog && secretDialog->isVisible());
        auto* secretName = secretDialog->findChild<QLineEdit*>(QStringLiteral("secretName"));
        auto* secretValue = secretDialog->findChild<QLineEdit*>(QStringLiteral("secretValue"));
        QVERIFY(secretName && secretValue);
        secretName->setText(QStringLiteral("demo-registry-token"));
        secretValue->setText(QStringLiteral("fictional-demo-value-not-a-secret"));
        captureWidget(secretDialog, QStringLiteral("dialog-create-secret"));
        QPushButton* submitSecret = nullptr;
        for (auto* button : secretDialog->findChildren<QPushButton*>())
            if (button->text() == QStringLiteral("Créer le secret")) submitSecret = button;
        QVERIFY(submitSecret);
        QTest::mouseClick(submitSecret, Qt::LeftButton);
        QVERIFY(waitFor([&] { return secrets->rowCount() > 0; }, 10000));
        secrets->selectRow(0);
        QTest::qWait(160);
        captureSizes(&window, QStringLiteral("secrets"));

        open("navBilling", "billingPage");
        auto* total = window.findChild<QLabel*>(QStringLiteral("invoiceTotal"));
        auto* quota = window.findChild<QLabel*>(QStringLiteral("quotaCpuValue"));
        QVERIFY(total && quota);
        QVERIFY(waitFor([&] { return total->text() != QStringLiteral("—") && quota->text() != QStringLiteral("—"); }, 12000));
        captureSizes(&window, QStringLiteral("billing"));

        open("navLab", "labPage");
        auto* timeline = window.findChild<QListWidget*>(QStringLiteral("labTimeline"));
        QVERIFY(timeline);
        QVERIFY(waitFor([&] { return timeline->count() > 0; }, 10000));
        captureSizes(&window, QStringLiteral("lab"));

        open("navSettings", "settingsPage");
        auto* sessionState = window.findChild<QLabel*>(QStringLiteral("sessionState"));
        QVERIFY(sessionState && sessionState->text().contains(QStringLiteral("Active")));
        captureSizes(&window, QStringLiteral("settings"));

        auto* sidebar = window.findChild<nimbus::console::Sidebar*>();
        auto* collapse = window.findChild<QPushButton*>(QStringLiteral("collapseButton"));
        QVERIFY(sidebar && collapse);
        window.resize(1366, 768);
        QTest::qWait(120);
        QTest::mouseClick(collapse, Qt::LeftButton);
        QVERIFY(waitFor([&] { return sidebar->isCollapsed() && sidebar->width() == 84; }, 2000));
        QTest::mouseClick(collapse, Qt::LeftButton);
        QVERIFY(waitFor([&] { return !sidebar->isCollapsed() && sidebar->width() == 248; }, 2000));

        window.activateWindow();
        QTest::qWait(80);
        QTest::keyClick(&window, Qt::Key_3, Qt::ControlModifier);
        auto* topologyPage = page("topologyPage");
        QVERIFY(topologyPage);
        QVERIFY(waitFor([&] { return topologyPage->isVisible(); }, 2000));
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        auto* search = window.findChild<QLineEdit*>(QStringLiteral("globalSearch"));
        QVERIFY(search);
        QVERIFY(waitFor([&] { return search->hasFocus(); }, 2000));

        bool confirmOpened = false;
        QTimer::singleShot(80, [&confirmOpened] {
            if (auto* dialog = QApplication::activeModalWidget()) {
                confirmOpened = true;
                QMetaObject::invokeMethod(dialog, "reject", Qt::QueuedConnection);
            }
        });
        QVERIFY(!nimbus::console::ConfirmDialog::ask(&window, QStringLiteral("Confirmation"),
                                                     QStringLiteral("Test sans écriture."),
                                                     QStringLiteral("Continuer")));
        QVERIFY(confirmOpened);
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
        auto* navIdentity = window.findChild<QPushButton*>(QStringLiteral("navIdentity"));
        QVERIFY(navIdentity);
        QTest::mouseClick(navIdentity, Qt::LeftButton);
        QVERIFY(waitFor([&] {
            auto* page = window.findChild<QWidget*>(QStringLiteral("identityPage"));
            return page && page->isVisible();
        }, 3000));
        QJsonObject skeletonStatement{{QStringLiteral("effect"), QStringLiteral("Allow")},
            {QStringLiteral("actions"), QJsonArray{QStringLiteral("nimbus:resource:read")}},
            {QStringLiteral("resources"), QJsonArray{QStringLiteral("nimbus:tenant/*")}}};
        QJsonObject skeleton{{QStringLiteral("name"), QStringLiteral("structured-rule")},
            {QStringLiteral("statements"), QJsonArray{skeletonStatement}}};
        editor->setPlainText(QString::fromUtf8(QJsonDocument(skeleton).toJson(QJsonDocument::Indented)));
        auto* effect = window.findChild<QComboBox*>(QStringLiteral("ruleEffect"));
        auto* action = window.findChild<QComboBox*>(QStringLiteral("ruleAction"));
        auto* resource = window.findChild<QLineEdit*>(QStringLiteral("ruleResources"));
        auto* conditionKind = window.findChild<QComboBox*>(QStringLiteral("ruleConditionKind"));
        auto* conditionKey = window.findChild<QLineEdit*>(QStringLiteral("ruleConditionKey"));
        auto* conditionValue = window.findChild<QLineEdit*>(QStringLiteral("ruleConditionValue"));
        auto* insertRule = window.findChild<QPushButton*>(QStringLiteral("insertRuleButton"));
        QVERIFY(effect && action && resource && conditionKind && conditionKey && conditionValue && insertRule);
        effect->setCurrentText(QStringLiteral("Deny"));
        action->setCurrentText(QStringLiteral("nimbus:vm:stop"));
        resource->setText(QStringLiteral("nimbus:tenant/*"));
        conditionKind->setCurrentIndex(3);
        conditionKey->setText(QStringLiteral("tier"));
        conditionValue->setText(QStringLiteral("front"));
        insertRule->click();
        QVERIFY2(status->text().contains(QStringLiteral("insérée")),
                 qPrintable(status->text() + QStringLiteral(" | ") + editor->toPlainText()));
        const auto inserted = QJsonDocument::fromJson(editor->toPlainText().toUtf8()).object();
        const auto statements = inserted.value(QStringLiteral("statements")).toArray();
        QCOMPARE(statements.size(), qsizetype{2});
        QCOMPARE(statements.at(0).toObject().value(QStringLiteral("effect")).toString(),
                 QStringLiteral("Allow"));
        const auto rule = statements.at(1).toObject();
        QCOMPARE(rule.value(QStringLiteral("effect")).toString(), QStringLiteral("Deny"));
        QCOMPARE(rule.value(QStringLiteral("actions")).toArray().at(0).toString(),
                 QStringLiteral("nimbus:vm:stop"));
        const auto conditions = rule.value(QStringLiteral("conditions")).toArray();
        QCOMPARE(conditions.size(), qsizetype{1});
        QCOMPARE(conditions.at(0).toObject().value(QStringLiteral("kind")).toString(),
                 QStringLiteral("resourceTag"));
        QCOMPARE(conditions.at(0).toObject().value(QStringLiteral("key")).toString(),
                 QStringLiteral("tier"));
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

    void laboratoryDemonstrationRunner() {
        QVERIFY(QDir().mkpath(QStringLiteral("/tmp/opencode/final-captures")));
        nimbus::console::LabPage page({});
        page.resize(1280, 900);
        page.show();
        auto* scene = page.findChild<QComboBox*>(QStringLiteral("demoScene"));
        auto* seed = page.findChild<QLineEdit*>(QStringLiteral("demoSeed"));
        auto* flavor = page.findChild<QLineEdit*>(QStringLiteral("demoFlavor"));
        auto* faultHost = page.findChild<QLineEdit*>(QStringLiteral("demoFaultHost"));
        auto* run = page.findChild<QPushButton*>(QStringLiteral("demoRunButton"));
        auto* status = page.findChild<QLabel*>(QStringLiteral("demoStatus"));
        auto* evidence = page.findChild<QListWidget*>(QStringLiteral("demoEvidence"));
        auto* demonstration = page.findChild<QWidget*>(QStringLiteral("demonstrationCard"));
        QVERIFY(scene && seed && flavor && faultHost && run && status && evidence && demonstration);
        scene->setCurrentIndex(1);
        seed->setText(QStringLiteral("20261209"));
        QTest::mouseClick(run, Qt::LeftButton);
        QVERIFY(waitFor([&] { return run->isEnabled(); }, 60000));
        QVERIFY(status->text().startsWith(QStringLiteral("Réussite")));
        QVERIFY(status->text().contains(QStringLiteral("scène 1")));
        bool sawStatefulNetworkProof = false;
        for (int index = 0; index < evidence->count(); ++index)
            sawStatefulNetworkProof = sawStatefulNetworkProof
                || evidence->item(index)->text().contains(
                    QStringLiteral("attached VM stateful reply"));
        QVERIFY(sawStatefulNetworkProof);
        QVERIFY(demonstration->grab().save(QStringLiteral("/tmp/opencode/final-captures/laboratory-demo.png")));

        scene->setCurrentIndex(2);
        flavor->setText(QStringLiteral("jury-100m-128MiB"));
        QTest::mouseClick(run, Qt::LeftButton);
        QVERIFY(waitFor([&] { return run->isEnabled(); }, 60000));
        QVERIFY2(status->text().startsWith(QStringLiteral("Réussite")), qPrintable(status->text()));
        bool sawJuryFlavor = false;
        for (int index = 0; index < evidence->count(); ++index)
            sawJuryFlavor = sawJuryFlavor
                || evidence->item(index)->text().contains(QStringLiteral("jury-100m-128MiB"));
        QVERIFY(sawJuryFlavor);

        seed->setText(QStringLiteral("18446744073709551616"));
        QTest::mouseClick(run, Qt::LeftButton);
        QVERIFY(status->text().contains(QStringLiteral("graine entière valide")));
    }

    void laboratoryCanCloseDuringRun() {
        auto* page = new nimbus::console::LabPage({});
        auto* run = page->findChild<QPushButton*>(QStringLiteral("demoRunButton"));
        QVERIFY(run);
        page->findChild<QComboBox*>(QStringLiteral("demoScene"))->setCurrentIndex(0);
        QElapsedTimer elapsed;
        elapsed.start();
        QTest::mouseClick(run, Qt::LeftButton);
        QVERIFY(elapsed.elapsed() < 500);
        delete page;
        nimbus::console::LabPage::waitForDemonstrations();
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

    static void captureSizes(QWidget* window, const QString& name) {
        const QSize sizes[] = {{1280,720},{1366,768},{1920,1080}};
        for (const auto& size : sizes) {
            window->resize(size);
            QTest::qWait(280);
            for (auto* scroll : window->findChildren<QScrollArea*>()) {
                if (!scroll->isVisible() || scroll->widget() == nullptr) continue;
                QVERIFY2(scroll->widget()->minimumSizeHint().width() <= scroll->viewport()->width() + 1,
                         qPrintable(QStringLiteral("%1: contenu trop large (%2 > %3)")
                                        .arg(name)
                                        .arg(scroll->widget()->minimumSizeHint().width())
                                        .arg(scroll->viewport()->width())));
            }
            const QString path = QStringLiteral("/tmp/opencode/f12-captures/%1-%2x%3.png")
                .arg(name).arg(size.width()).arg(size.height());
            QVERIFY2(window->grab().save(path), qPrintable(path));
        }
    }
    static void captureWidget(QWidget* widget, const QString& name) {
        const QString path = QStringLiteral("/tmp/opencode/f12-captures/%1.png").arg(name);
        QVERIFY2(widget->grab().save(path), qPrintable(path));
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
