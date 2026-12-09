#pragma once

// Nimbus F6 — privilege escalation analyzer. Owner: TOLOFON Nelkaël.
// Builds a permission graph from persisted IAM data and reports paths with minimal fixes.

#include <string>
#include <vector>

#include "nimbus/contracts/Policy.hpp"
#include "nimbus/core/iam/IamStore.hpp"

namespace nimbus::core::privileges {

class PrivilegeAnalyzer final : public contracts::IPrivilegeAnalyzer {
public:
    explicit PrivilegeAnalyzer(const iam::IamStore& store) noexcept : store_(store) {}

    [[nodiscard]] std::vector<contracts::PrivilegePath> findEscalationPaths(
        const contracts::TenantId& tenant) const override;
    [[nodiscard]] std::vector<std::string> findings(const contracts::TenantId& tenant) const override;

private:
    const iam::IamStore& store_;
};

}  // namespace nimbus::core::privileges
