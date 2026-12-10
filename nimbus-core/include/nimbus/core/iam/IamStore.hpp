#pragma once

// Nimbus F5 — persistence IAM. Owner: TOLOFON Nelkaël.
// One dedicated SQLite connection (iam.sqlite) per instance, confined to its thread.
// Every read/write is tenant-scoped at the SQL level; all queries are prepared.

#include <optional>
#include <string>
#include <vector>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QString>
#include <QVariantList>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Policy.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::core::iam {

using namespace nimbus::contracts;
class GroupId : public ResourceId {
public:
    using ResourceId::ResourceId;
    GroupId() = default;
    static GroupId fromString(const std::string& text) {
        return GroupId(ResourceId::fromString(text).raw());
    }
};

struct UserRecord {
    UserId id;
    TenantId tenant;
    std::string name;
    std::string secretRef;  // reference only, never a secret value
    bool active = true;
};

struct GroupRecord {
    GroupId id;
    TenantId tenant;
    std::string name;
};

struct RoleRecord {
    RoleId id;
    TenantId tenant;
    std::string name;
    PermissionBound bound;
};

struct SessionRecord {
    SessionId id;
    std::string token;  // cryptographic random, never logged
    TenantId tenant;
    UserId actor;
    contracts::Tick issuedAt{};
    contracts::Tick expiresAt{};
    bool mfaVerified = false;
    std::optional<RoleId> assumedRole;
    std::string assumptionNonce;  // links an assumed-role session to its revocable grant
    std::vector<RoleId> roles;  // snapshot at issue time
    bool revoked = false;
};

struct AssumptionRecord {
    std::string id;
    TenantId tenant;
    UserId actor;
    RoleId role;
    contracts::Tick issuedAt{};
    contracts::Tick expiresAt{};
    std::string nonce;
    bool revoked = false;
};

class IamStore final {
public:
    explicit IamStore(const QString& databasePath);
    ~IamStore();
    IamStore(const IamStore&) = delete;
    IamStore& operator=(const IamStore&) = delete;

    [[nodiscard]] contracts::Result<TenantId> createTenant(const std::string& name,
                                                            contracts::Tick now);
    [[nodiscard]] contracts::Result<UserId> createUser(const TenantId& tenant,
                                                        const std::string& name,
                                                        const std::string& secretRef);
    [[nodiscard]] contracts::Result<GroupId> createGroup(const TenantId& tenant,
                                                          const std::string& name);
    [[nodiscard]] contracts::Result<void> addUserToGroup(const TenantId& tenant,
                                                          const UserId& user,
                                                          const GroupId& group);
    [[nodiscard]] contracts::Result<RoleId> createRole(const TenantId& tenant,
                                                        const std::string& name,
                                                        const PermissionBound& bound);
    [[nodiscard]] contracts::Result<void> attachRoleToUser(const TenantId& tenant,
                                                            const UserId& user,
                                                            const RoleId& role);
    [[nodiscard]] contracts::Result<void> attachRoleToGroup(const TenantId& tenant,
                                                             const GroupId& group,
                                                             const RoleId& role);
    [[nodiscard]] contracts::Result<void> putPolicy(const PolicyDocument& document,
                                                     contracts::Tick now);

    [[nodiscard]] contracts::Result<SessionId> insertSession(const SessionRecord& session);
    [[nodiscard]] contracts::Result<SessionRecord> sessionByToken(const std::string& token) const;
    [[nodiscard]] contracts::Result<SessionRecord> sessionById(const SessionId& id) const;
    [[nodiscard]] contracts::Result<void> revokeSession(const TenantId& tenant,
                                                         const SessionId& id);
    [[nodiscard]] contracts::Result<void> insertAssumption(const AssumptionRecord& assumption);
    [[nodiscard]] contracts::Result<SessionId> insertAssumedSession(
        const AssumptionRecord& assumption, const SessionRecord& session);
    [[nodiscard]] contracts::Result<void> setUserBound(const TenantId& tenant,
        const UserId& user, const PermissionBound& bound);
    [[nodiscard]] contracts::Result<std::optional<PermissionBound>> userBound(
        const TenantId& tenant, const UserId& user) const;
    [[nodiscard]] contracts::Result<void> revokeAssumption(const TenantId& tenant,
                                                            const std::string& nonce);

    // Snapshots for the policy engine. Tenant filtering is available per method.
    [[nodiscard]] contracts::Result<UserRecord> userById(const UserId& id) const;
    [[nodiscard]] contracts::Result<RoleRecord> roleById(const RoleId& id) const;
    [[nodiscard]] contracts::Result<std::vector<UserRecord>> users() const;
    [[nodiscard]] contracts::Result<std::vector<GroupRecord>> groups() const;
    [[nodiscard]] contracts::Result<std::vector<RoleRecord>> roles() const;
    [[nodiscard]] contracts::Result<std::vector<PolicyDocument>> policies() const;
    [[nodiscard]] contracts::Result<std::vector<RoleId>> rolesOfUser(const UserId& user) const;
    [[nodiscard]] contracts::Result<std::vector<RoleId>> rolesOfGroup(const GroupId& group) const;
    [[nodiscard]] contracts::Result<std::vector<GroupId>> groupsOfUser(const UserId& user) const;
    [[nodiscard]] contracts::Result<std::vector<AssumptionRecord>> assumptions() const;

    [[nodiscard]] const QString& path() const noexcept { return path_; }

private:
    [[nodiscard]] bool prepareAndExec(const QString& sql, const QVariantList& values) const;
    [[nodiscard]] static SessionRecord sessionFromQuery(const QSqlQuery& query);
    [[nodiscard]] static UserRecord userFromQuery(const QSqlQuery& query);
    [[nodiscard]] static RoleRecord roleFromQuery(const QSqlQuery& query);

    QString path_;
    QSqlDatabase db_;  // mutable handle: all const methods execute queries on this connection
};

}  // namespace nimbus::core::iam
