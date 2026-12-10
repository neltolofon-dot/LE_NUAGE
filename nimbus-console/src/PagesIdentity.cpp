#include "nimbus/console/Pages.hpp"

#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"

#include <QComboBox>
#include <QSizePolicy>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSyntaxHighlighter>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextCharFormat>
#include <QTextDocument>
#include <QTimer>
#include <QVBoxLayout>

namespace nimbus::console {
namespace {

class JsonHighlighter final : public QSyntaxHighlighter {
public:
    explicit JsonHighlighter(QTextDocument* document) : QSyntaxHighlighter(document) {}
protected:
    void highlightBlock(const QString& text) override {
        static const QRegularExpression tokens(
            QStringLiteral("\"(?:\\\\.|[^\"\\\\])*\"(?=\\s*:) | \"(?:\\\\.|[^\"\\\\])*\" | -?\\b\\d+(?:\\.\\d+)?\\b | \\b(?:true|false|null)\\b"),
            QRegularExpression::ExtendedPatternSyntaxOption);
        QTextCharFormat format;
        auto match = tokens.globalMatch(text);
        while (match.hasNext()) {
            const auto item = match.next();
            const auto value = item.captured();
            if (value.startsWith(QLatin1Char('"')))
                format.setForeground(value.endsWith(QLatin1Char('"')) && text.mid(item.capturedEnd(), 8).trimmed().startsWith(QLatin1Char(':'))
                                         ? QColor(design::palette().primary)
                                         : QColor(design::palette().success));
            else if (value == QLatin1String("true") || value == QLatin1String("false") ||
                     value == QLatin1String("null"))
                format.setForeground(QColor(design::palette().warning));
            else
                format.setForeground(QColor(design::palette().danger));
            setFormat(item.capturedStart(), item.capturedLength(), format);
        }
    }
};

QStringList identityActions() {
    return {QStringLiteral("nimbus:resource:read"), QStringLiteral("nimbus:resource:create"),
            QStringLiteral("nimbus:resource:update"), QStringLiteral("nimbus:resource:delete"),
            QStringLiteral("nimbus:vm:start"), QStringLiteral("nimbus:vm:stop"),
            QStringLiteral("nimbus:iam:identity:read"), QStringLiteral("nimbus:iam:identity:write"),
            QStringLiteral("nimbus:iam:policy:read"), QStringLiteral("nimbus:iam:policy:write"),
            QStringLiteral("nimbus:iam:analyze"), QStringLiteral("nimbus:audit:read"),
            QStringLiteral("nimbus:secret:read"), QStringLiteral("nimbus:secret:write"),
            QStringLiteral("nimbus:billing:read"), QStringLiteral("nimbus:billing:manage"),
            QStringLiteral("nimbus:platform:read"), QStringLiteral("nimbus:simulation:inject")};
}

void fillCombo(QComboBox* combo, const QJsonArray& rows, const QString& idKey) {
    if (combo == nullptr) return;
    const auto previous = combo->currentData().toString();
    combo->clear();
    for (const auto& value : rows) {
        const auto row = value.toObject();
        combo->addItem(row.value(QStringLiteral("name")).toString(),
                       row.value(idKey).toString());
    }
    const int index = combo->findData(previous);
    if (index >= 0) combo->setCurrentIndex(index);
}

}  // namespace

IdentityPage::IdentityPage(const ConsoleApi& api, QWidget* parent) : QWidget(parent), api_(api) {
    setObjectName(QStringLiteral("identityPage"));
    auto* layout = pages::pageLayout(this);

    auto* actions = new QWidget(this);
    auto* actionLayout = new QHBoxLayout(actions);
    actionLayout->setContentsMargins(0, 0, 0, 0);
    actionLayout->setSpacing(8);
    loadIdentitiesButton_ = ui::button(QStringLiteral("Lister les identités"), QStringLiteral("secondary"),
                                       QStringLiteral("nav-identity"), actions);
    loadIdentitiesButton_->setObjectName(QStringLiteral("loadIdentitiesButton"));
    actionLayout->addWidget(loadIdentitiesButton_);
    loadPoliciesButton_ = ui::button(QStringLiteral("Lister les politiques"), QStringLiteral("secondary"),
                                     QStringLiteral("shield-check"), actions);
    loadPoliciesButton_->setObjectName(QStringLiteral("loadPoliciesButton"));
    actionLayout->addWidget(loadPoliciesButton_);
    pages::addPageHeader(layout, QStringLiteral("Identités et accès"),
                         QStringLiteral("Utilisateurs, groupes, rôles et politiques du locataire. "
                                        "Toute écriture exige une confirmation du moteur."),
                         {actions});

    auto* tabs = new QTabWidget(this);
    tabs->setObjectName(QStringLiteral("identityTabs"));

    auto* directory = new QWidget(tabs);
    auto* directoryLayout = new QVBoxLayout(directory);
    directoryLayout->setContentsMargins(0, 12, 0, 0);
    directoryLayout->setSpacing(12);
    auto* tablesRow = new QHBoxLayout;
    tablesRow->setSpacing(12);
    const auto addTable = [&](const QString& title, const QStringList& headers, QTableWidget** target) {
        auto* card = ui::card(directory);
        auto* cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(12, 12, 12, 12);
        cardLayout->setSpacing(8);
        cardLayout->addWidget(ui::label(title, QStringLiteral("sectionTitle"), card));
        auto* table = pages::makeTable(headers.size(), headers, card);
        table->setMinimumHeight(170);
        table->setMinimumWidth(0);
        table->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Expanding);
        cardLayout->addWidget(table, 1);
        *target = table;
        tablesRow->addWidget(card, 1);
    };
    addTable(QStringLiteral("Utilisateurs"), {QStringLiteral("NOM"), QStringLiteral("ACTIF"),
                                              QStringLiteral("GROUPES"), QStringLiteral("RÔLES")}, &users_);
    users_->setObjectName(QStringLiteral("identityUsers"));
    addTable(QStringLiteral("Groupes"), {QStringLiteral("NOM"), QStringLiteral("RÔLES"),
                                         QStringLiteral("IDENTIFIANT")}, &groups_);
    groups_->setObjectName(QStringLiteral("identityGroups"));
    addTable(QStringLiteral("Rôles"), {QStringLiteral("NOM"), QStringLiteral("ACTIONS MAX"),
                                       QStringLiteral("PLAFOND")}, &roles_);
    roles_->setObjectName(QStringLiteral("identityRoles"));
    directoryLayout->addLayout(tablesRow);

