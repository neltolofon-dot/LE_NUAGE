#pragma once

// Nimbus - billing.sqlite connection and migrations (owner: Steve, F10).
// Same discipline as EngineDatabase: one connection per object, thread-confined,
// WAL + foreign keys + bounded busy timeout, prepared statements only.

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QString>
#include <QVariant>
#include <cstdint>
#include <string_view>
#include <thread>

#include "nimbus/contracts/Errors.hpp"

namespace nimbus::f10 {

namespace detail {
extern const char* const kBillingSchemaSql;
}  // namespace detail

class BillingDatabase;

class BillingTransaction final {
public:
    explicit BillingTransaction(BillingDatabase& database);
    ~BillingTransaction();
    BillingTransaction(const BillingTransaction&) = delete;
    BillingTransaction& operator=(const BillingTransaction&) = delete;
    BillingTransaction(BillingTransaction&&) = delete;
    BillingTransaction& operator=(BillingTransaction&&) = delete;

    [[nodiscard]] contracts::Result<void> commit();

private:
    BillingDatabase* database_ = nullptr;
    bool active_ = false;
};

class BillingDatabase final {
public:
    [[nodiscard]] static contracts::Result<BillingDatabase> open(const QString& filePath);

    ~BillingDatabase();
    BillingDatabase(const BillingDatabase&) = delete;
    BillingDatabase& operator=(const BillingDatabase&) = delete;
    BillingDatabase(BillingDatabase&& other) noexcept;
    BillingDatabase& operator=(BillingDatabase&&) = delete;

    /// Throws contracts::InternalException when used from a foreign thread.
    [[nodiscard]] QSqlDatabase& db();

    [[nodiscard]] contracts::Result<void> migrate();
    [[nodiscard]] contracts::Result<void> execute(const QString& sql);
    [[nodiscard]] contracts::Result<void> prepare(QSqlQuery& query, const QString& sql);
    [[nodiscard]] static contracts::Error storageError(const QSqlError& error, const char* context);

private:
    BillingDatabase(QSqlDatabase database, QString connectionName);

    QSqlDatabase db_;
    QString connectionName_;
    std::thread::id owner_;
};

[[nodiscard]] std::uint64_t fnv1a64(std::string_view text) noexcept;

}  // namespace nimbus::f10
