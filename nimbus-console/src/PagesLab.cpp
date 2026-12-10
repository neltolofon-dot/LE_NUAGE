#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"
#include "nimbus/demo/Runner.hpp"
#include "nimbus/demo/CryptoThreadScope.hpp"

#include <QCheckBox>
#include <QColor>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QPointer>
#include <QSet>
#include <QRegularExpression>
#include <QRegularExpressionValidator>
#include <QSettings>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QThread>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

QMutex& demoWorkersMutex() {
    static QMutex mutex;
    return mutex;
}

QSet<QThread*>& demoWorkers() {
    static QSet<QThread*> workers;
    return workers;
}

void registerDemoWorker(QThread* worker) {
    QMutexLocker lock(&demoWorkersMutex());
    demoWorkers().insert(worker);
}

void unregisterDemoWorker(QThread* worker) {
    QMutexLocker lock(&demoWorkersMutex());
    demoWorkers().remove(worker);
}

void waitForDemoWorkers() {
    for (;;) {
        QThread* worker = nullptr;
        {
            QMutexLocker lock(&demoWorkersMutex());
            if (demoWorkers().isEmpty()) return;
            worker = *demoWorkers().cbegin();
        }
        if (worker == QThread::currentThread()) return;
        worker->wait();
        unregisterDemoWorker(worker);
    }
}

QString eventLine(const QJsonObject& event) {
    const auto at = static_cast<qint64>(event.value(QStringLiteral("at")).toDouble());
    const auto when = at > 100000000000LL
        ? QDateTime::fromMSecsSinceEpoch(at).toString(QStringLiteral("HH:mm:ss"))
        : QStringLiteral("t=%1").arg(at);
    return QStringLiteral("%1   %2 %3   ·   %4")
        .arg(when,
             event.value(QStringLiteral("method")).toString(),
             event.value(QStringLiteral("path")).toString(),
             event.value(QStringLiteral("host")).toString(QStringLiteral("local")));
}

QPlainTextEdit* jsonView(QWidget* parent, const QString& objectName) {
    auto* view = new QPlainTextEdit(parent);
    view->setObjectName(objectName);
    view->setReadOnly(true);
    view->setPlaceholderText(QStringLiteral("Aucune réponse pour le moment."));
    return view;
}

}  // namespace