    auto* formsRow = new QHBoxLayout;
    formsRow->setSpacing(12);
    auto* createCard = ui::card(directory);
    auto* createLayout = new QVBoxLayout(createCard);
    createLayout->setContentsMargins(14, 12, 14, 12);
    createLayout->setSpacing(8);
    createLayout->addWidget(ui::label(QStringLiteral("Créer une identité"), QStringLiteral("sectionTitle"), createCard));
    auto* createRow = new QHBoxLayout;
    auto* identityKind = new QComboBox(createCard);
    identityKind->setObjectName(QStringLiteral("identityKind"));
    identityKind->addItems({QStringLiteral("Utilisateur"), QStringLiteral("Groupe"), QStringLiteral("Rôle")});
    auto* identityName = new QLineEdit(createCard);
    identityName->setObjectName(QStringLiteral("identityName"));
    identityName->setPlaceholderText(QStringLiteral("Nom unique, 1 à 128 caractères"));
    auto* createButton = ui::button(QStringLiteral("Créer"), QStringLiteral("primary"),
                                    QStringLiteral("plus"), createCard);
    createButton->setObjectName(QStringLiteral("createIdentityButton"));
    createRow->addWidget(identityKind);
    createRow->addWidget(identityName, 1);
    createRow->addWidget(createButton);
    createLayout->addLayout(createRow);
    auto* createNote = ui::label(
        QStringLiteral("Un rôle reçoit un plafond conservateur : lecture des ressources, 1 000 mCPU, "
                       "1 GiB de mémoire et 1 GiB de stockage."),
        QStringLiteral("tiny"), createCard);
    createNote->setWordWrap(true);
    createLayout->addWidget(createNote);
    formsRow->addWidget(createCard, 3);

    auto* association = ui::card(directory);
    auto* associationLayout = new QVBoxLayout(association);
    associationLayout->setContentsMargins(14, 12, 14, 12);
    associationLayout->setSpacing(8);
    associationLayout->addWidget(ui::label(QStringLiteral("Associations"), QStringLiteral("sectionTitle"), association));
    auto* groupRow = new QHBoxLayout;
    auto* groupUser = new QComboBox(association);
    groupUser->setObjectName(QStringLiteral("groupUserCombo"));
    auto* group = new QComboBox(association);
    group->setObjectName(QStringLiteral("groupCombo"));
    auto* addGroup = ui::button(QStringLiteral("Ajouter au groupe"), QStringLiteral("secondary"), {}, association);
    addGroup->setObjectName(QStringLiteral("addGroupMemberButton"));
    for (auto* combo : {groupUser, group}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setMinimumWidth(80);
    }
    groupRow->addWidget(groupUser, 1);
    groupRow->addWidget(group, 1);
    groupRow->addWidget(addGroup);
    associationLayout->addLayout(groupRow);
    auto* roleRow = new QHBoxLayout;
    auto* role = new QComboBox(association);
    role->setObjectName(QStringLiteral("roleCombo"));
    auto* roleUser = new QComboBox(association);
    roleUser->setObjectName(QStringLiteral("roleUserCombo"));
    auto* addRole = ui::button(QStringLiteral("Associer le rôle"), QStringLiteral("secondary"), {}, association);
    addRole->setObjectName(QStringLiteral("addRoleMemberButton"));
    for (auto* combo : {role, roleUser}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(8);
        combo->setMinimumWidth(80);
    }
    roleRow->addWidget(role, 1);
    roleRow->addWidget(roleUser, 1);
    roleRow->addWidget(addRole);
    associationLayout->addLayout(roleRow);
    formsRow->addWidget(association, 4);
    directoryLayout->addLayout(formsRow);
    directoryLayout->addStretch();
    tabs->addTab(directory, QStringLiteral("Répertoire"));

