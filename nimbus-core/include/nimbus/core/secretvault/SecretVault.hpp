#pragma once

// Nimbus F8 — encrypted per-tenant secret vault. Owner: TOLOFON Nelkaël.
// No plaintext secret, key or value hash is ever stored, logged or returned in an error.

#include <QByteArray>
#include <QSqlDatabase>
#include <QString>

#include "nimbus/contracts/Audit.hpp"
#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Secrets.hpp"
#include "nimbus/core/iam/IamService.hpp"

namespace nimbus::core::secrets {

/// AES-256-GCM envelope. Nonces are CSPRNG 96-bit; AAD binds tenant, id and version.
class SecretEnvelope final : public contracts::ISecretEnvelope {
public:
    explicit SecretEnvelope(QByteArray tenantKey) : key_(std::move(tenantKey)) {}
    [[nodiscard]] contracts::Result<std::string> encrypt(const contracts::TenantId& tenant,
                                                          const std::string& plaintext) override;
    [[nodiscard]] contracts::Result<std::string> decrypt(const contracts::TenantId& tenant,
                                                          const std::string& sealed) override;
    [[nodiscard]] static QByteArray newKey();
    [[nodiscard]] static contracts::Result<std::string> sealWith(const QByteArray& wrappingKey,
                                                                  const QByteArray& payload,
                                                                  const QByteArray& aad);
    [[nodiscard]] static contracts::Result<QByteArray> openWith(const QByteArray& wrappingKey,
                                                                 const std::string& sealed,
                                                                 const QByteArray& aad);

private:
    QByteArray key_;
};

class SecretStore final : public contracts::ISecretStore {
public:
    SecretStore(const QString& databasePath, QByteArray masterKey,
                const contracts::ISimClock& clock, core::iam::IamService& iam);
    ~SecretStore() override;
    SecretStore(const SecretStore&) = delete;
    SecretStore& operator=(const SecretStore&) = delete;

    /// Optional test/integration sink. Events contain no secret value or hash thereof.
    void setAuditSink(contracts::IAuditLog* sink) noexcept { audit_ = sink; }

    [[nodiscard]] contracts::Result<contracts::SecretId> put(
        const contracts::AuthContext& context, const std::string& name,
        const std::string& plaintext) override;
    [[nodiscard]] contracts::Result<std::string> get(const contracts::AuthContext& context,
                                                     const contracts::SecretId& id,
                                                     std::uint32_t version = 0) override;
    [[nodiscard]] contracts::Result<void> rotate(const contracts::AuthContext& context,
                                                  const contracts::SecretId& id) override;
    [[nodiscard]] contracts::Result<std::vector<contracts::SecretMetadata>> list(
        const contracts::AuthContext& context) const override;
    [[nodiscard]] contracts::Result<std::vector<contracts::SecretVersionInfo>> versions(
        const contracts::AuthContext& context, const contracts::SecretId& id) const override;

private:
    [[nodiscard]] contracts::Decision authorize(const contracts::AuthContext& context,
                                                 const contracts::SecretId& id,
                                                 const char* action) const;
    [[nodiscard]] bool record(const contracts::AuthContext& context, const contracts::SecretId& id,
                              const char* method, contracts::ErrorCode result) const;
    [[nodiscard]] contracts::Result<QByteArray> tenantKey(const contracts::TenantId& tenant);
    [[nodiscard]] bool prepare(const QString& sql, const QVariantList& values) const;

    QString connection_;
    QSqlDatabase db_;
    QByteArray master_;
    const contracts::ISimClock& clock_;
    core::iam::IamService& iam_;
    contracts::IAuditLog* audit_ = nullptr;
};

}  // namespace nimbus::core::secrets
