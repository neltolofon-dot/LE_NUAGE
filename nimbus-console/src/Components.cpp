#include "nimbus/console/Components.hpp"

#include "nimbus/console/DesignTokens.hpp"
#include "nimbus/console/Theme.hpp"
#include "nimbus/console/Theme.hpp"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGraphicsDropShadowEffect>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPropertyAnimation>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QVBoxLayout>

namespace nimbus::console {
namespace ui {
QIcon icon(const QString& name) {
    return QIcon(design::iconPath(name));
}

QString stateLabel(const QString& value, bool desired) {
    bool ok = false;
    const int state = value.toInt(&ok);
    if (!ok) return value;
    if (desired) {
        switch (state) {
        case 1: return QStringLiteral("Absent");
        case 2: return QStringLiteral("Présent");
        case 3: return QStringLiteral("En exécution");
        case 4: return QStringLiteral("Arrêté");
        default: return value;
        }
    }
    switch (state) {
    case 0: return QStringLiteral("Inconnu");
    case 1: return QStringLiteral("En attente");
    case 2: return QStringLiteral("Création");
    case 3: return QStringLiteral("En exécution");
    case 4: return QStringLiteral("Dégradé");
    case 5: return QStringLiteral("Arrêté");
    case 6: return QStringLiteral("Échec");
    case 7: return QStringLiteral("Suppression");
    case 8: return QStringLiteral("Absent");
    default: return value;
    }
}

QString stateTone(const QString& value) {
    const QString state = value.toLower();
    if (state.contains(QLatin1String("running")) || state.contains(QLatin1String("ready")) ||
        state.contains(QLatin1String("healthy")) || state.contains(QLatin1String("present")) ||
        state == QLatin1String("3") || state == QLatin1String("2"))
        return QStringLiteral("success");
    if (state.contains(QLatin1String("failed")) || state.contains(QLatin1String("error")) ||
        state.contains(QLatin1String("absent")) || state == QLatin1String("6") || state == QLatin1String("1"))
        return QStringLiteral("danger");
    if (state.contains(QLatin1String("degraded")) || state.contains(QLatin1String("pending")) ||
        state.contains(QLatin1String("creating")) || state.contains(QLatin1String("stopped")) ||
        state == QLatin1String("4") || state == QLatin1String("5") || state == QLatin1String("7"))
        return QStringLiteral("warning");
    return QStringLiteral("neutral");
}

QString groupDigits(qint64 value) {
    const bool negative = value < 0;
    const QString digits = QString::number(negative ? -value : value);
    QString grouped;
    grouped.reserve(digits.size() + digits.size() / 3);
    for (int i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) grouped += QChar(0x202F);
        grouped += digits.at(i);
    }
    return negative ? QLatin1Char('-') + grouped : grouped;
}

QString formatPermille(qint64 permille) {
    if (permille < 0) return QStringLiteral("—");
    return QStringLiteral("%1 %").arg(static_cast<double>(permille) / 10.0, 0, 'f', 1);
}

QString formatCapacity(qint64 value, const QString& unit) {
    return QStringLiteral("%1 %2").arg(groupDigits(value), unit);
}

void setVariant(QPushButton* button, const QString& variant) {
    if (button == nullptr) return;
    button->setProperty("variant", variant);
    theme::repolish(button);
}

QPushButton* button(const QString& text, const QString& variant, const QString& iconName,
                    QWidget* parent) {
    auto* result = new QPushButton(text, parent);
    result->setCursor(Qt::PointingHandCursor);
    if (!iconName.isEmpty()) result->setIcon(icon(iconName));
    setVariant(result, variant);
    return result;
}

QPushButton* iconButton(const QString& iconName, const QString& tooltip, QWidget* parent) {
    auto* result = new QPushButton(parent);
    result->setIcon(icon(iconName));
    result->setIconSize(QSize(17, 17));
    result->setToolTip(tooltip);
    result->setAccessibleName(tooltip);
    result->setCursor(Qt::PointingHandCursor);
    setVariant(result, QStringLiteral("icon"));
    return result;
}

QLabel* label(const QString& text, const QString& objectName, QWidget* parent) {
    auto* result = new QLabel(text, parent);
    result->setObjectName(objectName);
    return result;
}

QLabel* pill(const QString& text, const QString& tone, QWidget* parent) {
    auto* result = new QLabel(text, parent);
    result->setProperty("pill", tone);
    result->setAlignment(Qt::AlignCenter);
    return result;
}

QFrame* card(QWidget* parent, const QString& objectName) {
    auto* result = new QFrame(parent);
    result->setObjectName(objectName);
    return result;
}

QFrame* softPanel(QWidget* parent) {
    auto* result = new QFrame(parent);
    result->setObjectName(QStringLiteral("softPanel"));
    return result;
}

QFrame* divider(QWidget* parent) {
    auto* result = new QFrame(parent);
    result->setObjectName(QStringLiteral("divider"));
    result->setFixedHeight(1);
    return result;
}

QLabel* sectionTitle(const QString& text, QWidget* parent) {
    return label(text, QStringLiteral("sectionTitle"), parent);
}

QHBoxLayout* cardHeader(QVBoxLayout* layout, const QString& title, const QString& subtitle,
                        QWidget* action) {
    auto* row = new QHBoxLayout;
    auto* text = new QVBoxLayout;
    text->setSpacing(2);
    text->addWidget(sectionTitle(title, layout->parentWidget()));
    if (!subtitle.isEmpty())
        text->addWidget(label(subtitle, QStringLiteral("sectionHint"), layout->parentWidget()));
    row->addLayout(text);
    row->addStretch();
    if (action != nullptr) row->addWidget(action, 0, Qt::AlignTop);
    layout->addLayout(row);
    return row;
}

QWidget* emptyState(const QString& iconName, const QString& title, const QString& body,
                    QWidget* parent, QPushButton* action) {
    auto* frame = new QFrame(parent);
    frame->setObjectName(QStringLiteral("emptyState"));
    auto* layout = new QVBoxLayout(frame);
    layout->setContentsMargins(24, 26, 24, 26);
    layout->setSpacing(8);
    auto* glyph = new QLabel(frame);
    glyph->setPixmap(icon(iconName).pixmap(26, 26));
    glyph->setAlignment(Qt::AlignCenter);
    layout->addWidget(glyph, 0, Qt::AlignHCenter);
    auto* heading = label(title, QStringLiteral("emptyTitle"), frame);
    heading->setAlignment(Qt::AlignCenter);
    heading->setWordWrap(true);
    layout->addWidget(heading);
    auto* text = label(body, QStringLiteral("emptyBody"), frame);
    text->setAlignment(Qt::AlignCenter);
    text->setWordWrap(true);
    layout->addWidget(text);
    if (action != nullptr) layout->addWidget(action, 0, Qt::AlignHCenter);
    return frame;
}

void addShadow(QWidget* widget, int blur, int yOffset, int alpha) {
    if (widget == nullptr) return;
    auto* shadow = new QGraphicsDropShadowEffect(widget);
    shadow->setBlurRadius(blur);
    shadow->setOffset(0, yOffset);
    shadow->setColor(QColor(16, 33, 61, alpha));
    widget->setGraphicsEffect(shadow);
}

void addHeaderIcon(QHBoxLayout* layout, const QString& iconName, int size) {
    auto* tile = new QFrame(layout->parentWidget());
    tile->setObjectName(QStringLiteral("softPanel"));
    tile->setFixedSize(size, size);
    auto* tileLayout = new QVBoxLayout(tile);
    tileLayout->setContentsMargins(0, 0, 0, 0);
    auto* glyph = new QLabel(tile);
    glyph->setPixmap(icon(iconName).pixmap(size - 16, size - 16));
    glyph->setAlignment(Qt::AlignCenter);
    tileLayout->addWidget(glyph);
    layout->addWidget(tile);
}

}  // namespace ui

