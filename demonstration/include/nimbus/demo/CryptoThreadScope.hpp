#pragma once

#include <openssl/crypto.h>

namespace nimbus::demo {
// Dedicated-thread owner guard: construct before cryptographic resources so
// their destruction precedes per-thread OpenSSL cleanup. Never global cleanup.
class CryptoThreadScope final {
public:
    CryptoThreadScope() = default;
    ~CryptoThreadScope() { OPENSSL_thread_stop(); }
    CryptoThreadScope(const CryptoThreadScope&) = delete;
    CryptoThreadScope& operator=(const CryptoThreadScope&) = delete;
};
}
