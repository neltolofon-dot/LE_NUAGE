#include "nimbus/console/Theme.hpp"

#include "nimbus/console/DesignTokens.hpp"

#include <QApplication>
#include <QLabel>
#include <QPalette>
#include <QSettings>
#include <QStyle>
#include <QStyleFactory>
#include <QWidget>

namespace nimbus::console::theme {
namespace {

QString expand(QString qss) {
    const auto& c = design::palette();
    const auto replace = [&qss](const char* token, const QString& value) {
        qss.replace(QLatin1String(token), value);
    };
    replace("@primaryHover", c.primaryHover);
    replace("@primaryPressed", c.primaryPressed);
    replace("@primarySoftBorder", c.primarySoftBorder);
    replace("@primarySoft", c.primarySoft);
    replace("@primary", c.primary);
    replace("@background", c.background);
    replace("@surfaceMuted", c.surfaceMuted);
    replace("@surface", c.surface);
    replace("@borderStrong", c.borderStrong);
    replace("@border", c.border);
    replace("@textPrimary", c.textPrimary);
    replace("@textSecondary", c.textSecondary);
    replace("@textTertiary", c.textTertiary);
    replace("@successSoft", c.successSoft);
    replace("@success", c.success);
    replace("@warningSoft", c.warningSoft);
    replace("@warning", c.warning);
    replace("@dangerSoft", c.dangerSoft);
    replace("@danger", c.danger);
    replace("@loginStart", c.loginStart);
    replace("@loginEnd", c.loginEnd);
    replace("@uiFont", design::uiFontFamily());
    replace("@monoFont", design::monoFontFamily());
    return qss;
}

}  // namespace

QString styleSheet() {
    return expand(QStringLiteral(R"qss(
QWidget {
    color: @textPrimary;
    font-family: @uiFont;
    font-size: 13px;
}
QMainWindow, QDialog, QWidget#appRoot, QWidget#loginRoot, QWidget#pageCanvas {
    background: @background;
}
QScrollArea, QScrollArea > QWidget > QWidget, QStackedWidget {
    background: transparent;
    border: none;
}
QLabel { background: transparent; }
QLabel#pageTitle { font-size: 26px; font-weight: 700; letter-spacing: -0.5px; }
QLabel#pageSubtitle { color: @textSecondary; font-size: 13px; }
QLabel#sectionTitle { font-size: 15px; font-weight: 700; letter-spacing: -0.2px; }
QLabel#sectionHint { color: @textSecondary; font-size: 12px; }
QLabel#eyebrow { color: @primary; font-size: 10px; font-weight: 700; letter-spacing: 1.6px; }
QLabel#muted, QLabel#messageLabel, QLabel[tone="muted"] { color: @textSecondary; }
QLabel[tone="success"] { color: @success; }
QLabel[tone="warning"] { color: @warning; }
QLabel[tone="error"] { color: @danger; }
QLabel#loginStatus { font-size: 12px; font-weight: 600; min-height: 18px; }
QLabel#tiny { color: @textTertiary; font-size: 11px; }
QLabel#brandName { font-size: 19px; font-weight: 700; letter-spacing: -0.4px; }
QLabel#brandTag { color: @textSecondary; font-size: 8px; font-weight: 700; letter-spacing: 0.8px; }
QLabel#brandNameLight { color: #FFFFFF; font-size: 34px; font-weight: 700; letter-spacing: -0.8px; }
QLabel#brandTagLight { color: #BFD4FF; font-size: 10px; font-weight: 700; letter-spacing: 2.2px; }
QLabel#loginSlogan { color: #F2F6FF; font-size: 25px; font-weight: 650; letter-spacing: -0.4px; }
QLabel#loginLead { color: #AFC6F5; font-size: 13px; }
QLabel#loginBullet { color: #DCE8FF; font-size: 12px; }
QLabel#loginCardTitle { font-size: 22px; font-weight: 700; letter-spacing: -0.4px; }
QLabel#loginCardHint { color: @textSecondary; font-size: 12px; }
QLabel#kpiValue { font-size: 27px; font-weight: 700; letter-spacing: -0.6px; }
QLabel#kpiValueSmall { font-size: 19px; font-weight: 700; }
QLabel#kpiLabel { color: @textSecondary; font-size: 11px; font-weight: 700; letter-spacing: 0.2px; }
QLabel#kpiHint { color: @textTertiary; font-size: 11px; }
QLabel#detailLabel { color: @textSecondary; font-size: 11px; }
QLabel#detailValue { color: @textPrimary; font-size: 13px; font-weight: 600; }
QLabel#mono { font-family: @monoFont; font-size: 12px; }
QLabel#emptyTitle { color: @textPrimary; font-size: 14px; font-weight: 650; }
QLabel#emptyBody { color: @textSecondary; font-size: 12px; }
QLabel#chip {
    background: #F1F5FB; color: @textSecondary; border: 1px solid @border;
    border-radius: 13px; padding: 4px 10px; font-size: 11px; font-weight: 600;
}
QLabel#successChip {
    background: @successSoft; color: @success; border: 1px solid #C7ECDE;
    border-radius: 13px; padding: 4px 10px; font-size: 11px; font-weight: 600;
}
QLabel#warningChip {
    background: @warningSoft; color: @warning; border: 1px solid #F3DFC0;
    border-radius: 13px; padding: 4px 10px; font-size: 11px; font-weight: 600;
}
QLabel#dangerChip {
    background: @dangerSoft; color: @danger; border: 1px solid #F6CFCF;
    border-radius: 13px; padding: 4px 10px; font-size: 11px; font-weight: 600;
}
QLabel#statusBadge, QLabel[pill="neutral"] {
    background: #F1F5F9; color: #475569; border: 1px solid @border;
    border-radius: 10px; padding: 2px 9px; font-size: 11px; font-weight: 700;
}
QLabel#statusBadge[state="running"], QLabel#statusBadge[state="ready"],
QLabel#statusBadge[state="healthy"], QLabel[pill="success"] {
    background: @successSoft; color: @success; border-color: #C7ECDE;
}
QLabel#statusBadge[state="degraded"], QLabel#statusBadge[state="pending"],
QLabel#statusBadge[state="creating"], QLabel[pill="warning"] {
    background: @warningSoft; color: @warning; border-color: #F3DFC0;
}
QLabel#statusBadge[state="failed"], QLabel#statusBadge[state="error"],
QLabel#statusBadge[state="stopped"], QLabel[pill="danger"] {
    background: @dangerSoft; color: @danger; border-color: #F6CFCF;
}
QLabel#statusBadge[state="present"], QLabel[pill="info"] {
    background: @primarySoft; color: @primary; border-color: @primarySoftBorder;
}
QLabel#connectionLabel {
    color: @textSecondary; background: @surfaceMuted; border: 1px solid @border;
    border-radius: 14px; padding: 6px 12px; font-size: 11px; font-weight: 600;
}
QLabel#connectionLabel[connected="true"] {
    color: @success; background: @successSoft; border-color: #C7ECDE;
}
QFrame#card, QFrame#panel, QFrame#kpiCard, QFrame#loginCard, QFrame#contextPanel {
    background: @surface;
    border: 1px solid @border;
    border-radius: 12px;
}
QFrame#kpiCard { border-radius: 12px; }
QFrame#softPanel {
    background: @surfaceMuted; border: 1px solid @border; border-radius: 10px;
}
QFrame#emptyState {
    background: #FBFCFE; border: 1px dashed @borderStrong; border-radius: 10px;
}
QFrame#sidebar {
    background: @surface;
    border: none;
    border-right: 1px solid @border;
}
QFrame#topbar {
    background: @surface;
    border: none;
    border-bottom: 1px solid @border;
}
QFrame#footer {
    background: @surface;
    border: none;
    border-top: 1px solid @border;
}
QFrame#loginBrandPanel {
    background: qlineargradient(x1:0, y1:0, x2:1, y2:1,
        stop:0 @loginStart, stop:1 @loginEnd);
    border: none;
}
QFrame#divider { background: @border; border: none; max-height: 1px; min-height: 1px; }
QFrame#swatch { border-radius: 6px; border: 1px solid rgba(16, 33, 61, 0.10); }
QPushButton {
    background: @primary; color: #FFFFFF; border: 1px solid @primary;
    border-radius: 8px; padding: 8px 14px; font-weight: 650; min-height: 20px;
}
QPushButton:hover { background: @primaryHover; border-color: @primaryHover; }
QPushButton:pressed { background: @primaryPressed; border-color: @primaryPressed; }
QPushButton:disabled {
    background: #EEF2F8; color: @textTertiary; border-color: @border;
}
QPushButton[variant="secondary"] {
    background: @surface; color: @textPrimary; border: 1px solid @border;
}
QPushButton[variant="secondary"]:hover { background: @surfaceMuted; border-color: @borderStrong; }
QPushButton[variant="secondary"]:pressed { background: #EEF2F8; }
QPushButton[variant="ghost"] {
    background: transparent; color: @textSecondary; border: 1px solid transparent;
}
QPushButton[variant="ghost"]:hover { background: #F1F5FB; color: @textPrimary; }
QPushButton[variant="soft"] {
    background: @primarySoft; color: @primary; border: 1px solid @primarySoftBorder;
}
QPushButton[variant="soft"]:hover { background: #E0EAFF; border-color: #C6D8FF; }
QPushButton[variant="danger"] {
    background: @danger; color: #FFFFFF; border-color: @danger;
}
QPushButton[variant="danger"]:hover { background: #B91C1C; border-color: #B91C1C; }
QPushButton[variant="icon"] {
    padding: 6px; min-width: 20px; min-height: 20px; border-radius: 8px;
    background: @surface; color: @textSecondary; border: 1px solid @border;
}
QPushButton[variant="icon"]:hover { background: @surfaceMuted; border-color: @borderStrong; }
QPushButton[variant="icon"]:checked { background: @primarySoft; border-color: @primarySoftBorder; }
QPushButton#navButton, QPushButton[nav="true"] {
    background: transparent; color: @textSecondary; border: 1px solid transparent;
    border-radius: 8px; padding: 8px 10px; text-align: left; font-weight: 600;
}
QPushButton#navButton:hover, QPushButton[nav="true"]:hover {
    background: #F2F6FD; color: @textPrimary;
}
QPushButton#navButton[active="true"], QPushButton[nav="true"][active="true"] {
    background: @primarySoft; color: @primary; border-color: @primarySoftBorder;
}
QPushButton#navButton[active="true"]:hover, QPushButton[nav="true"][active="true"]:hover {
    background: #E0EAFF;
}
QPushButton#navButton[collapsed="true"], QPushButton[nav="true"][collapsed="true"] {
    padding-left: 9px; padding-right: 9px;
}
QPushButton#collapseButton, QPushButton#avatarButton, QPushButton#signOutButton,
QPushButton#userButton {
    background: transparent; border: 1px solid transparent; color: @textSecondary;
    padding: 5px; border-radius: 8px;
}
QPushButton#collapseButton:hover, QPushButton#signOutButton:hover,
QPushButton#userButton:hover { background: #F1F5FB; color: @textPrimary; }
QPushButton#avatarButton, QPushButton#userButton {
    background: @primarySoft; color: @primary; font-weight: 700;
    border: 1px solid @primarySoftBorder; border-radius: 16px; padding: 5px 8px;
}
QLineEdit, QPlainTextEdit, QTextEdit, QComboBox, QSpinBox, QDoubleSpinBox {
    background: @surface; color: @textPrimary; border: 1px solid @border;
    border-radius: 8px; padding: 7px 10px; min-height: 20px;
    selection-background-color: #CFE0FF; selection-color: @textPrimary;
}
QLineEdit:focus, QPlainTextEdit:focus, QTextEdit:focus,
QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {
    border: 1px solid @primary;
}
QLineEdit:read-only { background: @surfaceMuted; color: @textSecondary; }
QLineEdit:disabled, QPlainTextEdit:disabled, QComboBox:disabled {
    background: #F2F5FA; color: @textTertiary; border-color: @border;
}
QLineEdit#globalSearch {
    background: @surfaceMuted; border: 1px solid transparent; padding-left: 8px;
}
QLineEdit#globalSearch:focus { background: @surface; border-color: @primary; }
QPlainTextEdit#policyEditor, QPlainTextEdit#jsonView, QPlainTextEdit#monoView {
    font-family: @monoFont; font-size: 12px; background: #FBFCFE;
    border: 1px solid @border; border-radius: 10px; padding: 10px;
}
QComboBox::drop-down { border: none; width: 28px; }
QComboBox::down-arrow { image: url(:/assets/icons/chevron-down.svg); width: 12px; height: 12px; }
QComboBox QAbstractItemView {
    background: @surface; border: 1px solid @border; border-radius: 8px;
    selection-background-color: @primarySoft; selection-color: @textPrimary;
    padding: 4px; outline: 0;
}
QSpinBox::up-button, QSpinBox::down-button { width: 18px; border: none; background: transparent; }
QCheckBox { spacing: 8px; color: @textPrimary; }
QCheckBox::indicator {
    width: 16px; height: 16px; border: 1px solid @borderStrong;
    border-radius: 4px; background: @surface;
}
QCheckBox::indicator:hover { border-color: @primary; }
QCheckBox::indicator:checked {
    background: @primary; border-color: @primary;
    image: url(:/assets/icons/check-white.svg);
}
QTableWidget, QTreeView, QTreeWidget, QListWidget {
    background: @surface; alternate-background-color: #FAFBFE;
    border: 1px solid @border; border-radius: 10px;
    gridline-color: #EEF2F7;
    selection-background-color: @primarySoft; selection-color: @textPrimary;
}
QTableWidget::item, QTreeView::item, QTreeWidget::item, QListWidget::item {
    padding: 7px 9px; border-bottom: 1px solid #F1F5F9;
}
QTableWidget::item:hover, QTreeView::item:hover, QTreeWidget::item:hover,
QListWidget::item:hover { background: #F6F9FF; }
QTableWidget::item:selected, QTreeView::item:selected,
QTreeWidget::item:selected, QListWidget::item:selected {
    background: @primarySoft; color: @textPrimary;
}
QHeaderView::section {
    background: @surfaceMuted; color: @textSecondary; padding: 9px 10px;
    border: none; border-bottom: 1px solid @border;
    font-size: 10px; font-weight: 700; letter-spacing: 0.6px;
}
QTableWidget QTableCornerButton::section { background: @surfaceMuted; border: none; }
QTreeView::branch { background: transparent; }
QProgressBar {
    background: #EEF2F8; border: none; border-radius: 4px;
    min-height: 8px; max-height: 8px; text-align: center; color: transparent;
}
QProgressBar::chunk { background: @primary; border-radius: 4px; }
QProgressBar[tone="success"]::chunk { background: @success; }
QProgressBar[tone="warning"]::chunk { background: @warning; }
QProgressBar[tone="danger"]::chunk { background: @danger; }
QSplitter::handle { background: transparent; }
QScrollBar:vertical { background: transparent; width: 10px; margin: 2px; }
QScrollBar::handle:vertical { background: #CBD5E1; border-radius: 4px; min-height: 28px; }
QScrollBar::handle:vertical:hover { background: #94A3B8; }
QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
QScrollBar:horizontal { background: transparent; height: 10px; margin: 2px; }
QScrollBar::handle:horizontal { background: #CBD5E1; border-radius: 4px; min-width: 28px; }
QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; }
QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }
QToolTip {
    background: #10213D; color: #F8FAFC; border: none;
    border-radius: 6px; padding: 6px 8px; font-size: 11px;
}
QMenu { background: @surface; border: 1px solid @border; border-radius: 8px; padding: 6px; }
QMenu::item { padding: 7px 18px 7px 12px; border-radius: 5px; }
QMenu::item:selected { background: @primarySoft; color: @primary; }
QStatusBar { background: @surface; color: @textSecondary; }
QGroupBox {
    background: @surface; border: 1px solid @border; border-radius: 10px;
    margin-top: 10px; padding-top: 14px; font-weight: 650;
}
QGroupBox::title { subcontrol-origin: margin; left: 14px; padding: 0 5px; color: @primary; }
)qss"));
}

