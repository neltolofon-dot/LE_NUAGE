#include "nimbus/console/ResourceModel.hpp"

#include "nimbus/console/DesignTokens.hpp"

#include <QFontMetrics>
#include <QHash>
#include <QKeyEvent>
#include <QMap>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QSet>
#include <QPropertyAnimation>
#include <QRegularExpression>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

namespace nimbus::console {
namespace {
QString observedLabel(const QString& value) {
    bool ok = false;
    const int state = value.toInt(&ok);
    if (!ok) return value;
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
QString desiredLabel(const QString& value) {
    bool ok = false;
    const int state = value.toInt(&ok);
    if (!ok) return value;
    switch (state) {
    case 1: return QStringLiteral("Absent");
    case 2: return QStringLiteral("Présent");
    case 3: return QStringLiteral("En exécution");
    case 4: return QStringLiteral("Arrêté");
    default: return value;
    }
}
QColor stateColor(const QString& value) {
    bool ok = false;
    const int state = value.toInt(&ok);
    if (ok) {
        if (state == 3 || state == 2) return QColor(design::palette().success);
        if (state == 4 || state == 1 || state == 5 || state == 7) return QColor(design::palette().warning);
        if (state == 6 || state == 8) return QColor(design::palette().danger);
        return QColor(design::palette().textTertiary);
    }
    const QString lowered = value.toLower();
    if (lowered.contains(QLatin1String("run")) || lowered.contains(QLatin1String("ready")) ||
        lowered.contains(QLatin1String("healthy"))) return QColor(design::palette().success);
    if (lowered.contains(QLatin1String("fail")) || lowered.contains(QLatin1String("error")))
        return QColor(design::palette().danger);
    if (lowered.contains(QLatin1String("degrad")) || lowered.contains(QLatin1String("pending")))
        return QColor(design::palette().warning);
    return QColor(design::palette().textTertiary);
}
QString elide(const QFontMetrics& metrics, const QString& text, int width) {
    return metrics.elidedText(text, Qt::ElideRight, qMax(10, width));
}
}

ResourceModel::ResourceModel(QObject* parent) : QAbstractTableModel(parent) {}
int ResourceModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : rows_.size(); }
int ResourceModel::columnCount(const QModelIndex&) const { return 5; }
QVariant ResourceModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rows_.size()) return {};
    const auto& r = rows_.at(index.row());
    if (role == Qt::UserRole) return r.id;
    if (role == Qt::ToolTipRole)
        return QStringLiteral("%1\n%2 · %3\nZone : %4\nHôte : %5\nCapacité : %6 mCPU · %7 MiB · %8 MiB")
            .arg(r.name, r.kind, r.id, r.zone.isEmpty() ? QStringLiteral("—") : r.zone,
                 r.host.isEmpty() ? QStringLiteral("—") : r.host)
            .arg(r.cpuMilli).arg(r.ramMiB).arg(r.storageMiB);
    if (role != Qt::DisplayRole) return {};
    switch (index.column()) {
    case 0: return r.name;
    case 1: return r.kind;
    case 2: return desiredLabel(r.desired);
    case 3: return observedLabel(r.observed);
    case 4: return r.tags;
    default: return {};
    }
}
QVariant ResourceModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    static const char* labels[] = {"RESSOURCE", "TYPE", "SOUHAITÉ", "OBSERVÉ", "ÉTIQUETTES"};
    return section >= 0 && section < 5 ? QString::fromUtf8(labels[section]) : QVariant{};
}
void ResourceModel::setRows(QVector<ResourceRow> rows) {
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
}

ResourceFilter::ResourceFilter(QObject* parent) : QSortFilterProxyModel(parent) {
    setFilterCaseSensitivity(Qt::CaseInsensitive);
    setSortCaseSensitivity(Qt::CaseInsensitive);
}
void ResourceFilter::setStateFilter(QString state) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    state_ = std::move(state);
    endFilterChange();
#else
    state_ = std::move(state);
    invalidateFilter();
#endif
}
void ResourceFilter::setKindFilter(QString kind) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    kind_ = std::move(kind);
    endFilterChange();
#else
    kind_ = std::move(kind);
    invalidateFilter();
#endif
}
void ResourceFilter::setTextFilter(QString text) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 10, 0)
    beginFilterChange();
    text_ = std::move(text);
    endFilterChange();
