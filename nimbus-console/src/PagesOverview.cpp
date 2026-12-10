#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QDateTime>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QListWidget>
#include <QPushButton>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

QString jsonMetric(const QJsonObject& object, const char* key, const QString& fallback) {
    const auto value = object.value(QLatin1String(key));
    if (value.isDouble()) return QString::number(static_cast<qint64>(value.toDouble()));
    if (value.isString()) return value.toString();
    return fallback;
}

QString eventTime(qint64 at) {
    if (at > 100000000000LL)
        return QDateTime::fromMSecsSinceEpoch(at).toString(QStringLiteral("HH:mm:ss"));
    return QStringLiteral("t=%1").arg(at);
}

}  // namespace

OverviewPage::OverviewPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("overviewPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    demoChip_ = ui::pill(QStringLiteral("Données de démonstration"), QStringLiteral("warning"), actions);
    demoChip_->setObjectName(QStringLiteral("demoChip"));
    demoChip_->setToolTip(QStringLiteral("Le moteur a renvoyé des ressources créées par le jeu de démonstration local."));
    demoChip_->hide();
    actionLayout->addWidget(demoChip_);
    dashboardButton_ = ui::button(QStringLiteral("Actualiser les métriques"), QStringLiteral("secondary"),
                                  QStringLiteral("refresh"), actions);
    dashboardButton_->setObjectName(QStringLiteral("dashboardButton"));
    actionLayout->addWidget(dashboardButton_);
    pages::addPageHeader(layout, QStringLiteral("Vue d’ensemble"),
                         QStringLiteral("L’état réel du moteur et de votre locataire, sans indicateur inventé."),
                         {actions});

    dashboardSummary_ = ui::label(
        QStringLiteral("Aucune métrique chargée. Connectez-vous puis actualisez : les valeurs proviennent "
                       "exclusivement du service local."),
        QStringLiteral("dashboardSummary"), this);
    dashboardSummary_->setWordWrap(true);
    dashboardSummary_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(dashboardSummary_);

    auto* kpis = new QGridLayout;
    kpis->setHorizontalSpacing(14);
    kpis->setVerticalSpacing(14);
    resources_ = new KpiCard(QStringLiteral("Ressources"), QStringLiteral("Snapshot autorisé du locataire"),
                             QStringLiteral("server"), this);
    running_ = new KpiCard(QStringLiteral("En exécution"), QStringLiteral("État observé par le moteur"),
                           QStringLiteral("activity"), this);
    alerts_ = new KpiCard(QStringLiteral("Alertes actives"), QStringLiteral("Anomalies du journal d’audit"),
                          QStringLiteral("shield-check"), this);
    cost_ = new KpiCard(QStringLiteral("Coût"), QStringLiteral("Unités serveur · facture courante"),
                        QStringLiteral("billing"), this);
    kpis->addWidget(resources_, 0, 0);
    kpis->addWidget(running_, 0, 1);
    kpis->addWidget(alerts_, 0, 2);
    kpis->addWidget(cost_, 0, 3);
    for (int column = 0; column < 4; ++column) kpis->setColumnStretch(column, 1);
    layout->addLayout(kpis);

    auto* row = new QHBoxLayout;
    row->setSpacing(14);

    auto* capacity = ui::card(this);
    auto* capacityLayout = new QVBoxLayout(capacity);
    capacityLayout->setContentsMargins(18, 16, 18, 16);
    capacityLayout->setSpacing(10);
    auto* capacityAction = ui::button(QStringLiteral("Topologie"), QStringLiteral("ghost"),
                                      QStringLiteral("nav-topology"), capacity);
    capacityAction->setCursor(Qt::PointingHandCursor);
    (void)ui::cardHeader(capacityLayout, QStringLiteral("Capacité du moteur"),
                   QStringLiteral("Remplissage et fragmentation mesurés par le plan de contrôle."),
                   capacityAction);
    auto* gauges = new QHBoxLayout;
    gauges->setSpacing(8);
    fill_ = new GaugeWidget(QStringLiteral("Remplissage"), capacity);
    fragmentation_ = new GaugeWidget(QStringLiteral("Fragmentation"), capacity);
    gauges->addWidget(fill_, 1);
    gauges->addWidget(fragmentation_, 1);
    capacityLayout->addLayout(gauges);
    capacityLayout->addWidget(ui::divider(capacity));
    availability_ = ui::label(QStringLiteral("Métriques non chargées."), QStringLiteral("muted"), capacity);
    availability_->setWordWrap(true);
    capacityLayout->addWidget(availability_);
    auto* capacityNote = ui::label(
        QStringLiteral("Les jauges restent vides lorsque le service ne fournit pas ces mesures."),
        QStringLiteral("tiny"), capacity);
    capacityNote->setWordWrap(true);
    capacityLayout->addWidget(capacityNote);
    row->addWidget(capacity, 3);

    auto* recent = ui::card(this);
    auto* recentLayout = new QVBoxLayout(recent);
    recentLayout->setContentsMargins(18, 16, 18, 16);
    recentLayout->setSpacing(10);
    auto* journal = ui::button(QStringLiteral("Journal complet"), QStringLiteral("ghost"),
                               QStringLiteral("chevron-right"), recent);
    (void)ui::cardHeader(recentLayout, QStringLiteral("Activité récente"),
                   QStringLiteral("Derniers événements du journal durable."), journal);
    recent_ = new QListWidget(recent);
    recent_->setObjectName(QStringLiteral("recentEvents"));
    recent_->setMinimumHeight(170);
    recent_->setAlternatingRowColors(false);
    recentLayout->addWidget(recent_, 1);
    row->addWidget(recent, 2);
    layout->addLayout(row, 1);

    connect(dashboardButton_, &QPushButton::clicked, this, &OverviewPage::reloadDashboard);
    connect(capacityAction, &QPushButton::clicked, this, [this] { if (api_.navigate) api_.navigate(QStringLiteral("topology")); });
    connect(journal, &QPushButton::clicked, this, [this] { if (api_.navigate) api_.navigate(QStringLiteral("security")); });
}

