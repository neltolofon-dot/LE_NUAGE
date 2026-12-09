#pragma once

#include <QMainWindow>

class QTabWidget;
class QLabel;

namespace nimbus::console {

/// Socle placeholder. Phase B adds Model/View, QPainter topology, policy editor
/// and dashboard. All data will arrive through IApiClient — never direct SQL.
class MainWindow final : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget* parent = nullptr);

private:
    QTabWidget* tabs_ = nullptr;
    QLabel* statusLabel_ = nullptr;
};

}  // namespace nimbus::console
