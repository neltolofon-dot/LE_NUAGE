#pragma once

// Nimbus - engine.sqlite connection, migrations and prepared-statement helpers
// (owner: Steve, F1). QtSql only: no Qt Widgets, no GUI dependency.
//
// Rules enforced here:
//  - one QSqlDatabase connection per EngineDatabase object, confined to the thread
//    that opened it (use from another thread throws nimbus::contracts::InternalException);
//  - WAL, foreign keys and a bounded busy timeout are enabled on open;
//  - migrations run inside one transaction and refuse a modified migration checksum;
//  - every query is prepared with bound values, never string-concatenated user input.

#include <QByteArray>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <thread>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::f1 {

/// SQL text of migration 001 (embedded at configure time from schema/001_initial.sql).
namespace detail {
extern const char* const kEngineSchemaSql;
}  // namespace detail

class EngineDatabase;

/// RAII transaction: rolls back on destruction unless commit() succeeded.
class Transaction final {
public:
    explicit Transaction(EngineDatabase& database);
    ~Transaction();

    Transaction(const Transaction&) = delete;
    Transaction& operator=(const Transaction&) = delete;
    Transaction(Transaction&&) = delete;
    Transaction& operator=(Transaction&&) = delete;

    [[nodiscard]] contracts::Result<void> commit();

private:
    EngineDatabase* database_ = nullptr;
    bool active_ = false;
};

class EngineDatabase final {
public:
    /// Opens (creating if absent) an SQLite file, enables pragmas and migrates to version 1.
    [[nodiscard]] static contracts::Result<EngineDatabase> open(const QString& filePath);

    ~EngineDatabase();
    EngineDatabase(const EngineDatabase&) = delete;
    EngineDatabase& operator=(const EngineDatabase&) = delete;
    EngineDatabase(EngineDatabase&& other) noexcept;
    EngineDatabase& operator=(EngineDatabase&&) = delete;

    /// Throws contracts::InternalException when called from a thread other than the owner.
    [[nodiscard]] QSqlDatabase& db();

    [[nodiscard]] contracts::Result<void> migrate();

    /// Executes a statement that must not fail; used for pragmas and migrations only.
    [[nodiscard]] contracts::Result<void> execute(const QString& sql);

    [[nodiscard]] contracts::Result<void> prepare(QSqlQuery& query, const QString& sql);
    [[nodiscard]] static contracts::Error storageError(const QSqlError& error, const char* context);

private:
    EngineDatabase(QSqlDatabase database, QString connectionName);

    QSqlDatabase db_;
    QString connectionName_;
    std::thread::id owner_;
};

template <class Tag>
[[nodiscard]] inline QByteArray idBytes(const contracts::StrongId<Tag>& id) {
    // StrongId storage is always 16 bytes (std::array<unsigned char, 16>).
    return QByteArray(reinterpret_cast<const char*>(id.raw().data()), 16);
}

template <class Tag>
[[nodiscard]] inline QVariant idVariant(const contracts::StrongId<Tag>& id) {
    return QVariant(idBytes(id));
}

template <class Tag>
[[nodiscard]] inline QVariant optionalIdVariant(const std::optional<contracts::StrongId<Tag>>& id) {
    if (!id.has_value()) return QVariant();
    return idVariant(*id);
}

template <class Tag>
[[nodiscard]] inline contracts::StrongId<Tag> idFromBytes(const QByteArray& bytes) {
    typename contracts::StrongId<Tag>::Storage raw{};
    const int count = std::min<int>(bytes.size(), static_cast<int>(raw.size()));
    for (int i = 0; i < count; ++i) {
        raw[static_cast<std::size_t>(i)] = static_cast<unsigned char>(bytes.at(i));
    }
    return contracts::StrongId<Tag>(raw);
}

template <class Tag>
[[nodiscard]] inline std::optional<contracts::StrongId<Tag>> optionalIdFromVariant(
    const QVariant& value) {
    if (value.isNull()) return std::nullopt;
    const QByteArray bytes = value.toByteArray();
    if (bytes.isEmpty()) return std::nullopt;
    return idFromBytes<Tag>(bytes);
}

/// Stable 64-bit checksum (FNV-1a) used for migration checksums and request fingerprints.
[[nodiscard]] std::uint64_t fnv1a64(std::string_view text) noexcept;

}  // namespace nimbus::f1