KpiCard::KpiCard(const QString& labelText, const QString& hintText, const QString& iconName,
                 QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("kpiCard"));
    setMinimumHeight(136);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(16, 15, 16, 15);
    layout->setSpacing(4);
    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    ui::addHeaderIcon(top, iconName, 34);
    top->addStretch();
    status_ = ui::pill(QString(), QStringLiteral("neutral"), this);
    status_->hide();
    top->addWidget(status_, 0, Qt::AlignTop);
    layout->addLayout(top);
    layout->addSpacing(4);
    value_ = ui::label(QStringLiteral("—"), QStringLiteral("kpiValue"), this);
    layout->addWidget(value_);
    layout->addWidget(ui::label(labelText, QStringLiteral("kpiLabel"), this));
    hint_ = ui::label(hintText, QStringLiteral("kpiHint"), this);
    hint_->setWordWrap(true);
    layout->addWidget(hint_);
    layout->addStretch();
    ui::addShadow(this);
}

void KpiCard::setValue(const QString& value) {
    if (value_ != nullptr) value_->setText(value);
}

void KpiCard::setHint(const QString& hint) {
    if (hint_ != nullptr) hint_->setText(hint);
}

void KpiCard::setStatus(const QString& text, const QString& tone) {
    if (status_ == nullptr) return;
    if (text.isEmpty()) {
        status_->hide();
        return;
    }
    status_->setText(text);
    status_->setProperty("pill", tone);
    status_->show();
    theme::repolish(status_);
}

