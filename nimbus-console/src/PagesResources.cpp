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
#include <QListWidget>
#include <QSpinBox>
#include <QPushButton>
#include <QSplitter>
#include <QStackedWidget>
#include <QStandardItemModel>
#include <QTreeView>
#include <QVBoxLayout>
#include <algorithm>
#include <numeric>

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
    modeCombo_ = new QComboBox(filterCard);
    modeCombo_->setObjectName(QStringLiteral("resourceViewMode"));
    modeCombo_->addItems({QStringLiteral("Arborescence"), QStringLiteral("Tableau")});
    filterLayout->addWidget(modeCombo_);
    countLabel_ = ui::label(QStringLiteral("0 ressource"), QStringLiteral("tiny"), filterCard);
    filterLayout->addWidget(countLabel_);
    layout->addWidget(filterCard);

    auto* splitter = new QSplitter(Qt::Horizontal, this);
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(12);
    auto* tableCard = ui::card(splitter);
    auto* tableLayout = new QVBoxLayout(tableCard);
    tableLayout->setContentsMargins(10, 10, 10, 10);
    viewStack_ = new QStackedWidget(tableCard);
    treeModel_ = new QStandardItemModel(this);
    tree_ = new QTreeView(viewStack_);
    tree_->setObjectName(QStringLiteral("resourceTree"));
    tree_->setModel(treeModel_);
    tree_->setHeaderHidden(true);
    tree_->setUniformRowHeights(true);
    tree_->setSelectionMode(QAbstractItemView::SingleSelection);
    tree_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    viewStack_->addWidget(tree_);
    view_ = new QTreeView(viewStack_);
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
    viewStack_->addWidget(view_);
    tableLayout->addWidget(viewStack_);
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
    connect(tree_->selectionModel(), &QItemSelectionModel::currentChanged, this,
            [this](const QModelIndex& current, const QModelIndex&) {
                const auto id = current.data(Qt::UserRole).toString();
                if (id.isEmpty()) return;
                if (const auto* row = rowById(id)) showRowDetails(*row);
            });
    connect(modeCombo_, &QComboBox::currentIndexChanged, this,
            [this](int index) { if (viewStack_ != nullptr) viewStack_->setCurrentIndex(index == 1 ? 1 : 0); });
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
    if (!selectedId_.isEmpty() && rowById(selectedId_) == nullptr) clearDetails();
    int demo = 0;
    for (const auto& row : rows_) if (row.name.contains(QStringLiteral("demo"), Qt::CaseInsensitive)) ++demo;
    if (demoChip_ != nullptr) {
        demoChip_->setVisible(demo > 0);
        demoChip_->setText(QStringLiteral("Jeu de démonstration · %1 ressource(s)").arg(demo));
    }
    applyFilter();
}

const ResourceRow* ResourcesPage::rowById(const QString& id) const {
    for (const auto& row : rows_) if (row.id == id) return &row;
    return nullptr;
}

