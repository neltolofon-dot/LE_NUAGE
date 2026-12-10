#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QDateTime>
#include <QDialog>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

QString stamp(qint64 value) {
    if (value <= 0) return QStringLiteral("—");
    if (value > 100000000000LL)
        return QDateTime::fromMSecsSinceEpoch(value).toString(QStringLiteral("dd/MM/yyyy HH:mm"));
    return QStringLiteral("t=%1").arg(value);
}

}  // namespace

SecretsPage::SecretsPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("secretsPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    auto* refresh = ui::button(QStringLiteral("Actualiser"), QStringLiteral("secondary"),
                               QStringLiteral("refresh"), actions);
    refresh->setObjectName(QStringLiteral("secretsRefreshButton"));
    actionLayout->addWidget(refresh);
    auto* create = ui::button(QStringLiteral("Nouveau secret"), QStringLiteral("primary"),
                              QStringLiteral("plus"), actions);
    create->setObjectName(QStringLiteral("createSecretButton"));
    actionLayout->addWidget(create);
    pages::addPageHeader(layout, QStringLiteral("Coffre de secrets"),
                         QStringLiteral("Valeurs chiffrées par le serveur. Une valeur révélée est masquée après 15 secondes."),
                         {actions});

    auto* row = new QHBoxLayout;
    row->setSpacing(14);
    auto* tableCard = ui::card(this);
    auto* tableLayout = new QVBoxLayout(tableCard);
    tableLayout->setContentsMargins(12, 12, 12, 12);
    tableLayout->setSpacing(8);
    tableLayout->addWidget(ui::label(QStringLiteral("Secrets du locataire"), QStringLiteral("sectionTitle"), tableCard));
    table_ = pages::makeTable(4, {QStringLiteral("NOM"), QStringLiteral("VERSION"),
                                  QStringLiteral("CRÉÉ"), QStringLiteral("ROTÉ")}, tableCard);
    table_->setObjectName(QStringLiteral("secretsTable"));
    tableLayout->addWidget(table_, 1);
    tableLayout->addWidget(ui::label(
        QStringLiteral("La liste ne contient jamais de valeur en clair. Seule une lecture explicite, auditée, "
                       "révèle ponctuellement un secret."),
        QStringLiteral("tiny"), tableCard));
    row->addWidget(tableCard, 3);

    auto* details = ui::card(this);
    details->setMinimumWidth(330);
    details->setMaximumWidth(390);
    auto* detailsLayout = new QVBoxLayout(details);
    detailsLayout->setContentsMargins(16, 14, 16, 14);
    detailsLayout->setSpacing(4);
    detailsLayout->addWidget(ui::label(QStringLiteral("DÉTAIL"), QStringLiteral("eyebrow"), details));
    detailName_ = ui::label(QStringLiteral("Aucun secret sélectionné"), QStringLiteral("sectionTitle"), details);
    detailName_->setWordWrap(true);
    detailsLayout->addWidget(detailName_);
    detailsLayout->addWidget(ui::divider(details));
    detailsLayout->addSpacing(6);
    const auto field = [&](const QString& caption, QLabel** value, const QString& objectName = QStringLiteral("detailValue")) {
        detailsLayout->addWidget(ui::label(caption, QStringLiteral("detailLabel"), details));
        auto* label = ui::label(QStringLiteral("—"), objectName, details);
        label->setWordWrap(true);
        label->setTextInteractionFlags(Qt::TextSelectableByMouse);
        detailsLayout->addWidget(label);
        detailsLayout->addSpacing(6);
        *value = label;
    };
    field(QStringLiteral("Identifiant"), &detailId_, QStringLiteral("mono"));
    field(QStringLiteral("Version active"), &detailVersion_);
    field(QStringLiteral("Dernière rotation"), &detailRotated_);
    detailsLayout->addWidget(ui::label(QStringLiteral("Valeur révélée · temporaire"),
                                       QStringLiteral("detailLabel"), details));
    revealed_ = new QLineEdit(details);
    revealed_->setObjectName(QStringLiteral("revealedSecret"));
    revealed_->setReadOnly(true);
    revealed_->setPlaceholderText(QStringLiteral("Masquée — action explicite requise"));
    detailsLayout->addWidget(revealed_);
    auto* actionsRow = new QHBoxLayout;
    revealButton_ = ui::button(QStringLiteral("Révéler"), QStringLiteral("secondary"),
                               QStringLiteral("eye"), details);
    revealButton_->setObjectName(QStringLiteral("revealSecretButton"));
    revealButton_->setEnabled(false);
    actionsRow->addWidget(revealButton_);
    rotateButton_ = ui::button(QStringLiteral("Rotation"), QStringLiteral("danger"),
                               QStringLiteral("rotate"), details);
    rotateButton_->setObjectName(QStringLiteral("rotateSecretButton"));
    rotateButton_->setEnabled(false);
    actionsRow->addWidget(rotateButton_);
    detailsLayout->addLayout(actionsRow);
    versionsButton_ = ui::button(QStringLiteral("Historique des versions"), QStringLiteral("ghost"),
                                 QStringLiteral("rotate"), details);
    versionsButton_->setObjectName(QStringLiteral("secretVersionsButton"));
    versionsButton_->setEnabled(false);
    detailsLayout->addWidget(versionsButton_);
    detailsLayout->addSpacing(4);
    versions_ = pages::makeTable(3, {QStringLiteral("VERSION"), QStringLiteral("CRÉÉ"), QStringLiteral("ACTIVE")}, details);
    versions_->setObjectName(QStringLiteral("secretVersions"));
    versions_->setMinimumHeight(140);
    detailsLayout->addWidget(versions_, 1);
    row->addWidget(details, 2);
    layout->addLayout(row, 1);

    hideTimer_ = new QTimer(this);
    hideTimer_->setSingleShot(true);
    hideTimer_->setInterval(15000);
    connect(hideTimer_, &QTimer::timeout, this, &SecretsPage::clearReveal);
    connect(refresh, &QPushButton::clicked, this, &SecretsPage::loadSecrets);
    connect(table_, &QTableWidget::currentCellChanged, this,
            [this](int row, int, int, int) { selectSecret(row); });
    connect(revealButton_, &QPushButton::clicked, this, &SecretsPage::revealSelected);
    connect(rotateButton_, &QPushButton::clicked, this, &SecretsPage::rotateSelected);
    connect(versionsButton_, &QPushButton::clicked, this, &SecretsPage::showVersions);
    connect(create, &QPushButton::clicked, this, [this] {
        if (createDialog_ == nullptr) {
            createDialog_ = new CreateSecretDialog(this);
            connect(createDialog_, &QDialog::accepted, this, [this] {
                const auto payload = createDialog_->payload();
                const auto name = payload.value(QStringLiteral("name")).toString();
                api_.call(QStringLiteral("POST"), QStringLiteral("/secrets"), payload,
                          [this, name](QByteArray, QString error) {
                              if (!error.isEmpty()) {
                                  if (api_.notify) api_.notify(error, true);
                                  return;
                              }
                              revealed_->clear();
                              if (api_.notify) api_.notify(QStringLiteral("Secret créé : %1.").arg(name), false);
                              loadSecrets();
                          });
            });
        }
        createDialog_->reset();
        createDialog_->open();
    });
}

