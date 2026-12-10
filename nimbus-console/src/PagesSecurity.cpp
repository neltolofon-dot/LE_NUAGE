#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QComboBox>
#include <QDateTime>
#include <QFile>
#include <QFileDialog>
#include <QFontMetrics>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

QString auditTime(qint64 at) {
    if (at > 100000000000LL)
        return QDateTime::fromMSecsSinceEpoch(at).toString(QStringLiteral("dd/MM HH:mm:ss"));
    return QStringLiteral("t=%1").arg(at);
}

QString anomalyKind(int kind) {
    return QStringLiteral("Type %1").arg(kind);
}

QColor severityColor(int severity) {
    const auto& c = design::palette();
    if (severity >= 4) return QColor(c.danger);
    if (severity == 3) return QColor(c.warning);
    if (severity == 2) return QColor(c.primary);
    return QColor(c.textSecondary);
}

}  // namespace

PrivilegePathWidget::PrivilegePathWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(210);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    setAccessibleName(QStringLiteral("Chemins d’escalade de privilèges calculés par le serveur"));
}

void PrivilegePathWidget::setPaths(const QJsonArray& paths) {
    paths_ = paths;
    updateGeometry();
    update();
}

void PrivilegePathWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto& c = design::palette();
    p.setPen(QPen(QColor(c.border), 1));
    p.setBrush(QColor(QStringLiteral("#FBFCFE")));
    p.drawRoundedRect(rect().adjusted(0, 0, -1, -1), 10, 10);
    if (paths_.isEmpty()) {
        p.setPen(QColor(c.textSecondary));
        p.drawText(rect().adjusted(18, 18, -18, -18), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("Aucun chemin d’escalade retourné par l’analyseur. "
                                  "Lancez une analyse pour interroger le moteur IAM."));
        return;
    }
    const QFont base = font();
    QFont title = base;
    title.setPixelSize(12);
    title.setWeight(QFont::DemiBold);
    const QFontMetrics titleMetrics(title);
    QFont small = base;
    small.setPixelSize(10);
    const QFontMetrics smallMetrics(small);
    const int rows = qMin(4, paths_.size());
    const qreal rowHeight = (height() - 12.0) / rows;
    for (int index = 0; index < rows; ++index) {
        const auto path = paths_.at(index).toObject();
        const int severity = path.value(QStringLiteral("severity")).toInt();
        const auto steps = path.value(QStringLiteral("steps")).toArray();
        const qreal top = 6 + index * rowHeight;
        p.setPen(Qt::NoPen);
        p.setBrush(severityColor(severity));
        p.drawEllipse(QPointF(15, top + rowHeight / 2.0), 4, 4);
        QFont stepFont = small;
        p.setFont(stepFont);
        p.setPen(QColor(c.textPrimary));
        qreal x = 28;
        const qreal available = width() - 42.0;
        const int count = qMax(1, steps.size());
        const qreal boxWidth = qMax<qreal>(64, (available - (count - 1) * 18.0) / count);
        for (int step = 0; step < steps.size() && step < 5; ++step) {
            const QString text = steps.at(step).toString();
            const QRectF box(x, top + 9, qMin<qreal>(boxWidth, x + boxWidth > width() - 12 ? width() - 12 - x : boxWidth), rowHeight - 30);
            if (box.width() < 24) break;
            p.setPen(QPen(QColor(c.border), 1));
            p.setBrush(QColor(c.surface));
            p.drawRoundedRect(box, 6, 6);
            p.setPen(QColor(c.textSecondary));
            p.drawText(box.adjusted(7, 0, -7, 0), Qt::AlignLeft | Qt::AlignVCenter,
                       smallMetrics.elidedText(text, Qt::ElideRight, int(box.width() - 14)));
            x = box.right();
            if (step + 1 < steps.size()) {
                p.setPen(QPen(QColor(c.borderStrong), 1.2));
                p.drawLine(QPointF(x + 3, box.center().y()), QPointF(x + 15, box.center().y()));
                p.drawLine(QPointF(x + 11, box.center().y() - 4), QPointF(x + 15, box.center().y()));
                p.drawLine(QPointF(x + 11, box.center().y() + 4), QPointF(x + 15, box.center().y()));
                x += 18;
            }
        }
        p.setFont(title);
        p.setPen(QColor(c.textPrimary));
        const auto kindText = QStringLiteral("Chemin %1 · sévérité %2")
                                  .arg(index + 1)
                                  .arg(severity > 0 ? QString::number(severity) : QStringLiteral("—"));
        p.drawText(QRectF(28, top + rowHeight - 22, width() - 42, 14),
                   Qt::AlignLeft | Qt::AlignVCenter,
                   titleMetrics.elidedText(kindText, Qt::ElideRight, width() - 42));
        const auto explanation = path.value(QStringLiteral("explanation")).toString();
        if (!explanation.isEmpty()) {
            p.setFont(small);
            p.setPen(QColor(c.textSecondary));
            p.drawText(QRectF(130, top + rowHeight - 22, width() - 144, 14),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       smallMetrics.elidedText(explanation, Qt::ElideRight, width() - 144));
        }
    }
}

