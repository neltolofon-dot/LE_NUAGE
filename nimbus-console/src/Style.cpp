#include "nimbus/console/Style.hpp"

#include <QLabel>
#include <QStyle>

namespace nimbus::console {

QString professionalStyleSheet() {
    // One reusable source of truth for the visual language. Widget code keeps
    // object names and semantics; the palette and spacing stay in this file.
    return QStringLiteral(R"qss(
QMainWindow, QWidget#root, QDialog {
    background: #f4f7fb;
    color: #0f172a;
    font-family: "Noto Sans", "Segoe UI", Arial, sans-serif;
    font-size: 12px;
}
QLabel { color: #0f172a; }
QLabel#muted, QLabel#messageLabel { color: #64748b; }
QLabel#eyebrow { color: #2563eb; font-size: 11px; font-weight: 700; letter-spacing: 2px; }
QLabel#title { color: #0f172a; font-size: 27px; font-weight: 650; }
QLabel#connectionLabel {
    color: #475569; background: #ffffff; border: 1px solid #dde4ed;
    border-radius: 14px; padding: 7px 13px;
}
QLabel#connectionLabel[connected="true"] {
    color: #1d4ed8; background: #eff4ff; border-color: #bfd3ff;
}
QLabel#statusBadge {
    background: #f1f5f9; color: #475569; border: 1px solid #dde4ed;
    border-radius: 10px; padding: 2px 9px; font-size: 12px; font-weight: 600;
}
QLabel#statusBadge[state="running"], QLabel#statusBadge[state="healthy"] {
    background: #e8f7f0; color: #0f7a55; border-color: #bfe6d4;
}
QLabel#statusBadge[state="degraded"], QLabel#statusBadge[state="pending"] {
    background: #fff5e6; color: #a35a08; border-color: #f2d8ad;
}
QLabel#statusBadge[state="failed"], QLabel#statusBadge[state="stopped"] {
    background: #fdecec; color: #b42318; border-color: #f4c7c3;
}
QFrame#card, QGroupBox {
    background: #ffffff; border: 1px solid #dde4ed; border-radius: 10px;
}
QGroupBox#sidebar {
    background: #ffffff; border: 1px solid #dde4ed;
    border-left: 3px solid #2563eb; border-radius: 10px;
}
QGroupBox { font-weight: 600; margin-top: 10px; padding-top: 14px; }
QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 5px; color: #1d4ed8; }
QLabel#dashboardSummary {
    background: #ffffff; border: 1px solid #dde4ed; border-radius: 8px;
    padding: 14px; color: #334155;
}
QPushButton {
    background: #2563eb; color: #ffffff; border: 1px solid #2563eb;
    border-radius: 6px; padding: 9px 15px; font-weight: 600;
}
QPushButton:hover { background: #1d4ed8; border-color: #1d4ed8; }
QPushButton:pressed { background: #1741a6; }
QPushButton:disabled { background: #eef2f7; color: #94a3b8; border-color: #dde4ed; }
QLineEdit, QComboBox, QPlainTextEdit {
    background: #ffffff; color: #0f172a; border: 1px solid #d3dce8;
    border-radius: 6px; padding: 8px 10px; selection-background-color: #cfe0ff;
}
QLineEdit:focus, QComboBox:focus, QPlainTextEdit:focus { border: 1px solid #2563eb; }
QLineEdit:read-only { background: #f8fafc; }
QTableWidget, QTreeView {
    background: #ffffff; alternate-background-color: #f8fafc;
    border: 1px solid #dde4ed; border-radius: 8px; gridline-color: #e8edf4;
}
QHeaderView::section {
    background: #f8fafc; color: #475569; border: 0;
    border-bottom: 1px solid #dde4ed; padding: 9px; font-weight: 700;
}
QTableWidget::item, QTreeView::item { padding: 7px; }
QTreeView::item:selected, QTableWidget::item:selected { background: #dbe8ff; color: #0f172a; }
QTabWidget::pane { border: 1px solid #dde4ed; border-radius: 8px; background: #ffffff; }
QTabBar::tab {
    background: transparent; color: #64748b; padding: 9px 16px;
    border-bottom: 2px solid transparent;
}
QTabBar::tab:selected { color: #1d4ed8; font-weight: 700; border-bottom-color: #2563eb; }
QStatusBar { color: #64748b; background: #f4f7fb; }
QScrollBar:vertical { background: #f4f7fb; width: 10px; }
QScrollBar::handle:vertical { background: #cbd5e1; border-radius: 5px; }
QMenu { background: #ffffff; border: 1px solid #dde4ed; }
QToolTip { background: #ffffff; color: #334155; border: 1px solid #dde4ed; padding: 6px; }
)qss");
}

void applyStatusBadge(QLabel* label, const QString& state) {
    if (label == nullptr) return;
    const QString normalized = state.isEmpty() ? QStringLiteral("neutral") : state.toLower();
    label->setObjectName(QStringLiteral("statusBadge"));
    label->setProperty("state", normalized);
    // Re-polish so a runtime change of state picks the matching QSS rule.
    label->style()->unpolish(label);
    label->style()->polish(label);
    label->update();
}

void setConnectionBadge(QLabel* label, bool connected) {
    if (label == nullptr) return;
    label->setObjectName(QStringLiteral("connectionLabel"));
    label->setProperty("connected", connected);
    label->setText(connected ? QStringLiteral("●  Session active")
                             : QStringLiteral("●  Non connecté"));
    label->style()->unpolish(label);
    label->style()->polish(label);
    label->update();
}

}  // namespace nimbus::console