LabPage::LabPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("labPage"));
    auto* layout = pages::pageLayout(this);
    pages::addPageHeader(layout, QStringLiteral("Laboratoire"),
                         QStringLiteral("Simulation déterministe du moteur : horloge, incidents, réseaux et "
                                        "déploiements. Ces commandes sont réelles et auditées."));

    auto* top = new QHBoxLayout;
    top->setSpacing(14);
    auto* clock = ui::card(this);
    auto* clockLayout = new QVBoxLayout(clock);
    clockLayout->setContentsMargins(16, 14, 16, 14);
    clockLayout->setSpacing(8);
    clockLayout->addWidget(ui::label(QStringLiteral("Avancer l’horloge simulée"),
                                     QStringLiteral("sectionTitle"), clock));
    auto* clockRow = new QHBoxLayout;
    advanceMs_ = new QSpinBox(clock);
    advanceMs_->setObjectName(QStringLiteral("advanceMs"));
    advanceMs_->setRange(1, 60000);
    advanceMs_->setValue(1000);
    advanceMs_->setSuffix(QStringLiteral(" ms"));
    clockRow->addWidget(advanceMs_, 1);
    auto* advance = ui::button(QStringLiteral("Avancer"), QStringLiteral("primary"),
                               QStringLiteral("activity"), clock);
    advance->setObjectName(QStringLiteral("advanceSimulationButton"));
    clockRow->addWidget(advance);
    clockLayout->addLayout(clockRow);
    clockLayout->addWidget(ui::label(
        QStringLiteral("Réservé à l’opérateur de simulation du serveur. Aucune horloge locale n’est modifiée."),
        QStringLiteral("tiny"), clock));
    top->addWidget(clock, 1);

    auto* inject = ui::card(this);
    auto* injectLayout = new QVBoxLayout(inject);
    injectLayout->setContentsMargins(16, 14, 16, 14);
    injectLayout->setSpacing(6);
    injectLayout->addWidget(ui::label(QStringLiteral("Injecter un événement"),
                                      QStringLiteral("sectionTitle"), inject));
    auto* typeRow = new QHBoxLayout;
    injectType_ = new QComboBox(inject);
    injectType_->setObjectName(QStringLiteral("injectType"));
    injectType_->addItems({QStringLiteral("host.failed"), QStringLiteral("host.recovered"),
                           QStringLiteral("zone.failed"), QStringLiteral("zone.recovered"),
                           QStringLiteral("link.latency"), QStringLiteral("link.loss"),
                           QStringLiteral("load.spike"), QStringLiteral("load.normal")});
    injectSubject_ = new QLineEdit(inject);
    injectSubject_->setObjectName(QStringLiteral("injectSubject"));
    injectSubject_->setPlaceholderText(QStringLiteral("Sujet · hôte, zone ou ressource"));
    injectSubject_->setMaxLength(128);
    typeRow->addWidget(injectType_, 1);
    typeRow->addWidget(injectSubject_, 2);
    injectLayout->addLayout(typeRow);
    injectDetail_ = new QPlainTextEdit(inject);
    injectDetail_->setObjectName(QStringLiteral("injectDetail"));
    injectDetail_->setPlainText(QStringLiteral("{}"));
    injectDetail_->setMaximumHeight(64);
    injectLayout->addWidget(injectDetail_);
    auto* injectButton = ui::button(QStringLiteral("Injecter"), QStringLiteral("secondary"),
                                    QStringLiteral("alert"), inject);
    injectButton->setObjectName(QStringLiteral("injectEventButton"));
    injectLayout->addWidget(injectButton, 0, Qt::AlignRight);
    top->addWidget(inject, 2);
    layout->addLayout(top);

    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(14);
    auto* timelineCard = ui::card(this);
    auto* timelineLayout = new QVBoxLayout(timelineCard);
    timelineLayout->setContentsMargins(16, 14, 16, 14);
    timelineLayout->setSpacing(8);
    auto* timelineHeader = new QHBoxLayout;
    timelineHeader->addWidget(ui::label(QStringLiteral("Chronologie observée"),
                                        QStringLiteral("sectionTitle"), timelineCard));
    timelineHeader->addStretch();
    auto* refresh = ui::button(QStringLiteral("Actualiser"), QStringLiteral("ghost"),
                               QStringLiteral("refresh"), timelineCard);
    timelineHeader->addWidget(refresh);
    timelineLayout->addLayout(timelineHeader);
    timeline_ = new QListWidget(timelineCard);
    timeline_->setObjectName(QStringLiteral("labTimeline"));
    timeline_->setMinimumHeight(180);
    timelineLayout->addWidget(timeline_, 1);
    bottom->addWidget(timelineCard, 2);

    auto* deployment = ui::card(this);
    auto* deploymentLayout = new QVBoxLayout(deployment);
    deploymentLayout->setContentsMargins(16, 14, 16, 14);
    deploymentLayout->setSpacing(6);
    deploymentLayout->addWidget(ui::label(QStringLiteral("Déploiement"), QStringLiteral("sectionTitle"), deployment));
    auto* idRow = new QHBoxLayout;
    deploymentId_ = new QLineEdit(deployment);
    deploymentId_->setObjectName(QStringLiteral("deploymentId"));
    deploymentId_->setPlaceholderText(QStringLiteral("Identifiant d’une ressource Deployment"));
    auto* inspect = ui::button(QStringLiteral("Inspecter"), QStringLiteral("secondary"), {}, deployment);
    inspect->setObjectName(QStringLiteral("inspectDeploymentButton"));
    idRow->addWidget(deploymentId_, 1);
    idRow->addWidget(inspect);
    deploymentLayout->addLayout(idRow);
    auto* revisionRow = new QHBoxLayout;
    revision_ = new QLineEdit(deployment);
    revision_->setObjectName(QStringLiteral("deploymentRevision"));
    revision_->setPlaceholderText(QStringLiteral("Révision cible · ex. rev-2"));
    revision_->setMaxLength(128);
    auto* revisionButton = ui::button(QStringLiteral("Demander"), QStringLiteral("ghost"), {}, deployment);
    revisionButton->setObjectName(QStringLiteral("deploymentRevisionButton"));
    revisionRow->addWidget(revision_, 1);
    revisionRow->addWidget(revisionButton);
    deploymentLayout->addLayout(revisionRow);
    auto* loadRow = new QHBoxLayout;
    loadPercent_ = new QSpinBox(deployment);
    loadPercent_->setObjectName(QStringLiteral("deploymentLoad"));
    loadPercent_->setRange(0, 100);
    loadPercent_->setValue(50);
    loadPercent_->setSuffix(QStringLiteral(" %"));
    auto* loadButton = ui::button(QStringLiteral("Observer la charge"), QStringLiteral("ghost"), {}, deployment);
    loadButton->setObjectName(QStringLiteral("deploymentLoadButton"));
    loadRow->addWidget(loadPercent_, 1);
    loadRow->addWidget(loadButton);
    deploymentLayout->addLayout(loadRow);
    auto* healthRow = new QHBoxLayout;
    replicaId_ = new QLineEdit(deployment);
    replicaId_->setObjectName(QStringLiteral("deploymentReplica"));
    replicaId_->setPlaceholderText(QStringLiteral("Réplica"));
    replicaHealthy_ = new QComboBox(deployment);
    replicaHealthy_->setObjectName(QStringLiteral("deploymentHealthy"));
    replicaHealthy_->addItems({QStringLiteral("Sain"), QStringLiteral("Dégradé")});
    auto* healthButton = ui::button(QStringLiteral("Appliquer"), QStringLiteral("ghost"), {}, deployment);
    healthButton->setObjectName(QStringLiteral("deploymentHealthButton"));
    healthRow->addWidget(replicaId_, 1);
    healthRow->addWidget(replicaHealthy_);
    healthRow->addWidget(healthButton);
    deploymentLayout->addLayout(healthRow);
    deploymentSummary_ = ui::label(QStringLiteral("Aucun déploiement inspecté."),
                                   QStringLiteral("tiny"), deployment);
    deploymentSummary_->setWordWrap(true);
    deploymentLayout->addWidget(deploymentSummary_);
    deploymentView_ = jsonView(deployment, QStringLiteral("deploymentView"));
    deploymentView_->setMinimumHeight(120);
    deploymentLayout->addWidget(deploymentView_, 1);
    auto* networkRow = new QHBoxLayout;
    networkId_ = new QLineEdit(deployment);
    networkId_->setObjectName(QStringLiteral("networkId"));
    networkId_->setPlaceholderText(QStringLiteral("Réseau"));
    networkCidr_ = new QLineEdit(deployment);
    networkCidr_->setObjectName(QStringLiteral("networkCidr"));
    networkCidr_->setPlaceholderText(QStringLiteral("10.20.0.0/24"));
    networkCidr_->setMaxLength(32);
    networkOwner_ = new QLineEdit(deployment);
    networkOwner_->setObjectName(QStringLiteral("networkOwner"));
    networkOwner_->setPlaceholderText(QStringLiteral("Propriétaire à allouer"));
    networkRow->addWidget(networkId_, 2);
    networkRow->addWidget(networkCidr_, 2);
    networkRow->addWidget(networkOwner_, 2);
    deploymentLayout->addLayout(networkRow);
    auto* networkButtons = new QHBoxLayout;
    auto* configure = ui::button(QStringLiteral("Configurer le CIDR"), QStringLiteral("ghost"), {}, deployment);
    configure->setObjectName(QStringLiteral("configureNetworkButton"));
    auto* allocate = ui::button(QStringLiteral("Allouer une adresse"), QStringLiteral("ghost"), {}, deployment);
    allocate->setObjectName(QStringLiteral("allocateNetworkButton"));
    networkButtons->addWidget(configure);
    networkButtons->addWidget(allocate);
    deploymentLayout->addLayout(networkButtons);
    bottom->addWidget(deployment, 3);
    layout->addLayout(bottom, 1);

    auto* demonstration = ui::card(this);
    demonstration->setObjectName(QStringLiteral("demonstrationCard"));
    auto* demonstrationLayout = new QVBoxLayout(demonstration);
    demonstrationLayout->setContentsMargins(16, 14, 16, 14);
    demonstrationLayout->setSpacing(8);
    demonstrationLayout->addWidget(ui::label(QStringLiteral("Parcours de soutenance"),
                                              QStringLiteral("sectionTitle"), demonstration));
    auto* scope = ui::label(
        QStringLiteral("Chaque lancement crée une fixture isolée et temporaire. Il ne modifie pas "
                       "la session active ni ses ressources. Les preuves ci-dessous décrivent "
                       "uniquement les scènes réellement exécutées."),
        QStringLiteral("tiny"), demonstration);
    scope->setWordWrap(true);
    demonstrationLayout->addWidget(scope);
    auto* runRow = new QHBoxLayout;
    demoScene_ = new QComboBox(demonstration);
    demoScene_->setObjectName(QStringLiteral("demoScene"));
    demoScene_->addItem(QStringLiteral("Toutes les scènes"), 0);
    for (int scene = 1; scene <= 7; ++scene)
        demoScene_->addItem(QStringLiteral("Scène %1").arg(scene), scene);
    demoSeed_ = new QLineEdit(demonstration);
    demoSeed_->setObjectName(QStringLiteral("demoSeed"));
    demoSeed_->setText(QStringLiteral("20261209"));
    demoSeed_->setPlaceholderText(QStringLiteral("Graine entière non signée"));
    demoSeed_->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[0-9]{1,20}")), demoSeed_));
    demoFlavor_ = new QLineEdit(demonstration);
    demoFlavor_->setObjectName(QStringLiteral("demoFlavor"));
    demoFlavor_->setText(QStringLiteral("standard-1"));
    demoFlavor_->setPlaceholderText(QStringLiteral("Gabarit · ex. standard-1"));
    demoFlavor_->setMaxLength(64);
    demoFlavor_->setValidator(new QRegularExpressionValidator(
        QRegularExpression(QStringLiteral("[A-Za-z0-9._-]{1,64}")), demoFlavor_));
    demoFaultHost_ = new QLineEdit(demonstration);
    demoFaultHost_->setObjectName(QStringLiteral("demoFaultHost"));
    demoFaultHost_->setPlaceholderText(QStringLiteral("Hôte à faire tomber · automatique"));
    demoFaultHost_->setMaxLength(128);
    demoRun_ = ui::button(QStringLiteral("Lancer"), QStringLiteral("primary"),
                          QStringLiteral("activity"), demonstration);
    demoRun_->setObjectName(QStringLiteral("demoRunButton"));
    runRow->addWidget(demoScene_, 1);
    runRow->addWidget(demoSeed_, 1);
    auto* optionsRow = new QHBoxLayout;
    optionsRow->addWidget(demoFlavor_, 1);
    optionsRow->addWidget(demoFaultHost_, 2);
    optionsRow->addWidget(demoRun_);
    demonstrationLayout->addLayout(runRow);
    demonstrationLayout->addLayout(optionsRow);
    demoStatus_ = ui::label(QStringLiteral("Aucun parcours exécuté."),
                            QStringLiteral("tiny"), demonstration);
    demoStatus_->setObjectName(QStringLiteral("demoStatus"));
    demoStatus_->setWordWrap(true);
    demonstrationLayout->addWidget(demoStatus_);
    demoEvidence_ = new QListWidget(demonstration);
    demoEvidence_->setObjectName(QStringLiteral("demoEvidence"));
    demoEvidence_->setMinimumHeight(120);
    demoEvidence_->setMaximumHeight(220);
    demoEvidence_->setWordWrap(true);
    demoEvidence_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    demonstrationLayout->addWidget(demoEvidence_);
    layout->addWidget(demonstration);

    connect(advance, &QPushButton::clicked, this, &LabPage::advanceSimulation);
    connect(injectButton, &QPushButton::clicked, this, &LabPage::injectEvent);
    connect(refresh, &QPushButton::clicked, this, [this] {
        if (api_.refreshAudit) api_.refreshAudit();
    });
    connect(inspect, &QPushButton::clicked, this, &LabPage::inspectDeployment);
    connect(revisionButton, &QPushButton::clicked, this,
            [this] { deploymentCommand(QStringLiteral("revision")); });
    connect(loadButton, &QPushButton::clicked, this,
            [this] { deploymentCommand(QStringLiteral("load")); });
    connect(healthButton, &QPushButton::clicked, this,
            [this] { deploymentCommand(QStringLiteral("health")); });
    connect(configure, &QPushButton::clicked, this, [this] {
        const auto id = networkId_->text().trimmed();
        const auto cidr = networkCidr_->text().trimmed();
        if (id.isEmpty() || cidr.isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Saisissez un réseau et un CIDR."), true);
            return;
        }
        api_.call(QStringLiteral("POST"), QStringLiteral("/networks/%1/configure").arg(id),
                  QJsonObject{{QStringLiteral("cidr"), cidr}},
                  [this](QByteArray, QString error) {
                      if (!error.isEmpty()) {
                          if (api_.notify) api_.notify(error, true);
                          return;
                      }
                      if (api_.notify) api_.notify(QStringLiteral("CIDR du réseau configuré par le moteur."), false);
                  });
    });
    connect(allocate, &QPushButton::clicked, this, [this] {
        const auto id = networkId_->text().trimmed();
        const auto owner = networkOwner_->text().trimmed();
        if (id.isEmpty() || owner.isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Saisissez un réseau et un propriétaire."), true);
            return;
        }
        api_.call(QStringLiteral("POST"), QStringLiteral("/networks/%1/allocate").arg(id),
                  QJsonObject{{QStringLiteral("ownerId"), owner}},
                  [this](QByteArray body, QString error) {
                      if (!error.isEmpty()) {
                          if (api_.notify) api_.notify(error, true);
                          return;
                      }
                      const auto object = pages::parseObject(body);
                      const auto address = object.value(QStringLiteral("address")).toString();
                      if (api_.notify)
                          api_.notify(address.isEmpty()
                                         ? QStringLiteral("Adresse allouée par le moteur.")
                                         : QStringLiteral("Adresse allouée : %1").arg(address), false);
                   });
    });
    connect(demoRun_, &QPushButton::clicked, this, &LabPage::runDemonstration);
}

