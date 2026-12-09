#include "nimbus/console/ResourceModel.hpp"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QRegularExpression>

namespace nimbus::console {
ResourceModel::ResourceModel(QObject* parent) : QAbstractTableModel(parent) {}
int ResourceModel::rowCount(const QModelIndex& parent) const { return parent.isValid() ? 0 : rows_.size(); }
int ResourceModel::columnCount(const QModelIndex&) const { return 5; }
QVariant ResourceModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= rows_.size()) return {};
    const auto& r = rows_.at(index.row());
    if (role == Qt::UserRole) return r.id;
    if (role != Qt::DisplayRole) return {};
    switch (index.column()) {
    case 0: return r.name;
    case 1: return r.kind;
    case 2: return r.desired;
    case 3: return r.observed;
    case 4: return r.tags;
    default: return {};
    }
}
QVariant ResourceModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    static const char* labels[] = {"RESOURCE", "TYPE", "SOUHAITÉ", "OBSERVÉ", "ÉTIQUETTES"};
    return section >= 0 && section < 5 ? QString::fromLatin1(labels[section]) : QVariant{};
}
void ResourceModel::setRows(QVector<ResourceRow> rows) {
    beginResetModel();
    rows_ = std::move(rows);
    endResetModel();
}
ResourceFilter::ResourceFilter(QObject* parent) : QSortFilterProxyModel(parent) {
    setFilterCaseSensitivity(Qt::CaseInsensitive);
}
void ResourceFilter::setStateFilter(QString state) {
    state_ = std::move(state);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    endFilterChange();
#else
    invalidateFilter();
#endif
}
void ResourceFilter::setTextFilter(QString text) {
    text_ = std::move(text);
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
    endFilterChange();
#else
    invalidateFilter();
#endif
}
bool ResourceFilter::filterAcceptsRow(int row, const QModelIndex& parent) const {
    const auto* m = qobject_cast<const ResourceModel*>(sourceModel());
    if (!m || row < 0 || row >= m->rowCount(parent)) return false;
    const auto observed = m->index(row, 3, parent).data().toString();
    const auto desired = m->index(row, 2, parent).data().toString();
    if (!state_.isEmpty() && state_ != QStringLiteral("Tous") &&
        state_ != observed && state_ != desired) return false;
    if (text_.isEmpty()) return true;
    for (int col = 0; col < m->columnCount(); ++col)
        if (m->index(row, col, parent).data().toString().contains(text_, Qt::CaseInsensitive)) return true;
    return false;
}
TopologyWidget::TopologyWidget(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(190);
    setFocusPolicy(Qt::StrongFocus);
    setMouseTracking(true);
    setAccessibleName(QStringLiteral("Topologie des ressources reçues du serveur"));
}
void TopologyWidget::setResources(QVector<ResourceRow> rows) {
    rows_ = std::move(rows);
    if (!selectedId_.isEmpty()) {
        bool exists = false;
        for (const auto& r : rows_) exists = exists || r.id == selectedId_;
        if (!exists) selectedId_.clear();
    }
    update();
}
void TopologyWidget::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.fillRect(rect(), QColor("#121a20"));
    nodeRects_.clear();
    if (rows_.isEmpty()) {
        p.setPen(QColor("#9aa8a7"));
        p.drawText(rect().adjusted(18, 12, -18, -12), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("Topologie indisponible — aucun snapshot de ressources renvoyé par le serveur."));
        return;
    }
    const int columns = qMax(1, qMin(4, width() / 185));
    const qreal cellW = qreal(width()) / columns;
    const qreal cellH = 76;
    for (int i = 0; i < rows_.size(); ++i) {
        const auto& r = rows_.at(i);
        const int col = i % columns, row = i / columns;
        QRectF box(16 + col * cellW, 14 + row * cellH, cellW - 30, 54);
        nodeRects_.push_back(box);
        const auto state = r.observed.toLower();
        const QColor color = state.contains("ready") || state.contains("running") ? QColor("#69d2aa") :
            state.contains("error") || state.contains("failed") ? QColor("#ef8f78") : QColor("#e5b86a");
        p.setPen(QPen(r.id == selectedId_ ? QColor("#d8fff0") : QColor("#35444c"), r.id == selectedId_ ? 2 : 1));
        p.setBrush(QColor("#1a252c"));
        p.drawRoundedRect(box, 8, 8);
        p.setPen(color);
        p.drawEllipse(QPointF(box.left()+14, box.center().y()), 4, 4);
        p.setPen(QColor("#e2e9e6"));
        p.drawText(box.adjusted(26, 5, -6, -27), Qt::AlignVCenter | Qt::TextSingleLine, r.name);
        p.setPen(QColor("#91a09f"));
        p.drawText(box.adjusted(26, 27, -6, -4), Qt::AlignVCenter | Qt::TextSingleLine,
                   QStringLiteral("%1 · %2").arg(r.kind, r.observed));
    }
}
void TopologyWidget::mouseMoveEvent(QMouseEvent* event) {
    hovered_ = -1;
    for (int i = 0; i < nodeRects_.size(); ++i) if (nodeRects_[i].contains(event->position())) { hovered_ = i; break; }
    setCursor(hovered_ >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
    update();
}
void TopologyWidget::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    for (int i = 0; i < nodeRects_.size(); ++i) if (nodeRects_[i].contains(event->position())) {
        selectedId_ = rows_.at(i).id;
        setFocus();
        update();
        return;
    }
}
void TopologyWidget::keyPressEvent(QKeyEvent* event) {
    if (rows_.isEmpty()) return;
    int current = -1;
    for (int i = 0; i < rows_.size(); ++i) if (rows_[i].id == selectedId_) current = i;
    if (event->key() == Qt::Key_Right || event->key() == Qt::Key_Down) current = (current + 1) % rows_.size();
    else if (event->key() == Qt::Key_Left || event->key() == Qt::Key_Up) current = current <= 0 ? rows_.size()-1 : current-1;
    else { QWidget::keyPressEvent(event); return; }
    selectedId_ = rows_.at(current).id;
    update();
}
}
