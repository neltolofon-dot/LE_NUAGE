#pragma once

// Internal helpers shared by the console page translation units.

#include <QColor>
#include <QJsonArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVBoxLayout>
#include <initializer_list>

class QTableWidget;
class QWidget;

namespace nimbus::console::pages {

[[nodiscard]] QVBoxLayout* pageLayout(QWidget* page);
void addPageHeader(QVBoxLayout* layout, const QString& title, const QString& subtitle,
                   std::initializer_list<QWidget*> actions = {});
[[nodiscard]] QTableWidget* makeTable(int columns, const QStringList& headers, QWidget* parent);
void setCell(QTableWidget* table, int row, int column, const QString& text,
             const QColor& foreground = {});
[[nodiscard]] QJsonObject parseObject(const QByteArray& body, bool* ok = nullptr);
[[nodiscard]] QJsonArray arrayField(const QByteArray& body, const QString& key, bool* ok = nullptr);
[[nodiscard]] QString stringField(const QJsonObject& object, const char* key,
                                  const QString& fallback = {});
[[nodiscard]] qint64 intField(const QJsonObject& object, const char* key, qint64 fallback = 0);
[[nodiscard]] QString resultText(qint64 code);
[[nodiscard]] QString tickText(qint64 tick);
[[nodiscard]] QString shortId(const QString& id, int length = 18);

}  // namespace nimbus::console::pages
