#include "nimbus/core/secretvault/SecretVault.hpp"

#include <QJsonArray>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <openssl/evp.h>
#include <openssl/rand.h>

#include <atomic>

#include "nimbus/core/iam/SecureToken.hpp"

namespace nimbus::core::secrets {
namespace contracts = nimbus::contracts;
using namespace nimbus::contracts;

namespace {

const char* const kSchema[] = {
    "CREATE TABLE IF NOT EXISTS tenant_keys (tenant_id TEXT PRIMARY KEY, wrapped_key TEXT NOT NULL, "
    "wrap_nonce TEXT NOT NULL, wrap_tag TEXT NOT NULL, created_at INTEGER NOT NULL)",
    "CREATE TABLE IF NOT EXISTS secrets (id TEXT PRIMARY KEY, tenant_id TEXT NOT NULL, name TEXT NOT NULL, "
    "current_version INTEGER NOT NULL, created_at INTEGER NOT NULL, rotated_at INTEGER NOT NULL, "
    "UNIQUE(tenant_id, name))",
    "CREATE INDEX IF NOT EXISTS idx_secrets_tenant ON secrets(tenant_id)",
    "CREATE TABLE IF NOT EXISTS secret_versions (secret_id TEXT NOT NULL REFERENCES secrets(id), "
    "version INTEGER NOT NULL, ciphertext TEXT NOT NULL, nonce TEXT NOT NULL, tag TEXT NOT NULL, "
    "created_at INTEGER NOT NULL, active INTEGER NOT NULL CHECK(active IN (0,1)), "
    "PRIMARY KEY(secret_id, version))",
};

std::atomic<int> gCounter{0};

QByteArray aadFor(const TenantId& tenant, const SecretId& id, std::uint32_t version) {
    return QByteArray("nimbus.f8.v1|") + QByteArray::fromStdString(tenant.toString()) + '|' +
           QByteArray::fromStdString(id.toString()) + '|' + QByteArray::number(version);
}

bool validName(const std::string& name) {
    return !name.empty() && name.size() <= 128;
}

bool validPlaintext(const std::string& value) {
    return !value.empty() && value.size() <= 65536;
}

Error fail(ErrorCode code, const char* what) { return Error{code, what}; }

}  // namespace

QByteArray SecretEnvelope::newKey() {
    QByteArray key(32, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(key.data()), key.size()) != 1) return {};
    return key;
}

Result<std::string> SecretEnvelope::sealWith(const QByteArray& wrappingKey,
                                             const QByteArray& payload, const QByteArray& aad) {
    if (wrappingKey.size() != 32 || payload.isEmpty()) {
        return fail(ErrorCode::InvalidArgument, "wrap input");
    }
    QByteArray nonce(12, Qt::Uninitialized);
    if (RAND_bytes(reinterpret_cast<unsigned char*>(nonce.data()), nonce.size()) != 1) {
        return fail(ErrorCode::StorageFailure, "csprng");
    }
    QByteArray output(payload.size() + 16, Qt::Uninitialized);
    int length = 0;
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return fail(ErrorCode::StorageFailure, "cipher alloc");
    const bool ok = EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
                    EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, nonce.size(), nullptr) == 1 &&
                    EVP_EncryptInit_ex(ctx, nullptr, nullptr,
                                       reinterpret_cast<const unsigned char*>(wrappingKey.constData()),
                                       reinterpret_cast<const unsigned char*>(nonce.constData())) == 1 &&
                    (aad.isEmpty() ||
                     EVP_EncryptUpdate(ctx, nullptr, &length,
                                       reinterpret_cast<const unsigned char*>(aad.constData()),
                                       aad.size()) == 1) &&
                    EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char*>(output.data()), &length,
                                      reinterpret_cast<const unsigned char*>(payload.constData()),
                                      payload.size()) == 1;
    int finalLength = 0;
    const bool finalOk = ok && EVP_EncryptFinal_ex(
                                    ctx, reinterpret_cast<unsigned char*>(output.data()) + length,
                                    &finalLength) == 1;
    QByteArray tag(16, Qt::Uninitialized);
    const bool tagOk = finalOk &&
                       EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, tag.size(), tag.data()) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!tagOk) {
        output.fill('\0');
        tag.fill('\0');
        return fail(ErrorCode::StorageFailure, "seal");
    }
    output.resize(length + finalLength);
    return (nonce + output + tag).toBase64().toStdString();
}

