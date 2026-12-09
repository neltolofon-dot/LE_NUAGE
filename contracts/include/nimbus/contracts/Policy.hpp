#pragma once

// Nimbus — IAM policy evaluation and privilege analysis (owner: Nel, F5/F6).
// Evaluation order is fixed by the cahier des charges:
//   1. explicit DENY  2. explicit ALLOW  3. implicit DENY (default refuse).

#include <optional>
#include <string>
#include <vector>

#include <QJsonObject>

#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

enum class Effect : std::int32_t { Deny = 0, Allow = 1 };
[[nodiscard]] const char* toString(Effect effect) noexcept;

enum class ConditionKind : std::int32_t {
    None = 0,
    SourceAddress,
    TimeWindow,
    ResourceTag,
    MfaRequired,
    MaxResources
};
[[nodiscard]] const char* toString(ConditionKind kind) noexcept;

struct PolicyCondition {
    ConditionKind kind = ConditionKind::None;
    std::string key;
    std::string value;
};

struct PolicyStatement {
    Effect effect = Effect::Deny;
    std::vector<std::string> actions;
    std::vector<std::string> resources;
    std::vector<PolicyCondition> conditions;
    std::string sid;
};

struct PolicyDocument {
    PolicyId id;
    std::string version = "2026-10-01";
    TenantId tenant;
    std::string name;
    std::vector<PolicyStatement> statements;
    std::vector<UserId> attachedUsers;
    std::vector<RoleId> attachedRoles;
    [[nodiscard]] QJsonObject toJson() const;
};

struct PolicyValidationIssue {
    std::string path;
    std::string message;
};

struct AccessRequest {
    AuthContext context;
    std::string action;
    ResourceId resource;
    std::string resourceType;
    Tags resourceTags;
    std::optional<Capacity> requested;
    std::vector<std::string> matchedPolicies;  // filled by the engine, read-only to callers
};

struct Decision {
    bool allowed = false;
    Effect effect = Effect::Deny;               // Deny also for implicit refuse
    std::string reason;                         // "explicit deny by policy P12" / "no allow matched"
    std::string policyId;                       // may be empty on implicit deny
    std::vector<std::string> evaluatedStatements;
};

class IPolicyEngine {
public:
    virtual ~IPolicyEngine() = default;
    [[nodiscard]] virtual Decision evaluate(const AccessRequest& request) const = 0;
    [[nodiscard]] virtual std::vector<PolicyValidationIssue> validate(const PolicyDocument& doc) const = 0;
    [[nodiscard]] virtual std::vector<std::string> whoCanAccess(const TenantId& tenant,
                                                                 const ResourceId& resource) const = 0;
};

class IPolicySimulator {
public:
    virtual ~IPolicySimulator() = default;
    struct Answer {
        std::string question;
        std::string answer;
        std::vector<std::string> explanations;
    };
    [[nodiscard]] virtual Answer can(const TenantId& tenant, const UserId& actor,
                                     const std::string& action, const ResourceId& resource) const = 0;
};

struct PrivilegePath {
    enum class Kind { SelfPolicyEdit, RoleEscalation, RoleTransfer, ResourceTakeover };
    Kind kind = Kind::SelfPolicyEdit;
    std::vector<std::string> steps;       // ordered actions
    std::vector<PolicyId> policies;
    std::string explanation;
    std::string minimalFix;
    std::int32_t severity = 0;            // 0..100
};

class IPrivilegeAnalyzer {
public:
    virtual ~IPrivilegeAnalyzer() = default;
    [[nodiscard]] virtual std::vector<PrivilegePath> findEscalationPaths(const TenantId& tenant) const = 0;
    [[nodiscard]] virtual std::vector<std::string> findings(const TenantId& tenant) const = 0;
};

}  // namespace nimbus::contracts
