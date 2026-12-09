#pragma once

// Nimbus — enveloped, versioned per-tenant secret store (owner: Nel, F8).
// Secrets are encrypted with AES-256-GCM by a per-tenant key wrapped by a master key.
// No plaintext secret may appear in code, logs, errors or snapshots.

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Identity.hpp"
#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

struct SecretMetadata {
    SecretId id;
    TenantId tenant;
    std::string name;
    std::uint32_t currentVersion = 0;
    Tick createdAt{};
    Tick rotatedAt{};
};

struct SecretVersionInfo {
    std::uint32_t version = 0;
    Tick createdAt{};
    bool active = false;
    std::string nonceB64;  // ciphertext nonce, never the plaintext
};

class ISecretStore {
public:
    virtual ~ISecretStore() = default;
    /// Requires an authenticated context with an IAM-authorized action in the engine.
    virtual Result<SecretId> put(const AuthContext& context, const std::string& name,
                                 const std::string& plaintext) = 0;
    virtual Result<std::string> get(const AuthContext& context, const SecretId& id,
                                    std::uint32_t version = 0) = 0;
    virtual Result<void> rotate(const AuthContext& context, const SecretId& id) = 0;
    [[nodiscard]] virtual Result<std::vector<SecretMetadata>> list(const AuthContext& context) const = 0;
    [[nodiscard]] virtual Result<std::vector<SecretVersionInfo>> versions(const AuthContext& context,
                                                                          const SecretId& id) const = 0;
};

/// Envelope encryption primitive. Implemented in nimbus-core with OpenSSL EVP.
class ISecretEnvelope {
public:
    virtual ~ISecretEnvelope() = default;
    [[nodiscard]] virtual Result<std::string> encrypt(const TenantId& tenant,
                                                      const std::string& plaintext) = 0;
    [[nodiscard]] virtual Result<std::string> decrypt(const TenantId& tenant,
                                                      const std::string& sealed) = 0;
};

}  // namespace nimbus::contracts