Result<QByteArray> SecretEnvelope::openWith(const QByteArray& wrappingKey,
                                            const std::string& sealed, const QByteArray& aad) {
    if (wrappingKey.size() != 32) return fail(ErrorCode::InvalidArgument, "unwrap key");
    const QByteArray raw = QByteArray::fromBase64(QByteArray::fromStdString(sealed));
    if (raw.size() < 12 + 16) return fail(ErrorCode::ValidationFailed, "sealed format");
    const QByteArray nonce = raw.left(12);
    const QByteArray tag = raw.right(16);
    const QByteArray ciphertext = raw.mid(12, raw.size() - 28);
    QByteArray output(ciphertext.size() + 16, Qt::Uninitialized);
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return fail(ErrorCode::StorageFailure, "cipher alloc");
    int length = 0;
    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, nonce.size(), nullptr) == 1 &&
              EVP_DecryptInit_ex(ctx, nullptr, nullptr,
                                 reinterpret_cast<const unsigned char*>(wrappingKey.constData()),
                                 reinterpret_cast<const unsigned char*>(nonce.constData())) == 1 &&
              (aad.isEmpty() ||
               EVP_DecryptUpdate(ctx, nullptr, &length,
                                 reinterpret_cast<const unsigned char*>(aad.constData()),
                                 aad.size()) == 1) &&
              EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char*>(output.data()), &length,
                                reinterpret_cast<const unsigned char*>(ciphertext.constData()),
                                ciphertext.size()) == 1 &&
              EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, tag.size(),
                                  const_cast<char*>(tag.constData())) == 1;
    int finalLength = 0;
    const bool finalOk = ok && EVP_DecryptFinal_ex(
                                    ctx, reinterpret_cast<unsigned char*>(output.data()) + length,
                                    &finalLength) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!finalOk) {
        output.fill('\0');
        return fail(ErrorCode::ValidationFailed, "integrity check failed");
    }
    output.resize(length + finalLength);
    return output;
}

Result<std::string> SecretEnvelope::encrypt(const TenantId& tenant, const std::string& plaintext) {
    if (key_.size() != 32 || !validPlaintext(plaintext)) {
        return fail(ErrorCode::InvalidArgument, "encrypt input");
    }
    static const SecretId placeholder{};
    return sealWith(key_, QByteArray::fromStdString(plaintext), aadFor(tenant, placeholder, 0));
}

Result<std::string> SecretEnvelope::decrypt(const TenantId& tenant, const std::string& sealed) {
    static const SecretId placeholder{};
    const auto opened = openWith(key_, sealed, aadFor(tenant, placeholder, 0));
    if (!opened) return opened.error();
    return opened.value().toStdString();
}

SecretStore::SecretStore(const QString& path, QByteArray masterKey, const ISimClock& clock,
                         iam::IamService& iam)
    : master_(std::move(masterKey)), clock_(clock), iam_(iam) {
    if (master_.size() != 32) throw ValidationException("invalid master key");
    connection_ = QStringLiteral("nimbus-secrets-%1").arg(gCounter.fetch_add(1));
    db_ = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connection_);
    db_.setDatabaseName(path);
    if (!db_.open()) throw StorageException("secrets database");
    QSqlQuery query(db_);
    query.exec(QStringLiteral("PRAGMA journal_mode=WAL"));
    query.exec(QStringLiteral("PRAGMA foreign_keys=ON"));
    query.exec(QStringLiteral("PRAGMA busy_timeout=2000"));
    for (const char* sql : kSchema) {
        if (!query.exec(QString::fromUtf8(sql))) throw StorageException("secrets schema");
    }
}

SecretStore::~SecretStore() {
    const QString name = connection_;
    db_.close();
    db_ = QSqlDatabase{};
    QSqlDatabase::removeDatabase(name);
    if (!master_.isEmpty()) OPENSSL_cleanse(master_.data(), static_cast<std::size_t>(master_.size()));
}

bool SecretStore::prepare(const QString& sql, const QVariantList& values) const {
    QSqlQuery query(db_);
    if (!query.prepare(sql)) return false;
    for (const auto& value : values) query.addBindValue(value);
    return query.exec();
}

