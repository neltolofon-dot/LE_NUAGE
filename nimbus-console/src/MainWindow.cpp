#include "nimbus/console/MainWindow.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"
#include "nimbus/console/Theme.hpp"

#include "nimbus/api/Protocol.hpp"
#include "nimbus/api/Server.hpp"

#include <QApplication>
#include <QDateTime>
#include <QFrame>
#include <QGraphicsOpacityEffect>
#include <QHBoxLayout>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QShortcut>
#include <QStackedWidget>
#include <QThread>
#include <QTimer>
#include <QVBoxLayout>
#include <QWidget>

void nimbusInitializeResources() {
    Q_INIT_RESOURCE(resources);
}

namespace nimbus::console {
namespace {

QString endpointError(nimbus::contracts::ErrorCode code) {
    using nimbus::contracts::ErrorCode;
    switch (code) {
    case ErrorCode::Unauthenticated:
        return QStringLiteral("Identifiants refusés. Vérifiez la clé et le secret.");
    case ErrorCode::Forbidden:
        return QStringLiteral("Cette clé n’a pas accès à cette vue.");
    case ErrorCode::RateLimited:
        return QStringLiteral("Trop de requêtes. Patientez avant de réessayer.");
    case ErrorCode::Unavailable:
        return QStringLiteral("Le service demandé est indisponible.");
    case ErrorCode::InvalidArgument:
        return QStringLiteral("Le serveur a refusé la requête.");
    default:
        return QStringLiteral("La requête n’a pas abouti. Vérifiez le serveur puis réessayez.");
    }
}

QJsonArray eventArray(const QByteArray& body, const QString& key) {
    const auto document = QJsonDocument::fromJson(body);
    if (document.isArray()) return document.array();
    return document.object().value(key).toArray();
}

QString labelForResource(const QJsonObject& object) {
    const auto name = object.value(QStringLiteral("name")).toString();
    return name.isEmpty() ? QStringLiteral("Sans nom") : name;
}

}  // namespace

MainWindow::MainWindow(QByteArray keyId, QByteArray secretHex, QWidget* parent, quint16 port)
    : QMainWindow(parent), port_(port) {
    nimbusInitializeResources();
    if (qApp != nullptr) theme::apply(*qApp);

    setWindowTitle(QStringLiteral("Nimbus · Console locale"));
    setWindowIcon(QIcon(QStringLiteral(":/assets/brand/app-icon.svg")));
    setMinimumSize(1024, 640);
    resize(1440, 860);

    rootStack_ = new QStackedWidget(this);
    rootStack_->setObjectName(QStringLiteral("appStack"));
    setCentralWidget(rootStack_);

    loginPage_ = new LoginPage(port_, keyId, secretHex, rootStack_);
    loginPage_->onSubmit = [this](quint16, QString, QString) { authenticate(); };
    rootStack_->addWidget(loginPage_);

    buildShell();
    setLoggedIn(false);
}

MainWindow::~MainWindow() {
    clearSession();
    if (task_ != nullptr) {
        task_->wait();
        delete task_;
        task_ = nullptr;
    }
}

ConsoleApi MainWindow::consoleApi() {
    ConsoleApi api;
    api.call = [this](QString method, QString path, QJsonObject payload, ApiCallback done) {
        apiCall(std::move(method), std::move(path), std::move(payload), std::move(done));
    };
    api.notify = [this](const QString& text, bool error) { showMessage(text, error); };
    api.navigate = [this](const QString& key) { navigate(key); };
    api.refreshAudit = [this] { loadAudit(); };
    api.signOut = [this] { signOut(); };
    api.reloadResources = [this] { loadResources(); };
    api.setSidebarCollapsed = [this](bool collapsed) {
        if (sidebar_ != nullptr) sidebar_->setCollapsed(collapsed, true);
    };
    return api;
}

void MainWindow::buildShell() {
    const auto api = consoleApi();

    shell_ = new QWidget(rootStack_);
    shell_->setObjectName(QStringLiteral("appRoot"));
    auto* shellLayout = new QHBoxLayout(shell_);
    shellLayout->setContentsMargins(0, 0, 0, 0);
    shellLayout->setSpacing(0);

    sidebar_ = new Sidebar(shell_);
    shellLayout->addWidget(sidebar_);

    auto* column = new QWidget(shell_);
    auto* columnLayout = new QVBoxLayout(column);
    columnLayout->setContentsMargins(0, 0, 0, 0);
    columnLayout->setSpacing(0);

    topbar_ = new Topbar(column);
    columnLayout->addWidget(topbar_);

    pageStack_ = new QStackedWidget(column);
    pageStack_->setObjectName(QStringLiteral("pageCanvas"));

    overviewPage_ = new OverviewPage(api, pageStack_);
    resourcesPage_ = new ResourcesPage(api, pageStack_);
    topologyPage_ = new TopologyPage(api, pageStack_);
    identityPage_ = new IdentityPage(api, pageStack_);
    securityPage_ = new SecurityPage(api, pageStack_);
    secretsPage_ = new SecretsPage(api, pageStack_);
    billingPage_ = new BillingPage(api, pageStack_);
    labPage_ = new LabPage(api, pageStack_);
    settingsPage_ = new SettingsPage(api, pageStack_);

    const auto addPage = [this](QWidget* page, const QString& key, const QString& title,
                                int minimumHeight) {
        page->setMinimumHeight(minimumHeight);
        auto* scroll = new QScrollArea(pageStack_);
        scroll->setWidgetResizable(true);
        scroll->setFrameShape(QFrame::NoFrame);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setWidget(page);
        pageIndex_.insert(key, pageStack_->addWidget(scroll));
        pageTitles_.insert(key, title);
    };
    addPage(overviewPage_, QStringLiteral("overview"), QStringLiteral("Vue d’ensemble"), 560);
    addPage(resourcesPage_, QStringLiteral("resources"), QStringLiteral("Ressources"), 520);
    addPage(topologyPage_, QStringLiteral("topology"), QStringLiteral("Topologie"), 520);
    addPage(identityPage_, QStringLiteral("identity"), QStringLiteral("Identités et accès"), 540);
    addPage(securityPage_, QStringLiteral("security"), QStringLiteral("Centre de sécurité"), 600);
    addPage(secretsPage_, QStringLiteral("secrets"), QStringLiteral("Coffre de secrets"), 460);
    addPage(billingPage_, QStringLiteral("billing"), QStringLiteral("Facturation"), 560);
    addPage(labPage_, QStringLiteral("lab"), QStringLiteral("Laboratoire"), 620);
    addPage(settingsPage_, QStringLiteral("settings"), QStringLiteral("Paramètres"), 440);
    columnLayout->addWidget(pageStack_, 1);

    auto* footer = new QFrame(column);
    footer->setObjectName(QStringLiteral("footer"));
    footer->setFixedHeight(38);
    auto* footerLayout = new QHBoxLayout(footer);
    footerLayout->setContentsMargins(20, 0, 20, 0);
    footerLayout->setSpacing(12);
    messageLabel_ = ui::label(
        QStringLiteral("Connectez-vous pour charger les événements réellement disponibles."),
        QStringLiteral("messageLabel"), footer);
    messageLabel_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    messageLabel_->setWordWrap(false);
    footerLayout->addWidget(messageLabel_, 1);
    footerLayout->addWidget(ui::label(QStringLiteral("Service local · signé · hors ligne"),
                                      QStringLiteral("tiny"), footer));
    columnLayout->addWidget(footer);

    shellLayout->addWidget(column, 1);
    rootStack_->addWidget(shell_);

    connect(sidebar_, &Sidebar::navigate, this, &MainWindow::navigate);
    connect(sidebar_, &Sidebar::collapsedChanged, this, [this](bool collapsed) {
        settingsPage_->setSidebarCollapsed(collapsed);
    });
    connect(topbar_->refreshButton(), &QPushButton::clicked, this, &MainWindow::refreshCurrentPage);
    connect(topbar_->searchEdit(), &QLineEdit::textChanged, this, [this](const QString& text) {
        if (auto* filter = resourcesPage_->findChild<QLineEdit*>(QStringLiteral("resourceFilter")))
            filter->setText(text);
        if (!text.trimmed().isEmpty() && currentPage_ != QStringLiteral("resources"))
            navigate(QStringLiteral("resources"));
    });
    connect(topbar_->userButton(), &QPushButton::clicked, this, [this] {
        QMenu menu(this);
        auto* tenant = menu.addAction(QStringLiteral("Locataire local"));
        tenant->setEnabled(false);
        auto* key = menu.addAction(keyId_.isEmpty() ? QStringLiteral("Aucune session")
                                                    : QStringLiteral("Clé %1").arg(QString::fromUtf8(keyId_)));
        key->setEnabled(false);
        menu.addSeparator();
        auto* settings = menu.addAction(QStringLiteral("Paramètres"));
        auto* signOutAction = menu.addAction(QStringLiteral("Fermer la session"));
        connect(settings, &QAction::triggered, this, [this] { navigate(QStringLiteral("settings")); });
        connect(signOutAction, &QAction::triggered, this, &MainWindow::signOut);
        menu.exec(topbar_->userButton()->mapToGlobal(
            QPoint(0, topbar_->userButton()->height())));
    });
    settingsPage_->setSidebarCollapsed(sidebar_->isCollapsed());

    struct Shortcut final { const char* key; const char* sequence; };
    const Shortcut shortcuts[] = {
        {"overview", "Ctrl+1"}, {"resources", "Ctrl+2"}, {"topology", "Ctrl+3"},
        {"identity", "Ctrl+4"}, {"security", "Ctrl+5"}, {"secrets", "Ctrl+6"},
        {"billing", "Ctrl+7"}, {"lab", "Ctrl+8"}, {"settings", "Ctrl+9"}};
    for (const auto& shortcut : shortcuts) {
        auto* action = new QShortcut(QKeySequence(QString::fromLatin1(shortcut.sequence)), this);
        const auto key = QString::fromLatin1(shortcut.key);
        connect(action, &QShortcut::activated, this, [this, key] { navigate(key); });
    }
    auto* refresh = new QShortcut(QKeySequence(QStringLiteral("Ctrl+R")), this);
    connect(refresh, &QShortcut::activated, this, &MainWindow::refreshCurrentPage);
    auto* search = new QShortcut(QKeySequence(QStringLiteral("Ctrl+K")), this);
    connect(search, &QShortcut::activated, this, [this] {
        topbar_->searchEdit()->setFocus();
        topbar_->searchEdit()->selectAll();
    });
    auto* preferences = new QShortcut(QKeySequence(QStringLiteral("Ctrl+,")), this);
    connect(preferences, &QShortcut::activated, this, [this] { navigate(QStringLiteral("settings")); });
}

void MainWindow::authenticate() {
    if (task_ != nullptr) return;
    bool portOk = false;
    const auto portValue = loginPage_->portInput()->text().trimmed().toUShort(&portOk);
    const auto key = loginPage_->keyInput()->text().trimmed().toUtf8();
    const auto hex = loginPage_->secretInput()->text().trimmed().toLatin1();
    static const QRegularExpression hexPattern(QStringLiteral("^(?:[0-9a-fA-F]{2}){32,128}$"));
    if (!portOk || portValue == 0 || key.isEmpty() || key.size() > 128 ||
        !hexPattern.match(QString::fromLatin1(hex)).hasMatch()) {
        const auto error = QStringLiteral("Saisissez un port valide, un identifiant et un secret "
                                          "hexadécimal de 32 à 128 octets.");
        loginPage_->setStatus(error, true);
        showMessage(error, true);
        return;
    }
    port_ = portValue;
    keyId_ = key;
    secret_ = QByteArray::fromHex(hex);
    loginPage_->setBusy(true);
    loginPage_->setStatus(QStringLiteral("Connexion au service local…"), false);
    showMessage(QStringLiteral("Connexion au service local…"));

    const auto secret = secret_;
    const auto identity = keyId_;
    const auto port = port_;
    const auto epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    auto* thread = QThread::create([this, secret, identity, port, epoch] {
        nimbus::api::TcpApiClient client(port, secret, 5000);
        nimbus::contracts::ApiRequest request;
        request.method = "POST";
        request.path = "/sessions";
        request.body = R"({"durationMs":3600000})";
        request.keyId = identity.toStdString();
        request.timestamp = static_cast<nimbus::contracts::Tick>(epoch);
        const auto result = client.call(request);
        QString message;
        QByteArray token;
        if (!result) message = endpointError(result.code());
        else if (result.value().status < 200 || result.value().status >= 300)
            message = endpointError(result.value().code);
        else {
            const auto json = QJsonDocument::fromJson(QByteArray::fromStdString(result.value().body)).object();
            token = json.value(QStringLiteral("sessionToken")).toString().toUtf8();
            if (token.isEmpty()) message = QStringLiteral("Réponse du serveur incomplète.");
        }
        QMetaObject::invokeMethod(this, [this, thread = QThread::currentThread(), token, message] {
            finishTask(thread);
            loginPage_->setBusy(false);
            if (token.isEmpty()) {
                loginPage_->setStatus(message, true);
                showMessage(message, true);
                return;
            }
            token_ = token;
            apiSession_ = new ApiSession(port_, keyId_, secret_, token_, this);
            connect(apiSession_, &ApiSession::completed, this,
                    [this](quint64 requestId, QString, QByteArray body, QString error) {
                        handleCompleted(requestId, body, error);
                    });
            loginPage_->secretInput()->clear();
            loginPage_->setStatus(QStringLiteral("Session active."), false);
            setLoggedIn(true);
            showMessage(QStringLiteral("Session ouverte. Les listes restent vides tant que le service "
                                       "ne renvoie aucune donnée réelle."));
            loadResources();
        }, Qt::QueuedConnection);
    });
    thread->setParent(this);
    task_ = thread;
    thread->start();
}

void MainWindow::finishTask(QThread* thread) {
    if (task_ != thread) return;
    thread->wait();
    // Destruction is deferred: the worker may still be leaving its event loop
    // after wait() observed completion, and deleting the QThread synchronously
    // from the callback it posted would destroy its wait condition too early.
    thread->deleteLater();
    task_ = nullptr;
}

void MainWindow::setLoggedIn(bool connected) {
    if (rootStack_ == nullptr) return;
    rootStack_->setCurrentWidget(connected ? static_cast<QWidget*>(shell_)
                                           : static_cast<QWidget*>(loginPage_));
    theme::setConnectionBadge(topbar_->connectionLabel(), connected);
    topbar_->refreshButton()->setEnabled(connected);
    if (connected) {
        topbar_->setTenant(QStringLiteral("Locataire local"));
        topbar_->setUser(QString::fromUtf8(keyId_));
        sidebar_->setTenant(QStringLiteral("Locataire local"));
        sidebar_->setUser(QString::fromUtf8(keyId_));
        settingsPage_->setSession(true, QString::fromUtf8(keyId_), port_);
        navigate(QStringLiteral("overview"));
    } else {
        topbar_->setUser({});
        sidebar_->setUser({});
        sidebar_->setActive(QStringLiteral("overview"));
        topbar_->setBreadcrumb(QStringLiteral("Vue d’ensemble"));
        settingsPage_->setSession(false, {}, port_);
        currentPage_ = QStringLiteral("overview");
    }
}

void MainWindow::signOut() {
    clearSession();
    setLoggedIn(false);
    showMessage(QStringLiteral("Session fermée. Le jeton et le secret en mémoire ont été effacés."));
}

void MainWindow::clearSession() {
    token_.fill('\0');
    secret_.fill('\0');
    keyId_.fill('\0');
    token_.clear();
    secret_.clear();
    keyId_.clear();
    if (apiSession_ != nullptr) {
        apiSession_->deleteLater();
        apiSession_ = nullptr;
    }
    queue_.clear();
    apiBusy_ = false;
    pendingRequest_ = 0;
    pendingDone_ = nullptr;
    if (resourcesPage_ != nullptr) resourcesPage_->setRows({});
    if (topologyPage_ != nullptr) topologyPage_->setRows({});
    if (securityPage_ != nullptr) securityPage_->reset();
    if (secretsPage_ != nullptr) secretsPage_->reset();
    if (billingPage_ != nullptr) billingPage_->reset();
    if (identityPage_ != nullptr) identityPage_->reset();
    if (overviewPage_ != nullptr) overviewPage_->reset();
    if (labPage_ != nullptr) labPage_->reset();
    if (loginPage_ != nullptr) loginPage_->secretInput()->clear();
}

void MainWindow::navigate(const QString& key) {
    const auto found = pageIndex_.constFind(key);
    if (found == pageIndex_.constEnd() || pageStack_ == nullptr) return;
    pageStack_->setCurrentIndex(found.value());
    currentPage_ = key;
    if (sidebar_ != nullptr) sidebar_->setActive(key);
    if (topbar_ != nullptr) topbar_->setBreadcrumb(pageTitles_.value(key, key));

    if (key == QStringLiteral("overview") && overviewPage_ != nullptr) {
        const auto* summary = overviewPage_->findChild<QLabel*>(QStringLiteral("dashboardSummary"));
        if (summary != nullptr && summary->text().startsWith(QStringLiteral("Aucune métrique")))
            overviewPage_->reloadDashboard();
    }
    if (key == QStringLiteral("identity") && identityPage_ != nullptr) identityPage_->ensureLoaded();
    if (key == QStringLiteral("security") && securityPage_ != nullptr) securityPage_->ensureLoaded();
    if (key == QStringLiteral("secrets") && secretsPage_ != nullptr) secretsPage_->ensureLoaded();
    if (key == QStringLiteral("billing") && billingPage_ != nullptr) billingPage_->ensureLoaded();
    if (key == QStringLiteral("settings") && settingsPage_ != nullptr)
        settingsPage_->setSession(!token_.isEmpty(), QString::fromUtf8(keyId_), port_);
    animateCurrentPage();
}

void MainWindow::animateCurrentPage() {
    if (theme::reduceMotion() || pageStack_ == nullptr) return;
    auto* widget = pageStack_->currentWidget();
    if (widget == nullptr || widget->graphicsEffect() != nullptr) return;
    auto* effect = new QGraphicsOpacityEffect(widget);
    effect->setOpacity(0.0);
    widget->setGraphicsEffect(effect);
    auto* animation = new QPropertyAnimation(effect, "opacity", effect);
    animation->setDuration(170);
    animation->setStartValue(0.0);
    animation->setEndValue(1.0);
    animation->setEasingCurve(QEasingCurve::OutCubic);
    connect(animation, &QPropertyAnimation::finished, this, [widget] {
        QTimer::singleShot(0, widget, [widget] {
            if (widget->graphicsEffect() != nullptr) widget->setGraphicsEffect(nullptr);
        });
    });
    animation->start();
}

void MainWindow::refreshCurrentPage() {
    if (token_.isEmpty()) return;
    loadResources();
    if (currentPage_ == QStringLiteral("overview") && overviewPage_ != nullptr)
        overviewPage_->reloadDashboard();
    if (currentPage_ == QStringLiteral("identity") && identityPage_ != nullptr) {
        if (auto* button = identityPage_->findChild<QPushButton*>(QStringLiteral("loadIdentitiesButton")))
            button->click();
    }
    if (currentPage_ == QStringLiteral("secrets") && secretsPage_ != nullptr) {
        if (auto* button = secretsPage_->findChild<QPushButton*>(QStringLiteral("secretsRefreshButton")))
            button->click();
    }
    if (currentPage_ == QStringLiteral("billing") && billingPage_ != nullptr) {
        if (auto* button = billingPage_->findChild<QPushButton*>(QStringLiteral("billingRefreshButton")))
            button->click();
        if (auto* button = billingPage_->findChild<QPushButton*>(QStringLiteral("invoiceLoadButton")))
            button->click();
    }
    showMessage(QStringLiteral("Actualisation demandée au service…"));
}

void MainWindow::showMessage(const QString& message, bool error) {
    if (messageLabel_ == nullptr) return;
    messageLabel_->setText(message);
    messageLabel_->setProperty("tone", error ? QStringLiteral("error") : QStringLiteral("muted"));
    theme::repolish(messageLabel_);
}

void MainWindow::apiCall(QString method, QString path, QJsonObject payload, ApiCallback done) {
    if (token_.isEmpty() || apiSession_ == nullptr) {
        if (done) done({}, QStringLiteral("Session fermée."));
        return;
    }
    queue_.push_back(PendingCall{std::move(method), std::move(path), std::move(payload), std::move(done)});
    pump();
}

void MainWindow::pump() {
    if (apiBusy_ || queue_.empty() || token_.isEmpty() || apiSession_ == nullptr) return;
    if (apiSession_->isBusy()) return;
    auto call = std::move(queue_.front());
    queue_.pop_front();
    apiBusy_ = true;
    const auto requestId = ++requestSerial_;
    pendingRequest_ = requestId;
    pendingDone_ = std::move(call.done);
    if (!apiSession_->request(call.method, call.path, call.payload, requestId)) {
        apiBusy_ = false;
        pendingRequest_ = 0;
        auto done = std::move(pendingDone_);
        pendingDone_ = nullptr;
        const auto error = QStringLiteral("Impossible de démarrer la requête.");
        if (done) done({}, error);
        else showMessage(error, true);
        QTimer::singleShot(0, this, [this] { pump(); });
    }
}

void MainWindow::handleCompleted(quint64 requestId, const QByteArray& body, const QString& error) {
    if (requestId != pendingRequest_) return;
    apiBusy_ = false;
    pendingRequest_ = 0;
    auto done = std::move(pendingDone_);
    pendingDone_ = nullptr;
    if (done) done(body, error);
    else if (!error.isEmpty()) showMessage(error, true);
    QTimer::singleShot(0, this, [this] { pump(); });
}

void MainWindow::loadResources() {
    if (token_.isEmpty()) return;
    apiCall(QStringLiteral("GET"), QStringLiteral("/snapshot"), {},
            [this](QByteArray body, QString error) {
                if (!error.isEmpty()) {
                    applyResourceRows(QByteArrayLiteral("{\"resources\":[]}"));
                    showMessage(error, true);
                    return;
                }
                applyResourceRows(body);
                loadAudit();
            });
}

void MainWindow::loadAudit() {
    if (token_.isEmpty()) return;
    apiCall(QStringLiteral("GET"), QStringLiteral("/audit"),
            QJsonObject{{QStringLiteral("limit"), 100}},
            [this](QByteArray body, QString error) {
                if (!error.isEmpty()) {
                    showMessage(error, true);
                    if (securityPage_ != nullptr) securityPage_->applyAudit({}, {});
                    return;
                }
                const auto events = eventArray(body, QStringLiteral("events"));
                apiCall(QStringLiteral("GET"), QStringLiteral("/audit/anomalies"),
                        QJsonObject{{QStringLiteral("limit"), 100}},
                        [this, events](QByteArray anomalyBody, QString anomalyError) {
                            const auto anomalies = anomalyError.isEmpty()
                                ? eventArray(anomalyBody, QStringLiteral("anomalies"))
                                : QJsonArray{};
                            if (securityPage_ != nullptr) securityPage_->applyAudit(events, anomalies);
                            if (overviewPage_ != nullptr) overviewPage_->setRecentEvents(events);
                            if (labPage_ != nullptr) labPage_->setRecentEvents(events);
                            if (!anomalyError.isEmpty())
                                showMessage(QStringLiteral("%1 événement(s) reçus · anomalies indisponibles.")
                                                .arg(events.size()), true);
                            else if (events.isEmpty() && anomalies.isEmpty())
                                showMessage(QStringLiteral("Aucun événement retourné par le serveur."));
                            else
                                showMessage(QStringLiteral("%1 événement(s), %2 anomalie(s) reçus du serveur.")
                                                .arg(events.size()).arg(anomalies.size()));
                            if (overviewPage_ != nullptr) {
                                const auto* summary = overviewPage_->findChild<QLabel*>(
                                    QStringLiteral("dashboardSummary"));
                                if (summary != nullptr &&
                                    summary->text().startsWith(QStringLiteral("Aucune métrique")))
                                    overviewPage_->reloadDashboard();
                            }
                        });
            });
}

void MainWindow::applyResourceRows(const QByteArray& body) {
    QVector<ResourceRow> rows;
    const auto document = QJsonDocument::fromJson(body);
    const auto resources = document.isArray() ? document.array()
                                               : document.object().value(QStringLiteral("resources")).toArray();
    rows.reserve(resources.size());
    QStringList ids;
    int running = 0;
    bool demo = false;
    for (const auto& value : resources) {
        const auto object = value.toObject();
        ResourceRow row;
        row.id = object.value(QStringLiteral("id")).toString();
        if (row.id.isEmpty()) continue;
        row.name = labelForResource(object);
        row.kind = object.value(QStringLiteral("kind")).toString();
        row.desired = QString::number(object.value(QStringLiteral("desired")).toInt());
        row.observed = QString::number(object.value(QStringLiteral("observed")).toInt());
        row.zone = object.value(QStringLiteral("zone")).toString();
        row.host = object.value(QStringLiteral("host")).toString();
        row.tenant = object.value(QStringLiteral("tenant")).toString();
        row.project = object.value(QStringLiteral("project")).toString();
        row.cpuMilli = static_cast<qint64>(object.value(QStringLiteral("cpuMilli")).toDouble());
        row.ramMiB = static_cast<qint64>(object.value(QStringLiteral("ramMiB")).toDouble());
        row.storageMiB = static_cast<qint64>(object.value(QStringLiteral("storageMiB")).toDouble());
        const auto tags = object.value(QStringLiteral("tags"));
        if (tags.isObject()) {
            QStringList labels;
            const auto tagObject = tags.toObject();
            for (auto it = tagObject.begin(); it != tagObject.end(); ++it) {
                row.tagMap.insert(it.key(), it.value().toString());
                labels.push_back(it.key() + QLatin1Char('=') + it.value().toString());
            }
            row.tags = labels.join(QStringLiteral(", "));
        } else {
            row.tags = tags.toString();
        }
        row.cidr = row.tagMap.value(QStringLiteral("nimbus/cidr"));
        row.securityGroup = row.tagMap.value(QStringLiteral("nimbus/securityGroup"));
        if (row.observed == QStringLiteral("3")) ++running;
        if (row.name.contains(QStringLiteral("demo"), Qt::CaseInsensitive)) demo = true;
        ids.push_back(row.id);
        rows.push_back(std::move(row));
    }
    QVector<TopologyNode> nodes;
    QVector<TopologyLink> links;
    QVector<TopologyFlow> flows;
    if (document.isObject()) {
        for (const auto& value : document.object().value(QStringLiteral("nodes")).toArray()) {
            const auto object = value.toObject();
            TopologyNode node;
            node.id = object.value(QStringLiteral("id")).toString();
            if (node.id.isEmpty()) continue;
            node.label = object.value(QStringLiteral("label")).toString();
            node.kind = object.value(QStringLiteral("kind")).toString();
            node.zone = object.value(QStringLiteral("zone")).toString();
            node.state = object.value(QStringLiteral("state")).toInt();
            nodes.push_back(std::move(node));
        }
        for (const auto& value : document.object().value(QStringLiteral("links")).toArray()) {
            const auto object = value.toObject();
            TopologyLink link;
            link.from = object.value(QStringLiteral("from")).toString();
            link.to = object.value(QStringLiteral("to")).toString();
            if (link.from.isEmpty() || link.to.isEmpty()) continue;
            link.label = object.value(QStringLiteral("label")).toString();
            link.degraded = object.value(QStringLiteral("degraded")).toBool();
            links.push_back(std::move(link));
        }
        for (const auto& value : document.object().value(QStringLiteral("flows")).toArray()) {
            const auto object = value.toObject();
            TopologyFlow flow;
            flow.at = static_cast<qint64>(object.value(QStringLiteral("at")).toDouble());
            flow.resource = object.value(QStringLiteral("resource")).toString();
            flow.subject = object.value(QStringLiteral("subject")).toString();
            flow.protocol = object.value(QStringLiteral("protocol")).toString();
            flow.remote = object.value(QStringLiteral("remote")).toString();
            flow.port = object.value(QStringLiteral("port")).toInt();
            flow.ingress = object.value(QStringLiteral("ingress")).toBool();
            flow.allowed = object.value(QStringLiteral("allowed")).toBool();
            if (flow.resource.isEmpty() && flow.subject.isEmpty()) continue;
            flows.push_back(std::move(flow));
        }
    }
    if (resourcesPage_ != nullptr) resourcesPage_->setRows(rows);
    if (topologyPage_ != nullptr) topologyPage_->setTopology(rows, nodes, links, flows);
    if (identityPage_ != nullptr) identityPage_->setResourceIds(ids);
    if (overviewPage_ != nullptr) overviewPage_->setResourceCounts(rows.size(), running, demo);
}

}  // namespace nimbus::console
