#include "nimbus/core/iam/IamStore.hpp"

#include "nimbus/core/iam/SecureToken.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QVariant>
#include <QUuid>
#include <QCryptographicHash>
#include "nimbus/core/iam/PolicyJson.hpp"

#include <atomic>

namespace nimbus::core::iam {
namespace contracts = nimbus::contracts;
using namespace nimbus::contracts;

namespace {

// Source exécutable du schéma. Le fichier database/schema/iam_001.sql en est le miroir.
const char* const kIamSchema[] = {
    "CREATE TABLE IF NOT EXISTS migrations (version INTEGER PRIMARY KEY, applied_at INTEGER NOT NULL)",
    "CREATE TABLE IF NOT EXISTS tenants (id TEXT PRIMARY KEY, name TEXT NOT NULL, created_at INTEGER NOT NULL, active INTEGER NOT NULL DEFAULT 1 CHECK(active IN (0,1)))",
    "CREATE TABLE IF NOT EXISTS users (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL REFERENCES tenants(id), name TEXT NOT NULL, secret_ref TEXT NOT NULL, active INTEGER NOT NULL DEFAULT 1 CHECK(active IN (0,1)), UNIQUE(tenant_id, name))",
    "CREATE TABLE IF NOT EXISTS groups (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL REFERENCES tenants(id), name TEXT NOT NULL, UNIQUE(tenant_id, name))",
    "CREATE TABLE IF NOT EXISTS group_members (group_id TEXT NOT NULL REFERENCES groups(id), user_id TEXT NOT NULL REFERENCES users(id), tenant_id TEXT NOT NULL, PRIMARY KEY(group_id, user_id))",
    "CREATE TABLE IF NOT EXISTS roles (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL REFERENCES tenants(id), name TEXT NOT NULL, max_actions TEXT NOT NULL DEFAULT '[]', max_cpu_milli INTEGER NOT NULL DEFAULT 0, max_ram_mib INTEGER NOT NULL DEFAULT 0, max_storage_mib INTEGER NOT NULL DEFAULT 0, max_spend INTEGER NOT NULL DEFAULT 0, UNIQUE(tenant_id, name))",
    "CREATE TABLE IF NOT EXISTS user_roles (user_id TEXT NOT NULL REFERENCES users(id), role_id TEXT NOT NULL REFERENCES roles(id), tenant_id TEXT NOT NULL, PRIMARY KEY(user_id, role_id))",
    "CREATE TABLE IF NOT EXISTS user_bounds (user_id TEXT PRIMARY KEY REFERENCES users(id), tenant_id TEXT NOT NULL REFERENCES tenants(id), max_actions TEXT NOT NULL, max_cpu_milli INTEGER NOT NULL, max_ram_mib INTEGER NOT NULL, max_storage_mib INTEGER NOT NULL, max_spend INTEGER NOT NULL)",
    "CREATE TABLE IF NOT EXISTS group_roles (group_id TEXT NOT NULL REFERENCES groups(id), role_id TEXT NOT NULL REFERENCES roles(id), tenant_id TEXT NOT NULL, PRIMARY KEY(group_id, role_id))",
    "CREATE TABLE IF NOT EXISTS policies (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL REFERENCES tenants(id), name TEXT NOT NULL, document TEXT NOT NULL, created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL)",
    "CREATE INDEX IF NOT EXISTS idx_policies_tenant ON policies(tenant_id)",
    "CREATE TABLE IF NOT EXISTS sessions (id TEXT PRIMARY KEY, token TEXT NOT NULL UNIQUE, tenant_id TEXT NOT NULL REFERENCES tenants(id), actor_id TEXT NOT NULL REFERENCES users(id), issued_at INTEGER NOT NULL, expires_at INTEGER NOT NULL, mfa_verified INTEGER NOT NULL CHECK(mfa_verified IN (0,1)), assumed_role TEXT NOT NULL DEFAULT '', assumption_nonce TEXT NOT NULL DEFAULT '', roles_json TEXT NOT NULL DEFAULT '[]', revoked INTEGER NOT NULL DEFAULT 0 CHECK(revoked IN (0,1)))",
    "CREATE INDEX IF NOT EXISTS idx_sessions_tenant ON sessions(tenant_id)",
    "CREATE TABLE IF NOT EXISTS role_assumptions (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL REFERENCES tenants(id), actor_id TEXT NOT NULL REFERENCES users(id), role_id TEXT NOT NULL REFERENCES roles(id), issued_at INTEGER NOT NULL, expires_at INTEGER NOT NULL, nonce TEXT NOT NULL UNIQUE, revoked INTEGER NOT NULL DEFAULT 0 CHECK(revoked IN (0,1)))",
    "INSERT OR IGNORE INTO migrations(version, applied_at) VALUES (1, 0)",
};

std::atomic<int> gConnectionCounter{0};

QString actionsToJson(const std::vector<std::string>& actions) {
    QJsonArray array;
    for (const auto& action : actions) array.append(QString::fromStdString(action));
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

std::vector<std::string> actionsFromJson(const QString& json) {
    std::vector<std::string> out;
    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray()) return out;
    for (const auto& value : doc.array()) {
        if (value.isString()) out.push_back(value.toString().toStdString());
    }
    return out;
}

QString rolesToJson(const std::vector<RoleId>& roles) {
    QJsonArray array;
    for (const auto& role : roles) array.append(QString::fromStdString(role.toString()));
    return QString::fromUtf8(QJsonDocument(array).toJson(QJsonDocument::Compact));
}

std::vector<RoleId> rolesFromJson(const QString& json) {
    std::vector<RoleId> out;
    const auto doc = QJsonDocument::fromJson(json.toUtf8());
    if (!doc.isArray()) return out;
    for (const auto& value : doc.array()) {
        if (value.isString()) {
            out.push_back(RoleId::fromString(value.toString().toStdString()));
        }
    }
    return out;
}

Error dbError(const QSqlQuery& query, const char* context) {
    return Error{ErrorCode::StorageFailure, std::string(context) + ": " +
                                                query.lastError().text().toStdString()};
}

Result<QSqlQuery> runPrepared(const QSqlDatabase& db, const QString& sql,
                              const QVariantList& values) {
    QSqlQuery query(db);
    if (!query.prepare(sql)) return dbError(query, "prepare");
    for (const auto& value : values) query.addBindValue(value);
    if (!query.exec()) return dbError(query, "exec");
    return query;
}

}  // namespace

IamStore::IamStore(const QString& databasePath) : path_(databasePath) {
    const QString connection =
        QStringLiteral("nimbus-iam-%1").arg(gConnectionCounter.fetch_add(1));
    db_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection);
    db_.setDatabaseName(path_);
    if (!db_.open()) {
        throw StorageException("IAM database open failed");
    }
    QSqlQuery query(db_);
    if (!query.exec(QStringLiteral("PRAGMA foreign_keys=ON")) ||
        !query.exec(QStringLiteral("PRAGMA journal_mode=WAL")) ||
        !query.exec(QStringLiteral("PRAGMA busy_timeout=2000")))
        throw StorageException("IAM database configuration failed");
    for (const char* statement : kIamSchema) {
        if (!query.exec(QString::fromUtf8(statement))) {
            throw StorageException("IAM schema initialization failed");
        }
    }
    if (!query.exec(QStringLiteral("SELECT max_storage_mib FROM roles LIMIT 0")))
        throw StorageException("incompatible IAM schema");
}