LabPage::~LabPage() = default;

void LabPage::waitForDemonstrations() {
    waitForDemoWorkers();
}

void LabPage::reset() {
    timeline_->clear();
    deploymentSummary_->setText(QStringLiteral("Aucun déploiement inspecté."));
    deploymentView_->clear();
    deploymentId_->clear();
    replicaId_->clear();
    revision_->clear();
    networkId_->clear();
    networkCidr_->clear();
    networkOwner_->clear();
    demoEvidence_->clear();
    demoStatus_->setText(QStringLiteral("Aucun parcours exécuté."));
}

void LabPage::runDemonstration() {
    if (demoWorker_ != nullptr) return;
    bool seedOk = false;
    const auto seed = demoSeed_->text().toULongLong(&seedOk);
    if (!seedOk) {
        demoStatus_->setText(QStringLiteral("Saisissez une graine entière valide (0 à 18446744073709551615)."));
        return;
    }
    const auto flavor = demoFlavor_->text().trimmed();
    if (flavor.isEmpty() || flavor.size() > 64) {
        demoStatus_->setText(QStringLiteral("Saisissez un gabarit de 1 à 64 caractères."));
        return;
    }
    const auto faultHost = demoFaultHost_->text().trimmed();
    const int scene = demoScene_->currentData().toInt();
    nimbus::demo::Options options;
    options.seed = seed;
    options.flavor = flavor.toStdString();
    options.faultHost = faultHost.toStdString();
    demoEvidence_->clear();
    demoStatus_->setText(scene == 0 ? QStringLiteral("Exécution des sept scènes…")
                                    : QStringLiteral("Exécution de la scène %1…").arg(scene));
    demoRun_->setEnabled(false);
    const QPointer<LabPage> guard(this);
    auto* application = QCoreApplication::instance();
    demoWorker_ = QThread::create([guard, application, scene, options, seed] {
        nimbus::demo::CryptoThreadScope cryptoThread;
        const auto appendEvidence = [guard, application](const nimbus::demo::Evidence& evidence) {
            const auto text = QStringLiteral("%1 · %2 — %3")
                .arg(QString::fromStdString(evidence.category),
                     QString::fromStdString(evidence.label),
                     QString::fromStdString(evidence.detail));
            QMetaObject::invokeMethod(application, [guard, text, passed = evidence.passed] {
                if (!guard) return;
                auto* item = new QListWidgetItem(text.left(140), guard->demoEvidence_);
                item->setToolTip(text);
                const auto& palette = design::palette();
                item->setForeground(QColor(passed ? palette.success : palette.danger));
            }, Qt::QueuedConnection);
        };
        QString summary;
        if (scene == 0) {
            const auto report = nimbus::demo::runAll(options, appendEvidence);
            summary = QStringLiteral("%1 · graine %2 · %3 scène(s) exécutée(s)")
                .arg(report.passed ? QStringLiteral("Réussite") : QStringLiteral("Échec"))
                .arg(static_cast<qulonglong>(report.seed))
                .arg(static_cast<qulonglong>(report.scenes.size()));
        } else {
            const auto report = nimbus::demo::runScene(scene, options, appendEvidence);
            summary = QStringLiteral("%1 · scène %2 · graine %3")
                .arg(report.passed ? QStringLiteral("Réussite") : QStringLiteral("Échec"))
                .arg(report.scene)
                .arg(static_cast<qulonglong>(seed));
        }
        QMetaObject::invokeMethod(application, [guard, summary, passed = summary.startsWith(QStringLiteral("Réussite"))] {
            if (!guard) return;
            guard->demoStatus_->setText(summary);
            guard->demoStatus_->setProperty("tone", passed ? QStringLiteral("success") : QStringLiteral("danger"));
            theme::repolish(guard->demoStatus_);
            guard->demoRun_->setEnabled(true);
            guard->demoWorker_ = nullptr;
        }, Qt::QueuedConnection);
    });
    demoWorker_->setParent(application);
    registerDemoWorker(demoWorker_);
    connect(demoWorker_, &QThread::finished, demoWorker_, [worker = demoWorker_] {
        unregisterDemoWorker(worker);
    }, Qt::DirectConnection);
    connect(demoWorker_, &QThread::finished, demoWorker_, &QObject::deleteLater);
    connect(application, &QCoreApplication::aboutToQuit, demoWorker_,
            [] { waitForDemoWorkers(); }, Qt::DirectConnection);
    connect(application, &QObject::destroyed, demoWorker_,
            [] { waitForDemoWorkers(); }, Qt::DirectConnection);
    demoWorker_->start();
}