GaugeWidget::GaugeWidget(const QString& caption, QWidget* parent)
    : QWidget(parent), caption_(caption) {
    setMinimumSize(150, 148);
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

void GaugeWidget::setValue(int permille, bool known) {
    permille_ = qBound(0, permille, 1000);
    known_ = known;
    update();
}

void GaugeWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto& c = design::palette();
    const int side = qMin(width(), height() - 30);
    const QRectF arcRect((width() - side) / 2.0 + 9, 9, side - 18, side - 18);
    QPen track(QColor(QStringLiteral("#EEF2F8")), 9, Qt::SolidLine, Qt::RoundCap);
    p.setPen(track);
    p.drawArc(arcRect, 225 * 16, -270 * 16);
    QString text = QStringLiteral("—");
    if (known_) {
        const QColor tone = permille_ >= 900 ? QColor(c.danger)
            : permille_ >= 700 ? QColor(c.warning) : QColor(c.primary);
        QPen value(tone, 9, Qt::SolidLine, Qt::RoundCap);
        p.setPen(value);
        p.drawArc(arcRect, 225 * 16, -qRound(270.0 * permille_ / 1000.0) * 16);
        text = QStringLiteral("%1%").arg(static_cast<double>(permille_) / 10.0, 0, 'f', 1);
    }
    QFont valueFont = font();
    valueFont.setFamily(QStringLiteral("Inter"));
    valueFont.setPixelSize(18);
    valueFont.setWeight(QFont::Bold);
    p.setFont(valueFont);
    p.setPen(QColor(c.textPrimary));
    p.drawText(arcRect.adjusted(0, 0, 0, 6), Qt::AlignCenter, text);
    QFont captionFont = font();
    captionFont.setPixelSize(11);
    p.setFont(captionFont);
    p.setPen(QColor(c.textSecondary));
    p.drawText(QRectF(0, height() - 28, width(), 20), Qt::AlignCenter, caption_);
}

