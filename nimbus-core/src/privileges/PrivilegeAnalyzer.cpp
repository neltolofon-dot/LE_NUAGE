#include "nimbus/core/privileges/PrivilegeAnalyzer.hpp"

#include <algorithm>
#include <map>
#include <set>

#include "nimbus/core/iam/PolicyJson.hpp"

namespace nimbus::core::privileges {
using namespace contracts;

namespace {

std::vector<RoleId> effectiveRoles(const iam::IamStore& store, const UserId& user) {
    std::vector<RoleId> out;
    const auto direct = store.rolesOfUser(user);
    if (direct) out.insert(out.end(), direct.value().begin(), direct.value().end());
    const auto groups = store.groupsOfUser(user);
    if (groups) {
        for (const auto& group : groups.value()) {
            const auto roles = store.rolesOfGroup(group);
            if (roles) out.insert(out.end(), roles.value().begin(), roles.value().end());
        }
    }
    std::vector<RoleId> uniqueRoles;
    for (const auto& role : out) {
        if (std::find(uniqueRoles.begin(), uniqueRoles.end(), role) == uniqueRoles.end()) {
            uniqueRoles.push_back(role);
        }
    }
    return uniqueRoles;
}

bool attached(const PolicyDocument& policy, const UserId& user, const std::vector<RoleId>& roles) {
    if (std::find(policy.attachedUsers.begin(), policy.attachedUsers.end(), user) !=
        policy.attachedUsers.end()) {
        return true;
    }
    return std::any_of(roles.begin(), roles.end(), [&](const RoleId& role) {
        return std::find(policy.attachedRoles.begin(), policy.attachedRoles.end(), role) !=
               policy.attachedRoles.end();
    });
}

bool actionAllows(const PolicyStatement& statement, const std::string& action) {
    return std::any_of(statement.actions.begin(), statement.actions.end(), [&](const auto& pattern) {
        return iam::matchesPattern(pattern, action);
    });
}

bool resourceAllows(const PolicyStatement& statement, const std::string& urn) {
    return std::any_of(statement.resources.begin(), statement.resources.end(), [&](const auto& pattern) {
        return iam::matchesPattern(pattern, urn);
    });
}

std::string fixFor(const PolicyDocument& policy, const PolicyStatement& statement) {
    return "retirer la déclaration " + statement.sid + " de la politique " +
           policy.name + " ou restreindre sa ressource";
}

}  // namespace

std::vector<PrivilegePath> PrivilegeAnalyzer::findEscalationPaths(const TenantId& tenant) const {
    std::vector<PrivilegePath> paths;
    const auto usersResult = store_.users();
    const auto policiesResult = store_.policies();
    const auto rolesResult = store_.roles();
    if (!usersResult || !policiesResult || !rolesResult) return paths;

    std::vector<std::pair<RoleId, std::string>> roleNames;
    for (const auto& role : rolesResult.value()) {
        if (role.tenant == tenant) roleNames.emplace_back(role.id, role.name);
    }

    for (const auto& user : usersResult.value()) {
        if (user.tenant != tenant || !user.active) continue;
        const auto roles = effectiveRoles(store_, user.id);
        const std::vector<RoleId> held = roles;
        const std::string userUrn = iam::resourceUrn(tenant, "user", ResourceId(user.id.raw()));

        bool canWritePolicy = false;
        bool canAssumeRole = false;
        bool canTakeResources = false;
        std::vector<PolicyId> involved;

        for (const auto& policy : policiesResult.value()) {
            if (policy.tenant != tenant || !attached(policy, user.id, roles)) continue;
            for (const auto& statement : policy.statements) {
                if (statement.effect != Effect::Allow) continue;
                involved.push_back(policy.id);

                if (actionAllows(statement, "nimbus:iam:policy:write") &&
                    resourceAllows(statement, userUrn)) {
                    PrivilegePath path;
                    path.kind = PrivilegePath::Kind::SelfPolicyEdit;
                    path.steps = {"l'utilisateur " + user.name + " possède nimbus:iam:policy:write",
                                  "il peut modifier sa propre politique",
                                  "il s'accorde ensuite nimbus:iam:role:assume"};
                    path.policies = {policy.id};
                    path.explanation = "auto-modification des politiques : élévation directe";
                    path.minimalFix = fixFor(policy, statement);
                    path.severity = 95;
                    paths.push_back(path);
                    canWritePolicy = true;
                }
                if (actionAllows(statement, "nimbus:iam:role:assume")) {
                    for (const auto& [roleId, name] : roleNames) {
                        const std::string roleUrn = iam::resourceUrn(tenant, "role", ResourceId(roleId.raw()));
                        if (!resourceAllows(statement, roleUrn)) continue;
                        if (std::find(held.begin(), held.end(), roleId) != held.end()) continue;
                        if (name.find("admin") == std::string::npos &&
                            name.find("administr") == std::string::npos) {
                            continue;
                        }
                        PrivilegePath path;
                        path.kind = PrivilegePath::Kind::RoleEscalation;
                        path.steps = {"l'utilisateur " + user.name + " peut assumer " + name,
                                      "le rôle assumed n'est pas dans ses rôles initiaux",
                                      "il obtient les droits administrateur"};
                        path.policies = {policy.id};
                        path.explanation = "assumption d'un rôle plus puissant : " + name;
                        path.minimalFix = fixFor(policy, statement);
                        path.severity = 90;
                        paths.push_back(path);
                        canAssumeRole = true;
                    }
                }
                if (actionAllows(statement, "nimbus:resource:delete") ||
                    actionAllows(statement, "nimbus:resource:create")) {
                    const std::string wildcard = "nimbus:tenant/" + tenant.toString() + "/*";
                    if (resourceAllows(statement, wildcard)) {
                        canTakeResources = true;
                        PrivilegePath path;
                        path.kind = PrivilegePath::Kind::ResourceTakeover;
                        path.steps = {"écriture sur toutes les ressources du locataire",
                                      "l'utilisateur peut remplacer une ressource contrôlée",
                                      "accès indirect aux données du locataire"};
                        path.policies = {policy.id};
                        path.explanation = "ressources du locataire trop largement accessibles";
                        path.minimalFix = fixFor(policy, statement);
                        path.severity = 75;
                        paths.push_back(path);
                    }
                }
            }
        }
        if (canWritePolicy && canAssumeRole) {
            PrivilegePath path;
            path.kind = PrivilegePath::Kind::RoleTransfer;
            path.steps = {"l'utilisateur peut écrire des politiques",
                          "il peut assumer un rôle administrateur",
                          "il peut transférer ce rôle à une ressource qu'il contrôle"};
            path.policies = involved;
            path.explanation = "combinaison écriture de politiques et assumption privilégiée";
            path.minimalFix = "supprimer l'une des deux autorisations";
            path.severity = 100;
            paths.push_back(path);
        }
        (void)canTakeResources;
    }
    return paths;
}

std::vector<std::string> PrivilegeAnalyzer::findings(const TenantId& tenant) const {
    std::vector<std::string> out;
    const auto users = store_.users();
    const auto roles = store_.roles();
    const auto policies = store_.policies();
    if (!users || !roles || !policies) return {"analyse indisponible"};

    std::vector<std::pair<RoleId, int>> usage;
    for (const auto& user : users.value()) {
        if (user.tenant != tenant) continue;
        if (!user.active) out.push_back("compte inactif : " + user.name);
        const auto held = store_.rolesOfUser(user.id);
        if (held) {
            for (const auto& role : held.value()) {
                const auto it = std::find_if(usage.begin(), usage.end(),
                                             [&](const auto& item) { return item.first == role; });
                if (it == usage.end()) usage.emplace_back(role, 1);
                else ++it->second;
            }
        }
    }
    for (const auto& role : roles.value()) {
        if (role.tenant != tenant) continue;
        const auto it = std::find_if(usage.begin(), usage.end(),
                                     [&](const auto& item) { return item.first == role.id; });
        if (it == usage.end() || it->second == 0) {
            out.push_back("rôle jamais utilisé : " + role.name);
        }
    }
    for (const auto& policy : policies.value()) {
        if (policy.tenant != tenant) continue;
        for (const auto& statement : policy.statements) {
            if (statement.effect != Effect::Allow) continue;
            if (std::find(statement.actions.begin(), statement.actions.end(), "*") !=
                    statement.actions.end() ||
                std::find(statement.resources.begin(), statement.resources.end(), "*") !=
                    statement.resources.end()) {
                out.push_back("politique trop large : " + policy.name);
            }
        }
    }
    return out;
}

}  // namespace nimbus::core::privileges