void LabPage::setRecentEvents(const QJsonArray& events) {
    if (timeline_ == nullptr) return;
    timeline_->clear();
    int shown = 0;
    for (const auto& value : events) {
        if (shown >= 80) break;
        timeline_->addItem(eventLine(value.toObject()));
        ++shown;
    }
    if (shown == 0) timeline_->addItem(QStringLiteral("Aucun événement retourné par le serveur."));
}

void LabPage::advanceSimulation() {
    api_.call(QStringLiteral("POST"), QStringLiteral("/simulation/advance"),
              QJsonObject{{QStringLiteral("milliseconds"), advanceMs_->value()}},
              [this](QByteArray, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  if (api_.notify)
                      api_.notify(QStringLiteral("Horloge simulée avancée de %1 ms.").arg(advanceMs_->value()), false);
                  if (api_.reloadResources) api_.reloadResources();
              });
}

void LabPage::injectEvent() {
    const auto subject = injectSubject_->text().trimmed();
    if (subject.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Saisissez le sujet de l’événement."), true);
        return;
    }
    bool ok = false;
    const auto detail = pages::parseObject(injectDetail_->toPlainText().toUtf8(), &ok);
    if (!ok) {
        if (api_.notify) api_.notify(QStringLiteral("Le détail doit être un objet JSON valide."), true);
        return;
    }
    const auto type = injectType_->currentText();
    api_.call(QStringLiteral("POST"), QStringLiteral("/simulation/inject"),
              QJsonObject{{QStringLiteral("type"), type},
                          {QStringLiteral("subject"), subject},
                          {QStringLiteral("detail"), QString::fromUtf8(QJsonDocument(detail).toJson(QJsonDocument::Compact))}},
              [this, type](QByteArray, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  if (api_.notify) api_.notify(QStringLiteral("Événement injecté : %1.").arg(type), false);
                  if (api_.reloadResources) api_.reloadResources();
              });
}

