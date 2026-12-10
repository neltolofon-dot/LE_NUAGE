#include "nimbus/core/iam/SecureToken.hpp"

#include <array>
#include <stdexcept>

namespace nimbus::core::iam {

contracts::StrongId<contracts::OpaqueTag> SecureRandom::id() {
    contracts::StrongId<contracts::OpaqueTag>::Storage raw{};
    if (RAND_bytes(raw.data(), static_cast<int>(raw.size())) != 1) {
        throw std::runtime_error("CSPRNG failure");
    }
    return contracts::StrongId<contracts::OpaqueTag>(raw);
}

std::string SecureRandom::hex(std::size_t byteCount) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(byteCount * 2);
    for (std::size_t i = 0; i < byteCount; ++i) {
        unsigned char byte = 0;
        if (RAND_bytes(&byte, 1) != 1) throw std::runtime_error("CSPRNG failure");
        out.push_back(kHex[(byte >> 4) & 0x0FU]);
        out.push_back(kHex[byte & 0x0FU]);
    }
    return out;
}

}  // namespace nimbus::core::iam
