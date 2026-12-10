#include "nimbus/core/iam/IamService.hpp"

#include <algorithm>
#include <limits>
#include <QJsonDocument>
#include <QJsonObject>

#include "nimbus/core/iam/PolicyJson.hpp"
#include "nimbus/core/iam/SecureToken.hpp"

namespace nimbus::core::iam {
namespace contracts = nimbus::contracts;
using namespace nimbus::contracts;

IamService::IamService(const QString& databasePath, const ISimClock& clock)
    : store_(databasePath), clock_(clock), engine_(clock) {
    engine_.reload(store_);
}

Result<TenantId> IamService::bootstrapTenant(const std::string& name) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.createTenant(name, clock_.now());
    if (result) engine_.reload(store_);
    return result;
}

Result<UserId> IamService::bootstrapUser(const TenantId& tenant, const std::string& name,
                                         const std::string& secretRef) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.createUser(tenant, name, secretRef);
    if (result) engine_.reload(store_);
    return result;
}

Result<RoleId> IamService::bootstrapRole(const TenantId& tenant, const std::string& name,
                                         const PermissionBound& bound) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.createRole(tenant, name, bound);
    if (result) engine_.reload(store_);
    return result;
}

Result<GroupId> IamService::bootstrapGroup(const TenantId& tenant, const std::string& name) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.createGroup(tenant, name);
    if (result) engine_.reload(store_);
    return result;
}

Result<void> IamService::bootstrapAttachRole(const TenantId& tenant, const UserId& user,
                                             const RoleId& role) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.attachRoleToUser(tenant, user, role);
    if (result) engine_.reload(store_);
    return result;
}

Result<void> IamService::bootstrapAttachRoleToGroup(const TenantId& tenant, const GroupId& group,
                                                     const RoleId& role) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.attachRoleToGroup(tenant, group, role);
    if (result) engine_.reload(store_);
    return result;
}

Result<void> IamService::bootstrapAddToGroup(const TenantId& tenant, const UserId& user,
                                              const GroupId& group) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.addUserToGroup(tenant, user, group);
    if (result) engine_.reload(store_);
    return result;
}

Result<PolicyId> IamService::bootstrapPolicy(const TenantId& tenant, const QByteArray& json) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    const PolicyId id = makeSecureId<PolicyId>();
    auto parsed = parsePolicyJson(json, tenant, id);
    if (!parsed) return parsed.error();
    if (!store_.putPolicy(parsed.value(), clock_.now())) {
        return Error{ErrorCode::StorageFailure, "store policy"};
    }
    engine_.reload(store_);
    return id;
}

Result<PolicyId> IamService::installPolicy(const AuthContext& caller, const QByteArray& json) {
    const auto verified = authoritative(caller);
    if (!verified) return verified.error();
    if (!caller.isAuthenticated() || caller.isExpired(clock_.now())) {
        return Error{ErrorCode::Unauthenticated, "no valid caller"};
    }
    const ResourceId target(caller.actor.raw());
    const auto decision = engine_.check(verified.value(), "nimbus:iam:policy:write", target, "user", {}, {});
    if (!decision.allowed) return Error{ErrorCode::Forbidden, decision.reason};

    const auto root=QJsonDocument::fromJson(json).object();
    PolicyId id=makeSecureId<PolicyId>();
    if(root.contains("id")) {
        id=PolicyId::fromString(root.value("id").toString().toStdString());
        if(!id.isValid()) return Error{ErrorCode::InvalidArgument,"invalid policy id"};
        const auto documents=store_.policies();
        if(!documents) return documents.error();
        const auto existing=std::find_if(documents.value().begin(),documents.value().end(),
            [&](const PolicyDocument& row) { return row.id==id && row.tenant==verified.value().tenant; });
        if(existing==documents.value().end()) return Error{ErrorCode::NotFound,"policy unavailable"};
        if(!can(verified.value(),"nimbus:iam:policy:write",ResourceId(id.raw()),"policy",{}).allowed)
            return Error{ErrorCode::Forbidden,"policy write denied"};
    }
    auto parsed = parsePolicyJson(json, verified.value().tenant, id);
    if (!parsed) return parsed.error();
    for (const auto& issue : validatePolicy(parsed.value())) {
        return Error{ErrorCode::ValidationFailed, issue.path + ": " + issue.message};
    }
    if (!store_.putPolicy(parsed.value(), clock_.now())) {
        return Error{ErrorCode::StorageFailure, "store policy"};
    }
    engine_.reload(store_);
    return id;
}