    auto* policies = new QWidget(tabs);
    auto* policiesLayout = new QHBoxLayout(policies);
    policiesLayout->setContentsMargins(0, 12, 0, 0);
    policiesLayout->setSpacing(12);
    auto* listCard = ui::card(policies);
    listCard->setMinimumWidth(260);
    listCard->setMaximumWidth(320);
    auto* listLayout = new QVBoxLayout(listCard);
    listLayout->setContentsMargins(12, 12, 12, 12);
    listLayout->setSpacing(8);
    listLayout->addWidget(ui::label(QStringLiteral("Documents"), QStringLiteral("sectionTitle"), listCard));
    policies_ = new QListWidget(listCard);
    policies_->setObjectName(QStringLiteral("policyList"));
    listLayout->addWidget(policies_, 1);
    auto* newPolicy = ui::button(QStringLiteral("Nouvelle politique"), QStringLiteral("secondary"),
                                 QStringLiteral("plus"), listCard);
    newPolicy->setObjectName(QStringLiteral("newPolicyButton"));
    listLayout->addWidget(newPolicy);
    policiesLayout->addWidget(listCard);

    auto* editorCard = ui::card(policies);
    auto* editorLayout = new QVBoxLayout(editorCard);
    editorLayout->setContentsMargins(14, 12, 14, 12);
    editorLayout->setSpacing(8);
    auto* editorHeader = new QHBoxLayout;
    editorHeader->addWidget(ui::label(QStringLiteral("Politique JSON"), QStringLiteral("sectionTitle"), editorCard));
    editorHeader->addStretch();
    auto* validate = ui::button(QStringLiteral("Valider"), QStringLiteral("secondary"), {}, editorCard);
    validate->setObjectName(QStringLiteral("validatePolicyButton"));
    auto* install = ui::button(QStringLiteral("Enregistrer"), QStringLiteral("primary"), {}, editorCard);
    install->setObjectName(QStringLiteral("installPolicyButton"));
    editorHeader->addWidget(validate);
    editorHeader->addWidget(install);
    editorLayout->addLayout(editorHeader);
    editor_ = new QPlainTextEdit(editorCard);
    editor_->setObjectName(QStringLiteral("policyEditor"));
    editor_->setPlaceholderText(QStringLiteral("Document JSON de politique"));
    editor_->setPlainText(QStringLiteral("{\n  \"rules\": []\n}"));
    editor_->setMinimumHeight(240);
    new JsonHighlighter(editor_->document());
    editorLayout->addWidget(editor_, 1);
    auto* rulePanel = ui::softPanel(editorCard);
    auto* ruleLayout = new QVBoxLayout(rulePanel);
    ruleLayout->setContentsMargins(12, 9, 12, 9);
    ruleLayout->setSpacing(6);
    ruleLayout->addWidget(ui::label(QStringLiteral("Assistant de règle structurée"), QStringLiteral("sectionTitle"), rulePanel));
    auto* ruleRow = new QHBoxLayout;
    ruleEffect_ = new QComboBox(rulePanel);
    ruleEffect_->setObjectName(QStringLiteral("ruleEffect"));
    ruleEffect_->addItems({QStringLiteral("Allow"), QStringLiteral("Deny")});
    ruleAction_ = new QComboBox(rulePanel);
    ruleAction_->setObjectName(QStringLiteral("ruleAction"));
    ruleAction_->setEditable(true);
    ruleAction_->addItems(identityActions());
    ruleResource_ = new QLineEdit(rulePanel);
    ruleResource_->setObjectName(QStringLiteral("ruleResources"));
    ruleResource_->setText(QStringLiteral("nimbus:tenant/*"));
    ruleResource_->setPlaceholderText(QStringLiteral("Ressources · ex. nimbus:tenant/*"));
    ruleRow->addWidget(ruleEffect_);
    ruleRow->addWidget(ruleAction_, 2);
    ruleRow->addWidget(ruleResource_, 2);
    ruleLayout->addLayout(ruleRow);
    auto* conditionRow = new QHBoxLayout;
    ruleConditionKind_ = new QComboBox(rulePanel);
    ruleConditionKind_->setObjectName(QStringLiteral("ruleConditionKind"));
    ruleConditionKind_->addItem(QStringLiteral("Aucune condition"), QString());
    ruleConditionKind_->addItem(QStringLiteral("Origine source"), QStringLiteral("sourceAddress"));
    ruleConditionKind_->addItem(QStringLiteral("Plage horaire"), QStringLiteral("timeWindow"));
    ruleConditionKind_->addItem(QStringLiteral("Étiquette ressource"), QStringLiteral("resourceTag"));
    ruleConditionKind_->addItem(QStringLiteral("MFA requise"), QStringLiteral("mfaRequired"));
    ruleConditionKind_->addItem(QStringLiteral("Ressources maximum"), QStringLiteral("maxResources"));
    ruleConditionKey_ = new QLineEdit(rulePanel);
    ruleConditionKey_->setObjectName(QStringLiteral("ruleConditionKey"));
    ruleConditionKey_->setPlaceholderText(QStringLiteral("Clé d’étiquette (si applicable)"));
    ruleConditionValue_ = new QLineEdit(rulePanel);
    ruleConditionValue_->setObjectName(QStringLiteral("ruleConditionValue"));
    ruleConditionValue_->setPlaceholderText(QStringLiteral("Valeur · CIDR, 9:18, tier=front, true, 40…"));
    auto* insertRule = ui::button(QStringLiteral("Insérer la règle"), QStringLiteral("secondary"),
                                  QStringLiteral("plus"), rulePanel);
    insertRule->setObjectName(QStringLiteral("insertRuleButton"));
    conditionRow->addWidget(ruleConditionKind_, 1);
    conditionRow->addWidget(ruleConditionKey_, 1);
    conditionRow->addWidget(ruleConditionValue_, 2);
    conditionRow->addWidget(insertRule);
    ruleLayout->addLayout(conditionRow);
    editorLayout->addWidget(rulePanel);
    policyStatus_ = ui::label(QStringLiteral("JSON prêt à vérifier"), QStringLiteral("policyStatus"), editorCard);
    policyStatus_->setProperty("tone", QStringLiteral("muted"));
    editorLayout->addWidget(policyStatus_);
    auto* editorNote = ui::label(
        QStringLiteral("La validation métier interroge le serveur ; l’enregistrement reste une commande auditée "
                       "et idempotente."),
        QStringLiteral("tiny"), editorCard);
    editorNote->setWordWrap(true);
    editorLayout->addWidget(editorNote);
    policiesLayout->addWidget(editorCard, 1);
    tabs->addTab(policies, QStringLiteral("Politiques"));