#else
    text_ = std::move(text);
    invalidateFilter();
#endif
}
bool ResourceFilter::filterAcceptsRow(int row, const QModelIndex& parent) const {
    const auto* m = qobject_cast<const ResourceModel*>(sourceModel());
    if (!m || row < 0 || row >= m->rowCount(parent)) return false;
    return accepts(m->rows().at(row));
}
bool ResourceFilter::accepts(const ResourceRow& row) const {
    const auto observed = observedLabel(row.observed);
    const auto desired = desiredLabel(row.desired);
    if (!kind_.isEmpty() && row.kind.compare(kind_, Qt::CaseInsensitive) != 0) return false;
    if (!state_.isEmpty() && state_ != QStringLiteral("Tous")) {
        const auto canonical = observedLabel(state_);
        if (observed.compare(canonical, Qt::CaseInsensitive) != 0 &&
            desired.compare(canonical, Qt::CaseInsensitive) != 0 &&
            observed.compare(state_, Qt::CaseInsensitive) != 0 &&
            desired.compare(state_, Qt::CaseInsensitive) != 0) return false;
    }
    if (text_.isEmpty()) return true;
    return row.observed.contains(text_, Qt::CaseInsensitive) ||
           row.desired.contains(text_, Qt::CaseInsensitive) ||
           row.name.contains(text_, Qt::CaseInsensitive) ||
           row.kind.contains(text_, Qt::CaseInsensitive) ||
           row.tags.contains(text_, Qt::CaseInsensitive) ||
           row.zone.contains(text_, Qt::CaseInsensitive) ||
           row.host.contains(text_, Qt::CaseInsensitive) ||
           row.id.contains(text_, Qt::CaseInsensitive) ||
           row.project.contains(text_, Qt::CaseInsensitive) ||
           row.tenant.contains(text_, Qt::CaseInsensitive);
}

TopologyWidget::TopologyWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(300);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(QStringLiteral("Topologie des zones, hôtes et ressources reçues du serveur"));
}

void TopologyWidget::setResources(QVector<ResourceRow> rows) {
    setTopology(std::move(rows), {}, {}, {});
}

void TopologyWidget::setTopology(QVector<ResourceRow> rows, QVector<TopologyNode> nodes,
                                 QVector<TopologyLink> links, QVector<TopologyFlow> flows) {
    QHash<QString, QString> previous;
    for (const auto& row : rows_) previous.insert(row.id, row.observed + QLatin1Char('/') + row.desired);
    changedIds_.clear();
    if (!previous.isEmpty()) {
        for (const auto& row : rows) {
            const auto it = previous.constFind(row.id);
            const QString state = row.observed + QLatin1Char('/') + row.desired;
            if (it == previous.constEnd() || it.value() != state) changedIds_.insert(row.id, state);
        }
    }
    const bool firstLoad = previous.isEmpty() && !rows.isEmpty();
    rows_ = std::move(rows);
    nodes_ = std::move(nodes);
    links_ = std::move(links);
    flows_ = std::move(flows);
    if (firstLoad) {
        recenter_ = true;
        userAdjusted_ = false;
    }
    const bool selectedExists = std::any_of(rows_.begin(), rows_.end(),
        [this](const auto& row) { return row.id == selectedId_; }) || findNode(selectedId_) != nullptr;
    if (!selectedId_.isEmpty() && !selectedExists) selectedId_.clear();
    if (animations_ && !changedIds_.isEmpty() && isVisible()) {
        auto* animation = new QPropertyAnimation(this, "pulse", this);
        animation->setStartValue(0.0);
        animation->setEndValue(1.0);
        animation->setDuration(520);
        animation->setEasingCurve(QEasingCurve::OutCubic);
        connect(animation, &QPropertyAnimation::finished, this, [this, animation] {
            changedIds_.clear();
            pulse_ = 1.0;
            animation->deleteLater();
            update();
        });
        animation->start();
    }
    update();
}