IamStore::~IamStore() {
    const QString name = db_.connectionName();
    db_.close();
    db_ = QSqlDatabase{};
    QSqlDatabase::removeDatabase(name);
}

bool IamStore::prepareAndExec(const QString& sql, const QVariantList& values) const {
    auto query = runPrepared(db_, sql, values);
    return query.isOk();
}

Result<TenantId> IamStore::createTenant(const std::string& name, Tick now) {
    if (name.empty() || name.size() > 128) {
        return Error{ErrorCode::InvalidArgument, "invalid tenant name"};
    }
    const TenantId id = makeSecureId<TenantId>();
    auto query = runPrepared(db_,
        QStringLiteral("INSERT INTO tenants(id,name,created_at,active) VALUES(?,?,?,1)"),
        {QString::fromStdString(id.toString()), QString::fromStdString(name),
         static_cast<qint64>(now)});
    if (!query) return query.error();
    return id;
}

Result<UserId> IamStore::createUser(const TenantId& tenant, const std::string& name,
                                    const std::string& secretRef) {
    if (!tenant.isValid() || name.empty() || name.size() > 128 || secretRef.empty()) {
        return Error{ErrorCode::InvalidArgument, "invalid user input"};
    }
    const UserId id = makeSecureId<UserId>();
    auto query = runPrepared(db_,
        QStringLiteral("INSERT INTO users(id,tenant_id,name,secret_ref,active) VALUES(?,?,?,?,1)"),
        {QString::fromStdString(id.toString()), QString::fromStdString(tenant.toString()),
         QString::fromStdString(name), QString::fromStdString(secretRef)});
    if (!query) {
        if (query.error().code == ErrorCode::StorageFailure) {
            return Error{ErrorCode::Conflict, "user already exists"};
        }
        return query.error();
    }
    return id;
}