void SecretsPage::ensureLoaded() {
    if (!loaded_ && !loading_) loadSecrets();
}

void SecretsPage::loadSecrets() {
    if (loading_) return;
    loading_ = true;
    if (api_.notify) api_.notify(QStringLiteral("Lecture de la liste des secrets…"), false);
    api_.call(QStringLiteral("GET"), QStringLiteral("/secrets"), {},
              [this](QByteArray body, QString error) {
                  loading_ = false;
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  applySecrets(body);
                  if (api_.notify)
                      api_.notify(QStringLiteral("%1 secret(s) listé(s) · aucune valeur affichée.")
                                      .arg(secrets_.size()), false);
              });
}

void SecretsPage::reset() {
    clearReveal();
    secrets_ = {};
    selectedId_.clear();
    selectedVersion_ = 0;
    loaded_ = false;
    loading_ = false;
    table_->setRowCount(0);
    versions_->setRowCount(0);
    detailName_->setText(QStringLiteral("Aucun secret sélectionné"));
    detailId_->setText(QStringLiteral("—"));
    detailVersion_->setText(QStringLiteral("—"));
    detailRotated_->setText(QStringLiteral("—"));
    revealButton_->setEnabled(false);
    rotateButton_->setEnabled(false);
    versionsButton_->setEnabled(false);
}