void OverviewPage::reloadDashboard() {
    if (dashboardButton_ == nullptr || !dashboardButton_->isEnabled()) return;
    dashboardButton_->setEnabled(false);
    dashboardSummary_->setText(QStringLiteral("Lecture des métriques auprès du service local…"));
    api_.call(QStringLiteral("GET"), QStringLiteral("/dashboard"), {},
              [this](QByteArray body, QString error) {
                  dashboardButton_->setEnabled(true);
                  if (!error.isEmpty()) {
                      dashboardSummary_->setText(error);
                      availability_->setText(error);
                      return;
                  }
                  bool ok = false;
                  const auto object = pages::parseObject(body, &ok);
                  if (!ok) {
                      dashboardSummary_->setText(QStringLiteral("Réponse métrique illisible."));
                      return;
                  }
                  dashboardLoaded_ = true;
                  applyDashboard(object);
              });
}

void OverviewPage::applyDashboard(const QJsonObject& dashboard) {
    const auto scope = jsonMetric(dashboard, "scope", QStringLiteral("inconnu"));
    const auto fill = jsonMetric(dashboard, "fillRatioPermille", QStringLiteral("—"));
    const auto fragmentation = jsonMetric(dashboard, "fragmentationPermille", QStringLiteral("—"));
    const auto formatPermille = [](const QString& raw) {
        bool ok = false;
        const auto value = raw.toLongLong(&ok);
        return ok ? QStringLiteral("%1 %").arg(static_cast<double>(value) / 10.0, 0, 'f', 1) : raw;
    };
    const auto fillText = formatPermille(fill);
    const auto fragmentationText = formatPermille(fragmentation);
    const auto cost = jsonMetric(dashboard, "cost", QStringLiteral("—"));
    const auto calls = jsonMetric(dashboard, "callsPerSecondMilli", QStringLiteral("—"));
    const auto alerts = jsonMetric(dashboard, "activeAlerts", QStringLiteral("—"));
    const auto resourceCount = jsonMetric(dashboard, "resourceCount", QStringLiteral("—"));
    const auto runningCount = jsonMetric(dashboard, "runningResources", QStringLiteral("—"));
    const auto at = jsonMetric(dashboard, "at", QStringLiteral("—"));

    resources_->setValue(resourceCount);
    resources_->setHint(QStringLiteral("Snapshot autorisé · portée %1").arg(scope));
    running_->setValue(runningCount);
    running_->setStatus(QStringLiteral("observé"), QStringLiteral("success"));
    alerts_->setValue(alerts);
    alerts_->setStatus(alerts == QStringLiteral("0") ? QStringLiteral("aucune") : QStringLiteral("à examiner"),
                       alerts == QStringLiteral("0") ? QStringLiteral("success") : QStringLiteral("warning"));
    cost_->setValue(ui::groupDigits(cost.toLongLong()));
    cost_->setHint(QStringLiteral("Unités serveur · tick %1").arg(at));

    bool fillOk = false;
    const auto fillValue = fill.toLongLong(&fillOk);
    fill_->setValue(fillOk ? static_cast<int>(fillValue) : 0, fillOk);
    bool fragmentationOk = false;
    const auto fragmentationValue = fragmentation.toLongLong(&fragmentationOk);
    fragmentation_->setValue(fragmentationOk ? static_cast<int>(fragmentationValue) : 0, fragmentationOk);

    const auto reserved = dashboard.value(QStringLiteral("reservedCapacity")).toObject();
    availability_->setText(
        QStringLiteral("CPU réservé : %1 m · RAM : %2 MiB · Stockage : %3 MiB")
            .arg(ui::groupDigits(static_cast<qint64>(reserved.value(QStringLiteral("cpuMilli")).toDouble())))
            .arg(ui::groupDigits(static_cast<qint64>(reserved.value(QStringLiteral("ramMiB")).toDouble())))
            .arg(ui::groupDigits(static_cast<qint64>(reserved.value(QStringLiteral("storageMiB")).toDouble()))));

    dashboardSummary_->setText(
        QStringLiteral("Portée : %1   ·   Remplissage : %2   ·   Fragmentation : %3\n"
                       "Coût : %4   ·   Appels/s × 1000 : %5   ·   Alertes : %6\n"
                       "Ressources : %7   ·   En exécution : %8   ·   Tick : %9")
            .arg(scope, fillText, fragmentationText, cost, calls, alerts, resourceCount, runningCount, at));
}