Result<GroupId> IamStore::createGroup(const TenantId& tenant, const std::string& name) {
    const GroupId id = makeSecureId<GroupId>();
    auto query = runPrepared(db_,
        QStringLiteral("INSERT INTO groups(id,tenant_id,name) VALUES(?,?,?)"),
        {QString::fromStdString(id.toString()), QString::fromStdString(tenant.toString()),
         QString::fromStdString(name)});
    if (!query) return query.error();
    return id;
}

Result<void> IamStore::addUserToGroup(const TenantId& tenant, const UserId& user,
                                      const GroupId& group) {
    auto valid = runPrepared(db_, QStringLiteral("SELECT 1 FROM users u JOIN groups g ON g.tenant_id=u.tenant_id WHERE u.id=? AND g.id=? AND u.tenant_id=?"),
        {QString::fromStdString(user.toString()), QString::fromStdString(group.toString()), QString::fromStdString(tenant.toString())});
    if (!valid || !valid.value().next()) return Error{ErrorCode::NotFound, "association unavailable"};
    if (!prepareAndExec(
            QStringLiteral("INSERT INTO group_members(group_id,user_id,tenant_id) VALUES(?,?,?)"),
            {QString::fromStdString(group.toString()), QString::fromStdString(user.toString()),
             QString::fromStdString(tenant.toString())})) {
        return Error{ErrorCode::StorageFailure, "addUserToGroup"};
    }
    return Result<void>{};
}

Result<RoleId> IamStore::createRole(const TenantId& tenant, const std::string& name,
                                     const PermissionBound& bound) {
    if (!validPermissionBound(bound))
        return Error{ErrorCode::ValidationFailed, "invalid bound"};
    const RoleId id = makeSecureId<RoleId>();
    auto query = runPrepared(db_,
        QStringLiteral("INSERT INTO roles(id,tenant_id,name,max_actions,max_cpu_milli,max_ram_mib,max_storage_mib,max_spend) "
                       "VALUES(?,?,?,?,?,?,?,?)"),
        {QString::fromStdString(id.toString()), QString::fromStdString(tenant.toString()),
         QString::fromStdString(name), actionsToJson(bound.maxActions),
         static_cast<qint64>(bound.maxResources.cpuMilli),
          static_cast<qint64>(bound.maxResources.ramMiB),
          static_cast<qint64>(bound.maxResources.storageMiB), static_cast<qint64>(bound.maxSpend)});
    if (!query) return query.error();
    return id;
}