const TopologyNode* TopologyWidget::findNode(const QString& id) const {
    for (const auto& node : nodes_) if (node.id == id) return &node;
    return nullptr;
}
QString TopologyWidget::nodeLabel(const QString& id) const {
    for (const auto& row : rows_) if (row.id == id) return row.name;
    if (const auto* node = findNode(id)) return node->label;
    return {};
}
QString TopologyWidget::nodeKind(const QString& id) const {
    for (const auto& row : rows_) if (row.id == id) return row.kind;
    if (const auto* node = findNode(id)) return node->kind;
    return {};
}
QString TopologyWidget::nodeZone(const QString& id) const {
    for (const auto& row : rows_) if (row.id == id) return row.zone;
    if (const auto* node = findNode(id)) return node->zone;
    return {};
}
int TopologyWidget::nodeState(const QString& id) const {
    for (const auto& row : rows_) if (row.id == id) return row.observed.toInt();
    if (const auto* node = findNode(id)) return node->state;
    return 0;
}

void TopologyWidget::setAnimationsEnabled(bool enabled) { animations_ = enabled; }

void TopologyWidget::setPulse(qreal pulse) {
    pulse_ = pulse;
    update();
}

void TopologyWidget::zoomIn() {
    userAdjusted_ = true;
    const qreal target = qMin<qreal>(2.5, zoom_ * 1.2);
    const QPointF center(width() / 2.0, height() / 2.0);
    const QPointF scenePoint = (center - pan_) / zoom_;
    zoom_ = target;
    pan_ = center - scenePoint * zoom_;
    update();
}

void TopologyWidget::zoomOut() {
    userAdjusted_ = true;
    const qreal target = qMax<qreal>(0.55, zoom_ / 1.2);
    const QPointF center(width() / 2.0, height() / 2.0);
    const QPointF scenePoint = (center - pan_) / zoom_;
    zoom_ = target;
    pan_ = center - scenePoint * zoom_;
    update();
}

void TopologyWidget::resetView() {
    zoom_ = 1.0;
    pan_ = QPointF(0, 0);
    userAdjusted_ = false;
    recenter_ = true;
    update();
}

void TopologyWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const auto& c = design::palette();
    p.fillRect(rect(), QColor(QStringLiteral("#F8FAFD")));
    nodeRects_.clear();
    displayIds_.clear();
    rectById_.clear();
    if (rows_.isEmpty() && nodes_.isEmpty()) {
        p.setPen(QColor(c.border));
        p.setBrush(QColor(c.surface));
        p.drawRoundedRect(rect().adjusted(24, 24, -24, -24), 12, 12);
        p.setPen(QColor(c.textSecondary));
        p.drawText(rect().adjusted(40, 40, -40, -40), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("Topologie indisponible — aucun snapshot de ressources renvoyé par le serveur."));
        return;
    }
    struct Entry {
        QString id, label, kind, zone, host, cidr;
        int state = 0;
        QString flowText;
        bool flowAllowed = false;
        int flowCount = 0;
    };
    QMap<QString, QVector<Entry>> byZone;
    QStringList zones;
    QSet<QString> seen;
    const auto flowFor = [this](const QString& id, int& count, QString& direction, bool& allowed) {
        const TopologyFlow* latest = nullptr;
        for (const auto& flow : flows_) {
            if (flow.resource != id && flow.subject != id) continue;
            if (latest == nullptr) latest = &flow;
            ++count;
        }
        if (latest == nullptr) return;
        allowed = latest->allowed;
        direction = latest->ingress ? QStringLiteral("←") : QStringLiteral("→");
    };
    for (const auto& row : rows_) {
        if (seen.contains(row.id)) continue;
        seen.insert(row.id);
        Entry entry;
        entry.id = row.id;
        entry.label = row.name;
        entry.kind = row.kind;
        entry.zone = row.zone.isEmpty() ? QStringLiteral("Zone locale") : row.zone;
        entry.host = row.host;
        entry.cidr = row.cidr;
        entry.state = row.observed.toInt();
        QString direction;
        bool allowed = false;
        flowFor(entry.id, entry.flowCount, direction, allowed);
        const TopologyFlow* latest = nullptr;
        for (const auto& flow : flows_)
            if (flow.resource == entry.id || flow.subject == entry.id) { latest = &flow; break; }
        if (latest != nullptr) {
            entry.flowAllowed = allowed;
            entry.flowText = QStringLiteral("%1 %2/%3 %4 %5%6")
                .arg(allowed ? QStringLiteral("✓") : QStringLiteral("✕"),
                     latest->protocol, QString::number(latest->port), direction, latest->remote)
                .arg(entry.flowCount > 1 ? QStringLiteral(" +%1").arg(entry.flowCount - 1) : QString());
        }
        if (!byZone.contains(entry.zone)) zones.push_back(entry.zone);
        byZone[entry.zone].push_back(entry);
    }
    for (const auto& node : nodes_) {
        if (seen.contains(node.id)) continue;
        seen.insert(node.id);
        Entry entry;
        entry.id = node.id;
        entry.label = node.label.isEmpty() ? node.id : node.label;
        entry.kind = node.kind;
        entry.zone = node.zone.isEmpty() ? QStringLiteral("Zone locale") : node.zone;
        entry.state = node.state;
        if (!byZone.contains(entry.zone)) zones.push_back(entry.zone);
        byZone[entry.zone].push_back(entry);
    }
    const int columns = width() < 760 ? 1 : 2;
    const qreal panelWidth = qMax<qreal>(330, (qMax(width(), 900) - 48.0 - (columns - 1) * 14) / columns);
    int maxRows = 1;
    for (const auto& zone : zones) maxRows = qMax(maxRows, int((byZone[zone].size() + 1) / 2));
    const qreal panelHeight = 50 + maxRows * 70;
    const qreal zoneRows = std::ceil(zones.size() / qreal(columns));
    const qreal sceneWidth = 24 + columns * panelWidth + (columns - 1) * 14;
    const qreal sceneHeight = 24 + zoneRows * (panelHeight + 14);
    if (recenter_) {
        pan_ = QPointF(qMax<qreal>(0.0, (width() - sceneWidth) / 2.0),
                       qMax<qreal>(0.0, (height() - sceneHeight) / 2.0));
        recenter_ = false;
    }
    p.translate(pan_);
    p.scale(zoom_, zoom_);

    QMap<QString, QRectF> panelRects;
    for (int zoneIndex = 0; zoneIndex < zones.size(); ++zoneIndex) {
        const QString& zone = zones.at(zoneIndex);
        const int column = zoneIndex % columns;
        const int row = zoneIndex / columns;
        panelRects.insert(zone, QRectF(12 + column * (panelWidth + 14), 12 + row * (panelHeight + 14),
                                      panelWidth, panelHeight));
    }
    const QFont baseFont = font();
    QFont heading = baseFont;
    heading.setPixelSize(11);
    heading.setWeight(QFont::DemiBold);
    for (const auto& zone : zones) {
        const auto panel = panelRects.value(zone);
        p.setPen(QPen(QColor(c.border), 1));
        p.setBrush(QColor(c.surface));
        p.drawRoundedRect(panel, 10, 10);
        p.setFont(heading);
        p.setPen(QColor(c.textSecondary));
        p.drawText(panel.adjusted(14, 9, -14, -panelHeight + 32), Qt::AlignLeft | Qt::AlignVCenter,
                   QStringLiteral("%1 · %2 nœud(s)").arg(zone.toUpper()).arg(byZone[zone].size()));
        p.setPen(QColor(c.border));
        p.drawLine(QPointF(panel.left() + 12, panel.top() + 34),
                   QPointF(panel.right() - 12, panel.top() + 34));
    }

    auto arrow = [&](const QPointF& from, const QPointF& to, const QColor& color, const QString& label) {
        const QPointF delta = to - from;
        const qreal length = std::hypot(delta.x(), delta.y());
        if (length < 1.0) return;
        const QPointF unit = delta / length;
        const QPointF normal(-unit.y(), unit.x());
        p.setPen(QPen(color, 1.3));
        p.drawLine(from, to);
        QPolygonF head;
        head << to << to - unit * 8.0 + normal * 4.0 << to - unit * 8.0 - normal * 4.0;
        p.setPen(Qt::NoPen);
        p.setBrush(color);
        p.drawPolygon(head);
        p.setBrush(Qt::NoBrush);
        if (!label.isEmpty()) {
            QFont labelFont = baseFont;
            labelFont.setPixelSize(8);
            p.setFont(labelFont);
            p.setPen(color);
            const QPointF middle = (from + to) / 2.0;
            p.drawText(QRectF(middle.x() - 60, middle.y() - 10, 120, 12),
                       Qt::AlignCenter, elide(QFontMetrics(labelFont), label, 118));
        }
    };

    // Zone-to-zone links use the same real snapshot links, never synthetic edges.
    for (const auto& link : links_) {
        if (!panelRects.contains(link.from) || !panelRects.contains(link.to) || link.from == link.to) continue;
        const auto a = panelRects.value(link.from), b = panelRects.value(link.to);
        arrow(a.center(), b.center(), link.degraded ? QColor(c.warning) : QColor(c.borderStrong), link.label);
    }

    for (const auto& zone : zones) {
        const auto panel = panelRects.value(zone);
        const auto& entries = byZone[zone];
        const qreal boxWidth = (panelWidth - 34) / 2.0;
        for (int local = 0; local < entries.size(); ++local) {
            const auto& entry = entries.at(local);
            const int boxColumn = local % 2;
            const int boxRow = local / 2;
            const QRectF box(panel.left() + 12 + boxColumn * (boxWidth + 10),
                             panel.top() + 42 + boxRow * 70, boxWidth, 62);
            displayIds_.push_back(entry.id);
            nodeRects_.push_back(box);
            rectById_.insert(entry.id, box);
        }
    }
    for (const auto& link : links_) {
        if (!rectById_.contains(link.from) || !rectById_.contains(link.to)) continue;
        const auto from = rectById_.value(link.from), to = rectById_.value(link.to);
        arrow(from.center(), to.center(), link.degraded ? QColor(c.warning) : QColor(c.borderStrong), link.label);
    }

    for (const auto& zone : zones) {
        const auto& entries = byZone[zone];
        const qreal boxWidth = (panelWidth - 34) / 2.0;
        for (int local = 0; local < entries.size(); ++local) {
            const auto& entry = entries.at(local);
            const int boxColumn = local % 2;
            const int boxRow = local / 2;
            const QRectF box(panelRects.value(zone).left() + 12 + boxColumn * (boxWidth + 10),
                             panelRects.value(zone).top() + 42 + boxRow * 70, boxWidth, 62);
            const bool hovered = hovered_ >= 0 && hovered_ < displayIds_.size() && displayIds_.at(hovered_) == entry.id;
            const bool selected = entry.id == selectedId_;
            QColor fill = hovered ? QColor(QStringLiteral("#F4F8FF")) : QColor(c.surface);
            QColor stroke = hovered ? QColor(c.borderStrong) : QColor(c.border);
            if (selected) {
                fill = QColor(c.primarySoft);
                stroke = QColor(c.primary);
            }
            p.setPen(QPen(stroke, selected ? 2.0 : 1.0));
            p.setBrush(fill);
            p.drawRoundedRect(box, 8, 8);
            if (changedIds_.contains(entry.id)) {
                QColor ring(c.primary);
                ring.setAlphaF(0.30 + 0.55 * (1.0 - pulse_));
                p.setPen(QPen(ring, 4));
                p.setBrush(Qt::NoBrush);
                p.drawRoundedRect(box.adjusted(-2, -2, 2, 2), 10, 10);
            }
            p.setPen(Qt::NoPen);
            p.setBrush(stateColor(QString::number(entry.state)));
            p.drawEllipse(QPointF(box.left() + 13, box.top() + 16), 3.5, 3.5);
            QFont nameFont = baseFont;
            nameFont.setPixelSize(12);
            nameFont.setWeight(QFont::DemiBold);
            p.setFont(nameFont);
            p.setPen(QColor(c.textPrimary));
            p.drawText(QRectF(box.left() + 24, box.top() + 6, box.width() - 32, 18),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       elide(QFontMetrics(nameFont), entry.label, int(box.width() - 32)));
            QFont detailFont = baseFont;
            detailFont.setPixelSize(11);
            p.setFont(detailFont);
            p.setPen(QColor(c.textSecondary));
            const QString kind = entry.kind.isEmpty() ? QStringLiteral("Ressource") : entry.kind;
            p.drawText(QRectF(box.left() + 24, box.top() + 23, box.width() - 32, 15),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       elide(QFontMetrics(detailFont),
                             QStringLiteral("%1 · %2").arg(kind, observedLabel(QString::number(entry.state))),
                             int(box.width() - 32)));
            QFont hostFont = detailFont;
            hostFont.setPixelSize(10);
            p.setFont(hostFont);
            p.setPen(QColor(c.textSecondary));
            QString placement = entry.host.isEmpty() ? QString() : QStringLiteral("hôte %1").arg(entry.host);
            if (!entry.cidr.isEmpty()) placement = placement.isEmpty()
                ? QStringLiteral("CIDR %1").arg(entry.cidr)
                : QStringLiteral("%1 · %2").arg(placement, entry.cidr);
            if (placement.isEmpty()) placement = entry.zone;
            p.drawText(QRectF(box.left() + 24, box.top() + 37, box.width() - 32, 13),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       elide(QFontMetrics(hostFont), placement, int(box.width() - 32)));
            if (!entry.flowText.isEmpty()) {
                QFont flowFont = hostFont;
                flowFont.setPixelSize(10);
                p.setFont(flowFont);
                p.setPen(entry.flowAllowed ? QColor(c.success) : QColor(c.danger));
                p.drawText(QRectF(box.left() + 12, box.top() + 49, box.width() - 20, 12),
                           Qt::AlignLeft | Qt::AlignVCenter,
                           elide(QFontMetrics(flowFont), entry.flowText, int(box.width() - 20)));
            }
        }
    }
}