Result<QByteArray> SecretStore::tenantKey(const TenantId& tenant) {
    if (!tenant.isValid()) return fail(ErrorCode::InvalidArgument, "tenant");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT wrapped_key,wrap_nonce,wrap_tag FROM tenant_keys WHERE tenant_id=?"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(tenant.toString()));
    if (!query.exec()) return fail(ErrorCode::StorageFailure, "query");
    if (!query.next()) {
        const QByteArray key = SecretEnvelope::newKey();
        if (key.size() != 32) return fail(ErrorCode::StorageFailure, "csprng");
        const QByteArray aad = QByteArray("nimbus.f8.key.v1|") + QByteArray::fromStdString(tenant.toString());
        const auto sealed = SecretEnvelope::sealWith(master_, key, aad);
        if (!sealed) return sealed.error();
        const QByteArray raw = QByteArray::fromBase64(QByteArray::fromStdString(sealed.value()));
        if (!prepare(QStringLiteral("INSERT INTO tenant_keys VALUES(?,?,?,?,?)"),
                     {QString::fromStdString(tenant.toString()), raw.mid(12, raw.size() - 28).toBase64(),
                      raw.left(12).toBase64(), raw.right(16).toBase64(),
                      static_cast<qlonglong>(clock_.now())})) {
            return fail(ErrorCode::StorageFailure, "store tenant key");
        }
        return key;
    }
    QByteArray raw;
    raw.append(QByteArray::fromBase64(query.value("wrap_nonce").toString().toUtf8()));
    raw.append(QByteArray::fromBase64(query.value("wrapped_key").toString().toUtf8()));
    raw.append(QByteArray::fromBase64(query.value("wrap_tag").toString().toUtf8()));
    const QByteArray aad = QByteArray("nimbus.f8.key.v1|") + QByteArray::fromStdString(tenant.toString());
    return SecretEnvelope::openWith(master_, raw.toBase64().toStdString(), aad);
}

Decision SecretStore::authorize(const AuthContext& context, const SecretId& id,
                                const char* action) const {
    return iam_.can(context, action, ResourceId(id.raw()), "secret", {});
}

bool SecretStore::record(const AuthContext& context, const SecretId& id, const char* method,
                         ErrorCode result) const {
    if (!audit_) return true;
    AuditEvent event;
    event.at = clock_.now();
    event.tenant = context.tenant;
    event.actor = context.actor;
    event.method = method;
    event.path = "/secrets/" + id.toString();
    event.result = result;
    event.requestHash = iam::SecureRandom::hex(32);  // public correlation, not a secret hash
    try { return bool(audit_->append(event)); } catch (...) { return false; }
}

Result<SecretId> SecretStore::put(const AuthContext& context, const std::string& name,
                                  const std::string& plaintext) {
    if (!validName(name) || !validPlaintext(plaintext)) {
        return fail(ErrorCode::InvalidArgument, "invalid secret input");
    }
    const SecretId id = iam::makeSecureId<SecretId>();
    const auto decision = authorize(context, id, "nimbus:secret:write");
    if (!decision.allowed) {
        (void)record(context, id, "PUT", ErrorCode::Forbidden);
        return fail(ErrorCode::Forbidden, "secret write denied");
    }
    const auto key = tenantKey(context.tenant);
    if (!key) return key.error();
    const auto sealed = SecretEnvelope::sealWith(key.value(), QByteArray::fromStdString(plaintext),
                                                  aadFor(context.tenant, id, 1));
    if (!sealed) return sealed.error();
    const QByteArray raw = QByteArray::fromBase64(QByteArray::fromStdString(sealed.value()));
    const auto now = static_cast<qlonglong>(clock_.now());
    if (!db_.transaction()) return fail(ErrorCode::StorageFailure, "transaction");
    const bool stored =
        prepare(QStringLiteral("INSERT INTO secrets VALUES(?,?,?,?,?,?)"),
                {QString::fromStdString(id.toString()), QString::fromStdString(context.tenant.toString()),
                 QString::fromStdString(name), 1, now, now}) &&
        prepare(QStringLiteral("INSERT INTO secret_versions VALUES(?,?,?,?,?,?,1)"),
                QVariantList{QString::fromStdString(id.toString()), 1,
                 raw.mid(12, raw.size() - 28).toBase64(), raw.left(12).toBase64(),
                 raw.right(16).toBase64(), now});
    if (!stored || !db_.commit()) {
        db_.rollback();
        return fail(ErrorCode::StorageFailure, "store secret");
    }
    if (!record(context, id, "PUT", ErrorCode::Ok)) {
        return fail(ErrorCode::StorageFailure, "audit delivery failed");
    }
    return id;
}

