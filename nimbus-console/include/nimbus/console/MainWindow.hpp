#pragma once

#include <QByteArray>
#include <QHash>
#include <QJsonObject>
#include <QMainWindow>
#include <QString>
#include <QThread>
#include <deque>
#include <functional>

#include "nimbus/console/ApiSession.hpp"
#include "nimbus/console/Pages.hpp"

class QLabel;
class QStackedWidget;

namespace nimbus::console {

class LoginPage;
class Sidebar;
class Topbar;
class OverviewPage;
class ResourcesPage;
class TopologyPage;
class IdentityPage;
class SecurityPage;
class SecretsPage;
class BillingPage;
class LabPage;
class SettingsPage;

class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QByteArray keyId = {}, QByteArray secretHex = {}, QWidget* parent = nullptr,
                        quint16 port = 4545);
    ~MainWindow() override;
private:
    struct PendingCall final {
        QString method;
        QString path;
        QJsonObject payload;
        ApiCallback done;
    };

    void buildShell();
    void authenticate();
    void finishTask(QThread* thread);
    void setLoggedIn(bool connected);
    void signOut();
    void clearSession();
    void navigate(const QString& key);
    void animateCurrentPage();
    void refreshCurrentPage();
    void showMessage(const QString& message, bool error = false);
    void apiCall(QString method, QString path, QJsonObject payload, ApiCallback done = {});
    void pump();
    void handleCompleted(quint64 requestId, const QByteArray& body, const QString& error);
    void loadResources();
    void loadAudit();
    void applyResourceRows(const QByteArray& body);
    ConsoleApi consoleApi();

    QStackedWidget* rootStack_ = nullptr;
    LoginPage* loginPage_ = nullptr;
    QWidget* shell_ = nullptr;
    Sidebar* sidebar_ = nullptr;
    Topbar* topbar_ = nullptr;
    QStackedWidget* pageStack_ = nullptr;
    OverviewPage* overviewPage_ = nullptr;
    ResourcesPage* resourcesPage_ = nullptr;
    TopologyPage* topologyPage_ = nullptr;
    IdentityPage* identityPage_ = nullptr;
    SecurityPage* securityPage_ = nullptr;
    SecretsPage* secretsPage_ = nullptr;
    BillingPage* billingPage_ = nullptr;
    LabPage* labPage_ = nullptr;
    SettingsPage* settingsPage_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QHash<QString, int> pageIndex_;
    QHash<QString, QString> pageTitles_;
    QString currentPage_;

    QByteArray token_;
    QByteArray secret_;
    QByteArray keyId_;
    quint16 port_ = 4545;
    QThread* task_ = nullptr;
    ApiSession* apiSession_ = nullptr;
    std::deque<PendingCall> queue_;
    bool apiBusy_ = false;
    quint64 requestSerial_ = 0;
    quint64 pendingRequest_ = 0;
    ApiCallback pendingDone_;
};

}  // namespace nimbus::console