void ResourcesPage::rebuildTree() {
    if (treeModel_ == nullptr) return;
    treeModel_->clear();
    QMap<QString, QMap<QString, QMap<QString, QVector<const ResourceRow*>>>> grouped;
    for (const auto& row : rows_)
        if (filter_.accepts(row)) {
            const auto tenant = row.tenant.isEmpty() ? QStringLiteral("Locataire courant") : row.tenant;
            const auto project = row.project.isEmpty() ? QStringLiteral("Projet local") : row.project;
            const auto kind = row.kind.isEmpty() ? QStringLiteral("Type inconnu") : row.kind;
            grouped[tenant][project][kind].push_back(&row);
        }
    auto* root = treeModel_->invisibleRootItem();
    for (auto tenantIt = grouped.begin(); tenantIt != grouped.end(); ++tenantIt) {
        auto* tenantItem = new QStandardItem(QStringLiteral("%1 · %2 ressource(s)")
            .arg(tenantIt.key()).arg(std::accumulate(tenantIt.value().begin(), tenantIt.value().end(), 0,
                [](int sum, const auto& projects) {
                    int count = 0;
                    for (const auto& rows : projects) count += rows.size();
                    return sum + count;
                })));
        tenantItem->setEditable(false);
        tenantItem->setSelectable(false);
        root->appendRow(tenantItem);
        for (auto projectIt = tenantIt.value().begin(); projectIt != tenantIt.value().end(); ++projectIt) {
            auto* projectItem = new QStandardItem(projectIt.key());
            projectItem->setEditable(false);
            projectItem->setSelectable(false);
            tenantItem->appendRow(projectItem);
            for (auto kindIt = projectIt.value().begin(); kindIt != projectIt.value().end(); ++kindIt) {
                auto* kindItem = new QStandardItem(QStringLiteral("%1 · %2").arg(kindIt.key()).arg(kindIt.value().size()));
                kindItem->setEditable(false);
                kindItem->setSelectable(false);
                projectItem->appendRow(kindItem);
                for (const auto* row : kindIt.value()) {
                    auto* item = new QStandardItem(QStringLiteral("%1 · %2")
                        .arg(row->name.isEmpty() ? QStringLiteral("Sans nom") : row->name,
                             ui::stateLabel(row->observed)));
                    item->setEditable(false);
                    item->setData(row->id, Qt::UserRole);
                    item->setToolTip(QStringLiteral("%1\n%2 · zone %3 · hôte %4")
                        .arg(row->id, row->kind, row->zone.isEmpty() ? QStringLiteral("—") : row->zone,
                             row->host.isEmpty() ? QStringLiteral("—") : row->host));
                    kindItem->appendRow(item);
                }
            }
        }
    }
    tree_->expandToDepth(2);
    if (!selectedId_.isEmpty()) selectResource(selectedId_);
}

void ResourcesPage::selectResource(const QString& id) {
    if (treeModel_ == nullptr || tree_ == nullptr || id.isEmpty()) return;
    const auto matches = treeModel_->match(treeModel_->index(0, 0), Qt::UserRole, id, 1,
                                           Qt::MatchExactly | Qt::MatchRecursive);
    if (matches.isEmpty()) return;
    auto index = matches.first();
    for (auto parent = index.parent(); parent.isValid(); parent = parent.parent())
        tree_->expand(parent);
    tree_->setCurrentIndex(index);
    tree_->scrollTo(index);
}

void ResourcesPage::applyFilter() {
    filter_.setTextFilter(filterEdit_->text().trimmed());
    const auto state = stateCombo_->currentText();
    filter_.setStateFilter(state == QStringLiteral("Tous") ? QString() : state);
    const auto kind = kindCombo_->currentText();
    filter_.setKindFilter(kind == QStringLiteral("Tous types") ? QString() : kind);
    rebuildTree();
    int accepted = 0;
    for (const auto& row : rows_) if (filter_.accepts(row)) ++accepted;
    if (countLabel_ != nullptr)
        countLabel_->setText(QStringLiteral("%1 / %2 ressource(s)").arg(accepted).arg(rows_.size()));
}

void ResourcesPage::showDetails(const QModelIndex& proxyIndex) {
    if (!proxyIndex.isValid()) {
        clearDetails();
        return;
    }
    const auto sourceIndex = filter_.mapToSource(proxyIndex);
    if (!sourceIndex.isValid() || sourceIndex.row() < 0 || sourceIndex.row() >= rows_.size()) {
        clearDetails();
        return;
    }
    showRowDetails(rows_.at(sourceIndex.row()));
    selectResource(selectedId_);
}