    auto* simulation = new QWidget(tabs);
    auto* simulationLayout = new QVBoxLayout(simulation);
    simulationLayout->setContentsMargins(0, 12, 0, 0);
    simulationLayout->setSpacing(12);
    auto* simulateCard = ui::card(simulation);
    auto* simulateLayout = new QVBoxLayout(simulateCard);
    simulateLayout->setContentsMargins(14, 12, 14, 12);
    simulateLayout->setSpacing(8);
    simulateLayout->addWidget(ui::label(QStringLiteral("Simuler une permission"), QStringLiteral("sectionTitle"), simulateCard));
    auto* simulateRow = new QHBoxLayout;
    actor_ = new QComboBox(simulateCard);
    actor_->setObjectName(QStringLiteral("simulationActor"));
    action_ = new QComboBox(simulateCard);
    action_->setObjectName(QStringLiteral("simulationAction"));
    action_->addItems(identityActions());
    resource_ = new QComboBox(simulateCard);
    resource_->setObjectName(QStringLiteral("simulationResource"));
    auto* simulate = ui::button(QStringLiteral("Simuler"), QStringLiteral("primary"),
                                QStringLiteral("activity"), simulateCard);
    simulate->setObjectName(QStringLiteral("simulatePermissionButton"));
    for (auto* combo : {actor_, action_, resource_}) {
        combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        combo->setMinimumContentsLength(12);
        combo->setMinimumWidth(90);
    }
    simulateRow->addWidget(actor_, 1);
    simulateRow->addWidget(action_, 2);
    simulateRow->addWidget(resource_, 2);
    simulateRow->addWidget(simulate);
    simulateLayout->addLayout(simulateRow);
    simulationAnswer_ = ui::label(QStringLiteral("Aucune simulation exécutée."), QStringLiteral("detailValue"), simulateCard);
    simulationAnswer_->setWordWrap(true);
    simulateLayout->addWidget(simulationAnswer_);
    simulationExplanations_ = new QListWidget(simulateCard);
    simulationExplanations_->setObjectName(QStringLiteral("simulationExplanations"));
    simulationExplanations_->setMinimumHeight(150);
    simulateLayout->addWidget(simulationExplanations_);
    auto* simulateNote = ui::label(
        QStringLiteral("La décision est calculée par le moteur IAM du serveur, jamais par la console."),
        QStringLiteral("tiny"), simulateCard);
    simulateNote->setWordWrap(true);
    simulateLayout->addWidget(simulateNote);
    simulationLayout->addWidget(simulateCard);
    simulationLayout->addStretch();
    tabs->addTab(simulation, QStringLiteral("Simulation"));
    layout->addWidget(tabs, 1);