Result<std::string> SecretStore::get(const AuthContext& context, const SecretId& id,
                                     std::uint32_t version) {
    if (!id.isValid()) return fail(ErrorCode::InvalidArgument, "invalid secret id");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT tenant_id FROM secrets WHERE id=?"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(id.toString()));
    if (!query.exec() || !query.next()) {
        (void)record(context, id, "GET", ErrorCode::NotFound);
        return fail(ErrorCode::NotFound, "secret unavailable");
    }
    const auto owner = TenantId::fromString(query.value(0).toString().toStdString());
    if (owner != context.tenant) {
        (void)record(context, id, "GET", ErrorCode::NotFound);
        return fail(ErrorCode::NotFound, "secret unavailable");  // uniform, no existence oracle
    }
    query.finish();
    const auto decision = authorize(context, id, "nimbus:secret:read");
    if (!decision.allowed) {
        (void)record(context, id, "GET", ErrorCode::Forbidden);
        return fail(ErrorCode::Forbidden, "secret read denied");
    }
    const auto key = tenantKey(context.tenant);
    if (!key) return key.error();
    QByteArray ciphertext, nonce, tag;
    std::uint32_t selected = version;
    if (selected == 0) {
        QSqlQuery active(db_);
        if (!active.prepare(QStringLiteral("SELECT version FROM secret_versions WHERE secret_id=? AND active=1"))) {
            return fail(ErrorCode::StorageFailure, "prepare active");
        }
        active.addBindValue(QString::fromStdString(id.toString()));
        if (!active.exec() || !active.next()) {
            return fail(ErrorCode::NotFound, "no active version");
        }
        selected = static_cast<std::uint32_t>(active.value(0).toUInt());
        active.finish();
    }
    if (!query.prepare(QStringLiteral("SELECT ciphertext,nonce,tag FROM secret_versions WHERE secret_id=? AND version=?"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(id.toString()));
    query.addBindValue(static_cast<int>(selected));
    if (!query.exec() || !query.next()) {
        (void)record(context, id, "GET", ErrorCode::NotFound);
        return fail(ErrorCode::NotFound, "version unavailable");
    }
    ciphertext = QByteArray::fromBase64(query.value(0).toString().toUtf8());
    nonce = QByteArray::fromBase64(query.value(1).toString().toUtf8());
    tag = QByteArray::fromBase64(query.value(2).toString().toUtf8());
    QByteArray raw;
    raw.append(nonce).append(ciphertext).append(tag);
    SecretEnvelope envelope(key.value());
    const auto opened = SecretEnvelope::openWith(key.value(), raw.toBase64().toStdString(),
                                                  aadFor(context.tenant, id, selected));
    if (!opened) {
        (void)record(context, id, "GET", opened.code());
        return opened.error();
    }
    if (!record(context, id, "GET", ErrorCode::Ok)) {
        return fail(ErrorCode::StorageFailure, "audit delivery failed");
    }
    return opened.value().toStdString();
}

Result<void> SecretStore::rotate(const AuthContext& context, const SecretId& id) {
    if (!id.isValid()) return fail(ErrorCode::InvalidArgument, "invalid secret id");
    const auto decision = authorize(context, id, "nimbus:secret:write");
    if (!decision.allowed) {
        (void)record(context, id, "ROTATE", ErrorCode::Forbidden);
        return fail(ErrorCode::Forbidden, "secret rotation denied");
    }
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT tenant_id,current_version FROM secrets WHERE id=?"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(id.toString()));
    if (!query.exec() || !query.next()) {
        (void)record(context, id, "ROTATE", ErrorCode::NotFound);
        return fail(ErrorCode::NotFound, "secret unavailable");
    }
    const auto owner = TenantId::fromString(query.value(0).toString().toStdString());
    if (owner != context.tenant) {
        (void)record(context, id, "ROTATE", ErrorCode::NotFound);
        return fail(ErrorCode::NotFound, "secret unavailable");
    }
    const auto current = static_cast<std::uint32_t>(query.value(1).toUInt());
    query.finish();
    if (current >= 1000000) return fail(ErrorCode::QuotaExceeded, "version ceiling");
    const auto plaintext = get(context, id, current);
    if (!plaintext) return plaintext.error();
    const auto key = tenantKey(context.tenant);
    if (!key) return key.error();
    const std::uint32_t next = current + 1;
    const auto sealed = SecretEnvelope::sealWith(key.value(), QByteArray::fromStdString(plaintext.value()),
                                                  aadFor(context.tenant, id, next));
    if (!sealed) return sealed.error();
    const QByteArray raw = QByteArray::fromBase64(QByteArray::fromStdString(sealed.value()));
    const auto now = static_cast<qlonglong>(clock_.now());
    if (!db_.transaction()) return fail(ErrorCode::StorageFailure, "transaction");
    const bool updated =
        prepare(QStringLiteral("UPDATE secret_versions SET active=0 WHERE secret_id=?"),
                {QString::fromStdString(id.toString())}) &&
        prepare(QStringLiteral("INSERT INTO secret_versions VALUES(?,?,?,?,?,?,1)"),
                QVariantList{QString::fromStdString(id.toString()), static_cast<int>(next),
                 raw.mid(12, raw.size() - 28).toBase64(), raw.left(12).toBase64(),
                 raw.right(16).toBase64(), now}) &&
        prepare(QStringLiteral("UPDATE secrets SET current_version=?,rotated_at=? WHERE id=?"),
                QVariantList{static_cast<int>(next), now, QString::fromStdString(id.toString())});
    if (!updated || !db_.commit()) {
        db_.rollback();
        return fail(ErrorCode::StorageFailure, "rotate");
    }
    if (!record(context, id, "ROTATE", ErrorCode::Ok)) {
        return fail(ErrorCode::StorageFailure, "audit delivery failed");
    }
    return Result<void>{};
}

Result<std::vector<SecretMetadata>> SecretStore::list(const AuthContext& context) const {
    AuthContext probe = context;
    const auto decision = iam_.can(probe, "nimbus:secret:read", ResourceId(context.tenant.raw()),
                                   "secret", {});
    if (!decision.allowed) return fail(ErrorCode::Forbidden, "secret list denied");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT id,tenant_id,name,current_version,created_at,rotated_at "
                                      "FROM secrets WHERE tenant_id=? ORDER BY name LIMIT 200"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(context.tenant.toString()));
    if (!query.exec()) return fail(ErrorCode::StorageFailure, "query");
    std::vector<SecretMetadata> out;
    while (query.next()) {
        SecretMetadata item;
        item.id = SecretId::fromString(query.value(0).toString().toStdString());
        item.tenant = TenantId::fromString(query.value(1).toString().toStdString());
        item.name = query.value(2).toString().toStdString();
        item.currentVersion = static_cast<std::uint32_t>(query.value(3).toUInt());
        item.createdAt = static_cast<Tick>(query.value(4).toLongLong());
        item.rotatedAt = static_cast<Tick>(query.value(5).toLongLong());
        out.push_back(std::move(item));
    }
    return out;
}

Result<std::vector<SecretVersionInfo>> SecretStore::versions(const AuthContext& context,
                                                             const SecretId& id) const {
    if (!id.isValid()) return fail(ErrorCode::InvalidArgument, "invalid secret id");
    QSqlQuery owner(db_);
    if (!owner.prepare(QStringLiteral("SELECT tenant_id FROM secrets WHERE id=?"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    owner.addBindValue(QString::fromStdString(id.toString()));
    if (!owner.exec() || !owner.next()) return fail(ErrorCode::NotFound, "secret unavailable");
    if (TenantId::fromString(owner.value(0).toString().toStdString()) != context.tenant) {
        return fail(ErrorCode::NotFound, "secret unavailable");  // uniform, no existence oracle
    }
    owner.finish();
    const auto decision = authorize(context, id, "nimbus:secret:read");
    if (!decision.allowed) return fail(ErrorCode::Forbidden, "secret versions denied");
    QSqlQuery query(db_);
    if (!query.prepare(QStringLiteral("SELECT version,created_at,active,nonce FROM secret_versions "
                                      "WHERE secret_id=? ORDER BY version LIMIT 200"))) {
        return fail(ErrorCode::StorageFailure, "prepare");
    }
    query.addBindValue(QString::fromStdString(id.toString()));
    if (!query.exec()) return fail(ErrorCode::StorageFailure, "query");
    std::vector<SecretVersionInfo> out;
    while (query.next()) {
        SecretVersionInfo item;
        item.version = static_cast<std::uint32_t>(query.value(0).toUInt());
        item.createdAt = static_cast<Tick>(query.value(1).toLongLong());
        item.active = query.value(2).toInt() != 0;
        item.nonceB64 = query.value(3).toString().toStdString();
        out.push_back(std::move(item));
    }
    return out;
}

}  // namespace nimbus::core::secrets
