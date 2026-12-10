#pragma once

// Nimbus F5/F7/F8 — cryptographic randomness for credentials.
// Simulation seeds stay deterministic (contracts::SeededIdGenerator); tokens and
// secret material MUST come from a cryptographic source (OpenSSL RAND_bytes).

#include <cstddef>
#include <string>

#include <openssl/rand.h>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::core::iam {

class SecureRandom final {
public:
    /// 128 bits from OpenSSL CSPRNG; used for IAM identifiers.
    [[nodiscard]] static contracts::StrongId<contracts::OpaqueTag> id();

    /// Lower-case hex of `byteCount` random bytes; 32 bytes => 64 hex chars.
    [[nodiscard]] static std::string hex(std::size_t byteCount);

    SecureRandom() = delete;
};

template <class Id>
[[nodiscard]] Id makeSecureId() {
    return Id(SecureRandom::id().raw());
}

}  // namespace nimbus::core::iam