void OverviewPage::setResourceCounts(int total, int running, bool demo) {
    if (!dashboardLoaded_) {
        resources_->setValue(QString::number(total));
        running_->setValue(QString::number(running));
    }
    if (demoChip_ != nullptr) demoChip_->setVisible(demo);
}

void OverviewPage::reset() {
    dashboardLoaded_ = false;
    dashboardSummary_->setText(
        QStringLiteral("Aucune métrique chargée. Connectez-vous puis actualisez : les valeurs proviennent "
                       "exclusivement du service local."));
    resources_->setValue(QStringLiteral("—"));
    resources_->setHint(QStringLiteral("Snapshot autorisé du locataire"));
    running_->setValue(QStringLiteral("—"));
    running_->setStatus({}, QStringLiteral("neutral"));
    alerts_->setValue(QStringLiteral("—"));
    alerts_->setStatus({}, QStringLiteral("neutral"));
    cost_->setValue(QStringLiteral("—"));
    cost_->setHint(QStringLiteral("Unités serveur · facture courante"));
    fill_->setValue(0, false);
    fragmentation_->setValue(0, false);
    availability_->setText(QStringLiteral("Métriques non chargées."));
    recent_->clear();
    if (demoChip_ != nullptr) demoChip_->hide();
}

void OverviewPage::setRecentEvents(const QJsonArray& events) {
    if (recent_ == nullptr) return;
    recent_->clear();
    int shown = 0;
    for (const auto& value : events) {
        if (shown >= 6) break;
        const auto event = value.toObject();
        const auto at = static_cast<qint64>(event.value(QStringLiteral("at")).toDouble());
        const auto result = static_cast<int>(event.value(QStringLiteral("result")).toDouble());
        auto* item = new QListWidgetItem(recent_);
        item->setText(QStringLiteral("%1   %2 %3\n%4")
                          .arg(eventTime(at),
                               event.value(QStringLiteral("method")).toString(),
                               event.value(QStringLiteral("path")).toString(),
                               event.value(QStringLiteral("host")).toString(QStringLiteral("local"))));
        item->setIcon(ui::icon(result == 0 ? QStringLiteral("check") : QStringLiteral("alert")));
        item->setForeground(QColor(result == 0 ? design::palette().textPrimary
                                               : design::palette().danger));
        ++shown;
    }
    if (shown == 0) {
        auto* item = new QListWidgetItem(QStringLiteral("Aucun événement retourné par le serveur."), recent_);
        item->setForeground(QColor(design::palette().textSecondary));
    }
}

}  // namespace nimbus::console