void ResourcesPage::showRowDetails(const ResourceRow& row) {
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
    QStringList facts;
    if (!row.tenant.isEmpty()) facts.push_back(QStringLiteral("locataire %1").arg(row.tenant));
    if (!row.project.isEmpty()) facts.push_back(QStringLiteral("projet %1").arg(row.project));
    if (!row.cidr.isEmpty()) facts.push_back(QStringLiteral("CIDR %1").arg(row.cidr));
    if (!row.securityGroup.isEmpty()) facts.push_back(QStringLiteral("groupe %1").arg(row.securityGroup));
    if (!row.tags.isEmpty()) facts.push_back(row.tags);
    detailTags_->setText(facts.isEmpty() ? QStringLiteral("—") : facts.join(QStringLiteral(" · ")));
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

    auto* flowCard = ui::card(this);
    auto* flowLayout = new QVBoxLayout(flowCard);
    flowLayout->setContentsMargins(14, 10, 14, 10);
    flowLayout->setSpacing(6);
    auto* flowHeader = new QHBoxLayout;
    flowHeader->addWidget(ui::label(QStringLiteral("Flux évalués par le moteur"), QStringLiteral("sectionTitle"), flowCard));
    flowHeader->addStretch();
    flowHeader->addWidget(ui::label(QStringLiteral("Autorisé / refusé · état réel du groupe de sécurité"),
                                    QStringLiteral("tiny"), flowCard));
    flowLayout->addLayout(flowHeader);
    flowList_ = new QListWidget(flowCard);
    flowList_->setObjectName(QStringLiteral("topologyFlows"));
    flowList_->setMaximumHeight(96);
    flowList_->setWordWrap(true);
    flowList_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    flowLayout->addWidget(flowList_);
    auto* testRow = new QHBoxLayout;
    flowProtocol_ = new QComboBox(flowCard);
    flowProtocol_->setObjectName(QStringLiteral("topologyTrafficProtocol"));
    flowProtocol_->addItems({QStringLiteral("tcp"), QStringLiteral("udp"), QStringLiteral("icmp")});
    flowPort_ = new QSpinBox(flowCard);
    flowPort_->setObjectName(QStringLiteral("topologyTrafficPort"));
    flowPort_->setRange(0, 65535);
    flowPort_->setValue(443);
    flowRemote_ = new QLineEdit(flowCard);
    flowRemote_->setObjectName(QStringLiteral("topologyTrafficRemote"));
    flowRemote_->setPlaceholderText(QStringLiteral("Adresse IPv4 distante · ex. 10.99.0.2"));
    flowRemote_->setMaxLength(15);
    flowTest_ = ui::button(QStringLiteral("Tester le flux"), QStringLiteral("secondary"),
                           QStringLiteral("activity"), flowCard);
    flowTest_->setObjectName(QStringLiteral("topologyTrafficTest"));
    flowTest_->setEnabled(false);
    testRow->addWidget(ui::label(QStringLiteral("Ingress"), QStringLiteral("tiny"), flowCard));
    testRow->addWidget(flowProtocol_);
    testRow->addWidget(flowPort_);
    testRow->addWidget(flowRemote_, 1);
    testRow->addWidget(flowTest_);
    flowLayout->addLayout(testRow);
    layout->addWidget(flowCard);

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
    connect(flowTest_, &QPushButton::clicked, this, &TopologyPage::testFlow);
    connect(topology_, &TopologyWidget::selectionChanged, this, &TopologyPage::applySelection);
}

void TopologyPage::setTopology(const QVector<ResourceRow>& rows, const QVector<TopologyNode>& nodes,
                               const QVector<TopologyLink>& links, const QVector<TopologyFlow>& flows) {
    rows_ = rows;
    flows_ = flows;
    topology_->setTopology(rows, nodes, links, flows);
    if (flowList_ != nullptr) {
        flowList_->clear();
        int shown = 0;
        for (const auto& flow : flows_) {
            if (shown++ >= 40) break;
            QString source;
            for (const auto& row : rows_) if (row.id == flow.resource) { source = row.name; break; }
            if (source.isEmpty()) source = topology_->nodeLabel(flow.resource);
            if (source.isEmpty()) source = flow.resource.left(12);
            const auto direction = flow.ingress ? QStringLiteral("←") : QStringLiteral("→");
            auto* item = new QListWidgetItem(QStringLiteral("%1 %2/%3 %4 %5 · %6")
                .arg(flow.allowed ? QStringLiteral("Autorisé") : QStringLiteral("Refusé"),
                     flow.protocol, QString::number(flow.port), direction, flow.remote, source));
            item->setForeground(QColor(flow.allowed ? design::palette().success : design::palette().danger));
            flowList_->addItem(item);
        }
        if (flows_.isEmpty()) {
            auto* item = new QListWidgetItem(
                QStringLiteral("Aucune évaluation de flux persistée. Sélectionnez une VM attachée à un groupe, puis testez un flux."));
            item->setForeground(QColor(design::palette().textTertiary));
            flowList_->addItem(item);
        }
    }
    if (rows_.isEmpty() && nodes.isEmpty()) {
        selectionTitle_->setText(QStringLiteral("Aucune ressource dans le snapshot"));
        selectionDetail_->setText(QStringLiteral("La topologie reste vide tant que le service ne renvoie rien."));
    } else if (!selectedId_.isEmpty()) {
        applySelection(selectedId_);
    }
}