int TopologyWidget::nodeAt(const QPointF& screenPosition) const {
    const QPointF scene = (screenPosition - pan_) / zoom_;
    for (int i = 0; i < nodeRects_.size(); ++i)
        if (nodeRects_.at(i).contains(scene)) return i;
    return -1;
}

void TopologyWidget::selectIndex(int index) {
    if (index < 0 || index >= displayIds_.size()) return;
    selectedId_ = displayIds_.at(index);
    setFocus();
    emit selectionChanged(selectedId_);
    update();
}

void TopologyWidget::resizeEvent(QResizeEvent* event) {
    if (!userAdjusted_) recenter_ = true;
    QWidget::resizeEvent(event);
}

void TopologyWidget::mouseMoveEvent(QMouseEvent* event) {
    if (dragging_) {
        userAdjusted_ = true;
        pan_ = panOrigin_ + (event->position() - dragOrigin_);
        update();
        return;
    }
    hovered_ = nodeAt(event->position());
    setCursor(hovered_ >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    setToolTip(hovered_ >= 0 && hovered_ < displayIds_.size() ? nodeLabel(displayIds_.at(hovered_)) : QString());
    update();
}

void TopologyWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() == Qt::LeftButton || event->button() == Qt::MiddleButton) {
        const int index = nodeAt(event->position());
        if (event->button() == Qt::LeftButton && index >= 0) {
            selectIndex(index);
            return;
        }
        dragging_ = true;
        dragOrigin_ = event->position();
        panOrigin_ = pan_;
        setCursor(Qt::ClosedHandCursor);
    }
}

