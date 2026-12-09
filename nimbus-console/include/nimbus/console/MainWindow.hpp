#pragma once

#include <QMainWindow>
#include <QByteArray>
#include <QThread>

class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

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
    QByteArray token_;
    QByteArray secret_;
    QByteArray keyId_;
    quint16 port_ = 4545;
    QThread* task_ = nullptr;
};
}
