#pragma once

#include <QMainWindow>
#include <QByteArray>
#include <QThread>

#include "nimbus/console/ResourceModel.hpp"

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class QTreeView;
class QLineEdit;
class QComboBox;

namespace nimbus::console {

class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QByteArray keyId = {}, QByteArray secretHex = {}, QWidget* parent = nullptr,
                        quint16 port = 4545);
    ~MainWindow() override;
private:
    void authenticate();
    void loadAudit();
    void loadResources();
    void applyResourceRows(const QByteArray& body);
    void finishTask(QThread* thread);
    void showMessage(const QString& message, bool error = false);
    void clearSession();
    QLineEdit* portInput_ = nullptr;
    QLineEdit* keyInput_ = nullptr;
    QLineEdit* secretInput_ = nullptr;
    QPushButton* connectButton_ = nullptr;
    QPushButton* refreshButton_ = nullptr;
    QLabel* connectionLabel_ = nullptr;
    QLabel* messageLabel_ = nullptr;
    QTableWidget* auditTable_ = nullptr;
    QTreeView* resourceView_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QComboBox* stateCombo_ = nullptr;
    TopologyWidget* topology_ = nullptr;
    ResourceModel resourceModel_;
    ResourceFilter resourceFilter_;
    QByteArray token_;
    QByteArray secret_;
    QByteArray keyId_;
    quint16 port_ = 4545;
    QThread* task_ = nullptr;
};
}