void LabPage::inspectDeployment() {
    const auto id = deploymentId_->text().trimmed();
    if (id.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Saisissez l’identifiant du déploiement."), true);
        return;
    }
    api_.call(QStringLiteral("GET"), QStringLiteral("/deployments/%1").arg(id), {},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      deploymentView_->setPlainText(error);
                      deploymentSummary_->setText(error);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  deploymentView_->setPlainText(QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Indented)));
                  deploymentSummary_->setText(
                      QStringLiteral("%1 · phase %2 · révision %3 → %4 · instances %5/%6 saines · rollbacks %7")
                          .arg(object.value(QStringLiteral("id")).toString(),
                               object.value(QStringLiteral("phase")).toString(),
                               object.value(QStringLiteral("currentRevision")).toString(),
                               object.value(QStringLiteral("targetRevision")).toString())
                          .arg(static_cast<qint64>(object.value(QStringLiteral("healthyInstances")).toDouble()))
                          .arg(static_cast<qint64>(object.value(QStringLiteral("observedInstances")).toDouble()))
                          .arg(static_cast<qint64>(object.value(QStringLiteral("rollbacks")).toDouble())));
              });
}

void LabPage::deploymentCommand(const QString& action) {
    const auto id = deploymentId_->text().trimmed();
    if (id.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Inspectez d’abord un déploiement."), true);
        return;
    }
    QJsonObject payload;
    if (action == QStringLiteral("revision")) {
        const auto revision = revision_->text().trimmed();
        if (revision.isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Saisissez une révision cible."), true);
            return;
        }
        payload.insert(QStringLiteral("revision"), revision);
    } else if (action == QStringLiteral("load")) {
        payload.insert(QStringLiteral("percent"), loadPercent_->value());
    } else {
        const auto replica = replicaId_->text().trimmed();
        if (replica.isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Saisissez l’identifiant du réplica."), true);
            return;
        }
        payload.insert(QStringLiteral("replicaId"), replica);
        payload.insert(QStringLiteral("healthy"), replicaHealthy_->currentIndex() == 0);
    }
    api_.call(QStringLiteral("POST"), QStringLiteral("/deployments/%1/%2").arg(id, action), payload,
              [this, action](QByteArray, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  if (api_.notify) api_.notify(QStringLiteral("Commande de déploiement acceptée : %1.").arg(action), false);
                  inspectDeployment();
              });
}