SecurityPage::SecurityPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("securityPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    auto* exportButton = ui::button(QStringLiteral("Exporter CSV"), QStringLiteral("secondary"),
                                    QStringLiteral("download"), actions);
    exportButton->setObjectName(QStringLiteral("exportCsvButton"));
    actionLayout->addWidget(exportButton);
    auto* analyze = ui::button(QStringLiteral("Analyser les privilèges"), QStringLiteral("primary"),
                               QStringLiteral("key"), actions);
    analyze->setObjectName(QStringLiteral("analyzePrivilegesButton"));
    actionLayout->addWidget(analyze);
    pages::addPageHeader(layout, QStringLiteral("Centre de sécurité"),
                         QStringLiteral("Journal durable, anomalies et chemins d’escalade calculés par le service."),
                         {actions});

    counts_ = ui::label(QStringLiteral("Journal non chargé."), QStringLiteral("chip"), this);
    layout->addWidget(counts_, 0, Qt::AlignLeft);

    auto* auditCard = ui::card(this);
    auto* auditLayout = new QVBoxLayout(auditCard);
    auditLayout->setContentsMargins(14, 12, 14, 12);
    auditLayout->setSpacing(8);
    auto* auditHeader = new QHBoxLayout;
    auditHeader->addWidget(ui::label(QStringLiteral("Journal d’audit"), QStringLiteral("sectionTitle"), auditCard));
    auditHeader->addStretch();
    auditFilter_ = new QLineEdit(auditCard);
    auditFilter_->setObjectName(QStringLiteral("auditFilter"));
    auditFilter_->setPlaceholderText(QStringLiteral("Filtrer acteur, route, hôte…"));
    auditFilter_->setClearButtonEnabled(true);
    auditFilter_->setMaximumWidth(300);
    auditHeader->addWidget(auditFilter_);
    resultFilter_ = new QComboBox(auditCard);
    resultFilter_->setObjectName(QStringLiteral("auditResultFilter"));
    resultFilter_->addItems({QStringLiteral("Tous"), QStringLiteral("Succès"),
                             QStringLiteral("Refusé"), QStringLiteral("Anomalies")});
    auditHeader->addWidget(resultFilter_);
    auditLayout->addLayout(auditHeader);
    auditTable_ = pages::makeTable(5, {QStringLiteral("HEURE"), QStringLiteral("ACTION"),
                                       QStringLiteral("RESSOURCE"), QStringLiteral("RÉSULTAT"),
                                       QStringLiteral("HÔTE")}, auditCard);
    auditTable_->setObjectName(QStringLiteral("auditTable"));
    auditTable_->setMinimumHeight(190);
    auditLayout->addWidget(auditTable_, 1);
    layout->addWidget(auditCard, 3);

    auto* privilegeCard = ui::card(this);
    auto* privilegeLayout = new QVBoxLayout(privilegeCard);
    privilegeLayout->setContentsMargins(14, 12, 14, 12);
    privilegeLayout->setSpacing(8);
    auto* privilegeHeader = new QHBoxLayout;
    privilegeHeader->addWidget(ui::label(QStringLiteral("Chemins de privilèges"),
                                         QStringLiteral("sectionTitle"), privilegeCard));
    privilegeSummary_ = ui::label(QStringLiteral("Analyse non lancée."), QStringLiteral("sectionHint"), privilegeCard);
    privilegeHeader->addWidget(privilegeSummary_);
    privilegeHeader->addStretch();
    privilegeLayout->addLayout(privilegeHeader);
    auto* questionRow = new QHBoxLayout;
    question_ = new QLineEdit(privilegeCard);
    question_->setObjectName(QStringLiteral("privilegeQuestion"));
    question_->setPlaceholderText(QStringLiteral("Ex. Qui peut assumer un rôle d’administration ?"));
    question_->setMaxLength(256);
    auto* ask = ui::button(QStringLiteral("Analyser la question"), QStringLiteral("secondary"),
                           QStringLiteral("search"), privilegeCard);
    ask->setObjectName(QStringLiteral("privilegeQuestionButton"));
    questionRow->addWidget(question_, 1);
    questionRow->addWidget(ask);
    privilegeLayout->addLayout(questionRow);
    pathView_ = new PrivilegePathWidget(privilegeCard);
    pathView_->setObjectName(QStringLiteral("privilegePaths"));
    privilegeLayout->addWidget(pathView_, 1);
    privilegeAnswer_ = ui::label(QStringLiteral("—"), QStringLiteral("detailValue"), privilegeCard);
    privilegeAnswer_->setWordWrap(true);
    privilegeLayout->addWidget(privilegeAnswer_);
    privilegeExplanations_ = new QListWidget(privilegeCard);
    privilegeExplanations_->setObjectName(QStringLiteral("privilegeExplanations"));
    privilegeExplanations_->setMaximumHeight(90);
    privilegeLayout->addWidget(privilegeExplanations_);
    layout->addWidget(privilegeCard, 2);

    connect(exportButton, &QPushButton::clicked, this, &SecurityPage::exportCsv);
    connect(analyze, &QPushButton::clicked, this, &SecurityPage::loadPrivileges);
    connect(ask, &QPushButton::clicked, this, &SecurityPage::simulateQuestion);
    connect(auditFilter_, &QLineEdit::textChanged, this, [this] { applyFilters(); });
    connect(resultFilter_, &QComboBox::currentTextChanged, this, [this] { applyFilters(); });
}

