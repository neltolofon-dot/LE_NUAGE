#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QComboBox>
#include <QItemSelectionModel>
#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSplitter>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>

namespace nimbus::console {
namespace {

QLabel* detailField(QVBoxLayout* layout, QWidget* parent, const QString& caption, QLabel** value,
                    const QString& objectName = QStringLiteral("detailValue")) {
    layout->addWidget(ui::label(caption, QStringLiteral("detailLabel"), parent));
    auto* field = ui::label(QStringLiteral("—"), objectName, parent);
    field->setWordWrap(true);
    field->setTextInteractionFlags(Qt::TextSelectableByMouse);
    layout->addWidget(field);
    layout->addSpacing(6);
    *value = field;
    return field;
}

}  // namespace

ResourcesPage::ResourcesPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("resourcesPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    demoChip_ = ui::pill(QStringLiteral("Jeu de démonstration"), QStringLiteral("warning"), actions);
    demoChip_->hide();
    actionLayout->addWidget(demoChip_);
    auto* headerRefresh = ui::button(QStringLiteral("Actualiser"), QStringLiteral("secondary"),
                                     QStringLiteral("refresh"), actions);
    headerRefresh->setObjectName(QStringLiteral("resourcesRefreshButton"));
    actionLayout->addWidget(headerRefresh);
    auto* create = ui::button(QStringLiteral("Nouvelle ressource"), QStringLiteral("primary"),
                              QStringLiteral("plus"), actions);
    create->setObjectName(QStringLiteral("createResourceButton"));
    actionLayout->addWidget(create);
    pages::addPageHeader(layout, QStringLiteral("Ressources"),
                         QStringLiteral("Snapshot autorisé du moteur. Les états souhaité et observé restent distincts."),
                         {actions});

    auto* filterCard = ui::card(this);
    auto* filterLayout = new QHBoxLayout(filterCard);
    filterLayout->setContentsMargins(14, 12, 14, 12);
    filterLayout->setSpacing(10);
    filterEdit_ = new QLineEdit(filterCard);
    filterEdit_->setObjectName(QStringLiteral("resourceFilter"));
    filterEdit_->setPlaceholderText(QStringLiteral("Rechercher un nom, une étiquette, un hôte…"));
    filterEdit_->setClearButtonEnabled(true);
    filterEdit_->addAction(ui::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    filterLayout->addWidget(filterEdit_, 1);
    stateCombo_ = new QComboBox(filterCard);
    stateCombo_->setObjectName(QStringLiteral("stateFilter"));
    stateCombo_->addItems({QStringLiteral("Tous"), QStringLiteral("En exécution"),
                           QStringLiteral("Dégradé"), QStringLiteral("En attente"),
                           QStringLiteral("Échec"), QStringLiteral("Arrêté")});
    filterLayout->addWidget(stateCombo_);
    kindCombo_ = new QComboBox(filterCard);
    kindCombo_->setObjectName(QStringLiteral("kindFilter"));
    kindCombo_->addItems({QStringLiteral("Tous types"), QStringLiteral("VirtualMachine"),
                          QStringLiteral("Container"), QStringLiteral("Volume"),
                          QStringLiteral("Network"), QStringLiteral("SecurityGroup"),
                          QStringLiteral("PublicAddress"), QStringLiteral("Deployment")});
    filterLayout->addWidget(kindCombo_);
    countLabel_ = ui::label(QStringLiteral("0 ressource"), QStringLiteral("tiny"), filterCard);
    filterLayout->addWidget(countLabel_);
    layout->addWidget(filterCard);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(12);
    auto* tableCard = ui::card(splitter);
    auto* tableLayout = new QVBoxLayout(tableCard);
    tableLayout->setContentsMargins(10, 10, 10, 10);
    view_ = new QTreeView(tableCard);
    view_->setObjectName(QStringLiteral("resourceView"));
    filter_.setSourceModel(&model_);
    filter_.setDynamicSortFilter(true);
    view_->setModel(&filter_);
    view_->setAlternatingRowColors(true);
    view_->setSortingEnabled(true);
    view_->sortByColumn(0, Qt::AscendingOrder);
    view_->setRootIsDecorated(false);
    view_->setUniformRowHeights(true);
    view_->header()->setStretchLastSection(true);
    view_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    for (int column = 1; column < 4; ++column)
        view_->header()->setSectionResizeMode(column, QHeaderView::ResizeToContents);
    tableLayout->addWidget(view_);
    splitter->addWidget(tableCard);

    auto* details = ui::card(splitter);
    details->setMinimumWidth(310);
    details->setMaximumWidth(360);
    auto* detailsLayout = new QVBoxLayout(details);
    detailsLayout->setContentsMargins(16, 15, 16, 15);
    detailsLayout->setSpacing(2);
    detailsLayout->addWidget(ui::label(QStringLiteral("DÉTAIL"), QStringLiteral("eyebrow"), details));
    detailName_ = ui::label(QStringLiteral("Aucune sélection"), QStringLiteral("sectionTitle"), details);
    detailName_->setWordWrap(true);
    detailsLayout->addWidget(detailName_);
    detailsLayout->addWidget(ui::divider(details));
    detailsLayout->addSpacing(8);
    detailField(detailsLayout, details, QStringLiteral("Identifiant"), &detailId_, QStringLiteral("mono"));
    detailField(detailsLayout, details, QStringLiteral("Type"), &detailKind_);
    detailField(detailsLayout, details, QStringLiteral("État souhaité"), &detailDesired_);
    detailField(detailsLayout, details, QStringLiteral("État observé"), &detailObserved_);
    detailField(detailsLayout, details, QStringLiteral("Capacité"), &detailCapacity_);
    detailField(detailsLayout, details, QStringLiteral("Placement"), &detailPlacement_);
    detailField(detailsLayout, details, QStringLiteral("Étiquettes"), &detailTags_);
    detailsLayout->addStretch();
    desiredButton_ = ui::button(QStringLiteral("Modifier l’état désiré"), QStringLiteral("primary"),
                                QStringLiteral("activity"), details);
    desiredButton_->setEnabled(false);
    detailsLayout->addWidget(desiredButton_);
    topologyButton_ = ui::button(QStringLiteral("Voir dans la topologie"), QStringLiteral("secondary"),
                                 QStringLiteral("nav-topology"), details);
    topologyButton_->setEnabled(false);
    detailsLayout->addWidget(topologyButton_);
    splitter->addWidget(details);
    splitter->setStretchFactor(0, 3);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes({680, 330});
    layout->addWidget(splitter, 1);

    connect(filterEdit_, &QLineEdit::textChanged, this, [this] { applyFilter(); });
    connect(stateCombo_, &QComboBox::currentTextChanged, this, [this] { applyFilter(); });
    connect(kindCombo_, &QComboBox::currentTextChanged, this, [this] { applyFilter(); });
    connect(view_->selectionModel(), &QItemSelectionModel::currentRowChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) { showDetails(current); });
    connect(create, &QPushButton::clicked, this, [this] {
        if (createDialog_ == nullptr) {
            createDialog_ = new CreateResourceDialog(this);
            connect(createDialog_, &QDialog::accepted, this, [this] {
                const auto payload = createDialog_->payload();
                api_.call(QStringLiteral("POST"), QStringLiteral("/resources"), payload,
                          [this](QByteArray, QString error) {
                              if (!error.isEmpty()) {
                                  if (api_.notify) api_.notify(error, true);
                                  return;
                              }
                              if (api_.notify)
                                  api_.notify(QStringLiteral("Ressource créée : %1.")
                                                  .arg(createDialog_->payload().value(QStringLiteral("name")).toString()), false);
                              if (api_.reloadResources) api_.reloadResources();
                          });
            });
        }
        createDialog_->reset();
        createDialog_->open();
    });
    connect(headerRefresh, &QPushButton::clicked, this, [this] {
        if (api_.reloadResources) api_.reloadResources();
    });
    connect(desiredButton_, &QPushButton::clicked, this, &ResourcesPage::requestDesiredChange);
    connect(topologyButton_, &QPushButton::clicked, this, [this] {
        if (api_.navigate) api_.navigate(QStringLiteral("topology"));
    });
}

void ResourcesPage::setRows(const QVector<ResourceRow>& rows) {
    rows_ = rows;
    model_.setRows(rows);
    if (!selectedId_.isEmpty() &&
        std::none_of(rows_.begin(), rows_.end(),
                     [this](const ResourceRow& row) { return row.id == selectedId_; })) {
        clearDetails();
    }
    int demo = 0;
    for (const auto& row : rows_) if (row.name.contains(QStringLiteral("demo"), Qt::CaseInsensitive)) ++demo;
    if (demoChip_ != nullptr) {
        demoChip_->setVisible(demo > 0);
        demoChip_->setText(QStringLiteral("Jeu de démonstration · %1 ressource(s)").arg(demo));
    }
    applyFilter();
}

void ResourcesPage::applyFilter() {
    filter_.setTextFilter(filterEdit_->text().trimmed());
    const auto state = stateCombo_->currentText();
    filter_.setStateFilter(state == QStringLiteral("Tous") ? QString() : state);
    const auto kind = kindCombo_->currentText();
    filter_.setKindFilter(kind == QStringLiteral("Tous types") ? QString() : kind);
    if (countLabel_ != nullptr)
        countLabel_->setText(QStringLiteral("%1 / %2 ressource(s)").arg(filter_.rowCount()).arg(rows_.size()));
}

void ResourcesPage::showDetails(const QModelIndex& proxyIndex) {
    if (!proxyIndex.isValid()) {
        clearDetails();
        return;
    }
    const auto sourceIndex = filter_.mapToSource(proxyIndex);
    const auto& row = rows_.at(sourceIndex.row());
    selectedId_ = row.id;
    selectedDesired_ = row.desired.toInt();
    detailName_->setText(row.name.isEmpty() ? QStringLiteral("Ressource sans nom") : row.name);
    detailId_->setText(row.id);
    detailKind_->setText(row.kind);
    detailDesired_->setText(ui::stateLabel(row.desired, true));
    detailObserved_->setText(ui::stateLabel(row.observed));
    detailCapacity_->setText(QStringLiteral("%1 mCPU · %2 MiB RAM · %3 MiB stockage")
                                 .arg(ui::groupDigits(row.cpuMilli), ui::groupDigits(row.ramMiB),
                                      ui::groupDigits(row.storageMiB)));
    detailPlacement_->setText(QStringLiteral("%1 · %2")
                                  .arg(row.zone.isEmpty() ? QStringLiteral("zone non exposée") : row.zone,
                                       row.host.isEmpty() ? QStringLiteral("hôte non exposé") : row.host));
    detailTags_->setText(row.tags.isEmpty() ? QStringLiteral("—") : row.tags);
    desiredButton_->setEnabled(true);
    topologyButton_->setEnabled(true);
}

void ResourcesPage::clearDetails() {
    selectedId_.clear();
    selectedDesired_ = 0;
    if (detailName_ != nullptr) detailName_->setText(QStringLiteral("Aucune sélection"));
    if (detailId_ != nullptr) {
        for (auto* field : {detailId_, detailKind_, detailDesired_, detailObserved_,
                            detailCapacity_, detailPlacement_, detailTags_})
            field->setText(QStringLiteral("—"));
    }
    if (desiredButton_ != nullptr) desiredButton_->setEnabled(false);
    if (topologyButton_ != nullptr) topologyButton_->setEnabled(false);
}

void ResourcesPage::requestDesiredChange() {
    if (selectedId_.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Sélectionnez d’abord une ressource."), true);
        return;
    }
    DesiredStateDialog dialog(selectedDesired_, this);
    if (dialog.exec() != QDialog::Accepted || dialog.desired() == selectedDesired_) return;
    if (!ConfirmDialog::ask(this, QStringLiteral("Confirmer l’état désiré"),
                            QStringLiteral("La ressource « %1 » passera à l’état « %2 ». "
                                           "Le moteur réconciliera cette demande de façon idempotente.")
                                .arg(detailName_->text(), ui::stateLabel(QString::number(dialog.desired()), true)),
                            QStringLiteral("Appliquer")))
        return;
    api_.call(QStringLiteral("POST"),
              QStringLiteral("/resources/%1/desired").arg(selectedId_),
              QJsonObject{{QStringLiteral("desired"), dialog.desired()}},
              [this](QByteArray, QString error) {
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  if (api_.notify)
                      api_.notify(QStringLiteral("État désiré transmis au moteur pour %1.").arg(selectedId_), false);
                  if (api_.reloadResources) api_.reloadResources();
              });
}

TopologyPage::TopologyPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("topologyPage"));
    auto* layout = pages::pageLayout(this);
    auto* refresh = ui::button(QStringLiteral("Rafraîchir le snapshot"), QStringLiteral("secondary"),
                               QStringLiteral("refresh"), this);
    refresh->setObjectName(QStringLiteral("topologyRefreshButton"));
    pages::addPageHeader(layout, QStringLiteral("Topologie"),
                         QStringLiteral("Zones, hôtes et ressources réellement renvoyés par le snapshot."),
                         {refresh});

    auto* toolbar = ui::card(this);
    auto* toolbarLayout = new QHBoxLayout(toolbar);
    toolbarLayout->setContentsMargins(12, 9, 12, 9);
    toolbarLayout->setSpacing(8);
    auto* zoomOut = ui::iconButton(QStringLiteral("minus"), QStringLiteral("Zoom arrière (moins)"), toolbar);
    zoomOut->setObjectName(QStringLiteral("zoomOutButton"));
    auto* reset = ui::button(QStringLiteral("Recentrer"), QStringLiteral("secondary"), {}, toolbar);
    reset->setObjectName(QStringLiteral("zoomResetButton"));
    auto* zoomIn = ui::iconButton(QStringLiteral("plus"), QStringLiteral("Zoom avant (plus)"), toolbar);
    zoomIn->setObjectName(QStringLiteral("zoomInButton"));
    toolbarLayout->addWidget(zoomOut);
    toolbarLayout->addWidget(reset);
    toolbarLayout->addWidget(zoomIn);
    toolbarLayout->addSpacing(8);
    toolbarLayout->addWidget(ui::pill(QStringLiteral("En exécution"), QStringLiteral("success"), toolbar));
    toolbarLayout->addWidget(ui::pill(QStringLiteral("Dégradé"), QStringLiteral("warning"), toolbar));
    toolbarLayout->addWidget(ui::pill(QStringLiteral("Échec"), QStringLiteral("danger"), toolbar));
    toolbarLayout->addStretch();
    auto* hint = ui::label(QStringLiteral("Molette : zoom · glisser : déplacer · flèches : parcourir"),
                           QStringLiteral("tiny"), toolbar);
    toolbarLayout->addWidget(hint);
    layout->addWidget(toolbar);

    auto* canvas = ui::card(this);
    auto* canvasLayout = new QVBoxLayout(canvas);
    canvasLayout->setContentsMargins(8, 8, 8, 8);
    topology_ = new TopologyWidget(canvas);
    topology_->setObjectName(QStringLiteral("topologyView"));
    canvasLayout->addWidget(topology_);
    layout->addWidget(canvas, 1);

    auto* selection = ui::softPanel(this);
    auto* selectionLayout = new QHBoxLayout(selection);
    selectionLayout->setContentsMargins(14, 10, 14, 10);
    selectionLayout->setSpacing(14);
    auto* icon = new QLabel(selection);
    icon->setPixmap(ui::icon(QStringLiteral("nav-topology")).pixmap(22, 22));
    selectionLayout->addWidget(icon);
    auto* texts = new QVBoxLayout;
    texts->setSpacing(1);
    selectionTitle_ = ui::label(QStringLiteral("Aucune ressource sélectionnée"), QStringLiteral("detailValue"), selection);
    selectionDetail_ = ui::label(QStringLiteral("Sélectionnez un nœud pour lire son état observé et son placement."),
                                 QStringLiteral("tiny"), selection);
    selectionDetail_->setWordWrap(true);
    texts->addWidget(selectionTitle_);
    texts->addWidget(selectionDetail_);
    selectionLayout->addLayout(texts, 1);
    layout->addWidget(selection);

    connect(refresh, &QPushButton::clicked, this, [this] {
        if (api_.reloadResources) api_.reloadResources();
    });
    connect(zoomOut, &QPushButton::clicked, topology_, &TopologyWidget::zoomOut);
    connect(zoomIn, &QPushButton::clicked, topology_, &TopologyWidget::zoomIn);
    connect(reset, &QPushButton::clicked, topology_, &TopologyWidget::resetView);
    connect(topology_, &TopologyWidget::selectionChanged, this, [this](const QString& id) {
        for (const auto& row : rows_) {
            if (row.id != id) continue;
            selectionTitle_->setText(row.name);
            selectionDetail_->setText(
                QStringLiteral("%1 · %2 · souhaité %3 · observé %4 · %5 mCPU / %6 MiB / %7 MiB · %8")
                    .arg(row.kind, row.id, ui::stateLabel(row.desired, true), ui::stateLabel(row.observed))
                    .arg(ui::groupDigits(row.cpuMilli), ui::groupDigits(row.ramMiB),
                         ui::groupDigits(row.storageMiB),
                         row.host.isEmpty() ? QStringLiteral("hôte non exposé") : row.host));
            return;
        }
        selectionTitle_->setText(QStringLiteral("Sélection hors snapshot"));
        selectionDetail_->setText(QStringLiteral("La ressource sélectionnée n’est plus présente dans le dernier snapshot."));
    });
}

void TopologyPage::setRows(const QVector<ResourceRow>& rows) {
    rows_ = rows;
    topology_->setResources(rows);
    if (rows_.isEmpty()) {
        selectionTitle_->setText(QStringLiteral("Aucune ressource dans le snapshot"));
        selectionDetail_->setText(QStringLiteral("La topologie reste vide tant que le service ne renvoie rien."));
    }
}

}  // namespace nimbus::console