SettingsPage::SettingsPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("settingsPage"));
    auto* layout = pages::pageLayout(this);
    pages::addPageHeader(layout, QStringLiteral("Paramètres"),
                         QStringLiteral("Préférences locales de la console et état de la session. "
                                        "Aucune préférence n’altère les données du serveur."));

    auto* appearance = ui::card(this);
    auto* appearanceLayout = new QVBoxLayout(appearance);
    appearanceLayout->setContentsMargins(16, 14, 16, 14);
    appearanceLayout->setSpacing(10);
    appearanceLayout->addWidget(ui::label(QStringLiteral("Apparence et mouvement"),
                                          QStringLiteral("sectionTitle"), appearance));
    reduceMotion_ = new QCheckBox(QStringLiteral("Réduire les animations"), appearance);
    reduceMotion_->setObjectName(QStringLiteral("reduceMotionToggle"));
    reduceMotion_->setChecked(theme::reduceMotion());
    appearanceLayout->addWidget(reduceMotion_);
    appearanceLayout->addWidget(ui::label(
        QStringLiteral("Désactive la transition de page et le pouls de la topologie. "
                       "Les animations restent brèves (150–250 ms) par défaut."),
        QStringLiteral("tiny"), appearance));
    collapsedSidebar_ = new QCheckBox(QStringLiteral("Menu latéral compact"), appearance);
    collapsedSidebar_->setObjectName(QStringLiteral("sidebarCompactToggle"));
    collapsedSidebar_->setChecked(QSettings().value(QStringLiteral("ui/sidebarCollapsed"), false).toBool());
    appearanceLayout->addWidget(collapsedSidebar_);
    auto* reset = ui::button(QStringLiteral("Réinitialiser les préférences"), QStringLiteral("ghost"), {}, appearance);
    reset->setObjectName(QStringLiteral("resetPreferencesButton"));
    appearanceLayout->addWidget(reset, 0, Qt::AlignLeft);
    layout->addWidget(appearance);

    auto* session = ui::card(this);
    auto* sessionLayout = new QVBoxLayout(session);
    sessionLayout->setContentsMargins(16, 14, 16, 14);
    sessionLayout->setSpacing(8);
    sessionLayout->addWidget(ui::label(QStringLiteral("Session"), QStringLiteral("sectionTitle"), session));
    const auto sessionField = [&](const QString& caption, QLabel** target, const QString& objectName) {
        auto* row = new QHBoxLayout;
        auto* captionLabel = ui::label(caption, QStringLiteral("detailLabel"), session);
        captionLabel->setMinimumWidth(130);
        auto* value = ui::label(QStringLiteral("—"), QStringLiteral("detailValue"), session);
        value->setObjectName(objectName);
        row->addWidget(captionLabel);
        row->addWidget(value, 1);
        sessionLayout->addLayout(row);
        *target = value;
    };
    sessionField(QStringLiteral("État"), &sessionState_, QStringLiteral("sessionState"));
    sessionField(QStringLiteral("Clé de service"), &sessionUser_, QStringLiteral("sessionUser"));
    sessionField(QStringLiteral("Port local"), &sessionPort_, QStringLiteral("sessionPort"));
    auto* signOut = ui::button(QStringLiteral("Fermer la session"), QStringLiteral("danger"),
                               QStringLiteral("logout"), session);
    signOut->setObjectName(QStringLiteral("signOutButton"));
    sessionLayout->addWidget(signOut, 0, Qt::AlignLeft);
    layout->addWidget(session);

    auto* about = ui::card(this);
    auto* aboutLayout = new QHBoxLayout(about);
    aboutLayout->setContentsMargins(18, 16, 18, 16);
    aboutLayout->setSpacing(14);
    auto* mark = new QLabel(about);
    mark->setPixmap(QPixmap(QStringLiteral(":/assets/brand/logo-mark.svg"))
                        .scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    mark->setFixedSize(48, 48);
    aboutLayout->addWidget(mark, 0, Qt::AlignTop);
    auto* aboutText = new QVBoxLayout;
    aboutText->setSpacing(3);
    aboutText->addWidget(ui::label(QStringLiteral("Nimbus · Cloud Control Platform"),
                                   QStringLiteral("sectionTitle"), about));
    auto* description = ui::label(
        QStringLiteral("Console locale, hors ligne. Aucun appel de commande système ni service tiers. "
                       "Le design system et la palette sont documentés dans docs/DESIGN-SYSTEM.md."),
        QStringLiteral("muted"), about);
    description->setWordWrap(true);
    aboutText->addWidget(description);
    auto* version = ui::label(QStringLiteral("Version 0.1.0 · Qt 6 · interface C++17"),
                              QStringLiteral("tiny"), about);
    aboutText->addWidget(version);
    aboutLayout->addLayout(aboutText, 1);
    layout->addWidget(about);
    layout->addStretch();

    connect(reduceMotion_, &QCheckBox::toggled, this, [this](bool enabled) {
        theme::setReduceMotion(enabled);
        if (api_.notify)
            api_.notify(enabled ? QStringLiteral("Animations réduites.")
                                : QStringLiteral("Animations réactivées."), false);
    });
    connect(collapsedSidebar_, &QCheckBox::toggled, this, [this](bool collapsed) {
        QSettings().setValue(QStringLiteral("ui/sidebarCollapsed"), collapsed);
        if (api_.setSidebarCollapsed) api_.setSidebarCollapsed(collapsed);
    });
    connect(reset, &QPushButton::clicked, this, &SettingsPage::resetPreferences);
    connect(signOut, &QPushButton::clicked, this, [this] {
        if (api_.signOut) api_.signOut();
    });
}

