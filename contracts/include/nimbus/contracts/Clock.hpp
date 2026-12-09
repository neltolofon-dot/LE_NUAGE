#pragma once

// Nimbus — injectable simulated clock and deterministic randomness.
// Same seed + same inputs => same results (PDF §2.4 rule 5).

#include <cstdint>
#include <functional>
#include <limits>
#include <memory>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Types.hpp"

namespace nimbus::contracts {

class ISimClock {
public:
    virtual ~ISimClock() = default;
    [[nodiscard]] virtual Tick now() const noexcept = 0;
    virtual void advance(Tick deltaMs) noexcept = 0;
    virtual void set(Tick absoluteMs) noexcept = 0;
    /// Called by drivers (QTimer, test harness) when time has moved.
    virtual void subscribe(std::function<void(Tick)> callback) = 0;
};

class ManualSimClock final : public ISimClock {
public:
    explicit ManualSimClock(Tick start = 0) noexcept : now_(start) {}
    [[nodiscard]] Tick now() const noexcept override { return now_; }
    void advance(Tick deltaMs) noexcept override;
    void set(Tick absoluteMs) noexcept override;
    void subscribe(std::function<void(Tick)> callback) override;

private:
    Tick now_ = 0;
    std::vector<std::function<void(Tick)>> observers_;
};

class IDeterministicRng {
public:
    virtual ~IDeterministicRng() = default;
    [[nodiscard]] virtual std::uint64_t nextUint64() noexcept = 0;
    [[nodiscard]] virtual std::uint32_t bounded(std::uint32_t upperExclusive) noexcept = 0;
    /// Independent stream derived from a label: chaos events must not disturb allocations.
    [[nodiscard]] virtual std::unique_ptr<IDeterministicRng> fork(std::string_view label) const = 0;
};

/// SplitMix64: small, deterministic, no undefined behaviour, no global state.
class SplitMix64Rng final : public IDeterministicRng {
public:
    explicit SplitMix64Rng(std::uint64_t seed) noexcept : state_(seed) {}
    [[nodiscard]] std::uint64_t nextUint64() noexcept override;
    [[nodiscard]] std::uint32_t bounded(std::uint32_t upperExclusive) noexcept override;
    [[nodiscard]] std::unique_ptr<IDeterministicRng> fork(std::string_view label) const override;

private:
    std::uint64_t state_;
};

/// Seeded identifier generator for reproducible demonstrations.
/// It is unpredictable inside the simulation but NOT cryptographically secure:
/// production-style entropy is provided by RandomIdGenerator when a real secret is used.
class SeededIdGenerator final : public IIdGenerator {
public:
    explicit SeededIdGenerator(std::uint64_t seed) noexcept : rng_(seed) {}
    StrongId<struct OpaqueTag> next128() override;

private:
    SplitMix64Rng rng_;
};

/// Non-deterministic generator (std::random_device). Used only outside replayable scenes.
class RandomIdGenerator final : public IIdGenerator {
public:
    StrongId<struct OpaqueTag> next128() override;
};

/// Derive a stable 64-bit seed from a string label (FNV-1a).
[[nodiscard]] std::uint64_t seedFromLabel(std::string_view label) noexcept;

}  // namespace nimbus::contracts