Result<void> IamStore::attachRoleToUser(const TenantId& tenant, const UserId& user,
                                        const RoleId& role) {
    auto valid = runPrepared(db_, QStringLiteral("SELECT 1 FROM users u JOIN roles r ON r.tenant_id=u.tenant_id WHERE u.id=? AND r.id=? AND u.tenant_id=?"),
        {QString::fromStdString(user.toString()), QString::fromStdString(role.toString()), QString::fromStdString(tenant.toString())});
    if (!valid || !valid.value().next()) return Error{ErrorCode::NotFound, "association unavailable"};
    if (!prepareAndExec(
            QStringLiteral("INSERT INTO user_roles(user_id,role_id,tenant_id) VALUES(?,?,?)"),
            {QString::fromStdString(user.toString()), QString::fromStdString(role.toString()),
             QString::fromStdString(tenant.toString())})) {
        return Error{ErrorCode::StorageFailure, "attachRoleToUser"};
    }
    return Result<void>{};
}

Result<void> IamStore::attachRoleToGroup(const TenantId& tenant, const GroupId& group,
                                         const RoleId& role) {
    auto valid = runPrepared(db_, QStringLiteral("SELECT 1 FROM groups g JOIN roles r ON r.tenant_id=g.tenant_id WHERE g.id=? AND r.id=? AND g.tenant_id=?"),
        {QString::fromStdString(group.toString()), QString::fromStdString(role.toString()), QString::fromStdString(tenant.toString())});
    if (!valid || !valid.value().next()) return Error{ErrorCode::NotFound, "association unavailable"};
    if (!prepareAndExec(
            QStringLiteral("INSERT INTO group_roles(group_id,role_id,tenant_id) VALUES(?,?,?)"),
            {QString::fromStdString(group.toString()), QString::fromStdString(role.toString()),
             QString::fromStdString(tenant.toString())})) {
        return Error{ErrorCode::StorageFailure, "attachRoleToGroup"};
    }
    return Result<void>{};
}

Result<void> IamStore::putPolicy(const PolicyDocument& document, Tick now) {
    for (const auto& id : document.attachedUsers) {
        const auto user = userById(id);
        if (!user || user.value().tenant != document.tenant)
            return Error{ErrorCode::ValidationFailed, "policy user unavailable"};
    }
    for (const auto& id : document.attachedRoles) {
        const auto role = roleById(id);
        if (!role || role.value().tenant != document.tenant)
            return Error{ErrorCode::ValidationFailed, "policy role unavailable"};
    }
    // PolicyDocument::toJson() (contract) does not include attachments, so they are
    // added here without changing the shared contract.
    QJsonObject root = document.toJson();
    QJsonArray users;
    for (const auto& user : document.attachedUsers) {
        users.append(QString::fromStdString(user.toString()));
    }
    QJsonArray roles;
    for (const auto& role : document.attachedRoles) {
        roles.append(QString::fromStdString(role.toString()));
    }
    root.insert(QStringLiteral("attachedUsers"), users);
    root.insert(QStringLiteral("attachedRoles"), roles);
    const QByteArray json = QJsonDocument(root).toJson(QJsonDocument::Compact);
    if (!prepareAndExec(
            QStringLiteral("INSERT OR REPLACE INTO policies(id,tenant_id,name,document,created_at,updated_at) "
                           "VALUES(?,?,?,?,?,?)"),
            {QString::fromStdString(document.id.toString()),
             QString::fromStdString(document.tenant.toString()),
             QString::fromStdString(document.name), QString::fromUtf8(json),
             static_cast<qint64>(now), static_cast<qint64>(now)})) {
        return Error{ErrorCode::StorageFailure, "putPolicy"};
    }
    return Result<void>{};
}