void SecurityPage::ensureLoaded() {
    if (counts_->text() == QStringLiteral("Journal non chargé.") && api_.refreshAudit)
        api_.refreshAudit();
}

void SecurityPage::reset() {
    events_ = {};
    anomalies_ = {};
    privilegePaths_ = {};
    auditTable_->setRowCount(0);
    counts_->setText(QStringLiteral("Journal non chargé."));
    counts_->setProperty("tone", QStringLiteral("muted"));
    theme::repolish(counts_);
    pathView_->setPaths({});
    privilegeSummary_->setText(QStringLiteral("Analyse non lancée."));
    privilegeAnswer_->setText(QStringLiteral("—"));
    privilegeExplanations_->clear();
    auditFilter_->clear();
    resultFilter_->setCurrentIndex(0);
}

void SecurityPage::applyAudit(const QJsonArray& events, const QJsonArray& anomalies) {
    events_ = events;
    anomalies_ = anomalies;
    const int total = events.size() + anomalies.size();
    auditTable_->setRowCount(total);
    int row = 0;
    for (const auto& value : events) {
        const auto event = value.toObject();
        const int result = static_cast<int>(event.value(QStringLiteral("result")).toDouble());
        const auto at = static_cast<qint64>(event.value(QStringLiteral("at")).toDouble());
        const auto method = event.value(QStringLiteral("method")).toString();
        const auto path = event.value(QStringLiteral("path")).toString();
        auto* timeItem = new QTableWidgetItem(auditTime(at));
        auto* actionItem = new QTableWidgetItem(method + QLatin1Char(' ') + path);
        auto* resourceItem = new QTableWidgetItem(pages::shortId(path, 44));
        auto* resultItem = new QTableWidgetItem(pages::resultText(result));
        auto* hostItem = new QTableWidgetItem(event.value(QStringLiteral("host")).toString(QStringLiteral("local")));
        resultItem->setForeground(QColor(result == 0 ? design::palette().success : design::palette().danger));
        timeItem->setData(Qt::UserRole, result);
        timeItem->setData(Qt::UserRole + 1, false);
        auditTable_->setItem(row, 0, timeItem);
        auditTable_->setItem(row, 1, actionItem);
        auditTable_->setItem(row, 2, resourceItem);
        auditTable_->setItem(row, 3, resultItem);
        auditTable_->setItem(row, 4, hostItem);
        ++row;
    }
    for (const auto& value : anomalies) {
        const auto anomaly = value.toObject();
        const auto at = static_cast<qint64>(anomaly.value(QStringLiteral("at")).toDouble());
        auto* timeItem = new QTableWidgetItem(auditTime(at));
        auto* actionItem = new QTableWidgetItem(QStringLiteral("ANOMALIE · %1")
            .arg(anomalyKind(static_cast<int>(anomaly.value(QStringLiteral("kind")).toDouble()))));
        auto* resourceItem = new QTableWidgetItem(anomaly.value(QStringLiteral("detail")).toString());
        auto* resultItem = new QTableWidgetItem(QStringLiteral("Confiance %1 %")
            .arg(qBound(0, static_cast<int>(anomaly.value(QStringLiteral("confidence")).toDouble()), 100)));
        auto* hostItem = new QTableWidgetItem(anomaly.value(QStringLiteral("host")).toString(QStringLiteral("local")));
        resultItem->setForeground(QColor(design::palette().warning));
        timeItem->setData(Qt::UserRole, -1);
        timeItem->setData(Qt::UserRole + 1, true);
        auditTable_->setItem(row, 0, timeItem);
        auditTable_->setItem(row, 1, actionItem);
        auditTable_->setItem(row, 2, resourceItem);
        auditTable_->setItem(row, 3, resultItem);
        auditTable_->setItem(row, 4, hostItem);
        ++row;
    }
    counts_->setText(events.isEmpty() && anomalies.isEmpty()
        ? QStringLiteral("Aucun événement retourné par le service.")
        : QStringLiteral("%1 événement(s) · %2 anomalie(s) · journal durable")
              .arg(events.size()).arg(anomalies.size()));
    applyFilters();
}