    validationTimer_ = new QTimer(this);
    validationTimer_->setSingleShot(true);
    validationTimer_->setInterval(240);
    connect(editor_, &QPlainTextEdit::textChanged, validationTimer_, qOverload<>(&QTimer::start));
    connect(validationTimer_, &QTimer::timeout, this, [this] {
        QJsonParseError error;
        QJsonDocument::fromJson(editor_->toPlainText().toUtf8(), &error);
        const bool valid = error.error == QJsonParseError::NoError;
        policyStatus_->setText(valid
            ? QStringLiteral("JSON valide · vérification métier disponible")
            : QStringLiteral("JSON invalide · ligne %1").arg(error.offset));
        policyStatus_->setProperty("tone", valid ? QStringLiteral("success") : QStringLiteral("error"));
        theme::repolish(policyStatus_);
    });
    connect(loadIdentitiesButton_, &QPushButton::clicked, this, &IdentityPage::loadIdentities);
    connect(loadPoliciesButton_, &QPushButton::clicked, this, &IdentityPage::loadPolicies);
    connect(createButton, &QPushButton::clicked, this, [this, identityKind] {
        createIdentity(identityKind->currentText());
    });
    connect(addGroup, &QPushButton::clicked, this, [this] { associate(QStringLiteral("group")); });
    connect(addRole, &QPushButton::clicked, this, [this] { associate(QStringLiteral("role")); });
    connect(validate, &QPushButton::clicked, this, [this] { validatePolicy(false); });
    connect(install, &QPushButton::clicked, this, [this] { validatePolicy(true); });
    connect(insertRule, &QPushButton::clicked, this, &IdentityPage::insertStructuredRule);
    connect(simulate, &QPushButton::clicked, this, &IdentityPage::simulatePermission);
    connect(policies_, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row < 0 || row >= policyRows_.size()) return;
        const auto document = policyRows_.at(row).toObject();
        editor_->setPlainText(QString::fromUtf8(QJsonDocument(document).toJson(QJsonDocument::Indented)));
    });
    connect(newPolicy, &QPushButton::clicked, this, [this] {
        policies_->clearSelection();
        editor_->setPlainText(QStringLiteral("{\n  \"version\": \"2026-10-01\",\n  \"name\": \"nouvelle-politique\",\n"
                                             "  \"statements\": [],\n  \"attachedUsers\": [],\n  \"attachedRoles\": []\n}"));
        policyStatus_->setText(QStringLiteral("Nouvelle politique · validation requise"));
    });
}

void IdentityPage::ensureLoaded() {
    if (!identitiesLoaded_ && !identitiesLoading_) loadIdentities();
}

void IdentityPage::reset() {
    identityUsers_ = {};
    identityGroups_ = {};
    identityRoles_ = {};
    policyRows_ = {};
    identitiesLoaded_ = false;
    policiesLoaded_ = false;
    identitiesLoading_ = false;
    policiesLoading_ = false;
    users_->setRowCount(0);
    groups_->setRowCount(0);
    roles_->setRowCount(0);
    policies_->clear();
    simulationExplanations_->clear();
    simulationAnswer_->setText(QStringLiteral("Aucune simulation exécutée."));
    for (const auto* name : { "groupUserCombo", "groupCombo", "roleCombo", "roleUserCombo" }) {
        if (auto* combo = findChild<QComboBox*>(QString::fromLatin1(name))) combo->clear();
    }
    if (actor_ != nullptr) actor_->clear();
    if (resource_ != nullptr) resource_->clear();
    policyStatus_->setText(QStringLiteral("JSON prêt à vérifier"));
    policyStatus_->setProperty("tone", QStringLiteral("muted"));
    theme::repolish(policyStatus_);
}

void IdentityPage::setResourceIds(const QStringList& ids) {
    resourceIds_ = ids;
    if (resource_ == nullptr) return;
    const auto previous = resource_->currentData().toString();
    resource_->clear();
    for (const auto& id : ids) resource_->addItem(pages::shortId(id), id);
    const int index = resource_->findData(previous);
    if (index >= 0) resource_->setCurrentIndex(index);
}

