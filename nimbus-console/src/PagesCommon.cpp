#include "PagesCommon.hpp"

#include "nimbus/console/Components.hpp"
#include "nimbus/console/DesignTokens.hpp"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonDocument>
#include <QLabel>
#include <QTableWidget>

namespace nimbus::console::pages {

QVBoxLayout* pageLayout(QWidget* page) {
    auto* layout = new QVBoxLayout(page);
    layout->setContentsMargins(24, 20, 24, 24);
    layout->setSpacing(18);
    return layout;
}

void addPageHeader(QVBoxLayout* layout, const QString& title, const QString& subtitle,
                   std::initializer_list<QWidget*> actions) {
    auto* header = new QHBoxLayout;
    header->setSpacing(10);
    auto* text = new QVBoxLayout;
    text->setSpacing(3);
    text->addWidget(ui::label(title, QStringLiteral("pageTitle"), layout->parentWidget()));
    auto* hint = ui::label(subtitle, QStringLiteral("pageSubtitle"), layout->parentWidget());
    hint->setWordWrap(true);
    text->addWidget(hint);
    header->addLayout(text);
    header->addStretch();
    for (auto* action : actions) {
        if (action != nullptr) header->addWidget(action, 0, Qt::AlignTop);
    }
    layout->addLayout(header);
}

QTableWidget* makeTable(int columns, const QStringList& headers, QWidget* parent) {
    auto* table = new QTableWidget(0, columns, parent);
    table->setHorizontalHeaderLabels(headers);
    table->verticalHeader()->hide();
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setAlternatingRowColors(true);
    table->setShowGrid(false);
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    return table;
}

void setCell(QTableWidget* table, int row, int column, const QString& text,
             const QColor& foreground) {
    auto* item = new QTableWidgetItem(text);
    if (foreground.isValid()) item->setForeground(foreground);
    table->setItem(row, column, item);
}

QJsonObject parseObject(const QByteArray& body, bool* ok) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(body, &error);
    const bool valid = error.error == QJsonParseError::NoError && document.isObject();
    if (ok != nullptr) *ok = valid;
    return valid ? document.object() : QJsonObject{};
}

QJsonArray arrayField(const QByteArray& body, const QString& key, bool* ok) {
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(body, &error);
    const bool valid = error.error == QJsonParseError::NoError;
    if (ok != nullptr) *ok = valid;
    if (!valid) return {};
    if (document.isArray()) return document.array();
    return document.object().value(key).toArray();
}

QString stringField(const QJsonObject& object, const char* key, const QString& fallback) {
    const auto value = object.value(QLatin1String(key));
    if (value.isString()) return value.toString();
    return fallback;
}

qint64 intField(const QJsonObject& object, const char* key, qint64 fallback) {
    const auto value = object.value(QLatin1String(key));
    if (value.isDouble()) return static_cast<qint64>(value.toDouble());
    if (value.isString()) {
        bool ok = false;
        const auto parsed = value.toString().toLongLong(&ok);
        if (ok) return parsed;
    }
    return fallback;
}

QString resultText(qint64 code) {
    return code == 0 ? QStringLiteral("OK") : QStringLiteral("Refusé · code %1").arg(code);
}

QString tickText(qint64 tick) {
    return QStringLiteral("t=%1").arg(tick);
}

QString shortId(const QString& id, int length) {
    if (id.size() <= length) return id;
    return id.left(length - 1) + QChar(0x2026);
}

}  // namespace nimbus::console::pages