void SecurityPage::applyFilters() {
    if (auditTable_ == nullptr) return;
    const auto text = auditFilter_->text().trimmed();
    const auto mode = resultFilter_->currentText();
    for (int row = 0; row < auditTable_->rowCount(); ++row) {
        const auto* item = auditTable_->item(row, 0);
        if (item == nullptr) continue;
        const int result = item->data(Qt::UserRole).toInt();
        const bool anomaly = item->data(Qt::UserRole + 1).toBool();
        bool visible = true;
        if (!text.isEmpty()) {
            bool found = false;
            for (int column = 0; column < auditTable_->columnCount(); ++column) {
                const auto* cell = auditTable_->item(row, column);
                if (cell != nullptr && cell->text().contains(text, Qt::CaseInsensitive)) {
                    found = true;
                    break;
                }
            }
            visible = found;
        }
        if (visible && mode == QStringLiteral("Succès")) visible = result == 0;
        if (visible && mode == QStringLiteral("Refusé")) visible = result > 0;
        if (visible && mode == QStringLiteral("Anomalies")) visible = anomaly;
        auditTable_->setRowHidden(row, !visible);
    }
}

void SecurityPage::exportCsv() {
    if (api_.notify) api_.notify(QStringLiteral("Préparation de l’export CSV…"), false);
    api_.call(QStringLiteral("GET"), QStringLiteral("/audit.csv"), {},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  const auto csv = object.value(QStringLiteral("csv")).toString();
                  if (csv.isEmpty()) {
                      if (api_.notify) api_.notify(QStringLiteral("Le serveur n’a renvoyé aucune ligne CSV."), true);
                      return;
                  }
                  const auto path = QFileDialog::getSaveFileName(this, QStringLiteral("Exporter le journal"),
                                                                 QStringLiteral("nimbus-audit.csv"),
                                                                 QStringLiteral("CSV (*.csv)"));
                  if (path.isEmpty()) return;
                  QFile file(path);
                  if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                      if (api_.notify) api_.notify(QStringLiteral("Impossible d’écrire le fichier CSV."), true);
                      return;
                  }
                  file.write(csv.toUtf8());
                  if (api_.notify) api_.notify(QStringLiteral("Journal exporté : %1").arg(path), false);
              });
}

void SecurityPage::loadPrivileges() {
    privilegeSummary_->setText(QStringLiteral("Analyse en cours…"));
    api_.call(QStringLiteral("GET"), QStringLiteral("/privileges"), {},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      privilegeSummary_->setText(error);
                      return;
                  }
                  bool ok = false;
                  const auto object = pages::parseObject(body, &ok);
                  if (!ok) {
                      privilegeSummary_->setText(QStringLiteral("Réponse d’analyse illisible."));
                      return;
                  }
                  privilegePaths_ = object.value(QStringLiteral("paths")).toArray();
                  pathView_->setPaths(privilegePaths_);
                  const auto findings = object.value(QStringLiteral("findings")).toArray().size();
                  privilegeSummary_->setText(QStringLiteral("%1 chemin(s) · %2 constat(s)")
                                                 .arg(privilegePaths_.size()).arg(findings));
                  privilegeExplanations_->clear();
                  for (const auto& value : object.value(QStringLiteral("findings")).toArray())
                      privilegeExplanations_->addItem(value.toString());
                  if (api_.notify)
                      api_.notify(QStringLiteral("Analyse de privilèges terminée : %1 chemin(s).")
                                      .arg(privilegePaths_.size()), false);
              });
}

void SecurityPage::simulateQuestion() {
    const auto question = question_->text().trimmed();
    if (question.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Saisissez une question de privilège."), true);
        return;
    }
    privilegeAnswer_->setText(QStringLiteral("Interrogation du moteur IAM…"));
    privilegeExplanations_->clear();
    api_.call(QStringLiteral("POST"), QStringLiteral("/privileges/simulate"),
              QJsonObject{{QStringLiteral("question"), question}},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      privilegeAnswer_->setText(error);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  privilegeAnswer_->setText(object.value(QStringLiteral("answer")).toString());
                  for (const auto& explanation : object.value(QStringLiteral("explanations")).toArray())
                      privilegeExplanations_->addItem(explanation.toString());
              });
}

}  // namespace nimbus::console