Sidebar::Sidebar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("sidebar"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
    setMinimumWidth(84);
    setMaximumWidth(248);
    setFixedWidth(248);
    widthAnimation_ = new QPropertyAnimation(this, "sidebarWidth", this);
    widthAnimation_->setDuration(190);
    widthAnimation_->setEasingCurve(QEasingCurve::OutCubic);

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(12, 16, 12, 14);
    layout->setSpacing(6);

    auto* top = new QHBoxLayout;
    top->setSpacing(8);
    auto* logo = new QLabel(this);
    const QPixmap mark(QStringLiteral(":/assets/brand/logo-mark.svg"));
    logo->setPixmap(mark.scaled(34, 34, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    logo->setFixedSize(34, 34);
    top->addWidget(logo);
    auto* brandText = new QWidget(this);
    auto* brandLayout = new QVBoxLayout(brandText);
    brandLayout->setContentsMargins(0, 0, 0, 0);
    brandLayout->setSpacing(1);
    wordmark_ = ui::label(QStringLiteral("Nimbus"), QStringLiteral("brandName"), brandText);
    signature_ = ui::label(QStringLiteral("CLOUD CONTROL PLATFORM"), QStringLiteral("brandTag"), brandText);
    brandLayout->addWidget(wordmark_);
    brandLayout->addWidget(signature_);
    top->addWidget(brandText);
    top->addStretch();
    collapseButton_ = ui::iconButton(QStringLiteral("menu"), QStringLiteral("Réduire la navigation"), this);
    collapseButton_->setObjectName(QStringLiteral("collapseButton"));
    collapseButton_->setIconSize(QSize(16, 16));
    top->addWidget(collapseButton_);
    layout->addLayout(top);
    layout->addSpacing(10);

    auto* tenantCard = ui::softPanel(this);
    auto* tenantLayout = new QVBoxLayout(tenantCard);
    tenantLayout->setContentsMargins(10, 8, 10, 8);
    tenantLayout->setSpacing(2);
    tenantLayout->addWidget(ui::label(QStringLiteral("ESPACE DE TRAVAIL"), QStringLiteral("eyebrow"), tenantCard));
    tenantLabel_ = ui::label(QStringLiteral("Locataire local"), QStringLiteral("detailValue"), tenantCard);
    tenantLayout->addWidget(tenantLabel_);
    tenantLayout->addWidget(ui::label(QStringLiteral("Isolation locale vérifiée"), QStringLiteral("tiny"), tenantCard));
    layout->addWidget(tenantCard);
    collapsible_.push_back(tenantCard);
    layout->addSpacing(8);

    const auto addSection = [this, layout](const QString& title) {
        auto* section = ui::label(title, QStringLiteral("eyebrow"), this);
        section->setContentsMargins(10, 8, 0, 2);
        layout->addWidget(section);
        sectionLabels_.push_back(section);
    };
    addSection(QStringLiteral("PILOTAGE"));
    addNav(QStringLiteral("overview"), QStringLiteral("Vue d’ensemble"), QStringLiteral("nav-overview"),
           QStringLiteral("navOverview"));
    addNav(QStringLiteral("resources"), QStringLiteral("Ressources"), QStringLiteral("nav-resources"),
           QStringLiteral("navResources"));
    addNav(QStringLiteral("topology"), QStringLiteral("Topologie réseau"), QStringLiteral("nav-topology"),
           QStringLiteral("navTopology"));
    addSection(QStringLiteral("GOUVERNANCE"));
    addNav(QStringLiteral("identity"), QStringLiteral("Identités et accès"), QStringLiteral("nav-identity"),
           QStringLiteral("navIdentity"));
    addNav(QStringLiteral("security"), QStringLiteral("Centre de sécurité"), QStringLiteral("nav-security"),
           QStringLiteral("navSecurity"));
    addNav(QStringLiteral("secrets"), QStringLiteral("Coffre de secrets"), QStringLiteral("nav-secrets"),
           QStringLiteral("navSecrets"));
    addSection(QStringLiteral("OPÉRATIONS"));
    addNav(QStringLiteral("billing"), QStringLiteral("Facturation"), QStringLiteral("nav-billing"),
           QStringLiteral("navBilling"));
    addNav(QStringLiteral("lab"), QStringLiteral("Laboratoire"), QStringLiteral("nav-lab"),
           QStringLiteral("navLab"));
    addNav(QStringLiteral("settings"), QStringLiteral("Paramètres"), QStringLiteral("nav-settings"),
           QStringLiteral("navSettings"));
    layout->addStretch();

    auto* footer = ui::softPanel(this);
    auto* footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(10, 8, 10, 8);
    footerLayout->setSpacing(2);
    sessionLabel_ = ui::label(QStringLiteral("Session locale"), QStringLiteral("detailValue"), footer);
    footerLayout->addWidget(sessionLabel_);
    userLabel_ = ui::label(QStringLiteral("Aucun utilisateur"), QStringLiteral("tiny"), footer);
    footerLayout->addWidget(userLabel_);
    layout->addWidget(footer);
    collapsible_.push_back(footer);
    layout->addSpacing(8);
    auto* hint = ui::label(QStringLiteral("Signé · aucun secret en clair"), QStringLiteral("tiny"), this);
    layout->addWidget(hint);
    collapsible_.push_back(hint);
    collapsible_.push_back(brandText);

    setCollapsed(QSettings().value(QStringLiteral("ui/sidebarCollapsed"), false).toBool(), false);
    connect(collapseButton_, &QPushButton::clicked, this, [this] {
        setCollapsed(!collapsed_, true);
    });
}

QPushButton* Sidebar::addNav(const QString& key, const QString& text, const QString& iconName,
                             const QString& objectName) {
    auto* nav = new QPushButton(this);
    nav->setObjectName(objectName);
    nav->setProperty("nav", true);
    nav->setIcon(ui::icon(iconName + QStringLiteral("-muted")));
    nav->setIconSize(QSize(18, 18));
    nav->setCursor(Qt::PointingHandCursor);
    nav->setMinimumHeight(38);
    nav->setFlat(true);
    navButtons_.insert(key, nav);
    navLabels_.insert(key, text);
    connect(nav, &QPushButton::clicked, this, [this, key] { emit navigate(key); });
    static_cast<QVBoxLayout*>(layout())->addWidget(nav);
    return nav;
}

void Sidebar::setActive(const QString& key) {
    for (auto it = navButtons_.begin(); it != navButtons_.end(); ++it) {
        const bool active = it.key() == key;
        auto* nav = it.value();
        nav->setProperty("active", active);
        const QString iconName = QStringLiteral("nav-%1%2").arg(it.key(),
            active ? QString() : QStringLiteral("-muted"));
        nav->setIcon(ui::icon(iconName));
        theme::repolish(nav);
    }
}

void Sidebar::setCollapsed(bool collapsed, bool animate) {
    collapsed_ = collapsed;
    applyVisuals();
    const int target = collapsed ? 84 : 248;
    if (!animate || !isVisible() || theme::reduceMotion()) {
        if (widthAnimation_ != nullptr) widthAnimation_->stop();
        setFixedWidth(target);
    } else {
        widthAnimation_->stop();
        widthAnimation_->setStartValue(width());
        widthAnimation_->setEndValue(target);
        widthAnimation_->start();
    }
    QSettings().setValue(QStringLiteral("ui/sidebarCollapsed"), collapsed);
    emit collapsedChanged(collapsed);
}

void Sidebar::setSidebarWidth(int width) {
    setFixedWidth(width);
}

void Sidebar::applyVisuals() {
    for (auto* widget : collapsible_) widget->setVisible(!collapsed_);
    for (auto* section : sectionLabels_) section->setVisible(!collapsed_);
    for (auto it = navButtons_.begin(); it != navButtons_.end(); ++it) {
        auto* nav = it.value();
        nav->setText(collapsed_ ? QString() : navLabels_.value(it.key()));
        nav->setToolTip(navLabels_.value(it.key()));
        nav->setProperty("collapsed", collapsed_);
        theme::repolish(nav);
    }
    collapseButton_->setToolTip(collapsed_ ? QStringLiteral("Déployer la navigation")
                                           : QStringLiteral("Réduire la navigation"));
}

void Sidebar::setTenant(const QString& name) {
    if (tenantLabel_ != nullptr) tenantLabel_->setText(name.isEmpty() ? QStringLiteral("Locataire local") : name);
}

void Sidebar::setUser(const QString& name) {
    if (userLabel_ != nullptr) userLabel_->setText(name.isEmpty() ? QStringLiteral("Aucun utilisateur") : name);
}

Topbar::Topbar(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("topbar"));
    setFixedHeight(64);
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(20, 10, 20, 10);
    layout->setSpacing(10);
    layout->addWidget(ui::label(QStringLiteral("Nimbus"), QStringLiteral("muted"), this));
    auto* chevron = new QLabel(this);
    chevron->setPixmap(ui::icon(QStringLiteral("chevron-right")).pixmap(12, 12));
    layout->addWidget(chevron);
    breadcrumb_ = ui::label(QStringLiteral("Vue d’ensemble"), QStringLiteral("sectionTitle"), this);
    layout->addWidget(breadcrumb_);
    layout->addStretch();

    searchEdit_ = new QLineEdit(this);
    searchEdit_->setObjectName(QStringLiteral("globalSearch"));
    searchEdit_->setPlaceholderText(QStringLiteral("Rechercher une ressource…"));
    searchEdit_->setClearButtonEnabled(true);
    searchEdit_->addAction(ui::icon(QStringLiteral("search")), QLineEdit::LeadingPosition);
    searchEdit_->setMinimumWidth(210);
    searchEdit_->setMaximumWidth(300);
    searchEdit_->setAccessibleName(QStringLiteral("Recherche globale de ressources"));
    layout->addWidget(searchEdit_, 1);

    tenantChip_ = ui::label(QStringLiteral("Locataire local"), QStringLiteral("chip"), this);
    layout->addWidget(tenantChip_);
    connectionLabel_ = new QLabel(this);
    theme::setConnectionBadge(connectionLabel_, false);
    layout->addWidget(connectionLabel_);
    refreshButton_ = ui::iconButton(QStringLiteral("refresh"),
                                    QStringLiteral("Actualiser les ressources et le journal"), this);
    refreshButton_->setObjectName(QStringLiteral("refreshButton"));
    refreshButton_->setEnabled(false);
    layout->addWidget(refreshButton_);
    userButton_ = new QPushButton(QStringLiteral("—"), this);
    userButton_->setObjectName(QStringLiteral("userButton"));
    userButton_->setToolTip(QStringLiteral("Session et préférences"));
    userButton_->setAccessibleName(QStringLiteral("Session utilisateur"));
    userButton_->setFixedSize(32, 32);
    userButton_->setCursor(Qt::PointingHandCursor);
    layout->addWidget(userButton_);
}

void Topbar::setBreadcrumb(const QString& title) {
    if (breadcrumb_ != nullptr) breadcrumb_->setText(title);
}

void Topbar::setTenant(const QString& tenant) {
    if (tenantChip_ != nullptr)
        tenantChip_->setText(tenant.isEmpty() ? QStringLiteral("Locataire local") : tenant);
}

void Topbar::setUser(const QString& user) {
    if (userButton_ == nullptr) return;
    QString initials = user.left(2).toUpper();
    if (initials.isEmpty()) initials = QStringLiteral("—");
    userButton_->setText(initials);
    userButton_->setToolTip(user.isEmpty() ? QStringLiteral("Session locale") : user);
}

CreateResourceDialog::CreateResourceDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("createResourceDialog"));
    setWindowTitle(QStringLiteral("Nouvelle ressource"));
    setModal(true);
    resize(560, 520);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(14);
    auto* header = new QHBoxLayout;
    ui::addHeaderIcon(header, QStringLiteral("plus"), 40);
    auto* titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addWidget(ui::label(QStringLiteral("Créer une ressource"), QStringLiteral("pageTitle"), this));
    titles->addWidget(ui::label(QStringLiteral("La demande est envoyée au moteur réel via l’API signée."),
                                QStringLiteral("pageSubtitle"), this));
    header->addLayout(titles);
    layout->addLayout(header);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignLeft);
    form->setHorizontalSpacing(18);
    form->setVerticalSpacing(10);
    kind_ = new QComboBox(this);
    kind_->setObjectName(QStringLiteral("resourceKind"));
    kind_->addItems({QStringLiteral("VirtualMachine"), QStringLiteral("Container"),
                     QStringLiteral("Volume"), QStringLiteral("Network")});
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("resourceName"));
    name_->setPlaceholderText(QStringLiteral("ex. api-front-01"));
    name_->setMaxLength(128);
    image_ = new QLineEdit(this);
    image_->setPlaceholderText(QStringLiteral("Image locale (ex. local)"));
    flavor_ = new QLineEdit(this);
    flavor_->setPlaceholderText(QStringLiteral("Gabarit (ex. standard-1)"));
    zone_ = new QLineEdit(this);
    zone_->setPlaceholderText(QStringLiteral("Zone (ex. local-a)"));
    tags_ = new QLineEdit(this);
    tags_->setPlaceholderText(QStringLiteral("clé=valeur, environnement=démo"));
    cpu_ = new QSpinBox(this);
    cpu_->setRange(0, 1000000000);
    cpu_->setValue(1000);
    cpu_->setSuffix(QStringLiteral(" mCPU"));
    ram_ = new QSpinBox(this);
    ram_->setRange(0, 1000000000);
    ram_->setValue(1024);
    ram_->setSuffix(QStringLiteral(" MiB"));
    storage_ = new QSpinBox(this);
    storage_->setRange(0, 1000000000);
    storage_->setValue(10240);
    storage_->setSuffix(QStringLiteral(" MiB"));
    form->addRow(QStringLiteral("Type"), kind_);
    form->addRow(QStringLiteral("Nom"), name_);
    form->addRow(QStringLiteral("Capacité CPU"), cpu_);
    form->addRow(QStringLiteral("Mémoire"), ram_);
    form->addRow(QStringLiteral("Stockage"), storage_);
    form->addRow(QStringLiteral("Image"), image_);
    form->addRow(QStringLiteral("Gabarit"), flavor_);
    form->addRow(QStringLiteral("Zone"), zone_);
    form->addRow(QStringLiteral("Étiquettes"), tags_);
    layout->addLayout(form);
    error_ = ui::label(QString(), QStringLiteral("tiny"), this);
    error_->setStyleSheet(QStringLiteral("color:%1; font-weight:600;")
        .arg(design::palette().danger));
    error_->setWordWrap(true);
    layout->addWidget(error_);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(this);
    auto* cancel = buttons->addButton(QStringLiteral("Annuler"), QDialogButtonBox::RejectRole);
    auto* create = buttons->addButton(QStringLiteral("Créer la ressource"), QDialogButtonBox::AcceptRole);
    ui::setVariant(cancel, QStringLiteral("secondary"));
    ui::setVariant(create, QStringLiteral("primary"));
    create->setObjectName(QStringLiteral("createResourceSubmit"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(create, &QPushButton::clicked, this, &CreateResourceDialog::validateAndAccept);
    layout->addWidget(buttons);
    connect(kind_, &QComboBox::currentTextChanged, this, [this](const QString& kind) {
        const bool compute = kind == QStringLiteral("VirtualMachine") || kind == QStringLiteral("Container");
        cpu_->setEnabled(compute);
        ram_->setEnabled(compute);
        storage_->setEnabled(kind != QStringLiteral("Network"));
        image_->setEnabled(kind == QStringLiteral("VirtualMachine") || kind == QStringLiteral("Container"));
    });
}

QJsonObject CreateResourceDialog::payload() const {
    const QString kind = kind_->currentText();
    QJsonObject tags;
    const auto parts = tags_->text().split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const auto& part : parts) {
        const auto pair = part.split(QLatin1Char('='), Qt::KeepEmptyParts);
        if (pair.size() == 2) tags.insert(pair.at(0).trimmed(), pair.at(1).trimmed());
    }
    const bool compute = kind == QStringLiteral("VirtualMachine") || kind == QStringLiteral("Container");
    QJsonObject result{{QStringLiteral("kind"), kind},
                       {QStringLiteral("name"), name_->text().trimmed()},
                       {QStringLiteral("image"), image_->text().trimmed()},
                       {QStringLiteral("flavor"), flavor_->text().trimmed()},
                       {QStringLiteral("zone"), zone_->text().trimmed()},
                       {QStringLiteral("cpuMilli"), compute ? cpu_->value() : 0},
                       {QStringLiteral("ramMiB"), compute ? ram_->value() : 0},
                       {QStringLiteral("storageMiB"), kind == QStringLiteral("Network") ? 0 : storage_->value()},
                       {QStringLiteral("tags"), tags}};
    if (result.value(QStringLiteral("image")).toString().isEmpty() &&
        (kind == QStringLiteral("VirtualMachine") || kind == QStringLiteral("Container")))
        result.insert(QStringLiteral("image"), QStringLiteral("local"));
    return result;
}