void TopologyWidget::mouseReleaseEvent(QMouseEvent*) {
    dragging_ = false;
    setCursor(hovered_ >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
}

void TopologyWidget::wheelEvent(QWheelEvent* event) {
    userAdjusted_ = true;
    const qreal factor = std::pow(1.0015, event->angleDelta().y());
    const qreal target = std::clamp(zoom_ * factor, 0.55, 2.5);
    const QPointF scenePoint = (event->position() - pan_) / zoom_;
    zoom_ = target;
    pan_ = event->position() - scenePoint * zoom_;
    update();
    event->accept();
}

void TopologyWidget::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Plus || event->key() == Qt::Key_Equal) {
        zoomIn();
        return;
    }
    if (event->key() == Qt::Key_Minus) {
        zoomOut();
        return;
    }
    if (event->key() == Qt::Key_0) {
        resetView();
        return;
    }
    if (displayIds_.isEmpty()) {
        QWidget::keyPressEvent(event);
        return;
    }
    int current = -1;
    for (int i = 0; i < displayIds_.size(); ++i) if (displayIds_.at(i) == selectedId_) current = i;
    if (event->key() == Qt::Key_Right || event->key() == Qt::Key_Down)
        current = (current + 1) % displayIds_.size();
    else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Up)
        current = current <= 0 ? displayIds_.size() - 1 : current - 1;
    else {
        QWidget::keyPressEvent(event);
        return;
    }
    selectIndex(current);
}

}  // namespace nimbus::console
