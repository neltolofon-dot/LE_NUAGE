#pragma once

#include <QAbstractItemModel>
#include <QSortFilterProxyModel>
#include <QWidget>
#include <QVector>

namespace nimbus::console {
struct ResourceRow {
    QString id, name, kind, desired, observed, tags;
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
private:
    QVector<ResourceRow> rows_;
};

class ResourceFilter final : public QSortFilterProxyModel {
    Q_OBJECT
public:
    explicit ResourceFilter(QObject* parent = nullptr);
    void setStateFilter(QString state);
    void setTextFilter(QString text);
protected:
    bool filterAcceptsRow(int sourceRow, const QModelIndex& sourceParent) const override;
private:
    QString state_, text_;
};

class TopologyWidget final : public QWidget {
    Q_OBJECT
public:
    explicit TopologyWidget(QWidget* parent = nullptr);
    void setResources(QVector<ResourceRow> rows);
    QString selectedId() const { return selectedId_; }
protected:
    void paintEvent(QPaintEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void keyPressEvent(QKeyEvent*) override;
private:
    QVector<ResourceRow> rows_;
    QVector<QRectF> nodeRects_;
    QString selectedId_;
    int hovered_ = -1;
};
}
