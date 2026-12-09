#include "nimbus/console/MainWindow.hpp"

#include <QLabel>
#include <QTabWidget>
#include <QVBoxLayout>
#include <QWidget>

namespace nimbus::console {

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QStringLiteral("Nimbus — plan de contrôle (socle)"));
    resize(900, 600);

    tabs_ = new QTabWidget(this);
    setCentralWidget(tabs_);

    auto placeholder = new QWidget(tabs_);
    auto layout = new QVBoxLayout(placeholder);
    statusLabel_ = new QLabel(
        QStringLiteral("Socle uniquement : l'interface fonctionnelle sera livrée en phase B."),
        placeholder);
    statusLabel_->setWordWrap(true);
    layout->addWidget(statusLabel_);
    layout->addStretch(1);
    tabs_->addTab(placeholder, QStringLiteral("Vue d'ensemble"));
}

}  // namespace nimbus::console
