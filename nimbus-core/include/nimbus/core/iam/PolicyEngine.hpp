#pragma once

// Nimbus F5 — real IAM policy engine. Owner: TOLOFON Nelkaël.
// Order: explicit Deny > explicit Allow > implicit Deny. Refuse by default.
// Holds immutable snapshots loaded from IamStore; no SQL during evaluation.

#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Policy.hpp"
#include "nimbus/core/iam/IamStore.hpp"

namespace nimbus::core::iam {

class PolicyEngine final : public contracts::IPolicyEngine {
public:
    explicit PolicyEngine(const contracts::ISimClock& clock) noexcept : clock_(clock) {}

    /// Refresh in-memory snapshots. Called by IamService after each IAM mutation.
    void reload(const IamStore& store);

    [[nodiscard]] contracts::Decision evaluate(const contracts::AccessRequest& request) const override;
    [[nodiscard]] std::vector<contracts::PolicyValidationIssue> validate(
        const contracts::PolicyDocument& document) const override;
    [[nodiscard]] std::vector<std::string> whoCanAccess(const contracts::TenantId& tenant,
                                                        const contracts::ResourceId& resource) const override;

    /// Convenience for the simulator and the API layer.
    [[nodiscard]] contracts::Decision check(const contracts::AuthContext& context,
                                            const std::string& action,
                                            const contracts::ResourceId& resource,
                                            const std::string& resourceType,
                                            const contracts::Tags& tags,
                                            const std::optional<contracts::Capacity>& requested) const;

private:
    struct CachedRole {
        RoleId id;
        TenantId tenant;
        std::string name;
        PermissionBound bound;
    };
    struct CachedUser {
        UserId id;
        TenantId tenant;
        std::string name;
        bool active = true;
        std::optional<PermissionBound> bound;
        std::vector<RoleId> roles;
    };

    [[nodiscard]] std::vector<RoleId> effectiveRoles(const contracts::AuthContext& context) const;
    [[nodiscard]] bool conditionsPass(const std::vector<contracts::PolicyCondition>& conditions,
                                      const contracts::AccessRequest& request) const;
    [[nodiscard]] std::optional<std::string> boundViolation(
        const std::vector<RoleId>& roles, const std::string& action,
        const std::optional<contracts::Capacity>& requested) const;

    const contracts::ISimClock& clock_;
    bool ready_ = false;
    std::vector<CachedUser> users_;
    std::vector<CachedRole> roles_;
    std::vector<contracts::PolicyDocument> policies_;
};

}  // namespace nimbus::core::iam
