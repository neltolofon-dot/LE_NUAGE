#pragma once

// Nimbus F5 — JSON policy parsing and validation. Owner: TOLOFON Nelkaël.
// Refuse par défaut : any malformed / oversized / unreasonable document is rejected
// before it reaches storage or the evaluation engine (S8).

#include <string>
#include <vector>

#include <QByteArray>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Policy.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::core::iam {

/// Actions connues du plan de contrôle. Une action inconnue est refusée.
[[nodiscard]] const std::vector<std::string>& knownActions();
[[nodiscard]] bool validPermissionBound(const contracts::PermissionBound& bound);

/// Valide un document déjà construit.
[[nodiscard]] std::vector<contracts::PolicyValidationIssue> validatePolicy(
    const contracts::PolicyDocument& document);

/// Parse et valide un JSON de politique ; l'identifiant est généré par l'appelant.
[[nodiscard]] contracts::Result<contracts::PolicyDocument> parsePolicyJson(
    const QByteArray& json, const contracts::TenantId& tenant, const contracts::PolicyId& id);

/// Correspondance contrôlée : uniquement 'x' exact ou 'prefix*' avec un seul '*' final.
[[nodiscard]] bool matchesPattern(const std::string& pattern, const std::string& value);

/// URN canonique utilisé dans les politiques et les simulateurs.
[[nodiscard]] std::string resourceUrn(const contracts::TenantId& tenant,
                                      const std::string& type,
                                      const contracts::ResourceId& resource);

}  // namespace nimbus::core::iam