Result<UserId> IamService::createUser(const AuthContext& caller, const std::string& name) {
    if(name.empty() || name.size()>128) return Error{ErrorCode::InvalidArgument,"invalid name"};
    const auto ctx=authoritative(caller);
    if(!ctx) return ctx.error();
    if(!can(ctx.value(),"nimbus:iam:identity:write",ResourceId(ctx.value().tenant.raw()),"Tenant").allowed)
        return Error{ErrorCode::Forbidden,"identity write denied"};
    // Disabled credential reference: creating an identity never provisions an API key.
    auto result=store_.createUser(ctx.value().tenant,name,"unprovisioned");
    if(result) engine_.reload(store_);
    return result;
}

Result<GroupId> IamService::createGroup(const AuthContext& caller, const std::string& name) {
    if(name.empty() || name.size()>128) return Error{ErrorCode::InvalidArgument,"invalid name"};
    const auto ctx=authoritative(caller);
    if(!ctx) return ctx.error();
    if(!can(ctx.value(),"nimbus:iam:identity:write",ResourceId(ctx.value().tenant.raw()),"Tenant").allowed)
        return Error{ErrorCode::Forbidden,"identity write denied"};
    auto result=store_.createGroup(ctx.value().tenant,name);
    if(result) engine_.reload(store_);
    return result;
}

Result<RoleId> IamService::createRole(const AuthContext& caller, const std::string& name,
                                    const PermissionBound& bound) {
    if(name.empty() || name.size()>128) return Error{ErrorCode::InvalidArgument,"invalid name"};
    const auto ctx=authoritative(caller);
    if(!ctx) return ctx.error();
    if(!can(ctx.value(),"nimbus:iam:identity:write",ResourceId(ctx.value().tenant.raw()),"Tenant").allowed)
        return Error{ErrorCode::Forbidden,"identity write denied"};
    if(!validPermissionBound(bound)) return Error{ErrorCode::InvalidArgument,"invalid bound"};
    auto result=store_.createRole(ctx.value().tenant,name,bound);
    if(result) engine_.reload(store_);
    return result;
}

Result<void> IamService::addGroupMember(const AuthContext& caller, const UserId& user, const GroupId& group) {
    const auto ctx=authoritative(caller);
    if(!ctx) return ctx.error();
    if(!can(ctx.value(),"nimbus:iam:identity:write",ResourceId(ctx.value().tenant.raw()),"Tenant").allowed)
        return Error{ErrorCode::Forbidden,"identity write denied"};
    auto result=store_.addUserToGroup(ctx.value().tenant,user,group);
    if(result) engine_.reload(store_);
    return result;
}

Result<void> IamService::addRoleMember(const AuthContext& caller, const RoleId& role,
                                     const std::optional<UserId>& user, const std::optional<GroupId>& group) {
    const auto ctx=authoritative(caller);
    if(!ctx) return ctx.error();
    if(!can(ctx.value(),"nimbus:iam:identity:write",ResourceId(ctx.value().tenant.raw()),"Tenant").allowed)
        return Error{ErrorCode::Forbidden,"identity write denied"};
    if(bool(user)==bool(group)) return Error{ErrorCode::InvalidArgument,"one member required"};
    auto result=user?store_.attachRoleToUser(ctx.value().tenant,*user,role):
                     store_.attachRoleToGroup(ctx.value().tenant,*group,role);
    if(result) engine_.reload(store_);
    return result;
}

