#include "nimbus/console/MainWindow.hpp"

#include <QDateTime>
#include <QHeaderView>
#include <QTreeView>
#include <QComboBox>
#include <QTabWidget>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <QGroupBox>
#include <QFrame>
#include <QRegularExpression>
#include <QStatusBar>
#include <QThread>
#include <QWidget>
#include <memory>
#include "nimbus/api/Server.hpp"

namespace nimbus::console {
namespace {
QString endpointError(nimbus::contracts::ErrorCode code) {
    using nimbus::contracts::ErrorCode;
    switch (code) {
    case ErrorCode::Unauthenticated: return QStringLiteral("Identifiants refusés. Vérifiez la clé et le secret.");
    case ErrorCode::Forbidden: return QStringLiteral("Cette clé n'a pas accès à cette vue.");
    case ErrorCode::RateLimited: return QStringLiteral("Trop de requêtes. Patientez avant de réessayer.");
    case ErrorCode::Unavailable: return QStringLiteral("Le service demandé est indisponible.");
    case ErrorCode::InvalidArgument: return QStringLiteral("Le serveur a refusé la requête.");
    default: return QStringLiteral("La requête n'a pas abouti. Vérifiez le serveur puis réessayez.");
    }
}
}

MainWindow::MainWindow(QByteArray keyId, QByteArray secretHex, QWidget* parent, quint16 port)
    : QMainWindow(parent), port_(port) {
    setWindowTitle(QStringLiteral("Nimbus  /  Console"));
    setMinimumSize(820, 600);
    resize(1120, 760);
    setStyleSheet(QStringLiteral(
        "QMainWindow,QWidget#root{background:#10151b;color:#e6e9e9;font-family:'Noto Sans';}"
        "QLabel{color:#e6e9e9;} QLabel#eyebrow{color:#84a49a;font-size:11px;letter-spacing:2px;}"
        "QLabel#muted{color:#8b979e;} QFrame#card,QGroupBox{background:#171f27;border:1px solid #29343d;border-radius:10px;}"
        "QPushButton{background:#b7e2d3;color:#13201c;border:0;border-radius:6px;padding:10px 16px;font-weight:700;}"
        "QPushButton:disabled{background:#36443f;color:#8b979e;} QLineEdit{background:#0f151a;border:1px solid #35424b;border-radius:5px;padding:9px;color:#e6e9e9;}"
        "QLineEdit:focus{border:1px solid #83b6a4;} QTableWidget{background:#141b22;border:1px solid #29343d;gridline-color:#29343d;}"
        "QHeaderView::section{background:#202a33;color:#a9b9b5;border:0;padding:9px;font-weight:600;}"
        "QTableWidget::item{padding:7px;} QStatusBar{color:#92a09f;background:#10151b;}"));

    auto* root = new QWidget(this);
    root->setObjectName(QStringLiteral("root"));
    auto* page = new QVBoxLayout(root);
    page->setContentsMargins(34, 26, 34, 24);
    page->setSpacing(18);
    auto* top = new QHBoxLayout;
    auto* brand = new QVBoxLayout;
    auto* eyebrow = new QLabel(QStringLiteral("N I M B U S     /     CONTRÔLE LOCAL"), root);
    eyebrow->setObjectName(QStringLiteral("eyebrow"));
    brand->addWidget(eyebrow);
    auto* title = new QLabel(QStringLiteral("Console d’administration"), root);
    title->setStyleSheet(QStringLiteral("font-size:27px;font-weight:650;"));
    brand->addWidget(title);
    top->addLayout(brand);
    top->addStretch();
    connectionLabel_ = new QLabel(QStringLiteral("●  Non connecté"), root);
    connectionLabel_->setStyleSheet(QStringLiteral("color:#a2adb2;background:#1c252d;border-radius:14px;padding:8px 13px;"));
    top->addWidget(connectionLabel_, 0, Qt::AlignTop);
    page->addLayout(top);

    auto* intro = new QLabel(QStringLiteral("Un aperçu honnête de l’état du projet — les données affichées viennent du service, jamais d’exemples fictifs."), root);
    intro->setObjectName(QStringLiteral("muted"));
    intro->setWordWrap(true);
    page->addWidget(intro);

    auto* status = new QHBoxLayout;
    const auto addStatus = [&](const QString& name, const QString& value, const QString& color) {
        auto* box = new QFrame(root);
        box->setObjectName(QStringLiteral("card"));
        auto* l = new QVBoxLayout(box);
        l->setContentsMargins(16, 13, 16, 13);
        auto* n = new QLabel(name, box);
        n->setObjectName(QStringLiteral("muted"));
        auto* v = new QLabel(value, box);
        v->setStyleSheet(QStringLiteral("font-size:16px;font-weight:600;color:%1;").arg(color));
        l->addWidget(n);
        l->addWidget(v);
        status->addWidget(box, 1);
    };
    addStatus(QStringLiteral("F5 · Identités & accès"), QStringLiteral("Livré · bibliothèque"), QStringLiteral("#62d7ad"));
    addStatus(QStringLiteral("F7 · API sécurisée"), QStringLiteral("Livré · TCP signé"), QStringLiteral("#62d7ad"));
    addStatus(QStringLiteral("F9 · Journal d’audit"), QStringLiteral("Bibliothèque · intégration"), QStringLiteral("#f0b36e"));
    addStatus(QStringLiteral("F12 · Console complète"), QStringLiteral("À réaliser"), QStringLiteral("#a2adb2"));
    page->addLayout(status);

    auto* login = new QGroupBox(QStringLiteral("Connexion au serveur local"), root);
    login->setStyleSheet(QStringLiteral("QGroupBox{padding-top:12px;font-weight:600;} QGroupBox::title{subcontrol-origin:margin;left:14px;padding:0 5px;color:#b7e2d3;}"));
    auto* form = new QHBoxLayout(login);
    form->setContentsMargins(16, 20, 16, 14);
    auto field = [&](const QString& label, int width) {
        auto* col = new QVBoxLayout;
        auto* l = new QLabel(label, login);
        l->setStyleSheet(QStringLiteral("color:#9caaaF;font-size:12px;"));
        auto* input = new QLineEdit(login);
        input->setObjectName(label.startsWith(QStringLiteral("Port")) ? QStringLiteral("portInput") :
            label.startsWith(QStringLiteral("Identifiant")) ? QStringLiteral("keyInput") : QStringLiteral("secretInput"));
        input->setFixedWidth(width);
        col->addWidget(l);
        col->addWidget(input);
        form->addLayout(col);
        return input;
    };
    portInput_ = field(QStringLiteral("Port"), 90);
    portInput_->setText(QString::number(port_));
    keyInput_ = field(QStringLiteral("Identifiant de clé"), 180);
    keyInput_->setText(QString::fromUtf8(keyId));
    secretInput_ = field(QStringLiteral("Secret de signature · hex"), 260);
    secretInput_->setEchoMode(QLineEdit::Password);
    secretInput_->setPlaceholderText(QStringLiteral("Secret fourni par l’administrateur"));
    secretInput_->setText(QString::fromLatin1(secretHex));
    form->addStretch();
    connectButton_ = new QPushButton(QStringLiteral("Se connecter"), login);
    connectButton_->setObjectName(QStringLiteral("connectButton"));
    form->addWidget(connectButton_, 0, Qt::AlignBottom);
    connect(connectButton_, &QPushButton::clicked, this, &MainWindow::authenticate);
    page->addWidget(login);

    auto* auditHeader = new QHBoxLayout;
    auto* auditTitle = new QVBoxLayout;
    auto* section = new QLabel(QStringLiteral("ACTIVITÉ"), root);
    section->setObjectName(QStringLiteral("eyebrow"));
    auditTitle->addWidget(section);
    auto* auditSub = new QLabel(QStringLiteral("Journal récent · données chargées à la demande"), root);
    auditSub->setStyleSheet(QStringLiteral("font-size:17px;font-weight:600;"));
    auditTitle->addWidget(auditSub);
    auditHeader->addLayout(auditTitle);
    auditHeader->addStretch();
    refreshButton_ = new QPushButton(QStringLiteral("Actualiser le journal"), root);
    refreshButton_->setObjectName(QStringLiteral("refreshButton"));
    refreshButton_->setEnabled(false);
    auditHeader->addWidget(refreshButton_);
    connect(refreshButton_, &QPushButton::clicked, this, &MainWindow::loadResources);
    page->addLayout(auditHeader);

    auditTable_ = new QTableWidget(0, 5, root);
    auditTable_->setObjectName(QStringLiteral("auditTable"));
    auditTable_->setHorizontalHeaderLabels({QStringLiteral("HEURE"), QStringLiteral("ACTION"), QStringLiteral("RESSOURCE"), QStringLiteral("RÉSULTAT"), QStringLiteral("HÔTE")});
    auditTable_->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    auditTable_->verticalHeader()->hide();
    auditTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    auditTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    auditTable_->setAlternatingRowColors(false);
    auto* tabs = new QTabWidget(root);
    auto* auditTab = new QWidget(tabs);
    auto* auditLayout = new QVBoxLayout(auditTab);
    auditLayout->addWidget(auditTable_);
    tabs->addTab(auditTab, QStringLiteral("Journal"));

    auto* resourceTab = new QWidget(tabs);
    auto* resourceLayout = new QVBoxLayout(resourceTab);
    auto* filters = new QHBoxLayout;
    filterEdit_ = new QLineEdit(resourceTab);
    filterEdit_->setPlaceholderText(QStringLiteral("Filtrer texte / étiquette"));
    filterEdit_->setObjectName(QStringLiteral("resourceFilter"));
    connect(filterEdit_, &QLineEdit::textChanged, &resourceFilter_, &ResourceFilter::setTextFilter);
    filters->addWidget(filterEdit_);
    stateCombo_ = new QComboBox(resourceTab);
    stateCombo_->addItems({QStringLiteral("Tous"), QStringLiteral("running"),
                           QStringLiteral("degraded"), QStringLiteral("pending"),
                           QStringLiteral("failed"), QStringLiteral("stopped")});
    stateCombo_->setObjectName(QStringLiteral("stateFilter"));
    connect(stateCombo_, &QComboBox::currentTextChanged, &resourceFilter_, [this](const QString& text) {
        resourceFilter_.setStateFilter(text == QStringLiteral("Tous") ? QString{} : text);
    });
    filters->addWidget(stateCombo_);
    resourceLayout->addLayout(filters);
    resourceView_ = new QTreeView(resourceTab);
    resourceView_->setObjectName(QStringLiteral("resourceView"));
    resourceFilter_.setSourceModel(&resourceModel_);
    resourceView_->setModel(&resourceFilter_);
    resourceView_->setAlternatingRowColors(true);
    resourceLayout->addWidget(resourceView_);
    tabs->addTab(resourceTab, QStringLiteral("Ressources"));

    auto* topologyTab = new QWidget(tabs);
    auto* topologyLayout = new QVBoxLayout(topologyTab);
    topology_ = new TopologyWidget(topologyTab);
    topology_->setObjectName(QStringLiteral("topologyView"));
    topologyLayout->addWidget(topology_);
    tabs->addTab(topologyTab, QStringLiteral("Topologie"));
    page->addWidget(tabs, 1);
    messageLabel_ = new QLabel(QStringLiteral("Connectez-vous pour charger les événements réellement disponibles."), root);
    messageLabel_->setObjectName(QStringLiteral("messageLabel"));
    messageLabel_->setStyleSheet(QStringLiteral("color:#8b979e;"));
    messageLabel_->setWordWrap(true);
    page->addWidget(messageLabel_);
    setCentralWidget(root);
    statusBar()->showMessage(QStringLiteral("La console n’enregistre ni clé ni jeton dans ses préférences."));
}

MainWindow::~MainWindow() {
    clearSession();
    if (task_) {
        task_->wait();
        delete task_;
    }
}

void MainWindow::showMessage(const QString& text, bool error) {
    messageLabel_->setText(text);
    messageLabel_->setStyleSheet(error ? QStringLiteral("color:#f0b36e;") : QStringLiteral("color:#92aaa1;"));
}
void MainWindow::finishTask(QThread* thread) {
    if (task_ != thread) return;
    thread->wait();
    delete thread;
    task_ = nullptr;
    connectButton_->setEnabled(true);
    refreshButton_->setEnabled(!token_.isEmpty());
}
void MainWindow::clearSession() {
    token_.fill('\0');
    secret_.fill('\0');
    token_.clear();
    secret_.clear();
    keyId_.clear();
    resourceModel_.setRows({});
    if(topology_) topology_->setResources({});
    refreshButton_->setEnabled(false);
}

void MainWindow::authenticate() {
    if (task_) return;
    if (!token_.isEmpty()) {
        clearSession();
        auditTable_->setRowCount(0);
        connectionLabel_->setText(QStringLiteral("●  Non connecté"));
        connectionLabel_->setStyleSheet(QStringLiteral("color:#a2adb2;background:#1c252d;border-radius:14px;padding:8px 13px;"));
        connectButton_->setText(QStringLiteral("Se connecter"));
        showMessage(QStringLiteral("Session fermée. Le jeton et le secret en mémoire ont été effacés."));
        return;
    }
    bool portOk = false;
    const auto portValue = portInput_->text().toUShort(&portOk);
    const auto key = keyInput_->text().trimmed().toUtf8();
    const auto hex = secretInput_->text().trimmed().toLatin1();
    static const QRegularExpression hexPattern(QStringLiteral("^(?:[0-9a-fA-F]{2}){32,128}$"));
    if (!portOk || portValue == 0 || key.isEmpty() || key.size() > 128 || !hexPattern.match(QString::fromLatin1(hex)).hasMatch()) {
        showMessage(QStringLiteral("Saisissez un port valide, un identifiant et un secret hexadécimal de 32 à 128 octets."), true);
        return;
    }
    port_ = portValue;
    keyId_ = key;
    secret_ = QByteArray::fromHex(hex);
    connectButton_->setEnabled(false);
    showMessage(QStringLiteral("Connexion en cours…"));
    const auto secret = secret_;
    const auto keyCopy = keyId_;
    const auto port = port_;
    const auto epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    auto* thread = QThread::create([this, secret, keyCopy, port, epoch] {
        nimbus::api::TcpApiClient client(port, secret, 5000);
        nimbus::contracts::ApiRequest request;
        request.method = "POST";
        request.path = "/sessions";
        request.body = R"({"durationMs":3600000})";
        request.keyId = keyCopy.toStdString();
        request.timestamp = static_cast<nimbus::contracts::Tick>(epoch);
        const auto result = client.call(request);
        QString message;
        QByteArray token;
        if (!result) message = endpointError(result.code());
        else if (result.value().status < 200 || result.value().status >= 300) message = endpointError(result.value().code);
        else {
            const auto json = QJsonDocument::fromJson(QByteArray::fromStdString(result.value().body)).object();
            token = json.value(QStringLiteral("sessionToken")).toString().toUtf8();
            if (token.isEmpty()) message = QStringLiteral("Réponse du serveur incomplète.");
        }
        QMetaObject::invokeMethod(this, [this, thread = QThread::currentThread(), token, message] {
            finishTask(thread);
            if (token.isEmpty()) {
                clearSession();
                connectionLabel_->setText(QStringLiteral("●  Non connecté"));
                showMessage(message, true);
                return;
            }
            token_ = token;
            connectionLabel_->setText(QStringLiteral("●  Session active"));
            connectionLabel_->setStyleSheet(QStringLiteral("color:#62d7ad;background:#1c252d;border-radius:14px;padding:8px 13px;"));
            connectButton_->setText(QStringLiteral("Se déconnecter"));
            refreshButton_->setEnabled(true);
            secretInput_->clear();
            loadResources();
            showMessage(QStringLiteral("Session ouverte. Les listes restent vides tant qu’aucune donnée réelle n’est renvoyée par le serveur."));
        }, Qt::QueuedConnection);
    });
    task_ = thread;
    thread->start();
}

void MainWindow::applyResourceRows(const QByteArray& body) {
    const auto doc = QJsonDocument::fromJson(body);
    QVector<ResourceRow> rows;
    const auto resources = doc.isArray() ? doc.array() :
        doc.object().value(QStringLiteral("resources")).toArray();
    {
        for (const auto& value : resources) {
            const auto object = value.toObject();
            ResourceRow row;
            row.id = object.value(QStringLiteral("id")).toString();
            row.name = object.value(QStringLiteral("name")).toString();
            row.kind = object.value(QStringLiteral("kind")).toString();
            row.desired = QString::number(object.value(QStringLiteral("desired")).toInt());
            row.observed = QString::number(object.value(QStringLiteral("observed")).toInt());
            const auto tags = object.value(QStringLiteral("tags"));
            if (tags.isObject()) {
                QStringList labels;
                const auto tagObject=tags.toObject();
                for(auto it=tagObject.begin();it!=tagObject.end();++it)
                    labels.push_back(it.key()+QStringLiteral("=")+it.value().toString());
                row.tags=labels.join(QStringLiteral(", "));
            } else row.tags=tags.toString();
            rows.push_back(std::move(row));
        }
    }
    resourceModel_.setRows(rows);
    topology_->setResources(rows);
}

void MainWindow::loadResources() {
    if (token_.isEmpty() || task_) return;
    const auto secret = secret_;
    const auto key = keyId_;
    const auto token = token_;
    const auto port = port_;
    const auto epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    auto* thread = QThread::create([this, secret, key, token, port, epoch] {
        nimbus::api::TcpApiClient client(port, secret, 5000);
        nimbus::contracts::ApiRequest request;
        request.method = "GET";
        request.path = "/snapshot";
        request.keyId = key.toStdString();
        request.body = QJsonDocument(QJsonObject{{QStringLiteral("sessionToken"), QString::fromUtf8(token)}})
                           .toJson(QJsonDocument::Compact).toStdString();
        request.timestamp = static_cast<nimbus::contracts::Tick>(epoch);
        const auto result = client.call(request);
        QByteArray body;
        QString error;
        if (result && result.value().status >= 200 && result.value().status < 300) {
            body = QByteArray::fromStdString(result.value().body);
        } else error=endpointError(result ? result.value().code : result.code());
        QMetaObject::invokeMethod(this, [this, thread = QThread::currentThread(), body, error] {
            finishTask(thread);
            if (!error.isEmpty()) {
                applyResourceRows("[]");
                showMessage(error,true);
                return;
            }
            if (!body.isEmpty()) applyResourceRows(body);
            loadAudit();
        }, Qt::QueuedConnection);
    });
    task_ = thread;
    thread->start();
}

void MainWindow::loadAudit() {
    if (task_ || token_.isEmpty()) return;
    refreshButton_->setEnabled(false);
    showMessage(QStringLiteral("Chargement du journal…"));
    const auto secret = secret_;
    const auto key = keyId_;
    const auto token = token_;
    const auto port = port_;
    const auto epoch = static_cast<quint64>(QDateTime::currentMSecsSinceEpoch());
    auto* thread = QThread::create([this, secret, key, token, port, epoch] {
        nimbus::api::TcpApiClient client(port, secret, 5000);
        QString error;
        const auto auditResult = [&] {
            nimbus::contracts::ApiRequest req;
            req.method = "GET"; req.path = "/audit"; req.keyId = key.toStdString();
            req.body = QJsonDocument(QJsonObject{{QStringLiteral("sessionToken"),QString::fromUtf8(token)},
                {QStringLiteral("limit"),100}}).toJson(QJsonDocument::Compact).toStdString();
            req.timestamp = static_cast<nimbus::contracts::Tick>(epoch);
            const auto result = client.call(req);
            if (!result) { error = endpointError(result.code()); return QJsonArray{}; }
            if (result.value().status < 200 || result.value().status >= 300) { error=endpointError(result.value().code); return QJsonArray{}; }
            const auto doc = QJsonDocument::fromJson(QByteArray::fromStdString(result.value().body));
            return doc.isArray() ? doc.array() : QJsonArray{};
        }();
        QString anomalyError;
        nimbus::contracts::ApiRequest anomaly;
        anomaly.method="GET"; anomaly.path="/audit/anomalies"; anomaly.keyId=key.toStdString();
        anomaly.body=QJsonDocument(QJsonObject{{QStringLiteral("sessionToken"),QString::fromUtf8(token)},
            {QStringLiteral("limit"),100}}).toJson(QJsonDocument::Compact).toStdString();
        anomaly.timestamp=static_cast<nimbus::contracts::Tick>(epoch);
        const auto anomalies=client.call(anomaly);
        if (!anomalies && error.isEmpty()) anomalyError=endpointError(anomalies.code());
        else if (anomalies && (anomalies.value().status < 200 || anomalies.value().status >= 300) && error.isEmpty())
            anomalyError=endpointError(anomalies.value().code);
        QJsonArray anomalyResult;
        if (anomalies && anomalies.value().status >= 200 && anomalies.value().status < 300) {
            const auto doc=QJsonDocument::fromJson(QByteArray::fromStdString(anomalies.value().body));
            if (doc.isArray()) anomalyResult=doc.array();
        }
        const QString finalError = !error.isEmpty() ? error : anomalyError;
        QMetaObject::invokeMethod(this, [this, thread=QThread::currentThread(), auditResult, anomalyResult, finalError] {
            finishTask(thread);
            if (!finalError.isEmpty()) {
                if (finalError.contains(QStringLiteral("session"), Qt::CaseInsensitive) ||
                    finalError.contains(QStringLiteral("identifiants"), Qt::CaseInsensitive)) {
                    clearSession();
                    auditTable_->setRowCount(0);
                    connectionLabel_->setText(QStringLiteral("●  Session expirée"));
                    connectionLabel_->setStyleSheet(QStringLiteral("color:#f0b36e;background:#1c252d;border-radius:14px;padding:8px 13px;"));
                    connectButton_->setText(QStringLiteral("Se connecter"));
                }
                showMessage(finalError, true);
                return;
            }
            auditTable_->setRowCount(auditResult.size()+anomalyResult.size());
            for (int row=0; row<auditResult.size()+anomalyResult.size(); ++row) {
                const bool isAnomaly=row>=auditResult.size();
                const auto event=(isAnomaly ? anomalyResult.at(row-auditResult.size()) : auditResult.at(row)).toObject();
                const auto at=event.value(QStringLiteral("at")).toVariant().toLongLong();
                const QString values[] = {
                    QStringLiteral("t=%1").arg(at),
                    isAnomaly ? QStringLiteral("Anomalie · %1").arg(event.value(QStringLiteral("kind")).toVariant().toString()) :
                        event.value(QStringLiteral("method")).toString()+QStringLiteral(" ")+event.value(QStringLiteral("path")).toString(),
                    isAnomaly ? event.value(QStringLiteral("detail")).toString() : QStringLiteral("—"),
                    isAnomaly ? QStringLiteral("%1 %").arg(qBound(0, event.value(QStringLiteral("confidence")).toInt(), 100)) :
                        event.value(QStringLiteral("result")).toVariant().toString(),
                    event.value(QStringLiteral("host")).toString(QStringLiteral("local"))
                };
                for(int col=0; col<5; ++col) auditTable_->setItem(row,col,new QTableWidgetItem(values[col]));
            }
            showMessage(auditResult.isEmpty() && anomalyResult.isEmpty() ? QStringLiteral("Aucun événement retourné par le serveur.") :
                QStringLiteral("%1 événement(s), %2 anomalie(s) reçus du serveur.").arg(auditResult.size()).arg(anomalyResult.size()));
        }, Qt::QueuedConnection);
    });
    task_ = thread;
    thread->start();
}
}