void SecretsPage::applySecrets(const QByteArray& body) {
    secrets_ = pages::arrayField(body, QStringLiteral("secrets"));
    table_->setRowCount(secrets_.size());
    QString keepId = selectedId_;
    for (int row = 0; row < secrets_.size(); ++row) {
        const auto secret = secrets_.at(row).toObject();
        const auto id = secret.value(QStringLiteral("id")).toString();
        const auto version = static_cast<qint64>(secret.value(QStringLiteral("currentVersion")).toDouble());
        auto* name = new QTableWidgetItem(secret.value(QStringLiteral("name")).toString());
        name->setData(Qt::UserRole, id);
        name->setData(Qt::UserRole + 1, version);
        auto* versionItem = new QTableWidgetItem(QStringLiteral("v%1").arg(version));
        auto* created = new QTableWidgetItem(stamp(static_cast<qint64>(secret.value(QStringLiteral("createdAt")).toDouble())));
        auto* rotated = new QTableWidgetItem(stamp(static_cast<qint64>(secret.value(QStringLiteral("rotatedAt")).toDouble())));
        table_->setItem(row, 0, name);
        table_->setItem(row, 1, versionItem);
        table_->setItem(row, 2, created);
        table_->setItem(row, 3, rotated);
    }
    loaded_ = true;
    table_->resizeColumnToContents(0);
    if (!keepId.isEmpty()) {
        for (int row = 0; row < table_->rowCount(); ++row) {
            if (table_->item(row, 0)->data(Qt::UserRole).toString() == keepId) {
                table_->selectRow(row);
                return;
            }
        }
    }
    if (secrets_.isEmpty()) {
        selectedId_.clear();
        detailName_->setText(QStringLiteral("Aucun secret"));
        detailId_->setText(QStringLiteral("—"));
        detailVersion_->setText(QStringLiteral("—"));
        detailRotated_->setText(QStringLiteral("—"));
        revealButton_->setEnabled(false);
        rotateButton_->setEnabled(false);
        versionsButton_->setEnabled(false);
    }
}

void SecretsPage::selectSecret(int row) {
    clearReveal();
    if (row < 0 || row >= table_->rowCount() || table_->item(row, 0) == nullptr) return;
    const auto* item = table_->item(row, 0);
    selectedId_ = item->data(Qt::UserRole).toString();
    selectedVersion_ = item->data(Qt::UserRole + 1).toLongLong();
    detailName_->setText(item->text());
    detailId_->setText(selectedId_);
    detailVersion_->setText(QStringLiteral("v%1").arg(selectedVersion_));
    detailRotated_->setText(table_->item(row, 3) != nullptr ? table_->item(row, 3)->text() : QStringLiteral("—"));
    revealButton_->setEnabled(!selectedId_.isEmpty());
    rotateButton_->setEnabled(!selectedId_.isEmpty());
    versionsButton_->setEnabled(!selectedId_.isEmpty());
    versions_->setRowCount(0);
}

void SecretsPage::rotateSelected() {
    if (selectedId_.isEmpty()) return;
    if (!ConfirmDialog::ask(this, QStringLiteral("Rotation du secret"),
                            QStringLiteral("Une nouvelle version sera créée et l’ancienne restera auditable. "
                                           "Continuer ?"),
                            QStringLiteral("Faire tourner"), true))
        return;
    api_.call(QStringLiteral("POST"),
              QStringLiteral("/secrets/%1/rotate").arg(selectedId_), {},
              [this](QByteArray, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  if (api_.notify) api_.notify(QStringLiteral("Secret tourné · nouvelle version active."), false);
                  loadSecrets();
              });
}

void SecretsPage::showVersions() {
    if (selectedId_.isEmpty()) return;
    api_.call(QStringLiteral("GET"),
              QStringLiteral("/secrets/%1/versions").arg(selectedId_), {},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  const auto rows = pages::arrayField(body, QStringLiteral("versions"));
                  versions_->setRowCount(rows.size());
                  for (int row = 0; row < rows.size(); ++row) {
                      const auto object = rows.at(row).toObject();
                      const auto version = static_cast<qint64>(object.value(QStringLiteral("version")).toDouble());
                      pages::setCell(versions_, row, 0, QStringLiteral("v%1").arg(version));
                      pages::setCell(versions_, row, 1,
                                     stamp(static_cast<qint64>(object.value(QStringLiteral("createdAt")).toDouble())));
                      pages::setCell(versions_, row, 2,
                                     object.value(QStringLiteral("active")).toBool() ? QStringLiteral("Oui")
                                                                                    : QStringLiteral("Non"));
                  }
              });
}

void SecretsPage::revealSelected() {
    if (selectedId_.isEmpty()) return;
    api_.call(QStringLiteral("GET"), QStringLiteral("/secrets/%1").arg(selectedId_),
              QJsonObject{{QStringLiteral("version"), selectedVersion_}},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  const auto plaintext = object.value(QStringLiteral("plaintext")).toString();
                  revealed_->setText(plaintext);
                  if (api_.notify) api_.notify(QStringLiteral("Valeur révélée pendant 15 secondes."), false);
                  hideTimer_->start();
              });
}

void SecretsPage::clearReveal() {
    if (hideTimer_ != nullptr) hideTimer_->stop();
    if (revealed_ != nullptr) revealed_->clear();
}

}  // namespace nimbus::console