Result<SessionRecord> IamService::issueSession(const UserId& actor, bool mfaVerified,
                                                Tick durationMs) {
    if (!setup_) return Error{ErrorCode::Forbidden, "provisioning session issuance sealed"};
    return mintSession(actor, mfaVerified, durationMs);
}

Result<SessionRecord> IamService::issueAuthenticatedSession(const UserId& actor, Tick durationMs) {
    return mintSession(actor, false, durationMs);
}

Result<SessionRecord> IamService::mintSession(const UserId& actor, bool mfaVerified,
                                              Tick durationMs) {
    const auto user = store_.userById(actor);
    if (!user) return user.error();
    if (!user.value().active) return Error{ErrorCode::Unauthenticated, "inactive account"};
    if (durationMs <= 0 || durationMs > 86'400'000LL) {
        return Error{ErrorCode::InvalidArgument, "invalid session duration"};
    }

    SessionRecord session;
    session.id = makeSecureId<SessionId>();
    session.token = SecureRandom::hex(32);
    session.tenant = user.value().tenant;  // tenant comes from the stored account
    session.actor = actor;
    session.issuedAt = clock_.now();
    if (session.issuedAt > std::numeric_limits<Tick>::max() - durationMs)
        return Error{ErrorCode::InvalidArgument, "session time overflow"};
    session.expiresAt = session.issuedAt + durationMs;
    session.mfaVerified = mfaVerified;
    const auto direct = store_.rolesOfUser(actor);
    if (!direct) return direct.error();
    if (direct) session.roles = direct.value();
    const auto groups = store_.groupsOfUser(actor);
    if (!groups) return groups.error();
    if (groups) {
        for (const auto& group : groups.value()) {
            const auto groupRoles = store_.rolesOfGroup(group);
            if (!groupRoles) return groupRoles.error();
            if (groupRoles) {
                for (const auto& role : groupRoles.value()) session.roles.push_back(role);
            }
        }
    }
    const auto stored = store_.insertSession(session);
    if (!stored) return stored.error();
    return session;
}

Result<AuthContext> IamService::contextForToken(const std::string& token,
                                                 const Origin& origin) const {
    if (token.empty() || token.size() > 128) {
        return Error{ErrorCode::Unauthenticated, "invalid token"};
    }
    const auto session = store_.sessionByToken(token);
    if (!session) return Error{ErrorCode::Unauthenticated, "token unavailable"};
    if (session.value().revoked) return Error{ErrorCode::Unauthenticated, "token revoked"};
    if (session.value().expiresAt <= clock_.now()) {
        return Error{ErrorCode::Unauthenticated, "token expired"};
    }

    AuthContext context;
    context.tenant = session.value().tenant;
    context.actor = session.value().actor;
    context.session = session.value().id;
    context.assumedRole = session.value().assumedRole;
    context.level = session.value().assumedRole ? AuthenticationLevel::AssumedRole
                                                : (session.value().mfaVerified
                                                       ? AuthenticationLevel::Mfa
                                                       : AuthenticationLevel::Signed);
    context.mfaVerified = session.value().mfaVerified;
    context.origin = origin;
    context.authenticatedAt = session.value().issuedAt;
    context.expiresAt = session.value().expiresAt;
    if (++resolutionsSincePrune_ >= 64) {
        pruneCapabilities();
        resolutionsSincePrune_ = 0;
    }
    const auto existing = std::find_if(capabilities_.begin(), capabilities_.end(),
        [&](const Capability& c) { return c.session == context.session; });
    if (existing != capabilities_.end()) {
        context.requestNonce = existing->nonce;
        capabilities_.splice(capabilities_.begin(), capabilities_, existing);
    } else {
        context.requestNonce = SecureRandom::hex(32);
        if (capabilities_.size() >= 4096) capabilities_.pop_back();
        capabilities_.push_front({context.session, context.requestNonce});
    }
    const auto verified = authoritative(context);
    if (!verified) capabilities_.pop_front();
    return verified;
}

