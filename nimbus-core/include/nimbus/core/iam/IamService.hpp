#pragma once

// Nimbus F5 — IAM orchestration. Owner: TOLOFON Nelkaël.
// Bootstrap methods are out-of-band provisioning for the region opening; all other
// methods require an authenticated AuthContext and derive the tenant from it.

#include <optional>
#include <list>
#include <string>
#include <vector>

#include <QByteArray>
#include <QString>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Policy.hpp"
#include "nimbus/core/iam/IamStore.hpp"
#include "nimbus/core/iam/PolicyEngine.hpp"

namespace nimbus::api { class SessionIssuer; }

namespace nimbus::core::iam {

class IamService final {
public:
    IamService(const QString& databasePath, const contracts::ISimClock& clock);

    // ---- Bootstrap (setup only, never exposed to a remote client) ----
    [[nodiscard]] contracts::Result<TenantId> bootstrapTenant(const std::string& name);
    [[nodiscard]] contracts::Result<UserId> bootstrapUser(const TenantId& tenant,
                                                           const std::string& name,
                                                           const std::string& secretRef);
    [[nodiscard]] contracts::Result<RoleId> bootstrapRole(const TenantId& tenant,
                                                           const std::string& name,
                                                           const contracts::PermissionBound& bound);
    [[nodiscard]] contracts::Result<GroupId> bootstrapGroup(const TenantId& tenant,
                                                             const std::string& name);
    [[nodiscard]] contracts::Result<void> bootstrapAttachRole(const TenantId& tenant,
                                                               const UserId& user,
                                                               const RoleId& role);
    [[nodiscard]] contracts::Result<void> bootstrapAttachRoleToGroup(const TenantId& tenant,
                                                                      const GroupId& group,
                                                                      const RoleId& role);
    [[nodiscard]] contracts::Result<void> bootstrapAddToGroup(const TenantId& tenant,
                                                               const UserId& user,
                                                               const GroupId& group);
    /// Setup-only first policy, needed to bootstrap the administrator itself.
    [[nodiscard]] contracts::Result<PolicyId> bootstrapPolicy(const TenantId& tenant,
                                                               const QByteArray& json);
    [[nodiscard]] contracts::Result<void> bootstrapUserBound(const TenantId& tenant,
        const UserId& user, const contracts::PermissionBound& bound);
    // Trusted local provisioning only; neither bootstrap nor issueSession may be
    // exposed as a client identity/MFA assertion. Seal bootstrap after setup.
    void sealBootstrap() noexcept { setup_ = false; }

    // ---- Authenticated operations ----
    [[nodiscard]] contracts::Result<UserId> createUser(const contracts::AuthContext&, const std::string& name);
    [[nodiscard]] contracts::Result<GroupId> createGroup(const contracts::AuthContext&, const std::string& name);
    [[nodiscard]] contracts::Result<RoleId> createRole(const contracts::AuthContext&, const std::string& name,
                                                     const contracts::PermissionBound&);
    [[nodiscard]] contracts::Result<void> addGroupMember(const contracts::AuthContext&, const UserId&, const GroupId&);
    [[nodiscard]] contracts::Result<void> addRoleMember(const contracts::AuthContext&, const RoleId&,
                                                      const std::optional<UserId>&, const std::optional<GroupId>&);
    /// JSON is validated before storage; caller must be allowed to write policies.
    [[nodiscard]] contracts::Result<PolicyId> installPolicy(const contracts::AuthContext& caller,
                                                             const QByteArray& json);

    /// The tenant is read from the stored user, never from a caller argument.
    [[nodiscard]] contracts::Result<SessionRecord> issueSession(const UserId& actor,
                                                                 bool mfaVerified,
                                                                 contracts::Tick durationMs);
    [[nodiscard]] contracts::Result<contracts::AuthContext> contextForToken(
        const std::string& token, const contracts::Origin& origin) const;
    [[nodiscard]] contracts::Result<SessionRecord> assumeRole(const contracts::AuthContext& caller,
                                                               const RoleId& role,
                                                               contracts::Tick durationMs);
    [[nodiscard]] contracts::Result<void> revokeSession(const contracts::AuthContext& caller,
                                                         const SessionId& id);
    [[nodiscard]] contracts::Result<void> revokeAssumption(const contracts::AuthContext& caller,
                                                            const std::string& nonce);

    // ---- Policy simulator ----
    [[nodiscard]] contracts::IPolicySimulator::Answer simulateCan(
        const contracts::TenantId& tenant, const UserId& actor, const std::string& action,
        const contracts::ResourceId& resource, const std::string& resourceType = "resource",
        const contracts::Tags& tags = {}) const;
    [[nodiscard]] contracts::IPolicySimulator::Answer simulatePrivilegeQuestion(
        const contracts::TenantId& tenant, const std::string& question) const;

    [[nodiscard]] contracts::Decision can(
        const contracts::AuthContext& context, const std::string& action,
        const contracts::ResourceId& resource, const std::string& resourceType = "resource",
        const contracts::Tags& tags = {},
        const std::optional<contracts::Capacity>& requested = {}) const;
    [[nodiscard]] std::vector<std::string> whoCanAccess(const contracts::AuthContext& context,
                                                        const contracts::ResourceId& resource) const;

    [[nodiscard]] const IamStore& store() const noexcept { return store_; }
    [[nodiscard]] const PolicyEngine& engine() const noexcept { return engine_; }

private:
    friend class nimbus::api::SessionIssuer;
    // Friend must first verify the signature against its configured key/user mapping.
    // A signature authenticates the account, not a second factor.
    [[nodiscard]] contracts::Result<SessionRecord> issueAuthenticatedSession(
        const UserId& actor, contracts::Tick durationMs);
    [[nodiscard]] contracts::Result<SessionRecord> mintSession(
        const UserId& actor, bool mfaVerified, contracts::Tick durationMs);
    void pruneCapabilities() const;
    [[nodiscard]] contracts::Result<contracts::AuthContext> authoritative(
        const contracts::AuthContext& context) const;
    // Local bearer-authenticated capabilities; requestNonce is not a client nonce
    // at this boundary. F7 must obtain contexts through contextForToken.
    // One capability per session, most recently used first. At 4096 active grants,
    // eviction fails old handles closed; resolving the bearer again mints a new
    // random capability, never reactivating the evicted handle.
    struct Capability {
        SessionId session;
        std::string nonce;
    };
    mutable std::list<Capability> capabilities_;
    mutable unsigned resolutionsSincePrune_ = 0;
    bool setup_ = true;
    IamStore store_;
    const contracts::ISimClock& clock_;
    mutable PolicyEngine engine_;
};

}  // namespace nimbus::core::iam