void TopologyPage::applySelection(const QString& id) {
    selectedId_ = id;
    const ResourceRow* selected = nullptr;
    for (const auto& row : rows_) if (row.id == id) { selected = &row; break; }
    if (selected != nullptr) {
        selectionTitle_->setText(selected->name.isEmpty() ? QStringLiteral("Ressource sans nom") : selected->name);
        selectionDetail_->setText(
            QStringLiteral("%1 · %2 · souhaité %3 · observé %4 · %5 mCPU / %6 MiB / %7 MiB · %8")
                .arg(selected->kind, selected->id, ui::stateLabel(selected->desired, true),
                     ui::stateLabel(selected->observed))
                .arg(ui::groupDigits(selected->cpuMilli), ui::groupDigits(selected->ramMiB),
                     ui::groupDigits(selected->storageMiB),
                     selected->host.isEmpty() ? QStringLiteral("hôte non exposé") : selected->host));
        const bool canTest = selected->kind == QStringLiteral("VirtualMachine") &&
                             !selected->securityGroup.isEmpty();
        flowTest_->setEnabled(canTest);
        flowTest_->setToolTip(canTest
            ? QStringLiteral("La décision est calculée par le moteur sur le groupe réellement attaché.")
            : QStringLiteral("Sélectionnez une VM attachée à un groupe de sécurité."));
        return;
    }
    flowTest_->setEnabled(false);
    const auto label = topology_->nodeLabel(id);
    if (!label.isEmpty()) {
        selectionTitle_->setText(label);
        selectionDetail_->setText(QStringLiteral("%1 · %2 · zone %3 · état %4")
            .arg(topology_->nodeKind(id), id, topology_->nodeZone(id),
                 ui::stateLabel(QString::number(topology_->nodeState(id)))));
    } else {
        selectionTitle_->setText(QStringLiteral("Sélection hors snapshot"));
        selectionDetail_->setText(QStringLiteral("La ressource sélectionnée n’est plus présente dans le dernier snapshot."));
    }
}

void TopologyPage::testFlow() {
    if (selectedId_.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Sélectionnez une VM avant de tester un flux."), true);
        return;
    }
    const ResourceRow* selected = nullptr;
    for (const auto& row : rows_) if (row.id == selectedId_) { selected = &row; break; }
    if (selected == nullptr || selected->kind != QStringLiteral("VirtualMachine") ||
        selected->securityGroup.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("La ressource sélectionnée n’a pas de groupe de sécurité attaché."), true);
        return;
    }
    const auto remote = flowRemote_->text().trimmed();
    if (remote.isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Saisissez l’adresse IPv4 distante du flux."), true);
        return;
    }
    const auto protocol = flowProtocol_->currentText();
    const auto port = protocol == QStringLiteral("icmp") ? 0 : flowPort_->value();
    if (api_.notify) api_.notify(QStringLiteral("Évaluation du flux par le moteur…"), false);
    flowTest_->setEnabled(false);
    flowTest_->setText(QStringLiteral("Évaluation…"));
    api_.call(QStringLiteral("POST"), QStringLiteral("/resources/%1/traffic").arg(selectedId_),
              QJsonObject{{QStringLiteral("ingress"), true},
                          {QStringLiteral("protocol"), protocol},
                          {QStringLiteral("port"), port},
                          {QStringLiteral("remote"), remote}},
              [this](QByteArray body, QString error) {
                  flowTest_->setEnabled(true);
                  flowTest_->setText(QStringLiteral("Tester le flux"));
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  const bool allowed = object.value(QStringLiteral("allowed")).toBool();
                  if (api_.notify)
                      api_.notify(allowed
                          ? QStringLiteral("Flux autorisé par le groupe de sécurité réel.")
                          : QStringLiteral("Flux refusé par le groupe de sécurité réel."), false);
                  if (api_.reloadResources) api_.reloadResources();
              });
}

void TopologyPage::setRows(const QVector<ResourceRow>& rows) {
    setTopology(rows, {}, {}, {});
}

}  // namespace nimbus::console
