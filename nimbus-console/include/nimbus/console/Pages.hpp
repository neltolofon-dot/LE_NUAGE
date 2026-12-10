#pragma once

// Page widgets for the Nimbus console. Pages render real API state and expose
// intent through callbacks; they never open SQLite, read credentials or run
// blocking network work on the GUI thread.

#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>
#include <QVector>
#include <QWidget>
#include <functional>

#include "nimbus/console/ResourceModel.hpp"

class QCheckBox;
class QComboBox;
class QDateTimeEdit;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QStandardItemModel;
class QTableWidget;
class QTimer;
class QTreeView;
class QModelIndex;
class QTreeWidget;
class QVBoxLayout;
class QGridLayout;
class QThread;

namespace nimbus::console {

class CreateResourceDialog;
class CreateSecretDialog;
class KpiCard;
class GaugeWidget;
class TopologyWidget;

using ApiCallback = std::function<void(QByteArray, QString)>;
using ApiCall = std::function<void(QString, QString, QJsonObject, ApiCallback)>;

struct ConsoleApi final {
    ApiCall call;
    std::function<void(const QString&, bool)> notify;
    std::function<void(const QString&)> navigate;
    std::function<void()> refreshAudit;
    std::function<void()> signOut;
    std::function<void()> reloadResources;
    std::function<void(bool)> setSidebarCollapsed;
};

class LoginPage final : public QWidget {
public:
    explicit LoginPage(quint16 port, const QByteArray& keyId, const QByteArray& secretHex,
                       QWidget* parent = nullptr);
    [[nodiscard]] QLineEdit* portInput() const { return portInput_; }
    [[nodiscard]] QLineEdit* keyInput() const { return keyInput_; }
    [[nodiscard]] QLineEdit* secretInput() const { return secretInput_; }
    [[nodiscard]] QPushButton* connectButton() const { return connectButton_; }
    void setStatus(const QString& text, bool error);
    void setBusy(bool busy);
    std::function<void(quint16, QString, QString)> onSubmit;
private:
    QLineEdit* portInput_ = nullptr;
    QLineEdit* keyInput_ = nullptr;
    QLineEdit* secretInput_ = nullptr;
    QPushButton* connectButton_ = nullptr;
    QLabel* status_ = nullptr;
};

class OverviewPage final : public QWidget {
public:
    explicit OverviewPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void reloadDashboard();
    void applyDashboard(const QJsonObject& dashboard);
    void setResourceCounts(int total, int running, bool demo);
    void setRecentEvents(const QJsonArray& events);
    void reset();
private:
    ConsoleApi api_;
    KpiCard* resources_ = nullptr;
    KpiCard* running_ = nullptr;
    KpiCard* alerts_ = nullptr;
    KpiCard* cost_ = nullptr;
    GaugeWidget* fill_ = nullptr;
    GaugeWidget* fragmentation_ = nullptr;
    QLabel* dashboardSummary_ = nullptr;
    QLabel* demoChip_ = nullptr;
    QLabel* availability_ = nullptr;
    QListWidget* recent_ = nullptr;
    QPushButton* dashboardButton_ = nullptr;
    bool dashboardLoaded_ = false;
};

class ResourcesPage final : public QWidget {
public:
    explicit ResourcesPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void setRows(const QVector<ResourceRow>& rows);
    [[nodiscard]] QString selectedId() const { return selectedId_; }
private:
    void showDetails(const QModelIndex& proxyIndex);
    void showRowDetails(const ResourceRow& row);
    void clearDetails();
    void applyFilter();
    void rebuildTree();
    void selectResource(const QString& id);
    [[nodiscard]] const ResourceRow* rowById(const QString& id) const;
    void requestDesiredChange();
    ConsoleApi api_;
    ResourceModel model_;
    ResourceFilter filter_;
    QVector<ResourceRow> rows_;
    QTreeView* view_ = nullptr;
    QTreeView* tree_ = nullptr;
    QStandardItemModel* treeModel_ = nullptr;
    QStackedWidget* viewStack_ = nullptr;
    QComboBox* modeCombo_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QComboBox* stateCombo_ = nullptr;
    QComboBox* kindCombo_ = nullptr;
    QLabel* countLabel_ = nullptr;
    QLabel* demoChip_ = nullptr;
    QLabel* detailName_ = nullptr;
    QLabel* detailId_ = nullptr;
    QLabel* detailKind_ = nullptr;
    QLabel* detailDesired_ = nullptr;
    QLabel* detailObserved_ = nullptr;
    QLabel* detailCapacity_ = nullptr;
    QLabel* detailPlacement_ = nullptr;
    QLabel* detailTags_ = nullptr;
    QPushButton* desiredButton_ = nullptr;
    QPushButton* topologyButton_ = nullptr;
    CreateResourceDialog* createDialog_ = nullptr;
    QString selectedId_;
    int selectedDesired_ = 0;
};

class TopologyPage final : public QWidget {
public:
    explicit TopologyPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void setRows(const QVector<ResourceRow>& rows);
    void setTopology(const QVector<ResourceRow>& rows, const QVector<TopologyNode>& nodes,
                     const QVector<TopologyLink>& links, const QVector<TopologyFlow>& flows);
    [[nodiscard]] TopologyWidget* topology() const { return topology_; }
private:
    void applySelection(const QString& id);
    void testFlow();
    ConsoleApi api_;
    TopologyWidget* topology_ = nullptr;
    QVector<ResourceRow> rows_;
    QVector<TopologyFlow> flows_;
    QLabel* selectionTitle_ = nullptr;
    QLabel* selectionDetail_ = nullptr;
    QListWidget* flowList_ = nullptr;
    QComboBox* flowProtocol_ = nullptr;
    QSpinBox* flowPort_ = nullptr;
    QLineEdit* flowRemote_ = nullptr;
    QPushButton* flowTest_ = nullptr;
    QString selectedId_;
};

class PrivilegePathWidget final : public QWidget {
public:
    explicit PrivilegePathWidget(QWidget* parent = nullptr);
    void setPaths(const QJsonArray& paths);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QJsonArray paths_;
};

class IdentityPage final : public QWidget {
public:
    explicit IdentityPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void ensureLoaded();
    void setResourceIds(const QStringList& ids);
    void reset();
private:
    void loadIdentities();
    void loadPolicies();
    void applyIdentity(const QByteArray& body);
    void applyPolicies(const QByteArray& body);
    void validatePolicy(bool install);
    void simulatePermission();
    void createIdentity(const QString& kind);
    void associate(const QString& kind);
    void insertStructuredRule();
    ConsoleApi api_;
    QTableWidget* users_ = nullptr;
    QTableWidget* groups_ = nullptr;
    QTableWidget* roles_ = nullptr;
    QListWidget* policies_ = nullptr;
    QPlainTextEdit* editor_ = nullptr;
    QLabel* policyStatus_ = nullptr;
    QComboBox* actor_ = nullptr;
    QComboBox* action_ = nullptr;
    QComboBox* resource_ = nullptr;
    QComboBox* ruleEffect_ = nullptr;
    QComboBox* ruleAction_ = nullptr;
    QLineEdit* ruleResource_ = nullptr;
    QComboBox* ruleConditionKind_ = nullptr;
    QLineEdit* ruleConditionKey_ = nullptr;
    QLineEdit* ruleConditionValue_ = nullptr;
    QLabel* simulationAnswer_ = nullptr;
    QListWidget* simulationExplanations_ = nullptr;
    QPushButton* loadIdentitiesButton_ = nullptr;
    QPushButton* loadPoliciesButton_ = nullptr;
    QTimer* validationTimer_ = nullptr;
    QJsonArray identityUsers_;
    QJsonArray identityGroups_;
    QJsonArray identityRoles_;
    QJsonArray policyRows_;
    QStringList resourceIds_;
    bool identitiesLoaded_ = false;
    bool policiesLoaded_ = false;
    bool identitiesLoading_ = false;
    bool policiesLoading_ = false;
};

class SecurityPage final : public QWidget {
public:
    explicit SecurityPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void applyAudit(const QJsonArray& events, const QJsonArray& anomalies);
    void ensureLoaded();
    void reset();
private:
    void applyFilters();
    void exportCsv();
    void loadPrivileges();
    void simulateQuestion();
    ConsoleApi api_;
    QTableWidget* auditTable_ = nullptr;
    QLineEdit* auditFilter_ = nullptr;
    QComboBox* resultFilter_ = nullptr;
    QLabel* counts_ = nullptr;
    PrivilegePathWidget* pathView_ = nullptr;
    QLineEdit* question_ = nullptr;
    QLabel* privilegeAnswer_ = nullptr;
    QListWidget* privilegeExplanations_ = nullptr;
    QLabel* privilegeSummary_ = nullptr;
    QJsonArray privilegePaths_;
    QJsonArray events_;
    QJsonArray anomalies_;
};

class SecretsPage final : public QWidget {
public:
    explicit SecretsPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void ensureLoaded();
    void reset();
private:
    void loadSecrets();
    void applySecrets(const QByteArray& body);
    void selectSecret(int row);
    void rotateSelected();
    void showVersions();
    void revealSelected();
    void clearReveal();
    ConsoleApi api_;
    QTableWidget* table_ = nullptr;
    QTableWidget* versions_ = nullptr;
    QLabel* detailName_ = nullptr;
    QLabel* detailId_ = nullptr;
    QLabel* detailVersion_ = nullptr;
    QLabel* detailRotated_ = nullptr;
    QLineEdit* revealed_ = nullptr;
    QPushButton* rotateButton_ = nullptr;
    QPushButton* versionsButton_ = nullptr;
    QPushButton* revealButton_ = nullptr;
    CreateSecretDialog* createDialog_ = nullptr;
    QTimer* hideTimer_ = nullptr;
    QJsonArray secrets_;
    QString selectedId_;
    qint64 selectedVersion_ = 0;
    bool loaded_ = false;
    bool loading_ = false;
};

class BillingPage final : public QWidget {
public:
    explicit BillingPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void ensureLoaded();
    void reset();
private:
    void loadQuotas();
    void applyQuotas(const QByteArray& body);
    void loadInvoice();
    void applyInvoice(const QByteArray& body);
    void downloadPdf();
    void recompute();
    ConsoleApi api_;
    QGridLayout* quotaGrid_ = nullptr;
    QLabel* quotaStatus_ = nullptr;
    QDateTimeEdit* from_ = nullptr;
    QDateTimeEdit* to_ = nullptr;
    QTableWidget* invoiceLines_ = nullptr;
    QLabel* invoiceSubtotal_ = nullptr;
    QLabel* invoiceTax_ = nullptr;
    QLabel* invoiceTotal_ = nullptr;
    QLabel* invoiceDigest_ = nullptr;
    QLabel* recomputeStatus_ = nullptr;
    QPushButton* pdfButton_ = nullptr;
    bool quotasLoaded_ = false;
    bool quotasLoading_ = false;
    qint64 invoiceFrom_ = 0;
    qint64 invoiceTo_ = 0;
    qint64 invoiceTotalValue_ = -1;
};

class LabPage final : public QWidget {
public:
    explicit LabPage(const ConsoleApi& api, QWidget* parent = nullptr);
    ~LabPage() override;
    // Intended for application shutdown and GUI-test teardown, never page destruction.
    static void waitForDemonstrations();
    void setRecentEvents(const QJsonArray& events);
    void reset();
private:
    void advanceSimulation();
    void injectEvent();
    void inspectDeployment();
    void deploymentCommand(const QString& action);
    void runDemonstration();
    ConsoleApi api_;
    QSpinBox* advanceMs_ = nullptr;
    QComboBox* injectType_ = nullptr;
    QLineEdit* injectSubject_ = nullptr;
    QPlainTextEdit* injectDetail_ = nullptr;
    QLineEdit* deploymentId_ = nullptr;
    QLineEdit* revision_ = nullptr;
    QLineEdit* networkId_ = nullptr;
    QLineEdit* networkCidr_ = nullptr;
    QLineEdit* networkOwner_ = nullptr;
    QSpinBox* loadPercent_ = nullptr;
    QLineEdit* replicaId_ = nullptr;
    QComboBox* replicaHealthy_ = nullptr;
    QLabel* deploymentSummary_ = nullptr;
    QPlainTextEdit* deploymentView_ = nullptr;
    QListWidget* timeline_ = nullptr;
    QLineEdit* demoSeed_ = nullptr;
    QLineEdit* demoFlavor_ = nullptr;
    QLineEdit* demoFaultHost_ = nullptr;
    QComboBox* demoScene_ = nullptr;
    QPushButton* demoRun_ = nullptr;
    QLabel* demoStatus_ = nullptr;
    QListWidget* demoEvidence_ = nullptr;
    QThread* demoWorker_ = nullptr;
};

class SettingsPage final : public QWidget {
public:
    explicit SettingsPage(const ConsoleApi& api, QWidget* parent = nullptr);
    void setSession(bool connected, const QString& user, quint16 port);
    void setSidebarCollapsed(bool collapsed);
private:
    void resetPreferences();
    ConsoleApi api_;
    QCheckBox* reduceMotion_ = nullptr;
    QCheckBox* collapsedSidebar_ = nullptr;
    QLabel* sessionState_ = nullptr;
    QLabel* sessionUser_ = nullptr;
    QLabel* sessionPort_ = nullptr;
};

}  // namespace nimbus::console