Result<SessionId> IamStore::insertSession(const SessionRecord& session) {
    const auto actor = userById(session.actor);
    if (!actor || actor.value().tenant != session.tenant || !actor.value().active ||
        !session.id.isValid() || session.token.size() != 64 ||
        session.issuedAt < 0 || session.expiresAt <= session.issuedAt)
        return Error{ErrorCode::ValidationFailed, "invalid session"};
    if (session.assumedRole) {
        auto grant = runPrepared(db_, QStringLiteral(
            "SELECT 1 FROM role_assumptions WHERE tenant_id=? AND actor_id=? AND role_id=? "
            "AND nonce=? AND revoked=0 AND issued_at<=? AND expires_at>=?"),
            {QString::fromStdString(session.tenant.toString()), QString::fromStdString(session.actor.toString()),
             QString::fromStdString(session.assumedRole->toString()),
             QString::fromStdString(session.assumptionNonce), static_cast<qint64>(session.issuedAt),
             static_cast<qint64>(session.expiresAt)});
        if (!grant || !grant.value().next())
            return Error{ErrorCode::ValidationFailed, "session grant unavailable"};
    } else if (!session.assumptionNonce.empty()) {
        return Error{ErrorCode::ValidationFailed, "unexpected session grant"};
    }
    auto query = runPrepared(
        db_,
        QStringLiteral("INSERT INTO sessions(id,token,tenant_id,actor_id,issued_at,expires_at,"
                       "mfa_verified,assumed_role,assumption_nonce,roles_json,revoked) "
                       "VALUES(?,?,?,?,?,?,?,?,?,?,0)"),
         {QString::fromStdString(session.id.toString()), QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(session.token), QCryptographicHash::Sha256).toHex()),
         QString::fromStdString(session.tenant.toString()),
         QString::fromStdString(session.actor.toString()),
         static_cast<qint64>(session.issuedAt), static_cast<qint64>(session.expiresAt),
         session.mfaVerified ? 1 : 0,
         QString::fromStdString(session.assumedRole ? session.assumedRole->toString() : ""),
         QString::fromStdString(session.assumptionNonce), rolesToJson(session.roles)});
    if (!query) return query.error();
    return session.id;
}

SessionRecord IamStore::sessionFromQuery(const QSqlQuery& query) {
    SessionRecord session;
    session.id = SessionId::fromString(query.value("id").toString().toStdString());
    session.tenant = TenantId::fromString(query.value("tenant_id").toString().toStdString());
    session.actor = UserId::fromString(query.value("actor_id").toString().toStdString());
    session.issuedAt = static_cast<Tick>(query.value("issued_at").toLongLong());
    session.expiresAt = static_cast<Tick>(query.value("expires_at").toLongLong());
    session.mfaVerified = query.value("mfa_verified").toInt() != 0;
    const QString assumed = query.value("assumed_role").toString();
    if (!assumed.isEmpty()) session.assumedRole = RoleId::fromString(assumed.toStdString());
    session.assumptionNonce = query.value("assumption_nonce").toString().toStdString();
    session.roles = rolesFromJson(query.value("roles_json").toString());
    session.revoked = query.value("revoked").toInt() != 0;
    return session;
}

Result<SessionRecord> IamStore::sessionByToken(const std::string& token) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM sessions WHERE token=?"),
                              {QString::fromLatin1(QCryptographicHash::hash(QByteArray::fromStdString(token), QCryptographicHash::Sha256).toHex())});
    if (!query) return query.error();
    if (!query.value().next()) return Error{ErrorCode::NotFound, "session unavailable"};
    return sessionFromQuery(query.value());
}

Result<SessionRecord> IamStore::sessionById(const SessionId& id) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM sessions WHERE id=?"),
                             {QString::fromStdString(id.toString())});
    if (!query) return query.error();
    if (!query.value().next()) return Error{ErrorCode::NotFound, "session unavailable"};
    return sessionFromQuery(query.value());
}

Result<void> IamStore::revokeSession(const TenantId& tenant, const SessionId& id) {
    if (!prepareAndExec(
            QStringLiteral("UPDATE sessions SET revoked=1 WHERE id=? AND tenant_id=?"),
            {QString::fromStdString(id.toString()), QString::fromStdString(tenant.toString())})) {
        return Error{ErrorCode::StorageFailure, "revokeSession"};
    }
    return Result<void>{};
}