void CreateResourceDialog::reset() {
    name_->clear();
    tags_->clear();
    error_->clear();
}

void CreateResourceDialog::validateAndAccept() {
    if (name_->text().trimmed().isEmpty()) {
        error_->setText(QStringLiteral("Un nom de 1 à 128 caractères est requis."));
        name_->setFocus();
        return;
    }
    const auto parts = tags_->text().split(QLatin1Char(','), Qt::SkipEmptyParts);
    for (const auto& part : parts) {
        const auto pair = part.split(QLatin1Char('='), Qt::KeepEmptyParts);
        if (pair.size() != 2 || pair.at(0).trimmed().isEmpty() || pair.at(1).trimmed().isEmpty()) {
            error_->setText(QStringLiteral("Étiquettes attendues sous la forme clé=valeur, séparées par des virgules."));
            return;
        }
    }
    error_->clear();
    accept();
}

CreateSecretDialog::CreateSecretDialog(QWidget* parent) : QDialog(parent) {
    setObjectName(QStringLiteral("createSecretDialog"));
    setWindowTitle(QStringLiteral("Nouveau secret"));
    setModal(true);
    resize(500, 300);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(12);
    auto* header = new QHBoxLayout;
    ui::addHeaderIcon(header, QStringLiteral("lock"), 40);
    auto* titles = new QVBoxLayout;
    titles->addWidget(ui::label(QStringLiteral("Créer un secret"), QStringLiteral("pageTitle"), this));
    titles->addWidget(ui::label(QStringLiteral("La valeur est chiffrée par le coffre. Elle ne sera plus réaffichée."),
                                QStringLiteral("pageSubtitle"), this));
    header->addLayout(titles);
    layout->addLayout(header);
    auto* form = new QFormLayout;
    form->setVerticalSpacing(10);
    name_ = new QLineEdit(this);
    name_->setObjectName(QStringLiteral("secretName"));
    name_->setPlaceholderText(QStringLiteral("ex. registry-token"));
    name_->setMaxLength(128);
    value_ = new QLineEdit(this);
    value_->setObjectName(QStringLiteral("secretValue"));
    value_->setEchoMode(QLineEdit::Password);
    value_->setPlaceholderText(QStringLiteral("Valeur confidentielle"));
    form->addRow(QStringLiteral("Nom"), name_);
    form->addRow(QStringLiteral("Valeur"), value_);
    layout->addLayout(form);
    auto* warning = ui::pill(QStringLiteral("Écriture auditée · usage unique"),
                             QStringLiteral("warning"), this);
    layout->addWidget(warning, 0, Qt::AlignLeft);
    error_ = ui::label(QString(), QStringLiteral("tiny"), this);
    error_->setStyleSheet(QStringLiteral("color:%1; font-weight:600;").arg(design::palette().danger));
    layout->addWidget(error_);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(this);
    auto* cancel = buttons->addButton(QStringLiteral("Annuler"), QDialogButtonBox::RejectRole);
    auto* create = buttons->addButton(QStringLiteral("Créer le secret"), QDialogButtonBox::AcceptRole);
    ui::setVariant(cancel, QStringLiteral("secondary"));
    ui::setVariant(create, QStringLiteral("primary"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(create, &QPushButton::clicked, this, &CreateSecretDialog::validateAndAccept);
    layout->addWidget(buttons);
}

QJsonObject CreateSecretDialog::payload() const {
    return QJsonObject{{QStringLiteral("name"), name_->text().trimmed()},
                       {QStringLiteral("plaintext"), value_->text()}};
}

void CreateSecretDialog::reset() {
    name_->clear();
    value_->clear();
    error_->clear();
}

void CreateSecretDialog::validateAndAccept() {
    if (name_->text().trimmed().isEmpty() || value_->text().isEmpty()) {
        error_->setText(QStringLiteral("Le nom et la valeur sont requis."));
        return;
    }
    accept();
}

DesiredStateDialog::DesiredStateDialog(int current, QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("État désiré"));
    setModal(true);
    resize(420, 210);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(12);
    layout->addWidget(ui::label(QStringLiteral("Modifier l’état désiré"), QStringLiteral("pageTitle"), this));
    layout->addWidget(ui::label(QStringLiteral("Le moteur réconciliera cet état de façon idempotente."),
                                QStringLiteral("pageSubtitle"), this));
    state_ = new QComboBox(this);
    state_->setObjectName(QStringLiteral("desiredState"));
    state_->addItem(QStringLiteral("1 · Absent"), 1);
    state_->addItem(QStringLiteral("2 · Présent"), 2);
    state_->addItem(QStringLiteral("3 · En exécution"), 3);
    state_->addItem(QStringLiteral("4 · Arrêté"), 4);
    const int index = state_->findData(current);
    if (index >= 0) state_->setCurrentIndex(index);
    layout->addWidget(state_);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(this);
    auto* cancel = buttons->addButton(QStringLiteral("Annuler"), QDialogButtonBox::RejectRole);
    auto* apply = buttons->addButton(QStringLiteral("Continuer"), QDialogButtonBox::AcceptRole);
    ui::setVariant(cancel, QStringLiteral("secondary"));
    ui::setVariant(apply, QStringLiteral("primary"));
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(apply, &QPushButton::clicked, this, &QDialog::accept);
    layout->addWidget(buttons);
}

int DesiredStateDialog::desired() const {
    return state_->currentData().toInt();
}

bool ConfirmDialog::ask(QWidget* parent, const QString& title, const QString& body,
                        const QString& confirmText, bool danger) {
    QDialog dialog(parent);
    dialog.setWindowTitle(title);
    dialog.setModal(true);
    dialog.resize(440, 230);
    auto* layout = new QVBoxLayout(&dialog);
    layout->setContentsMargins(24, 22, 24, 20);
    layout->setSpacing(10);
    auto* header = new QHBoxLayout;
    ui::addHeaderIcon(header, danger ? QStringLiteral("alert") : QStringLiteral("shield-check"), 40);
    header->addWidget(ui::label(title, QStringLiteral("sectionTitle"), &dialog), 1);
    layout->addLayout(header);
    auto* text = ui::label(body, QStringLiteral("muted"), &dialog);
    text->setWordWrap(true);
    layout->addWidget(text);
    layout->addStretch();
    auto* buttons = new QDialogButtonBox(&dialog);
    auto* cancel = buttons->addButton(QStringLiteral("Annuler"), QDialogButtonBox::RejectRole);
    auto* confirm = buttons->addButton(confirmText, QDialogButtonBox::AcceptRole);
    ui::setVariant(cancel, QStringLiteral("secondary"));
    ui::setVariant(confirm, danger ? QStringLiteral("danger") : QStringLiteral("primary"));
    QObject::connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    QObject::connect(confirm, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    return dialog.exec() == QDialog::Accepted;
}

}  // namespace nimbus::console