void IamService::pruneCapabilities() const {
    const auto assumptions = store_.assumptions();
    for (auto it = capabilities_.begin(); it != capabilities_.end();) {
        const auto session = store_.sessionById(it->session);
        const bool inactiveAssumption = session && session.value().assumedRole &&
            (!assumptions || !std::any_of(assumptions.value().begin(), assumptions.value().end(),
                [&](const AssumptionRecord& a) {
                    return a.nonce == session.value().assumptionNonce && !a.revoked &&
                           a.issuedAt <= clock_.now() && a.expiresAt > clock_.now();
                }));
        if (!session || session.value().revoked || session.value().expiresAt <= clock_.now() ||
            inactiveAssumption)
            it = capabilities_.erase(it);
        else
            ++it;
    }
}

Result<SessionRecord> IamService::assumeRole(const AuthContext& caller, const RoleId& role,
                                              Tick durationMs) {
    const auto verified = authoritative(caller);
    if (!verified) return verified.error();
    if (!caller.isAuthenticated() || caller.isExpired(clock_.now())) {
        return Error{ErrorCode::Unauthenticated, "no valid caller"};
    }
    const auto roleRecord = store_.roleById(role);
    if (!roleRecord || roleRecord.value().tenant != caller.tenant) {
        return Error{ErrorCode::NotFound, "role unavailable"};  // uniform, no tenant leak
    }
    const ResourceId target(role.raw());
    const auto decision = engine_.check(verified.value(), "nimbus:iam:role:assume", target, "role", {}, {});
    if (!decision.allowed) return Error{ErrorCode::Forbidden, decision.reason};
    if (durationMs <= 0 || durationMs > 3'600'000LL) {
        return Error{ErrorCode::InvalidArgument, "invalid assumption duration"};
    }

    AssumptionRecord assumption;
    assumption.id = SecureRandom::hex(16);
    assumption.tenant = caller.tenant;
    assumption.actor = caller.actor;
    assumption.role = role;
    assumption.issuedAt = clock_.now();
    if (assumption.issuedAt > std::numeric_limits<Tick>::max() - durationMs)
        return Error{ErrorCode::InvalidArgument, "assumption time overflow"};
    assumption.expiresAt = std::min(assumption.issuedAt + durationMs, verified.value().expiresAt);
    assumption.nonce = SecureRandom::hex(16);

    SessionRecord session;
    session.id = makeSecureId<SessionId>();
    session.token = SecureRandom::hex(32);
    session.tenant = caller.tenant;
    session.actor = caller.actor;
    session.issuedAt = assumption.issuedAt;
    session.expiresAt = assumption.expiresAt;
    session.mfaVerified = verified.value().mfaVerified;
    session.assumedRole = role;
    session.assumptionNonce = assumption.nonce;
    session.roles = {role};  // jamais plus que le rôle assumé
    const auto stored = store_.insertAssumedSession(assumption, session);
    if (!stored) return stored.error();
    return session;
}

Result<void> IamService::revokeSession(const AuthContext& caller, const SessionId& id) {
    const auto verified = authoritative(caller);
    if (!verified) return verified.error();
    const auto session = store_.sessionById(id);
    if (!session || session.value().tenant != caller.tenant) {
        return Error{ErrorCode::NotFound, "session unavailable"};
    }
    if (id != verified.value().session &&
        !engine_.check(verified.value(), "nimbus:iam:session:revoke", ResourceId(id.raw()),
                       "session", {}, {}).allowed)
        return Error{ErrorCode::Forbidden, "session revocation forbidden"};
    return store_.revokeSession(caller.tenant, id);
}

