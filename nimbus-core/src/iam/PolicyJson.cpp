#include "nimbus/core/iam/PolicyJson.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QJsonValue>

#include <algorithm>
#include <set>
#include <charconv>
#include <cstdint>

namespace nimbus::core::iam {
namespace contracts = nimbus::contracts;
using namespace nimbus::contracts;

namespace {
bool integer(const std::string& text, std::int64_t& value) {
    if (text.empty() || text.front() < '0' || text.front() > '9') return false;
    const auto r = std::from_chars(text.data(), text.data() + text.size(), value);
    return r.ec == std::errc{} && r.ptr == text.data() + text.size();
}

bool fields(const QJsonObject& object, const QStringList& allowed) {
    for (auto it = object.begin(); it != object.end(); ++it)
        if (!allowed.contains(it.key())) return false;
    return true;
}

const std::vector<std::string> kKnownActions = {
    "nimbus:iam:identity:read", "nimbus:iam:identity:write", "nimbus:billing:manage", "nimbus:platform:read",
    "nimbus:iam:policy:read",    "nimbus:iam:policy:write", "nimbus:iam:role:assume",
    "nimbus:iam:session:revoke", "nimbus:iam:user:create",  "nimbus:iam:user:read",
    "nimbus:resource:read",      "nimbus:resource:create",  "nimbus:resource:delete",
    "nimbus:vm:start",           "nimbus:vm:stop",          "nimbus:network:create",
    "nimbus:billing:read",       "nimbus:audit:read",       "nimbus:secret:read",
    "nimbus:secret:write",       "nimbus:resource:update", "nimbus:iam:analyze",
    "nimbus:simulation:inject",
};

// Un joker d'action est accepté uniquement sur un namespace connu et jamais sur
// le namespace complet : '*' ou 'nimbus:*' sont refusés (jokers déraisonnables).
const std::vector<std::string> kKnownNamespaces = {
    "nimbus:iam:identity", "nimbus:platform",
    "nimbus:iam",        "nimbus:iam:policy", "nimbus:iam:role",    "nimbus:iam:session",
    "nimbus:iam:user",   "nimbus:resource",   "nimbus:vm",          "nimbus:network",
    "nimbus:billing",    "nimbus:audit",      "nimbus:secret", "nimbus:simulation",
};

bool isKnownAction(const std::string& action) {
    return std::find(kKnownActions.begin(), kKnownActions.end(), action) != kKnownActions.end();
}

bool isKnownNamespace(const std::string& prefix) {
    return std::find(kKnownNamespaces.begin(), kKnownNamespaces.end(), prefix) !=
           kKnownNamespaces.end();
}

bool validActionPattern(const std::string& pattern) {
    if (pattern.empty() || pattern.size() > 128) return false;
    const auto star = pattern.find('*');
    // Les actions connues sont énumérées ci-dessus ; toute autre action est refusée
    // (politique "connues uniquement" documentée dans docs/CONTRACTS.md).
    if (star == std::string::npos) return isKnownAction(pattern);
    if (star == 0 || star != pattern.size() - 1 ||
        pattern.find('*', star + 1) != std::string::npos) {
        return false;
    }
    // Le préfixe avant le joker doit être un namespace suivi de ':', jamais 'nimbus:*'.
    const auto prefix = pattern.substr(0, star);
    if (prefix.back() != ':') return false;
    return isKnownNamespace(prefix.substr(0, prefix.size() - 1));
}

bool validResourcePattern(const std::string& pattern) {
    if (pattern.empty() || pattern.size() > 256) return false;
    const auto star = pattern.find('*');
    if (star == std::string::npos) {
        return pattern.rfind("nimbus:tenant/", 0) == 0 && pattern.size() > 16;
    }
    return star == pattern.size() - 1 && pattern.find('*', star + 1) == std::string::npos &&
           pattern.rfind("nimbus:tenant/", 0) == 0 && star > 14;
}

bool validCondition(const PolicyCondition& condition) {
    if (condition.value.empty() || condition.value.size() > 256 || condition.key.size() > 128) {
        return false;
    }
    switch (condition.kind) {
        case ConditionKind::None:
            return false;
        case ConditionKind::SourceAddress: {
            const auto slash = condition.value.find('/');
            if (slash == std::string::npos || slash == 0 || slash + 1 >= condition.value.size()) {
                return false;
            }
            std::int64_t prefix = 0;
            const auto prefixText = condition.value.substr(slash + 1);
            if (!integer(prefixText, prefix) || prefix > 32 ||
                prefixText != std::to_string(prefix)) return false;
            const auto address = condition.value.substr(0, slash);
            std::size_t start = 0;
            for (int i = 0; i < 4; ++i) {
                const auto end = address.find('.', start);
                const auto token = address.substr(start, end == std::string::npos ? end : end - start);
                std::int64_t octet = 0;
                if (token.size() > 3 || !integer(token, octet) || octet > 255) return false;
                if (end == std::string::npos) return i == 3;
                start = end + 1;
            }
            return false;
        }
        case ConditionKind::TimeWindow: {
            const auto colon = condition.value.find(':');
            if (colon == std::string::npos) return false;
            std::int64_t from = 0, to = 0;
            return integer(condition.value.substr(0, colon), from) &&
                   integer(condition.value.substr(colon + 1), to) && from <= to;
        }
        case ConditionKind::ResourceTag:
            return !condition.key.empty();
        case ConditionKind::MfaRequired:
            return condition.value == "true" || condition.value == "false";
        case ConditionKind::MaxResources:
            { std::int64_t maximum = 0; return integer(condition.value, maximum); }
    }
    return false;
}

}  // namespace

const std::vector<std::string>& knownActions() { return kKnownActions; }

bool validPermissionBound(const PermissionBound& b) {
    return b.maxActions.size() <= 64 && b.maxResources.cpuMilli >= 0 &&
        b.maxResources.ramMiB >= 0 && b.maxResources.storageMiB >= 0 && b.maxSpend >= 0 &&
        std::all_of(b.maxActions.begin(), b.maxActions.end(), validActionPattern);
}

bool matchesPattern(const std::string& pattern, const std::string& value) {
    if (pattern.empty()) return false;
    if (pattern == value) return true;
    if (pattern.back() != '*') return false;
    const std::string prefix = pattern.substr(0, pattern.size() - 1);
    // Keep delimiters literal: X/* must never match a neighboring tenant Xsuffix.
    if (pattern.find('*') != pattern.size() - 1) return false;
    return value.rfind(prefix, 0) == 0;
}

std::string resourceUrn(const TenantId& tenant, const std::string& type,
                        const ResourceId& resource) {
    return "nimbus:tenant/" + tenant.toString() + "/" + type + "/" + resource.toString();
}

std::vector<PolicyValidationIssue> validatePolicy(const PolicyDocument& document) {
    std::vector<PolicyValidationIssue> issues;
    const auto add = [&](const std::string& path, const std::string& message) {
        issues.push_back(PolicyValidationIssue{path, message});
    };

    if (document.version != "2026-10-01") add("version", "version de politique inconnue");
    if (!document.tenant.isValid()) add("tenant", "locataire absent");
    if (!document.id.isValid()) add("id", "identifiant absent");
    if (document.name.empty() || document.name.size() > 128) add("name", "nom invalide");
    if (document.statements.empty() || document.statements.size() > 64) {
        add("statements", "nombre de déclarations hors bornes");
    }

    std::set<std::string> sids;
    for (std::size_t i = 0; i < document.statements.size(); ++i) {
        const auto& statement = document.statements[i];
        const std::string path = "statements[" + std::to_string(i) + "]";
        if (!statement.sid.empty()) {
            if (statement.sid.size() > 64 || !sids.insert(statement.sid).second) {
                add(path + ".sid", "sid vide, trop long ou dupliqué");
            }
        }
        if (statement.actions.empty() || statement.actions.size() > 64) {
            add(path + ".actions", "nombre d'actions hors bornes");
        }
        if (statement.resources.empty() || statement.resources.size() > 64) {
            add(path + ".resources", "nombre de ressources hors bornes");
        }
        if (statement.conditions.size() > 16) {
            add(path + ".conditions", "trop de conditions");
        }
        for (const auto& action : statement.actions) {
            if (!validActionPattern(action)) add(path + ".actions", "action ou joker invalide: " + action);
        }
        for (const auto& resource : statement.resources) {
            if (!validResourcePattern(resource)) {
                add(path + ".resources", "ressource ou joker invalide: " + resource);
            }
        }
        for (const auto& condition : statement.conditions) {
            if (!validCondition(condition)) add(path + ".conditions", "condition invalide");
        }
    }
    return issues;
}

Result<PolicyDocument> parsePolicyJson(const QByteArray& json, const TenantId& tenant,
                                       const PolicyId& id) {
    if (json.isEmpty() || json.size() > 65536) {
        return Error{ErrorCode::ValidationFailed, "policy document size out of bounds"};
    }
    QJsonParseError parseError{};
    const auto doc = QJsonDocument::fromJson(json, &parseError);
    if (parseError.error != QJsonParseError::NoError || !doc.isObject()) {
        return Error{ErrorCode::ValidationFailed, "invalid policy JSON"};
    }
    const QJsonObject root = doc.object();
    if (!fields(root, {"id", "tenant", "version", "name", "statements", "attachedUsers", "attachedRoles"}) ||
        !root.value("version").isString() || !root.value("name").isString() ||
        !root.value("statements").isArray() ||
        (root.contains("attachedUsers") && !root.value("attachedUsers").isArray()) ||
        (root.contains("attachedRoles") && !root.value("attachedRoles").isArray()))
        return Error{ErrorCode::ValidationFailed, "invalid policy fields"};

    PolicyDocument policy;
    policy.id = id;
    policy.tenant = tenant;
    policy.version = root.value(QStringLiteral("version")).toString().toStdString();
    policy.name = root.value(QStringLiteral("name")).toString().toStdString();
    if ((root.contains("id") && (!root.value("id").isString() ||
         root.value("id").toString().toStdString() != id.toString())) ||
        (root.contains("tenant") && (!root.value("tenant").isString() ||
         root.value("tenant").toString().toStdString() != tenant.toString())))
        return Error{ErrorCode::ValidationFailed, "policy identity mismatch"};

    const auto statements = root.value(QStringLiteral("statements")).toArray();
    for (const auto& value : statements) {
        if (!value.isObject()) return Error{ErrorCode::ValidationFailed, "statement is not an object"};
        const auto item = value.toObject();
        if (!fields(item, {"sid", "effect", "actions", "resources", "conditions"}) ||
            (item.contains("sid") && !item.value("sid").isString()) ||
            !item.value("actions").isArray() || !item.value("resources").isArray() ||
            (item.contains("conditions") && !item.value("conditions").isArray()))
            return Error{ErrorCode::ValidationFailed, "invalid statement fields"};
        PolicyStatement statement;
        statement.sid = item.value(QStringLiteral("sid")).toString().toStdString();
        const auto effect = item.value(QStringLiteral("effect")).toString();
        if (effect == QStringLiteral("Allow")) {
            statement.effect = Effect::Allow;
        } else if (effect == QStringLiteral("Deny")) {
            statement.effect = Effect::Deny;
        } else {
            return Error{ErrorCode::ValidationFailed, "unknown effect"};
        }
        for (const auto& action : item.value(QStringLiteral("actions")).toArray()) {
            if (!action.isString()) return Error{ErrorCode::ValidationFailed, "action is not a string"};
            statement.actions.push_back(action.toString().toStdString());
        }
        for (const auto& resource : item.value(QStringLiteral("resources")).toArray()) {
            if (!resource.isString()) {
                return Error{ErrorCode::ValidationFailed, "resource is not a string"};
            }
            statement.resources.push_back(resource.toString().toStdString());
        }
        for (const auto& conditionValue : item.value(QStringLiteral("conditions")).toArray()) {
            if (!conditionValue.isObject()) {
                return Error{ErrorCode::ValidationFailed, "condition is not an object"};
            }
            const auto conditionObject = conditionValue.toObject();
            if (!fields(conditionObject, {"kind", "key", "value"}) ||
                !conditionObject.value("kind").isString() ||
                !conditionObject.value("value").isString() ||
                (conditionObject.contains("key") && !conditionObject.value("key").isString()))
                return Error{ErrorCode::ValidationFailed, "invalid condition fields"};
            PolicyCondition condition;
            const auto kind = conditionObject.value(QStringLiteral("kind")).toString();
            if (kind == QStringLiteral("sourceAddress"))
                condition.kind = ConditionKind::SourceAddress;
            else if (kind == QStringLiteral("timeWindow"))
                condition.kind = ConditionKind::TimeWindow;
            else if (kind == QStringLiteral("resourceTag"))
                condition.kind = ConditionKind::ResourceTag;
            else if (kind == QStringLiteral("mfaRequired"))
                condition.kind = ConditionKind::MfaRequired;
            else if (kind == QStringLiteral("maxResources"))
                condition.kind = ConditionKind::MaxResources;
            else
                return Error{ErrorCode::ValidationFailed, "unknown condition kind"};
            condition.key = conditionObject.value(QStringLiteral("key")).toString().toStdString();
            condition.value = conditionObject.value(QStringLiteral("value")).toString().toStdString();
            statement.conditions.push_back(std::move(condition));
        }
        policy.statements.push_back(std::move(statement));
    }

    for (const auto& user : root.value(QStringLiteral("attachedUsers")).toArray()) {
        if (!user.isString() || !UserId::fromString(user.toString().toStdString()).isValid())
            return Error{ErrorCode::ValidationFailed, "invalid attached user"};
        policy.attachedUsers.push_back(UserId::fromString(user.toString().toStdString()));
    }
    for (const auto& role : root.value(QStringLiteral("attachedRoles")).toArray()) {
        if (!role.isString() || !RoleId::fromString(role.toString().toStdString()).isValid())
            return Error{ErrorCode::ValidationFailed, "invalid attached role"};
        policy.attachedRoles.push_back(RoleId::fromString(role.toString().toStdString()));
    }

    const auto issues = validatePolicy(policy);
    if (!issues.empty()) {
        std::string detail = "policy validation failed";
        for (const auto& issue : issues) detail += " | " + issue.path + ": " + issue.message;
        return Error{ErrorCode::ValidationFailed, detail};
    }
    return policy;
}

}  // namespace nimbus::core::iam