Result<void> IamStore::insertAssumption(const AssumptionRecord& assumption) {
    const auto actor = userById(assumption.actor);
    const auto role = roleById(assumption.role);
    if (!actor || !role || actor.value().tenant != assumption.tenant ||
        role.value().tenant != assumption.tenant || !actor.value().active ||
        assumption.nonce.empty() || assumption.issuedAt < 0 ||
        assumption.expiresAt <= assumption.issuedAt)
        return Error{ErrorCode::ValidationFailed, "invalid assumption"};
    if (!prepareAndExec(
            QStringLiteral("INSERT INTO role_assumptions(id,tenant_id,actor_id,role_id,issued_at,"
                           "expires_at,nonce,revoked) VALUES(?,?,?,?,?,?,?,0)"),
            {QString::fromStdString(assumption.id),
             QString::fromStdString(assumption.tenant.toString()),
             QString::fromStdString(assumption.actor.toString()),
             QString::fromStdString(assumption.role.toString()),
             static_cast<qint64>(assumption.issuedAt), static_cast<qint64>(assumption.expiresAt),
             QString::fromStdString(assumption.nonce)})) {
        return Error{ErrorCode::StorageFailure, "insertAssumption"};
    }
    return Result<void>{};
}

Result<SessionId> IamStore::insertAssumedSession(const AssumptionRecord& a,
                                               const SessionRecord& session) {
    if (!db_.transaction()) return Error{ErrorCode::StorageFailure, "begin assumption"};
    const auto grant = insertAssumption(a);
    if (!grant) { db_.rollback(); return grant.error(); }
    const auto result = insertSession(session);
    if (!result) { db_.rollback(); return result.error(); }
    if (!db_.commit()) { db_.rollback(); return Error{ErrorCode::StorageFailure, "commit assumption"}; }
    return result;
}

Result<void> IamStore::setUserBound(const TenantId& tenant, const UserId& user,
                                   const PermissionBound& bound) {
    const auto account = userById(user);
    if (!account || account.value().tenant != tenant)
        return Error{ErrorCode::NotFound, "user unavailable"};
    if (!validPermissionBound(bound))
        return Error{ErrorCode::ValidationFailed, "invalid bound"};
    auto q = runPrepared(db_, QStringLiteral("INSERT OR REPLACE INTO user_bounds VALUES(?,?,?,?,?,?,?)"),
        {QString::fromStdString(user.toString()), QString::fromStdString(tenant.toString()),
         actionsToJson(bound.maxActions), static_cast<qint64>(bound.maxResources.cpuMilli),
         static_cast<qint64>(bound.maxResources.ramMiB), static_cast<qint64>(bound.maxResources.storageMiB),
         static_cast<qint64>(bound.maxSpend)});
    if (!q) return q.error();
    return {};
}

Result<std::optional<PermissionBound>> IamStore::userBound(const TenantId& tenant,
                                                          const UserId& user) const {
    auto q = runPrepared(db_, QStringLiteral("SELECT * FROM user_bounds WHERE tenant_id=? AND user_id=?"),
        {QString::fromStdString(tenant.toString()), QString::fromStdString(user.toString())});
    if (!q) return q.error();
    if (!q.value().next()) return std::optional<PermissionBound>{};
    PermissionBound b;
    b.maxActions = actionsFromJson(q.value().value("max_actions").toString());
    b.maxResources = Capacity{q.value().value("max_cpu_milli").toLongLong(),
                             q.value().value("max_ram_mib").toLongLong(),
                             q.value().value("max_storage_mib").toLongLong()};
    b.maxSpend = q.value().value("max_spend").toLongLong();
    if (!validPermissionBound(b) ||
        actionsToJson(b.maxActions) != q.value().value("max_actions").toString())
        return Error{ErrorCode::StorageFailure, "invalid stored user bound"};
    return std::optional<PermissionBound>{b};
}