void IdentityPage::loadIdentities() {
    if (identitiesLoading_) return;
    identitiesLoading_ = true;
    if (api_.notify) api_.notify(QStringLiteral("Chargement du répertoire…"), false);
    api_.call(QStringLiteral("GET"), QStringLiteral("/identity"), {},
              [this](QByteArray body, QString error) {
                  identitiesLoading_ = false;
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  bool ok = false;
                  const auto object = pages::parseObject(body, &ok);
                  if (!ok || !object.contains(QStringLiteral("users"))) {
                      if (api_.notify) api_.notify(QStringLiteral("Répertoire illisible."), true);
                      return;
                  }
                  applyIdentity(body);
                  if (api_.notify)
                      api_.notify(QStringLiteral("Identités chargées : %1 utilisateur(s), %2 groupe(s), %3 rôle(s).")
                                      .arg(identityUsers_.size())
                                      .arg(identityGroups_.size())
                                      .arg(identityRoles_.size()), false);
              });
}

void IdentityPage::applyIdentity(const QByteArray& body) {
    bool ok = false;
    const auto object = pages::parseObject(body, &ok);
    if (!ok) return;
    identityUsers_ = object.value(QStringLiteral("users")).toArray();
    identityGroups_ = object.value(QStringLiteral("groups")).toArray();
    identityRoles_ = object.value(QStringLiteral("roles")).toArray();
    identitiesLoaded_ = true;

    users_->setRowCount(identityUsers_.size());
    for (int row = 0; row < identityUsers_.size(); ++row) {
        const auto user = identityUsers_.at(row).toObject();
        pages::setCell(users_, row, 0, user.value(QStringLiteral("name")).toString());
        pages::setCell(users_, row, 1, user.value(QStringLiteral("active")).toBool()
                                           ? QStringLiteral("Oui") : QStringLiteral("Non"));
        pages::setCell(users_, row, 2, QString::number(user.value(QStringLiteral("groupIds")).toArray().size()));
        pages::setCell(users_, row, 3, QString::number(user.value(QStringLiteral("roleIds")).toArray().size()));
    }
    groups_->setRowCount(identityGroups_.size());
    for (int row = 0; row < identityGroups_.size(); ++row) {
        const auto group = identityGroups_.at(row).toObject();
        pages::setCell(groups_, row, 0, group.value(QStringLiteral("name")).toString());
        pages::setCell(groups_, row, 1, QString::number(group.value(QStringLiteral("roleIds")).toArray().size()));
        pages::setCell(groups_, row, 2, pages::shortId(group.value(QStringLiteral("id")).toString()));
    }
    roles_->setRowCount(identityRoles_.size());
    for (int row = 0; row < identityRoles_.size(); ++row) {
        const auto role = identityRoles_.at(row).toObject();
        const auto bound = role.value(QStringLiteral("bound")).toObject();
        pages::setCell(roles_, row, 0, role.value(QStringLiteral("name")).toString());
        pages::setCell(roles_, row, 1,
                       QString::number(bound.value(QStringLiteral("maxActions")).toArray().size()));
        pages::setCell(roles_, row, 2,
                       ui::groupDigits(static_cast<qint64>(bound.value(QStringLiteral("maxSpend")).toDouble())));
    }

    fillCombo(findChild<QComboBox*>(QStringLiteral("groupUserCombo")), identityUsers_, QStringLiteral("id"));
    fillCombo(findChild<QComboBox*>(QStringLiteral("groupCombo")), identityGroups_, QStringLiteral("id"));
    fillCombo(findChild<QComboBox*>(QStringLiteral("roleCombo")), identityRoles_, QStringLiteral("id"));
    fillCombo(findChild<QComboBox*>(QStringLiteral("roleUserCombo")), identityUsers_, QStringLiteral("id"));
    fillCombo(actor_, identityUsers_, QStringLiteral("id"));
}

void IdentityPage::loadPolicies() {
    if (policiesLoading_) return;
    policiesLoading_ = true;
    if (api_.notify) api_.notify(QStringLiteral("Chargement des politiques…"), false);
    api_.call(QStringLiteral("GET"), QStringLiteral("/policies"), {},
              [this](QByteArray body, QString error) {
                  policiesLoading_ = false;
                  if (!error.isEmpty()) {
                      if (api_.notify) api_.notify(error, true);
                      return;
                  }
                  policyRows_ = pages::arrayField(body, QStringLiteral("policies"));
                  policies_->clear();
                  for (const auto& value : policyRows_) {
                      const auto policy = value.toObject();
                      auto* item = new QListWidgetItem(policy.value(QStringLiteral("name")).toString(), policies_);
                      item->setToolTip(policy.value(QStringLiteral("id")).toString());
                  }
                  policiesLoaded_ = true;
                  if (api_.notify)
                      api_.notify(QStringLiteral("Politiques chargées : %1 document(s).").arg(policyRows_.size()), false);
              });
}