void SettingsPage::setSession(bool connected, const QString& user, quint16 port) {
    sessionState_->setText(connected ? QStringLiteral("Active · signée") : QStringLiteral("Fermée"));
    sessionState_->setProperty("tone", connected ? QStringLiteral("success") : QStringLiteral("muted"));
    theme::repolish(sessionState_);
    sessionUser_->setText(user.isEmpty() ? QStringLiteral("—") : user);
    sessionPort_->setText(QString::number(port));
}

void SettingsPage::setSidebarCollapsed(bool collapsed) {
    if (collapsedSidebar_ == nullptr) return;
    const QSignalBlocker blocker(collapsedSidebar_);
    collapsedSidebar_->setChecked(collapsed);
}

void SettingsPage::resetPreferences() {
    QSettings settings;
    settings.setValue(QStringLiteral("ui/reduceMotion"), false);
    settings.setValue(QStringLiteral("ui/sidebarCollapsed"), false);
    {
        const QSignalBlocker a(reduceMotion_);
        const QSignalBlocker b(collapsedSidebar_);
        reduceMotion_->setChecked(false);
        collapsedSidebar_->setChecked(false);
    }
    if (api_.setSidebarCollapsed) api_.setSidebarCollapsed(false);
    if (api_.notify) api_.notify(QStringLiteral("Préférences locales réinitialisées."), false);
}

}  // namespace nimbus::console