Result<void> IamService::revokeAssumption(const AuthContext& caller, const std::string& nonce) {
    const auto verified = authoritative(caller);
    if (!verified) return verified.error();
    const auto assumptions = store_.assumptions();
    if (!assumptions) return assumptions.error();
    const bool found = std::any_of(assumptions.value().begin(), assumptions.value().end(),
                                   [&](const AssumptionRecord& record) {
                                       return record.nonce == nonce &&
                                              record.tenant == caller.tenant;
                                   });
    if (!found) return Error{ErrorCode::NotFound, "assumption unavailable"};
    for (const auto& record : assumptions.value()) {
        if (record.nonce == nonce && record.actor != verified.value().actor &&
            !engine_.check(verified.value(), "nimbus:iam:session:revoke",
                           ResourceId(record.role.raw()), "role", {}, {}).allowed)
            return Error{ErrorCode::Forbidden, "assumption revocation forbidden"};
    }
    return store_.revokeAssumption(caller.tenant, nonce);
}

Decision IamService::can(const AuthContext& context, const std::string& action,
                         const ResourceId& resource, const std::string& resourceType,
                         const Tags& tags, const std::optional<Capacity>& requested) const {
    const auto verified = authoritative(context);
    if (!verified) {
        Decision denied;
        denied.reason = "identité absente, expirée ou révoquée";
        return denied;
    }
    return engine_.check(verified.value(), action, resource, resourceType, tags, requested);
}

std::vector<std::string> IamService::whoCanAccess(const AuthContext& context,
                                                  const ResourceId& resource) const {
    const auto verified = authoritative(context);
    if (!verified) {
        return {"refus implicite (appelant non authentifié)"};
    }
    return engine_.whoCanAccess(verified.value().tenant, resource);
}

IPolicySimulator::Answer IamService::simulateCan(const TenantId& tenant, const UserId& actor,
                                                  const std::string& action,
                                                  const ResourceId& resource, const std::string& resourceType,
                                                  const Tags& tags) const {
    IPolicySimulator::Answer answer;
    answer.question = "X peut-il faire " + action + " sur R ?";
    const auto user = store_.userById(actor);
    if (!user || user.value().tenant != tenant) {
        answer.answer = "refusé";
        answer.explanations.push_back("utilisateur introuvable pour ce locataire");
        return answer;
    }
    AuthContext context;
    context.tenant = tenant;
    context.actor = actor;
    context.level = AuthenticationLevel::Signed;
    context.mfaVerified = false;
    context.origin.host.clear(); // hypothetical simulation, no transport origin
    context.expiresAt = std::numeric_limits<Tick>::max();
    const auto decision = engine_.check(context, action, resource, resourceType, tags, {});
    answer.answer = decision.allowed ? "autorisé" : "refusé";
    answer.explanations.push_back("simulation hypothétique sans MFA, origine inconnue");
    answer.explanations.push_back(decision.reason);
    answer.explanations.insert(answer.explanations.end(), decision.evaluatedStatements.begin(),
                               decision.evaluatedStatements.end());
    return answer;
}