Result<void> IamStore::revokeAssumption(const TenantId& tenant, const std::string& nonce) {
    if (!prepareAndExec(
            QStringLiteral("UPDATE role_assumptions SET revoked=1 WHERE nonce=? AND tenant_id=?"),
            {QString::fromStdString(nonce), QString::fromStdString(tenant.toString())})) {
        return Error{ErrorCode::StorageFailure, "revokeAssumption"};
    }
    return Result<void>{};
}

UserRecord IamStore::userFromQuery(const QSqlQuery& query) {
    UserRecord user;
    user.id = UserId::fromString(query.value("id").toString().toStdString());
    user.tenant = TenantId::fromString(query.value("tenant_id").toString().toStdString());
    user.name = query.value("name").toString().toStdString();
    user.secretRef = query.value("secret_ref").toString().toStdString();
    user.active = query.value("active").toInt() != 0;
    return user;
}

Result<UserRecord> IamStore::userById(const UserId& id) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT u.* FROM users u JOIN tenants t ON t.id=u.tenant_id WHERE u.id=? AND t.active=1"),
                             {QString::fromStdString(id.toString())});
    if (!query) return query.error();
    if (!query.value().next()) return Error{ErrorCode::NotFound, "user unavailable"};
    return userFromQuery(query.value());
}

Result<RoleRecord> IamStore::roleById(const RoleId& id) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM roles WHERE id=?"),
                             {QString::fromStdString(id.toString())});
    if (!query) return query.error();
    if (!query.value().next()) return Error{ErrorCode::NotFound, "role unavailable"};
    const auto role = roleFromQuery(query.value());
    if (!validPermissionBound(role.bound) ||
        actionsToJson(role.bound.maxActions) != query.value().value("max_actions").toString())
        return Error{ErrorCode::StorageFailure, "invalid stored role bound"};
    return role;
}

Result<std::vector<UserRecord>> IamStore::users() const {
    auto query = runPrepared(db_, QStringLiteral("SELECT u.* FROM users u JOIN tenants t ON t.id=u.tenant_id WHERE t.active=1 ORDER BY u.name"), {});
    if (!query) return query.error();
    std::vector<UserRecord> out;
    while (query.value().next()) out.push_back(userFromQuery(query.value()));
    return out;
}

Result<std::vector<GroupRecord>> IamStore::groups() const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM groups ORDER BY name"), {});
    if (!query) return query.error();
    std::vector<GroupRecord> out;
    while (query.value().next()) {
        GroupRecord group;
        group.id = GroupId::fromString(query.value().value("id").toString().toStdString());
        group.tenant = TenantId::fromString(query.value().value("tenant_id").toString().toStdString());
        group.name = query.value().value("name").toString().toStdString();
        out.push_back(std::move(group));
    }
    return out;
}

RoleRecord IamStore::roleFromQuery(const QSqlQuery& query) {
    RoleRecord role;
    role.id = RoleId::fromString(query.value("id").toString().toStdString());
    role.tenant = TenantId::fromString(query.value("tenant_id").toString().toStdString());
    role.name = query.value("name").toString().toStdString();
    role.bound.maxActions = actionsFromJson(query.value("max_actions").toString());
    role.bound.maxResources.cpuMilli = query.value("max_cpu_milli").toLongLong();
    role.bound.maxResources.ramMiB = query.value("max_ram_mib").toLongLong();
    role.bound.maxResources.storageMiB = query.value("max_storage_mib").toLongLong();
    role.bound.maxSpend = query.value("max_spend").toLongLong();
    return role;
}

Result<std::vector<RoleRecord>> IamStore::roles() const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM roles ORDER BY name"), {});
    if (!query) return query.error();
    std::vector<RoleRecord> out;
    while (query.value().next()) {
        const auto role = roleFromQuery(query.value());
        if (!validPermissionBound(role.bound) ||
            actionsToJson(role.bound.maxActions) != query.value().value("max_actions").toString())
            return Error{ErrorCode::StorageFailure, "invalid stored role bound"};
        out.push_back(role);
    }
    return out;
}

