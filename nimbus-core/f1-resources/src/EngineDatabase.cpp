#include "nimbus/f1/EngineDatabase.hpp"

#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <vector>

namespace nimbus::f1 {
namespace {

/// Splits a migration script into single statements. Handles '--' line comments and
/// single/double quoted literals so a ';' inside a literal never splits a statement.
std::vector<QString> splitStatements(const QString& sql) {
    std::vector<QString> statements;
    QString current;
    bool inSingleQuote = false;
    bool inDoubleQuote = false;
    bool inLineComment = false;

    for (int i = 0; i < sql.size(); ++i) {
        const QChar character = sql.at(i);
        if (inLineComment) {
            if (character == QLatin1Char('\n')) inLineComment = false;
            continue;
        }
        if (!inSingleQuote && !inDoubleQuote && character == QLatin1Char('-') &&
            i + 1 < sql.size() && sql.at(i + 1) == QLatin1Char('-')) {
            inLineComment = true;
            ++i;
            continue;
        }
        if (!inDoubleQuote && character == QLatin1Char('\'')) {
            inSingleQuote = !inSingleQuote;
        } else if (!inSingleQuote && character == QLatin1Char('"')) {
            inDoubleQuote = !inDoubleQuote;
        }
        if (character == QLatin1Char(';') && !inSingleQuote && !inDoubleQuote) {
            const QString statement = current.trimmed();
            if (!statement.isEmpty()) statements.push_back(statement);
            current.clear();
            continue;
        }
        current.append(character);
    }
    const QString statement = current.trimmed();
    if (!statement.isEmpty()) statements.push_back(statement);
    return statements;
}

QString checksumOf(const char* sql) {
    const auto digest = fnv1a64(std::string_view(sql));
    return QString::number(static_cast<qulonglong>(digest), 16);
}

contracts::Error errorFrom(const QSqlError& error, const QString& context) {
    return contracts::Error(contracts::ErrorCode::StorageFailure,
                            (context + QStringLiteral(": ") + error.text()).toStdString());
}

}  // namespace

std::uint64_t fnv1a64(std::string_view text) noexcept {
    std::uint64_t hash = 1469598103934665603ULL;
    for (const char character : text) {
        hash ^= static_cast<unsigned char>(character);
        hash *= 1099511628211ULL;
    }
    return hash;
}

Transaction::Transaction(EngineDatabase& database) : database_(&database) {
    QSqlQuery query(database.db());
    const bool ok = query.exec(QStringLiteral("BEGIN IMMEDIATE"));
    active_ = ok;
}

Transaction::~Transaction() {
    if (active_ && database_ != nullptr) {
        QSqlQuery query(database_->db());
        query.exec(QStringLiteral("ROLLBACK"));
    }
}

contracts::Result<void> Transaction::commit() {
    if (!active_ || database_ == nullptr) {
        return contracts::Error(contracts::ErrorCode::Internal,
                                "transaction already finished");
    }
    QSqlQuery query(database_->db());
    if (!query.exec(QStringLiteral("COMMIT"))) {
        return errorFrom(query.lastError(), QStringLiteral("commit"));
    }
    active_ = false;
    return {};
}

EngineDatabase::EngineDatabase(QSqlDatabase database, QString connectionName)
    : db_(std::move(database)),
      connectionName_(std::move(connectionName)),
      owner_(std::this_thread::get_id()) {}

EngineDatabase::~EngineDatabase() {
    // A moved-from handle keeps a QSqlDatabase alias but no connection name; closing it
    // would shut the connection now owned by the destination object. Only the owner of
    // the connection name may close and remove it.
    if (connectionName_.isEmpty()) return;
    if (db_.isOpen()) db_.close();
    db_ = QSqlDatabase();
    QSqlDatabase::removeDatabase(connectionName_);
}

EngineDatabase::EngineDatabase(EngineDatabase&& other) noexcept
    : db_(std::move(other.db_)),
      connectionName_(std::move(other.connectionName_)),
      owner_(other.owner_) {
    other.db_ = QSqlDatabase();
    other.connectionName_.clear();
}

contracts::Result<EngineDatabase> EngineDatabase::open(const QString& filePath) {
    if (filePath.isEmpty()) {
        return contracts::Error(contracts::ErrorCode::InvalidArgument,
                                "engine database path must not be empty");
    }
    const QString connectionName =
        QStringLiteral("nimbus-engine-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
    database.setDatabaseName(filePath);
    if (!database.open()) {
        const QString text = database.lastError().text();
        database = QSqlDatabase();
        QSqlDatabase::removeDatabase(connectionName);
        return contracts::Error(contracts::ErrorCode::StorageFailure,
                                ("open engine.sqlite: " + text).toStdString());
    }

    EngineDatabase handle(std::move(database), connectionName);
    const std::pair<const char*, const char*> pragmas[] = {
        {"PRAGMA journal_mode = WAL", "pragma journal_mode"},
        {"PRAGMA synchronous = NORMAL", "pragma synchronous"},
        {"PRAGMA foreign_keys = ON", "pragma foreign_keys"},
        {"PRAGMA busy_timeout = 5000", "pragma busy_timeout"},
    };
    for (const auto& [sql, context] : pragmas) {
        const auto applied = handle.execute(QString::fromLatin1(sql));
        if (!applied) return contracts::Error(applied.error());
    }

    const auto migrated = handle.migrate();
    if (!migrated) return contracts::Error(migrated.error());
    return handle;
}

QSqlDatabase& EngineDatabase::db() {
    if (std::this_thread::get_id() != owner_) {
        throw contracts::InternalException(
            "engine.sqlite connection used from a thread that does not own it");
    }
    return db_;
}

contracts::Result<void> EngineDatabase::execute(const QString& sql) {
    QSqlQuery query(db());
    if (!query.exec(sql)) {
        return errorFrom(query.lastError(), QStringLiteral("execute"));
    }
    return {};
}

contracts::Result<void> EngineDatabase::prepare(QSqlQuery& query, const QString& sql) {
    if (!query.prepare(sql)) {
        return errorFrom(query.lastError(), QStringLiteral("prepare"));
    }
    return {};
}

contracts::Error EngineDatabase::storageError(const QSqlError& error, const char* context) {
    return errorFrom(error, QString::fromLatin1(context));
}

contracts::Result<void> EngineDatabase::migrate() {
    Transaction transaction(*this);

    const auto createRegistry = execute(QStringLiteral(
        "CREATE TABLE IF NOT EXISTS schema_migrations ("
        " version INTEGER PRIMARY KEY NOT NULL,"
        " name TEXT NOT NULL,"
        " checksum TEXT NOT NULL,"
        " applied_at INTEGER NOT NULL)"));
    if (!createRegistry) return createRegistry;

    const QString checksum = checksumOf(detail::kEngineSchemaSql);
    QSqlQuery existing(db());
    const auto prepared = prepare(
        existing, QStringLiteral("SELECT checksum FROM schema_migrations WHERE version = ?"));
    if (!prepared) return prepared;
    existing.addBindValue(1);
    if (!existing.exec()) {
        return storageError(existing.lastError(), "read migration state");
    }

    if (existing.next()) {
        const QString applied = existing.value(0).toString();
        existing.finish();
        if (applied != checksum) {
            return contracts::Error(
                contracts::ErrorCode::StorageFailure,
                "migration 001 checksum mismatch: the embedded schema differs from the "
                "database (expected " +
                    checksum.toStdString() + ", found " + applied.toStdString() + ")");
        }
        return transaction.commit();
    }
    existing.finish();

    for (const QString& statement : splitStatements(QString::fromUtf8(detail::kEngineSchemaSql))) {
        const auto applied = execute(statement);
        if (!applied) return applied;
    }

    QSqlQuery insert(db());
    const auto preparedInsert = prepare(
        insert,
        QStringLiteral("INSERT INTO schema_migrations (version, name, checksum, applied_at)"
                       " VALUES (?, ?, ?, ?)"));
    if (!preparedInsert) return preparedInsert;
    insert.addBindValue(1);
    insert.addBindValue(QStringLiteral("001_initial"));
    insert.addBindValue(checksum);
    insert.addBindValue(QVariant::fromValue<qint64>(0));
    if (!insert.exec()) {
        return storageError(insert.lastError(), "record migration 001");
    }
    insert.finish();
    return transaction.commit();
}

}  // namespace nimbus::f1