IPolicySimulator::Answer IamService::simulatePrivilegeQuestion(
    const TenantId& tenant, const std::string& question) const {
    IPolicySimulator::Answer answer;
    answer.question = question;
    const bool asksAdmin = question.find("administrateur") != std::string::npos ||
                           question.find("admin") != std::string::npos;
    if (!asksAdmin) {
        answer.answer = "question non reconnue";
        return answer;
    }
    const auto users = store_.users();
    const auto roles = store_.roles();
    if (!users || !roles) {
        answer.answer = "indisponible";
        return answer;
    }
    std::vector<std::string> candidates;
    for (const auto& user : users.value()) {
        if (user.tenant != tenant || !user.active) continue;
        for (const auto& role : roles.value()) {
            if (role.tenant != tenant || role.name.find("admin") == std::string::npos) continue;
            AuthContext context;
            context.tenant = tenant;
            context.actor = user.id;
            context.level = AuthenticationLevel::Signed;
            context.mfaVerified = false;
            context.origin.host.clear();
            context.expiresAt = std::numeric_limits<Tick>::max();
            const auto decision = engine_.check(
                context, "nimbus:iam:role:assume", ResourceId(role.id.raw()), "role", {}, {});
            if (decision.allowed) {
                candidates.push_back(user.name + " -> " + role.name + " (" + decision.reason + ")");
            }
        }
    }
    answer.answer = candidates.empty() ? "personne" : "les utilisateurs suivants";
    answer.explanations = candidates;
    answer.explanations.insert(answer.explanations.begin(),
        "simulation hypothétique sans MFA, origine inconnue");
    return answer;
}

Result<void> IamService::bootstrapUserBound(const TenantId& tenant, const UserId& user,
                                           const PermissionBound& bound) {
    if (!setup_) return Error{ErrorCode::Forbidden, "bootstrap sealed"};
    auto result = store_.setUserBound(tenant, user, bound);
    if (result) engine_.reload(store_);
    return result;
}

Result<AuthContext> IamService::authoritative(const AuthContext& input) const {
    const auto capability = std::find_if(capabilities_.begin(), capabilities_.end(),
        [&](const Capability& c) {
            return c.nonce == input.requestNonce && c.session == input.session;
        });
    if (capability == capabilities_.end())
        return Error{ErrorCode::Unauthenticated, "bearer authentication required"};
    capabilities_.splice(capabilities_.begin(), capabilities_, capability);
    const auto stored = store_.sessionById(input.session);
    if (!stored) return Error{ErrorCode::Unauthenticated, "session unavailable"};
    const auto& s = stored.value();
    if (s.revoked || s.expiresAt <= clock_.now() || s.issuedAt > clock_.now())
        return Error{ErrorCode::Unauthenticated, "session inactive"};
    if (!s.assumedRole && !s.assumptionNonce.empty())
        return Error{ErrorCode::Unauthenticated, "invalid session grant"};
    const auto user = store_.userById(s.actor);
    if (!user || !user.value().active || user.value().tenant != s.tenant)
        return Error{ErrorCode::Unauthenticated, "account inactive"};
    if (input.tenant != s.tenant || input.actor != s.actor ||
        input.mfaVerified != s.mfaVerified || input.assumedRole != s.assumedRole)
        return Error{ErrorCode::Unauthenticated, "context identity modified"};
    if (s.assumedRole) {
        const auto records = store_.assumptions();
        if (!records) return Error{ErrorCode::Unauthenticated, "assumption unavailable"};
        const bool active = std::any_of(records.value().begin(), records.value().end(),
            [&](const AssumptionRecord& a) {
                return a.nonce == s.assumptionNonce && a.tenant == s.tenant &&
                       a.actor == s.actor && a.role == s.assumedRole.value() &&
                       !a.revoked && a.issuedAt <= clock_.now() && a.expiresAt > clock_.now();
            });
        if (!active) return Error{ErrorCode::Unauthenticated, "assumption inactive"};
    }
    AuthContext result;
    result.tenant = s.tenant;
    result.actor = s.actor;
    result.session = s.id;
    result.assumedRole = s.assumedRole;
    result.mfaVerified = s.mfaVerified;
    result.level = s.assumedRole ? AuthenticationLevel::AssumedRole :
        (s.mfaVerified ? AuthenticationLevel::Mfa : AuthenticationLevel::Signed);
    result.authenticatedAt = s.issuedAt;
    result.expiresAt = s.expiresAt;
    result.origin = input.origin; // supplied only by verified transport
    result.requestNonce = input.requestNonce;
    engine_.reload(store_); // authoritative DB policies/roles/bounds at every call
    return result;
}

}  // namespace nimbus::core::iam