Result<std::vector<PolicyDocument>> IamStore::policies() const {
    auto query = runPrepared(db_, QStringLiteral("SELECT id,tenant_id,document FROM policies"), {});
    if (!query) return query.error();
    std::vector<PolicyDocument> out;
    while (query.value().next()) {
        const auto json = query.value().value("document").toString().toUtf8();
        const auto doc = QJsonDocument::fromJson(json);
        if (!doc.isObject()) return Error{ErrorCode::StorageFailure, "invalid stored policy"};
        const auto parsed = parsePolicyJson(json,
            TenantId::fromString(query.value().value("tenant_id").toString().toStdString()),
            PolicyId::fromString(query.value().value("id").toString().toStdString()));
        if (!parsed) return Error{ErrorCode::StorageFailure, "invalid stored policy"};
        out.push_back(parsed.value());
    }
    return out;
}

Result<std::vector<RoleId>> IamStore::rolesOfUser(const UserId& user) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT a.role_id FROM user_roles a JOIN users u ON u.id=a.user_id AND u.tenant_id=a.tenant_id JOIN roles r ON r.id=a.role_id AND r.tenant_id=a.tenant_id WHERE u.id=?"),
                             {QString::fromStdString(user.toString())});
    if (!query) return query.error();
    std::vector<RoleId> out;
    while (query.value().next()) {
        out.push_back(RoleId::fromString(query.value().value(0).toString().toStdString()));
    }
    return out;
}

Result<std::vector<RoleId>> IamStore::rolesOfGroup(const GroupId& group) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT a.role_id FROM group_roles a JOIN groups g ON g.id=a.group_id AND g.tenant_id=a.tenant_id JOIN roles r ON r.id=a.role_id AND r.tenant_id=a.tenant_id WHERE g.id=?"),
                             {QString::fromStdString(group.toString())});
    if (!query) return query.error();
    std::vector<RoleId> out;
    while (query.value().next()) {
        out.push_back(RoleId::fromString(query.value().value(0).toString().toStdString()));
    }
    return out;
}

Result<std::vector<GroupId>> IamStore::groupsOfUser(const UserId& user) const {
    auto query = runPrepared(db_, QStringLiteral("SELECT a.group_id FROM group_members a JOIN users u ON u.id=a.user_id AND u.tenant_id=a.tenant_id JOIN groups g ON g.id=a.group_id AND g.tenant_id=a.tenant_id WHERE u.id=?"),
                             {QString::fromStdString(user.toString())});
    if (!query) return query.error();
    std::vector<GroupId> out;
    while (query.value().next()) {
        out.push_back(GroupId::fromString(query.value().value(0).toString().toStdString()));
    }
    return out;
}

Result<std::vector<AssumptionRecord>> IamStore::assumptions() const {
    auto query = runPrepared(db_, QStringLiteral("SELECT * FROM role_assumptions"), {});
    if (!query) return query.error();
    std::vector<AssumptionRecord> out;
    while (query.value().next()) {
        AssumptionRecord record;
        record.id = query.value().value("id").toString().toStdString();
        record.tenant = TenantId::fromString(query.value().value("tenant_id").toString().toStdString());
        record.actor = UserId::fromString(query.value().value("actor_id").toString().toStdString());
        record.role = RoleId::fromString(query.value().value("role_id").toString().toStdString());
        record.issuedAt = static_cast<Tick>(query.value().value("issued_at").toLongLong());
        record.expiresAt = static_cast<Tick>(query.value().value("expires_at").toLongLong());
        record.nonce = query.value().value("nonce").toString().toStdString();
        record.revoked = query.value().value("revoked").toInt() != 0;
        out.push_back(std::move(record));
    }
    return out;
}

}  // namespace nimbus::core::iam