void IdentityPage::validatePolicy(bool install) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(editor_->toPlainText().toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        policyStatus_->setText(QStringLiteral("JSON invalide · ligne %1").arg(error.offset));
        policyStatus_->setProperty("tone", QStringLiteral("error"));
        theme::repolish(policyStatus_);
        return;
    }
    policyStatus_->setText(install ? QStringLiteral("Enregistrement de la politique…")
                                   : QStringLiteral("Vérification métier en cours…"));
    policyStatus_->setProperty("tone", QStringLiteral("muted"));
    theme::repolish(policyStatus_);
    api_.call(QStringLiteral("POST"),
              install ? QStringLiteral("/policies") : QStringLiteral("/policies/validate"),
              QJsonObject{{QStringLiteral("document"), document.object()}},
              [this, install](QByteArray, QString callError) {
                  if (!callError.isEmpty()) {
                      policyStatus_->setText(QStringLiteral("Politique refusée · %1").arg(callError));
                      policyStatus_->setProperty("tone", QStringLiteral("error"));
                      theme::repolish(policyStatus_);
                      if (api_.notify) api_.notify(callError, true);
                      return;
                  }
                  policyStatus_->setText(install
                      ? QStringLiteral("Politique enregistrée · le moteur a rechargé ses règles.")
                      : QStringLiteral("Politique valide · le serveur a accepté la vérification."));
                  policyStatus_->setProperty("tone", QStringLiteral("success"));
                  theme::repolish(policyStatus_);
                  if (api_.notify)
                      api_.notify(install ? QStringLiteral("Politique enregistrée.")
                                          : QStringLiteral("Politique validée par le service."), false);
                  if (install) loadPolicies();
              });
}

void IdentityPage::insertStructuredRule() {
    QJsonParseError error;
    auto document = QJsonDocument::fromJson(editor_->toPlainText().toUtf8(), &error);
    if (error.error != QJsonParseError::NoError || !document.isObject()) {
        policyStatus_->setText(QStringLiteral("JSON invalide · impossible d’insérer la règle"));
        policyStatus_->setProperty("tone", QStringLiteral("error"));
        theme::repolish(policyStatus_);
        return;
    }
    auto root = document.object();
    if (root.contains(QStringLiteral("statements")) && !root.value(QStringLiteral("statements")).isArray()) {
        policyStatus_->setText(QStringLiteral("Le champ statements doit être un tableau JSON"));
        policyStatus_->setProperty("tone", QStringLiteral("error"));
        theme::repolish(policyStatus_);
        return;
    }
    const auto action = ruleAction_->currentText().trimmed();
    const auto resource = ruleResource_->text().trimmed();
    if (action.isEmpty() || resource.isEmpty()) {
        policyStatus_->setText(QStringLiteral("Renseignez une action et une ressource"));
        policyStatus_->setProperty("tone", QStringLiteral("error"));
        theme::repolish(policyStatus_);
        return;
    }
    QJsonObject statement{{QStringLiteral("effect"), ruleEffect_->currentText()},
                          {QStringLiteral("actions"), QJsonArray{action}},
                          {QStringLiteral("resources"), QJsonArray{resource}}};
    const auto conditionKind = ruleConditionKind_->currentData().toString();
    if (!conditionKind.isEmpty()) {
        const auto value = ruleConditionValue_->text().trimmed();
        if (value.isEmpty()) {
            policyStatus_->setText(QStringLiteral("Renseignez la valeur de la condition"));
            policyStatus_->setProperty("tone", QStringLiteral("error"));
            theme::repolish(policyStatus_);
            return;
        }
        QJsonObject condition{{QStringLiteral("kind"), conditionKind},
                              {QStringLiteral("value"), value}};
        const auto key = ruleConditionKey_->text().trimmed();
        if (!key.isEmpty()) condition.insert(QStringLiteral("key"), key);
        if (!ruleConditionKey_->text().trimmed().isEmpty() || conditionKind == QStringLiteral("resourceTag")) {
            if (key.isEmpty()) {
                policyStatus_->setText(QStringLiteral("Renseignez la clé de l’étiquette"));
                policyStatus_->setProperty("tone", QStringLiteral("error"));
                theme::repolish(policyStatus_);
                return;
            }
        }
        statement.insert(QStringLiteral("conditions"), QJsonArray{condition});
    }
    auto statements = root.value(QStringLiteral("statements")).toArray();
    statements.append(statement);
    root.insert(QStringLiteral("statements"), statements);
    editor_->setPlainText(QString::fromUtf8(QJsonDocument(root).toJson(QJsonDocument::Indented)));
    policyStatus_->setText(QStringLiteral("Règle structurée insérée · validation métier requise"));
    policyStatus_->setProperty("tone", QStringLiteral("success"));
    theme::repolish(policyStatus_);
}