void apply(QApplication& app) {
    static bool applied = false;
    if (!applied) {
        app.setStyle(QStyleFactory::create(QStringLiteral("Fusion")));
        applied = true;
    }
    QPalette p;
    const auto& c = design::palette();
    p.setColor(QPalette::Window, QColor(c.background));
    p.setColor(QPalette::WindowText, QColor(c.textPrimary));
    p.setColor(QPalette::Base, QColor(c.surface));
    p.setColor(QPalette::AlternateBase, QColor(c.surfaceMuted));
    p.setColor(QPalette::Text, QColor(c.textPrimary));
    p.setColor(QPalette::Button, QColor(c.surface));
    p.setColor(QPalette::ButtonText, QColor(c.textPrimary));
    p.setColor(QPalette::Highlight, QColor(c.primary));
    p.setColor(QPalette::HighlightedText, QColor(QStringLiteral("#FFFFFF")));
    p.setColor(QPalette::ToolTipBase, QColor(c.textPrimary));
    p.setColor(QPalette::ToolTipText, QColor(QStringLiteral("#F8FAFC")));
    p.setColor(QPalette::PlaceholderText, QColor(c.textTertiary));
    app.setPalette(p);
    app.setStyleSheet(styleSheet());
}

bool reduceMotion() {
    QSettings settings;
    return settings.value(QStringLiteral("ui/reduceMotion"), false).toBool();
}

void setReduceMotion(bool reduce) {
    QSettings settings;
    settings.setValue(QStringLiteral("ui/reduceMotion"), reduce);
}

int pageTransitionMs() {
    return reduceMotion() ? 0 : 180;
}

void repolish(QWidget* widget) {
    if (widget == nullptr) return;
    widget->style()->unpolish(widget);
    widget->style()->polish(widget);
    widget->update();
}

void setConnectionBadge(QLabel* label, bool connected) {
    if (label == nullptr) return;
    label->setObjectName(QStringLiteral("connectionLabel"));
    label->setProperty("connected", connected);
    label->setText(connected ? QStringLiteral("●  Session active")
                             : QStringLiteral("●  Non connecté"));
    repolish(label);
}

}  // namespace nimbus::console::theme
