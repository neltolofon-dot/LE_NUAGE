#include "nimbus/contracts/Clock.hpp"

#include <algorithm>
#include <array>
#include <random>

namespace nimbus::contracts {

void ManualSimClock::advance(Tick deltaMs) noexcept {
    if (deltaMs <= 0) return;
    set(now_ + deltaMs);
}

void ManualSimClock::set(Tick absoluteMs) noexcept {
    now_ = absoluteMs;
    for (const auto& observer : observers_) {
        if (observer) observer(now_);
    }
}

void ManualSimClock::subscribe(std::function<void(Tick)> callback) {
    if (callback) observers_.push_back(std::move(callback));
}

std::uint64_t SplitMix64Rng::nextUint64() noexcept {
    state_ += 0x9e3779b97f4a7c15ULL;
    std::uint64_t z = state_;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

std::uint32_t SplitMix64Rng::bounded(std::uint32_t upperExclusive) noexcept {
    if (upperExclusive == 0) return 0;
    return static_cast<std::uint32_t>(nextUint64() % upperExclusive);
}

std::unique_ptr<IDeterministicRng> SplitMix64Rng::fork(std::string_view label) const {
    return std::make_unique<SplitMix64Rng>(seedFromLabel(label) ^ state_);
}

StrongId<OpaqueTag> SeededIdGenerator::next128() {
    StrongId<OpaqueTag>::Storage raw{};
    for (std::size_t i = 0; i < raw.size(); i += 8) {
        const std::uint64_t v = rng_.nextUint64();
        for (std::size_t j = 0; j < 8 && i + j < raw.size(); ++j) {
            raw[i + j] = static_cast<unsigned char>((v >> (8 * j)) & 0xFFU);
        }
    }
    return StrongId<OpaqueTag>(raw);
}

StrongId<OpaqueTag> RandomIdGenerator::next128() {
    StrongId<OpaqueTag>::Storage raw{};
    std::random_device device;
    for (auto& byte : raw) {
        byte = static_cast<unsigned char>(device());
    }
    return StrongId<OpaqueTag>(raw);
}

std::uint64_t seedFromLabel(std::string_view label) noexcept {
    std::uint64_t hash = 0xcbf29ce484222325ULL;
    for (const char c : label) {
        hash ^= static_cast<unsigned char>(c);
        hash *= 0x100000001b3ULL;
    }
    return hash;
}

}  // namespace nimbus::contracts
