#pragma once

// Reusable presentation components. They contain no business decisions and no
// network access; pages and the shell wire them to real API state.

#include <QDialog>
#include <QFrame>
#include <QHash>
#include <QIcon>
#include <QJsonObject>
#include <QString>
#include <QVector>
#include <QWidget>

class QComboBox;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QVBoxLayout;
class QPropertyAnimation;

namespace nimbus::console {

namespace ui {

[[nodiscard]] QIcon icon(const QString& name);
[[nodiscard]] QString stateLabel(const QString& value, bool desired = false);
[[nodiscard]] QString stateTone(const QString& value);
[[nodiscard]] QString groupDigits(qint64 value);
[[nodiscard]] QString formatPermille(qint64 permille);
[[nodiscard]] QString formatCapacity(qint64 value, const QString& unit);

void setVariant(QPushButton* button, const QString& variant);
[[nodiscard]] QPushButton* button(const QString& text, const QString& variant = QStringLiteral("primary"),
                                  const QString& iconName = {}, QWidget* parent = nullptr);
[[nodiscard]] QPushButton* iconButton(const QString& iconName, const QString& tooltip,
                                      QWidget* parent = nullptr);
[[nodiscard]] QLabel* label(const QString& text, const QString& objectName, QWidget* parent = nullptr);
[[nodiscard]] QLabel* pill(const QString& text, const QString& tone, QWidget* parent = nullptr);
[[nodiscard]] QFrame* card(QWidget* parent = nullptr, const QString& objectName = QStringLiteral("card"));
[[nodiscard]] QFrame* softPanel(QWidget* parent = nullptr);
[[nodiscard]] QFrame* divider(QWidget* parent = nullptr);
[[nodiscard]] QLabel* sectionTitle(const QString& text, QWidget* parent = nullptr);
[[nodiscard]] QHBoxLayout* cardHeader(QVBoxLayout* layout, const QString& title,
                                      const QString& subtitle = {}, QWidget* action = nullptr);
[[nodiscard]] QWidget* emptyState(const QString& iconName, const QString& title,
                                  const QString& body, QWidget* parent = nullptr,
                                  QPushButton* action = nullptr);
void addShadow(QWidget* widget, int blur = 28, int yOffset = 5, int alpha = 20);
void addHeaderIcon(QHBoxLayout* layout, const QString& iconName, int size = 36);

}  // namespace ui

class KpiCard final : public QFrame {
public:
    explicit KpiCard(const QString& label, const QString& hint, const QString& iconName,
                     QWidget* parent = nullptr);
    void setValue(const QString& value);
    void setHint(const QString& hint);
    void setStatus(const QString& text, const QString& tone);
private:
    QLabel* value_ = nullptr;
    QLabel* hint_ = nullptr;
    QLabel* status_ = nullptr;
};

class GaugeWidget final : public QWidget {
public:
    explicit GaugeWidget(const QString& caption, QWidget* parent = nullptr);
    void setValue(int permille, bool known);
protected:
    void paintEvent(QPaintEvent*) override;
private:
    QString caption_;
    int permille_ = 0;
    bool known_ = false;
};

class Sidebar final : public QFrame {
    Q_OBJECT
    Q_PROPERTY(int sidebarWidth READ sidebarWidth WRITE setSidebarWidth)
public:
    explicit Sidebar(QWidget* parent = nullptr);
    void setActive(const QString& key);
    void setCollapsed(bool collapsed, bool animate = true);
    [[nodiscard]] bool isCollapsed() const { return collapsed_; }
    [[nodiscard]] int sidebarWidth() const { return width(); }
    void setSidebarWidth(int width);
    void setTenant(const QString& name);
    void setUser(const QString& name);
signals:
    void navigate(const QString& key);
    void collapsedChanged(bool collapsed);
private:
    void animateWidth(int target);
    void applyVisuals();
    QPushButton* addNav(const QString& key, const QString& label, const QString& iconName,
                        const QString& objectName);
    QHash<QString, QPushButton*> navButtons_;
    QHash<QString, QString> navLabels_;
    QVector<QWidget*> collapsible_;
    QVector<QLabel*> sectionLabels_;
    QPropertyAnimation* widthAnimation_ = nullptr;
    QLabel* wordmark_ = nullptr;
    QLabel* signature_ = nullptr;
    QLabel* tenantLabel_ = nullptr;
    QLabel* userLabel_ = nullptr;
    QLabel* sessionLabel_ = nullptr;
    QPushButton* collapseButton_ = nullptr;
    bool collapsed_ = false;
};

class Topbar final : public QFrame {
public:
    explicit Topbar(QWidget* parent = nullptr);
    void setBreadcrumb(const QString& title);
    void setTenant(const QString& tenant);
    void setUser(const QString& user);
    [[nodiscard]] QLabel* connectionLabel() const { return connectionLabel_; }
    [[nodiscard]] QPushButton* refreshButton() const { return refreshButton_; }
    [[nodiscard]] QLineEdit* searchEdit() const { return searchEdit_; }
    [[nodiscard]] QPushButton* userButton() const { return userButton_; }
private:
    QLabel* breadcrumb_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QLabel* connectionLabel_ = nullptr;
    QLabel* tenantChip_ = nullptr;
    QPushButton* refreshButton_ = nullptr;
    QPushButton* userButton_ = nullptr;
};

class CreateResourceDialog final : public QDialog {
public:
    explicit CreateResourceDialog(QWidget* parent = nullptr);
    [[nodiscard]] QJsonObject payload() const;
    void reset();
private:
    void validateAndAccept();
    QComboBox* kind_ = nullptr;
    QLineEdit* name_ = nullptr;
    QLineEdit* image_ = nullptr;
    QLineEdit* flavor_ = nullptr;
    QLineEdit* zone_ = nullptr;
    QLineEdit* tags_ = nullptr;
    QSpinBox* cpu_ = nullptr;
    QSpinBox* ram_ = nullptr;
    QSpinBox* storage_ = nullptr;
    QLabel* error_ = nullptr;
};

class CreateSecretDialog final : public QDialog {
public:
    explicit CreateSecretDialog(QWidget* parent = nullptr);
    [[nodiscard]] QJsonObject payload() const;
    void reset();
private:
    void validateAndAccept();
    QLineEdit* name_ = nullptr;
    QLineEdit* value_ = nullptr;
    QLabel* error_ = nullptr;
};

class DesiredStateDialog final : public QDialog {
public:
    explicit DesiredStateDialog(int current, QWidget* parent = nullptr);
    [[nodiscard]] int desired() const;
private:
    QComboBox* state_ = nullptr;
};

class ConfirmDialog final : public QDialog {
public:
    static bool ask(QWidget* parent, const QString& title, const QString& body,
                    const QString& confirmText, bool danger = false);
};

}  // namespace nimbus::console
