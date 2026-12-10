#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QMap>
#include <QSortFilterProxyModel>
#include <QWidget>
#include <QVector>

namespace nimbus::console {
struct ResourceRow {
    QString id, name, kind, desired, observed, tags;
    QString zone = {};
    QString host = {};
    QString tenant = {};
    QString project = {};
    QString securityGroup = {};
    QString cidr = {};
    QMap<QString, QString> tagMap = {};
    qint64 cpuMilli = 0;
    qint64 ramMiB = 0;
    qint64 storageMiB = 0;
};

struct TopologyNode {
    QString id, label, kind, zone;
    int state = 0;
};

struct TopologyLink {
    QString from, to, label;
    bool degraded = false;
};

struct TopologyFlow {
    qint64 at = 0;
    QString resource, subject, protocol, remote;
    int port = 0;
    bool ingress = true;
    bool allowed = false;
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
    [[nodiscard]] bool accepts(const ResourceRow& row) const;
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
    void setTopology(QVector<ResourceRow> rows, QVector<TopologyNode> nodes,
                     QVector<TopologyLink> links, QVector<TopologyFlow> flows);
    void setAnimationsEnabled(bool enabled);
    [[nodiscard]] QString selectedId() const { return selectedId_; }
    [[nodiscard]] qreal pulse() const { return pulse_; }
    [[nodiscard]] QString nodeLabel(const QString& id) const;
    [[nodiscard]] QString nodeKind(const QString& id) const;
    [[nodiscard]] QString nodeZone(const QString& id) const;
    [[nodiscard]] int nodeState(const QString& id) const;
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
    [[nodiscard]] const TopologyNode* findNode(const QString& id) const;
    QVector<ResourceRow> rows_;
    QVector<TopologyNode> nodes_;
    QVector<TopologyLink> links_;
    QVector<TopologyFlow> flows_;
    QVector<QString> displayIds_;
    QVector<QRectF> nodeRects_;
    QMap<QString, QRectF> rectById_;
    QHash<QString, QString> changedIds_;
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
