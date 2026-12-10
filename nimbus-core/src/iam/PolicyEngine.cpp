#include "nimbus/core/iam/PolicyEngine.hpp"

#include <algorithm>
#include <cstdint>
#include <limits>
#include <string_view>

#include "nimbus/core/iam/PolicyJson.hpp"

namespace nimbus::core::iam {
namespace contracts = nimbus::contracts;
using namespace nimbus::contracts;

namespace {

bool parseIpv4(std::string_view text, std::uint32_t& out) {
    std::uint32_t value = 0;
    std::size_t start = 0;
    for (int part = 0; part < 4; ++part) {
        const auto end = text.find('.', start);
        const auto token = text.substr(start, end == std::string_view::npos ? end : end - start);
        if (token.empty() || token.size() > 3) return false;
        int octet = 0;
        for (const char c : token) {
            if (c < '0' || c > '9') return false;
            octet = octet * 10 + (c - '0');
        }
        if (octet > 255) return false;
        value = (value << 8) | static_cast<std::uint32_t>(octet);
        if (end == std::string_view::npos) {
            out = value;
            return part == 3;
        }
        start = end + 1;
    }
    return false;
}

bool cidrContains(std::string_view cidr, std::string_view address) {
    const auto slash = cidr.find('/');
    if (slash == std::string_view::npos) return false;
    std::uint32_t network = 0;
    std::uint32_t host = 0;
    if (!parseIpv4(cidr.substr(0, slash), network) || !parseIpv4(address, host)) return false;
    const auto prefixText = cidr.substr(slash + 1);
    if (prefixText.empty() || prefixText.size() > 2) return false;
    int prefix = 0;
    for (const char c : prefixText) {
        if (c < '0' || c > '9') return false;
        prefix = prefix * 10 + (c - '0');
    }
    if (prefix < 0 || prefix > 32) return false;
    const std::uint32_t mask = prefix == 0 ? 0U : (0xFFFFFFFFU << (32 - prefix));
    return (host & mask) == (network & mask);
}

}  // namespace

void PolicyEngine::reload(const IamStore& store) {
    ready_ = false;
    users_.clear();
    roles_.clear();
    policies_.clear();

    const auto userRecords = store.users();
    if (!userRecords) return;
    if (userRecords) {
        for (const auto& record : userRecords.value()) {
            CachedUser user;
            user.id = record.id;
            user.tenant = record.tenant;
            user.name = record.name;
            user.active = record.active;
            const auto bound = store.userBound(record.tenant, record.id);
            if (!bound) return;
            user.bound = bound.value();
            const auto direct = store.rolesOfUser(record.id);
            if (!direct) return;
            if (direct) user.roles.insert(user.roles.end(), direct.value().begin(), direct.value().end());
            const auto groups = store.groupsOfUser(record.id);
            if (!groups) return;
            if (groups) {
                for (const auto& group : groups.value()) {
                    const auto groupRoles = store.rolesOfGroup(group);
                    if (!groupRoles) return;
                    if (groupRoles) {
                        user.roles.insert(user.roles.end(), groupRoles.value().begin(), groupRoles.value().end());
                    }
                }
            }
            users_.push_back(std::move(user));
        }
    }

    const auto roleRecords = store.roles();
    if (!roleRecords) return;
    if (roleRecords) {
        for (const auto& record : roleRecords.value()) {
            roles_.push_back(CachedRole{record.id, record.tenant, record.name, record.bound});
        }
    }

    const auto policyRecords = store.policies();
    if (policyRecords) policies_ = std::move(policyRecords.value());
    ready_ = policyRecords.isOk();
}

std::vector<PolicyValidationIssue> PolicyEngine::validate(const PolicyDocument& document) const {
    return validatePolicy(document);
}

std::vector<RoleId> PolicyEngine::effectiveRoles(const AuthContext& context) const {
    if (context.assumedRole) return {*context.assumedRole};
    std::vector<RoleId> out;
    for (const auto& user : users_) {
        if (user.id == context.actor && user.tenant == context.tenant) {
            out.assign(user.roles.begin(), user.roles.end());
            break;
        }
    }
    return out;
}

bool PolicyEngine::conditionsPass(const std::vector<PolicyCondition>& conditions,
                                  const AccessRequest& request) const {
    for (const auto& condition : conditions) {
        switch (condition.kind) {
            case ConditionKind::SourceAddress:
                if (!cidrContains(condition.value, request.context.origin.host)) return false;
                break;
            case ConditionKind::TimeWindow: {
                const auto colon = condition.value.find(':');
                if (colon == std::string::npos) return false;
                try {
                    const auto from = std::stoll(condition.value.substr(0, colon));
                    const auto to = std::stoll(condition.value.substr(colon + 1));
                    const Tick now = clock_.now();
                    if (now < from || now > to) return false;
                } catch (...) {
                    return false;
                }
                break;
            }
            case ConditionKind::ResourceTag: {
                const auto it = request.resourceTags.find(condition.key);
                if (it == request.resourceTags.end() || it->second != condition.value) return false;
                break;
            }
            case ConditionKind::MfaRequired: {
                const bool required = condition.value == "true";
                if (required != request.context.mfaVerified) return false;
                break;
            }
            case ConditionKind::MaxResources:
                try {
                    const auto maximum = std::stoll(condition.value);
                    if (!request.requested || request.requested->cpuMilli > maximum) return false;
                } catch (...) {
                    return false;
                }
                break;
            case ConditionKind::None:
                return false;
        }
    }
    return true;
}

std::optional<std::string> PolicyEngine::boundViolation(
    const std::vector<RoleId>& roles, const std::string& action,
    const std::optional<Capacity>& requested) const {
    for (const auto& roleId : roles) {
        const auto it = std::find_if(roles_.begin(), roles_.end(),
                                     [&](const CachedRole& role) { return role.id == roleId; });
        if (it == roles_.end()) return "rôle indisponible";
        const auto& bound = it->bound;
        if (bound.maxSpend != 0) return "plafond de dépenses non vérifiable";
        if (!bound.maxActions.empty()) {
            bool actionAllowed = false;
            for (const auto& pattern : bound.maxActions) {
                if (matchesPattern(pattern, action)) actionAllowed = true;
            }
            if (!actionAllowed) {
                return "plafond de permissions du rôle " + it->name + " atteint pour " + action;
            }
        }
        if (bound.maxResources.cpuMilli > 0 || bound.maxResources.ramMiB > 0 ||
            bound.maxResources.storageMiB > 0) {
            if (!requested && (action == "nimbus:resource:create" || action == "nimbus:vm:start"))
                return "plafond de ressources : capacité requise";
            if (requested && !requested->fitsWithin(bound.maxResources)) {
                return "plafond de ressources du rôle " + it->name + " dépassé";
            }
        }
    }
    return std::nullopt;
}

Decision PolicyEngine::evaluate(const AccessRequest& request) const {
    return check(request.context, request.action, request.resource, request.resourceType,
                 request.resourceTags, request.requested);
}

Decision PolicyEngine::check(const AuthContext& context, const std::string& action,
                             const ResourceId& resource, const std::string& resourceType,
                             const Tags& tags, const std::optional<Capacity>& requested) const {
    Decision decision;
    decision.effect = Effect::Deny;
    decision.reason = "refus implicite (aucune autorisation correspondante)";
    if (!ready_) return decision;
    const auto account = std::find_if(users_.begin(), users_.end(), [&](const CachedUser& u) {
        return u.id == context.actor && u.tenant == context.tenant && u.active;
    });
    if (account == users_.end()) return decision;
    if (std::find(knownActions().begin(), knownActions().end(), action) == knownActions().end())
        return decision;
    if (requested && (requested->cpuMilli < 0 || requested->ramMiB < 0 || requested->storageMiB < 0))
        return decision;
    AuthContext effectiveContext = context;
    if (!effectiveContext.isAuthenticated() || effectiveContext.isExpired(clock_.now())) {
        decision.reason = "identité absente, expirée ou non authentifiée";
        return decision;
    }
    if (action.empty() || action.size() > 128 || !resource.isValid()) return decision;

    AccessRequest request;
    request.context = effectiveContext;
    request.action = action;
    request.resource = resource;
    request.resourceType = resourceType.empty() ? std::string("resource") : resourceType;
    request.resourceTags = tags;
    request.requested = requested;
    const std::string urn = resourceUrn(effectiveContext.tenant, request.resourceType, resource);

    const auto effective = effectiveRoles(effectiveContext);
    bool allowMatched = false;

    // Passe 1 : refus explicite — il l'emporte toujours.
    for (const auto& policy : policies_) {
        if (policy.tenant != context.tenant) continue;
        const bool attachedToUser =
            std::find(policy.attachedUsers.begin(), policy.attachedUsers.end(), effectiveContext.actor) !=
            policy.attachedUsers.end();
        const bool attachedToRole = std::any_of(
            effective.begin(), effective.end(), [&](const RoleId& role) {
                return std::find(policy.attachedRoles.begin(), policy.attachedRoles.end(), role) !=
                       policy.attachedRoles.end();
            });
        // Un rôle assumé ne peut jamais donner plus que lui-même : on ignore les
        // politiques attachées à l'utilisateur pendant une assumption.
        if (effectiveContext.assumedRole ? !attachedToRole : !(attachedToUser || attachedToRole)) continue;

        for (const auto& statement : policy.statements) {
            bool actionMatches = false;
            for (const auto& pattern : statement.actions) {
                if (matchesPattern(pattern, action)) actionMatches = true;
            }
            if (!actionMatches) continue;
            bool resourceMatches = false;
            for (const auto& pattern : statement.resources) {
                if (matchesPattern(pattern, urn)) {
                    resourceMatches = true;
                }
            }
            if (!resourceMatches) continue;
            const bool conditionsOk = conditionsPass(statement.conditions, request);
            if (!conditionsOk) continue;

            decision.evaluatedStatements.push_back(policy.id.toString() + ":" + statement.sid);
            if (statement.effect == Effect::Deny) {
                decision.allowed = false;
                decision.effect = Effect::Deny;
                decision.policyId = policy.id.toString();
                decision.reason = "refus explicite par la politique " + policy.id.toString();
                return decision;
            }
            allowMatched = true;
            if (decision.policyId.empty()) decision.policyId = policy.id.toString();
        }
    }

    if (!allowMatched) return decision;
    if (account->bound) {
        const auto& b = account->bound.value();
        if (b.maxSpend != 0 ||
            (!b.maxActions.empty() && std::none_of(b.maxActions.begin(), b.maxActions.end(),
                [&](const std::string& p) { return matchesPattern(p, action); })) ||
            ((b.maxResources.cpuMilli > 0 || b.maxResources.ramMiB > 0 ||
              b.maxResources.storageMiB > 0) &&
             ((!requested && (action == "nimbus:resource:create" || action == "nimbus:vm:start")) ||
              (requested && !requested->fitsWithin(b.maxResources))))) {
            decision.reason = "plafond de permissions utilisateur dépassé";
            return decision;
        }
    }

    // Passe 2 : les plafonds de rôles sont une limite, jamais une extension de droits.
    if (const auto violation = boundViolation(effective, action, requested)) {
        decision.allowed = false;
        decision.effect = Effect::Deny;
        decision.reason = *violation;
        return decision;
    }

    decision.allowed = true;
    decision.effect = Effect::Allow;
    decision.reason = "autorisation explicite par la politique " + decision.policyId;
    return decision;
}

std::vector<std::string> PolicyEngine::whoCanAccess(const TenantId& tenant,
                                                    const ResourceId& resource) const {
    std::vector<std::string> answer;
    for (const auto& user : users_) {
        if (user.tenant != tenant || !user.active) continue;
        AuthContext context;
        context.tenant = user.tenant;
        context.actor = user.id;
        context.level = AuthenticationLevel::Signed;
        context.mfaVerified = false;
        context.origin.host.clear();
        context.expiresAt = std::numeric_limits<Tick>::max();
        const auto decision = check(context, "nimbus:resource:read", resource, "resource", {}, {});
        if (decision.allowed) {
            answer.push_back("utilisateur " + user.name + " (" + user.id.toString() +
                             ") : hypothèse sans MFA, origine inconnue, autorisé via " + decision.policyId);
        }
    }
    if (answer.empty()) answer.push_back("aucun utilisateur autorisé");
    return answer;
}

}  // namespace nimbus::core::iam