void IdentityPage::simulatePermission() {
    const auto actor = actor_->currentData().toString();
    const auto resource = resource_->currentData().toString();
    if (actor.isEmpty() || resource.isEmpty()) {
        simulationAnswer_->setText(QStringLiteral("Sélectionnez un acteur et une ressource réelle."));
        return;
    }
    simulationAnswer_->setText(QStringLiteral("Simulation en cours…"));
    simulationExplanations_->clear();
    api_.call(QStringLiteral("POST"), QStringLiteral("/permissions/simulate"),
              QJsonObject{{QStringLiteral("actorId"), actor},
                          {QStringLiteral("action"), action_->currentText()},
                          {QStringLiteral("resourceId"), resource}},
              [this](QByteArray body, QString error) {
                  if (!error.isEmpty()) {
                      simulationAnswer_->setText(error);
                      return;
                  }
                  const auto object = pages::parseObject(body);
                  simulationAnswer_->setText(object.value(QStringLiteral("answer")).toString());
                  simulationExplanations_->clear();
                  for (const auto& explanation : object.value(QStringLiteral("explanations")).toArray())
                      simulationExplanations_->addItem(explanation.toString());
              });
}

void IdentityPage::createIdentity(const QString& kind) {
    auto* name = findChild<QLineEdit*>(QStringLiteral("identityName"));
    if (name == nullptr || name->text().trimmed().isEmpty()) {
        if (api_.notify) api_.notify(QStringLiteral("Saisissez un nom d’identité."), true);
        return;
    }
    QJsonObject payload{{QStringLiteral("name"), name->text().trimmed()}};
    QString path = QStringLiteral("/identity/users");
    if (kind == QStringLiteral("Groupe")) path = QStringLiteral("/identity/groups");
    if (kind == QStringLiteral("Rôle")) {
        path = QStringLiteral("/identity/roles");
        payload.insert(QStringLiteral("bound"), QJsonObject{
            {QStringLiteral("maxActions"), QJsonArray{QStringLiteral("nimbus:resource:read")}},
            {QStringLiteral("maxResources"), QJsonObject{{QStringLiteral("cpuMilli"), 1000},
                                                         {QStringLiteral("ramMiB"), 1024},
                                                         {QStringLiteral("storageMiB"), 1024}}},
            {QStringLiteral("maxSpend"), 0}});
    }
    const auto display = name->text().trimmed();
    api_.call(QStringLiteral("POST"), path, payload, [this, display](QByteArray, QString error) {
        if (!error.isEmpty()) {
            if (api_.notify) api_.notify(error, true);
            return;
        }
        if (api_.notify) api_.notify(QStringLiteral("Identité créée : %1.").arg(display), false);
        loadIdentities();
    });
}

void IdentityPage::associate(const QString& kind) {
    QJsonObject payload;
    QString path;
    if (kind == QStringLiteral("group")) {
        const auto user = findChild<QComboBox*>(QStringLiteral("groupUserCombo"));
        const auto group = findChild<QComboBox*>(QStringLiteral("groupCombo"));
        if (user == nullptr || group == nullptr || user->currentData().toString().isEmpty() ||
            group->currentData().toString().isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Sélectionnez un utilisateur et un groupe."), true);
            return;
        }
        payload = QJsonObject{{QStringLiteral("userId"), user->currentData().toString()},
                              {QStringLiteral("groupId"), group->currentData().toString()}};
        path = QStringLiteral("/identity/group-members");
    } else {
        const auto role = findChild<QComboBox*>(QStringLiteral("roleCombo"));
        const auto user = findChild<QComboBox*>(QStringLiteral("roleUserCombo"));
        if (role == nullptr || user == nullptr || role->currentData().toString().isEmpty() ||
            user->currentData().toString().isEmpty()) {
            if (api_.notify) api_.notify(QStringLiteral("Sélectionnez un rôle et un utilisateur."), true);
            return;
        }
        payload = QJsonObject{{QStringLiteral("roleId"), role->currentData().toString()},
                              {QStringLiteral("userId"), user->currentData().toString()}};
        path = QStringLiteral("/identity/role-members");
    }
    api_.call(QStringLiteral("POST"), path, payload, [this](QByteArray, QString error) {
        if (!error.isEmpty()) {
            if (api_.notify) api_.notify(error, true);
            return;
        }
        if (api_.notify) api_.notify(QStringLiteral("Association enregistrée par le service."), false);
        loadIdentities();
    });
}

}  // namespace nimbus::console
