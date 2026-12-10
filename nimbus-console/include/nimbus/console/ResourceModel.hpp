#pragma once

#include <QAbstractItemModel>
#include <QSortFilterProxyModel>
#include <QWidget>
#include <QVector>

namespace nimbus::console {
struct ResourceRow {
    QString id, name, kind, desired, observed, tags;
    QString zone = {};
    QString host = {};
    qint64 cpuMilli = 0;
    qint64 ramMiB = 0;
    qint64 storageMiB = 0;
};

class ResourceModel final : public QAbstractTableModel {
    Q_OBJECT
public:
    explicit ResourceModel(QObject* parent = nullptr);
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex&, int role) const override;
    QVariant headerData(int, Qt::Orientation, int role) const override;
    void setRows(QVector<ResourceRow> rows);
    [[nodiscard]] const QVector<ResourceRow>& rows() const { return rows_; }
private:
    QVector<ResourceRow> rows_;
};

class ResourceFilter final : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit ResourceFilter(QObject* parent = nullptr);
    void setStateFilter(QString state);
    void setKindFilter(QString kind);
    void setTextFilter(QString text);
protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
private:
    QString state_, kind_, text_;
};

class TopologyWidget final : public QWidget {
    Q_OBJECT
    Q_PROPERTY(qreal pulse READ pulse WRITE setPulse)
public:
    explicit TopologyWidget(QWidget* parent = nullptr);
    void setResources(QVector<ResourceRow> rows);
    void setAnimationsEnabled(bool enabled);
    [[nodiscard]] QString selectedId() const { return selectedId_; }
    [[nodiscard]] qreal pulse() const { return pulse_; }
    void setPulse(qreal pulse);
    void zoomIn();
    void zoomOut();
    void resetView();
signals:
    void selectionChanged(const QString& id);
protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void wheelEvent(QWheelEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
    void resizeEvent(QResizeEvent*) override;
private:
    [[nodiscard]] int nodeAt(const QPointF& screenPosition) const;
    void selectIndex(int index);
    QVector<ResourceRow> rows_;
    QVector<QRectF> nodeRects_;
    QVector<QString> changedIds_;
    QString selectedId_;
    QPointF pan_;
    qreal zoom_ = 1.0;
    qreal pulse_ = 1.0;
    bool animations_ = true;
    bool dragging_ = false;
    bool recenter_ = true;
    bool userAdjusted_ = false;
    QPointF dragOrigin_;
    QPointF panOrigin_;
    int hovered_ = -1;
};
}  // namespace nimbus::console
