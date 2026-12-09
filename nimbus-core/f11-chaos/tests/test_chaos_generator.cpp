#include <QtTest/QTest>

#include <iomanip>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "nimbus/contracts/Clock.hpp"
#include "nimbus/contracts/Errors.hpp"
#include "nimbus/contracts/Resources.hpp"
#include "nimbus/contracts/Types.hpp"
#include "nimbus/f11/ChaosGenerator.hpp"

using nimbus::contracts::ErrorCode;
using nimbus::contracts::HostId;
using nimbus::contracts::SimulationEvent;
using nimbus::contracts::SplitMix64Rng;
using namespace nimbus::f11;

namespace {

HostId makeHost(unsigned value) {
    std::ostringstream out;
    out << std::hex << std::setw(32) << std::setfill('0') << value;
    return HostId::fromString(out.str());
}

ChaosInventory makeInventory() {
    ChaosInventory inventory;
    inventory.hosts = {
        HostEntry{makeHost(1), "Zone Alpha"},
        HostEntry{makeHost(2), "Zone Alpha"},
        HostEntry{makeHost(3), "Zone B"},
        HostEntry{makeHost(4), "Zone B"},
    };
    inventory.zones = {"Zone Alpha", "Zone B"};
    inventory.links = {
        LinkEntry{"link one", "Zone Alpha", "Zone B"},
        LinkEntry{"link-2", "Zone Alpha", "Zone B"},
        LinkEntry{"link-3", "Zone B", "Zone B"},
        LinkEntry{"link-4", "Zone Alpha", "Zone Alpha"},
    };
    return inventory;
}

/// Full profile: guarantees host, zone, load and link activity.
ChaosProfile makeFullProfile() {
    ChaosProfile profile;
    profile.horizon = 600 * 1000;
    profile.hostFailureCount = 4;
    profile.zoneFailureCount = 4;
    profile.linkDegradationCount = 10;
    profile.loadSpikeCount = 4;
    profile.minRepairDelayMs = 1 * 1000;
    profile.maxRepairDelayMs = 60 * 1000;
    profile.minLatencyMs = 10;
    profile.maxLatencyMs = 500;
    profile.minLossPercent = 1;
    profile.maxLossPercent = 80;
    return profile;
}

bool typeIs(const SimulationEvent& event, std::string_view type) {
    return event.type == std::string(type);
}

std::string fingerprint(const ChaosSchedule& schedule) {
    std::string out;
    for (const auto& event : schedule.events()) {
        out += std::to_string(event.at);
        out += '|';
        out += event.type;
        out += '|';
        out += event.subject;
        out += '|';
        out += std::to_string(event.sequence);
        out += '|';
        out += event.detail;
        out += '\n';
    }
    return out;
}

std::size_t countType(const ChaosSchedule& schedule, std::string_view type) {
    std::size_t count = 0;
    for (const auto& event : schedule.events()) {
        if (event.type == std::string(type)) ++count;
    }
    return count;
}

}  // namespace

class TestChaosGenerator : public QObject {
    Q_OBJECT
private slots:
    void sameSeedIsByteIdentical() {
        const ChaosInventory inventory = makeInventory();
        const ChaosProfile profile = makeFullProfile();

        SplitMix64Rng rngA(20261209U);
        ChaosGenerator first(rngA, 20261209U, profile);
        const auto scheduleA = first.generate(inventory);
        QVERIFY(scheduleA.isOk());

        // Same generator, second call: pure and call-order independent.
        const auto scheduleA2 = first.generate(inventory);
        QVERIFY(scheduleA2.isOk());
        QVERIFY(fingerprint(scheduleA.value()) == fingerprint(scheduleA2.value()));

        // Freshly constructed generator with the same seed: identical schedule.
        SplitMix64Rng rngB(20261209U);
        ChaosGenerator second(rngB, 20261209U, profile);
        const auto scheduleB = second.generate(inventory);
        QVERIFY(scheduleB.isOk());
        QVERIFY(fingerprint(scheduleA.value()) == fingerprint(scheduleB.value()));
        QVERIFY(!scheduleA.value().events().empty());
    }

    void differentSeedsDiverge() {
        const ChaosInventory inventory = makeInventory();
        const ChaosProfile profile = makeFullProfile();

        SplitMix64Rng rngA(1U);
        ChaosGenerator first(rngA, 1U, profile);
        const auto scheduleA = first.generate(inventory);
        QVERIFY(scheduleA.isOk());

        SplitMix64Rng rngB(2U);
        ChaosGenerator second(rngB, 2U, profile);
        const auto scheduleB = second.generate(inventory);
        QVERIFY(scheduleB.isOk());

        QVERIFY(scheduleA.value().events().size() == scheduleB.value().events().size());
        QVERIFY(fingerprint(scheduleA.value()) != fingerprint(scheduleB.value()));
    }

    void orderingAndStrictSequence() {
        SplitMix64Rng rng(77U);
        ChaosGenerator generator(rng, 77U, makeFullProfile());
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());

        const auto& events = schedule.value().events();
        QVERIFY(events.size() > 4U);
        for (std::size_t i = 0; i < events.size(); ++i) {
            QVERIFY(events[i].sequence == static_cast<std::uint64_t>(i) + 1U);
            if (i > 0) {
                QVERIFY(events[i - 1].at <= events[i].at);
                QVERIFY(events[i - 1].sequence < events[i].sequence);
            }
        }
    }

    void recoveryFollowsFailure() {
        SplitMix64Rng rng(4242U);
        ChaosGenerator generator(rng, 4242U, makeFullProfile());
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());
        QVERIFY(countType(schedule.value(), kHostFailed) > 0U);
        QVERIFY(countType(schedule.value(), kHostRecovered) > 0U);
        QVERIFY(countType(schedule.value(), kZoneFailed) > 0U);
        QVERIFY(countType(schedule.value(), kLoadSpike) > 0U);

        // Track down/up transitions per subject: never a recovery before a
        // failure, never two failures in a row without a recovery.
        std::map<std::string, bool> down;
        for (const auto& event : schedule.value().events()) {
            const bool isHostFailure = typeIs(event, kHostFailed);
            const bool isZoneFailure = typeIs(event, kZoneFailed);
            const bool isSpike = typeIs(event, kLoadSpike);
            const bool isHostRecovery = typeIs(event, kHostRecovered);
            const bool isZoneRecovery = typeIs(event, kZoneRecovered);
            const bool isNormal = typeIs(event, kLoadNormal);
            // Failure and recovery of one subject share a family key: the event
            // type itself differs ("host.failed" vs "host.recovered").
            std::string family;
            if (isHostFailure || isHostRecovery) {
                family = "host";
            } else if (isZoneFailure || isZoneRecovery) {
                family = "zone";
            } else if (isSpike || isNormal) {
                family = "load";
            } else {
                continue;
            }
            const std::string key = family + "/" + event.subject;
            const bool isFailure = isHostFailure || isZoneFailure || isSpike;
            const bool isRecovery = isHostRecovery || isZoneRecovery || isNormal;
            if (isFailure) {
                QVERIFY2(!down[key], "failure repeated without a recovery");
                down[key] = true;
            } else if (isRecovery) {
                QVERIFY2(down[key], "recovery before its failure");
                down[key] = false;
            }
        }
        for (const auto& entry : down) {
            QVERIFY2(!entry.second, "failure left without recovery inside the horizon");
        }
    }

    void latencyAndLossBounded() {
        bool sawLatency = false;
        bool sawLoss = false;
        for (unsigned seed = 1; seed <= 8U; ++seed) {
            SplitMix64Rng rng(seed);
            ChaosGenerator generator(rng, seed, makeFullProfile());
            const auto schedule = generator.generate(makeInventory());
            QVERIFY(schedule.isOk());
            for (const auto& event : schedule.value().events()) {
                if (typeIs(event, kLinkLatency)) {
                    sawLatency = true;
                    QVERIFY(event.detail.find("\"from\":\"") != std::string::npos);
                    QVERIFY(event.detail.find("\"to\":\"") != std::string::npos);
                } else if (typeIs(event, kLinkLoss)) {
                    sawLoss = true;
                    QVERIFY(event.detail.find("\"lossPercent\":") != std::string::npos);
                }
            }
        }
        QVERIFY2(sawLatency, "no link.latency episode across seeds");
        QVERIFY2(sawLoss, "no link.loss episode across seeds");

        // Exact numeric bounds on a deterministic schedule.
        SplitMix64Rng rng(1234U);
        ChaosGenerator generator(rng, 1234U, makeFullProfile());
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());
        for (const auto& event : schedule.value().events()) {
            if (typeIs(event, kLinkLatency)) {
                const auto pos = event.detail.find("\"latencyMs\":");
                QVERIFY(pos != std::string::npos);
                const int value = std::stoi(event.detail.substr(pos + 12));
                QVERIFY(value >= 10 && value <= 500);
            } else if (typeIs(event, kLinkLoss)) {
                const auto pos = event.detail.find("\"lossPercent\":");
                QVERIFY(pos != std::string::npos);
                const int value = std::stoi(event.detail.substr(pos + 14));
                QVERIFY(value >= 0 && value <= 100);
            }
        }
    }

    void loadSpikeAndNormalisationCarryTheirOwnValues() {
        SplitMix64Rng rng(777U);
        ChaosGenerator generator(rng, 777U, makeFullProfile());
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());

        bool sawSpike = false;
        bool sawNormal = false;
        for (const auto& event : schedule.value().events()) {
            if (!typeIs(event, kLoadSpike) && !typeIs(event, kLoadNormal)) continue;
            const auto pos = event.detail.find("\"loadPercent\":");
            QVERIFY(pos != std::string::npos);
            const int value = std::stoi(event.detail.substr(pos + 14));
            if (typeIs(event, kLoadSpike)) {
                sawSpike = true;
                QVERIFY(value >= 70 && value <= 99);
            } else {
                sawNormal = true;
                QVERIFY(value <= 30);
            }
        }
        QVERIFY2(sawSpike, "no load.spike event");
        QVERIFY2(sawNormal, "no load.normal event");
    }

    void emptyInventoryGivesEmptySchedule() {
        ChaosInventory empty;
        SplitMix64Rng rng(9U);
        ChaosGenerator generator(rng, 9U);
        const auto schedule = generator.generate(empty);
        QVERIFY(schedule.isOk());
        QVERIFY(schedule.value().events().empty());
        QVERIFY(!schedule.value().isHostDownAt(makeHost(1), 0));
        QVERIFY(!schedule.value().isZoneDownAt("nowhere", 0));
    }

    void duplicateInventoryRejected() {
        SplitMix64Rng rng(11U);
        ChaosGenerator generator(rng, 11U);

        ChaosInventory duplicateHosts;
        duplicateHosts.hosts = {HostEntry{makeHost(1), "A"}, HostEntry{makeHost(1), "B"}};
        const auto hostsResult = generator.generate(duplicateHosts);
        QVERIFY(!hostsResult.isOk());
        QVERIFY(hostsResult.code() == ErrorCode::InvalidArgument);

        ChaosInventory duplicateZones;
        duplicateZones.zones = {"A", "A"};
        QVERIFY(generator.generate(duplicateZones).code() == ErrorCode::InvalidArgument);

        ChaosInventory duplicateLinks;
        duplicateLinks.links = {LinkEntry{"l", "A", "B"}, LinkEntry{"l", "B", "A"}};
        QVERIFY(generator.generate(duplicateLinks).code() == ErrorCode::InvalidArgument);
    }

    void invalidProfileRejected() {
        SplitMix64Rng rng(12U);
        ChaosProfile profile;
        profile.horizon = 0;
        ChaosGenerator generator(rng, 12U, profile);
        QVERIFY(generator.generate(makeInventory()).code() == ErrorCode::InvalidArgument);
    }

    void noEventOutsideHorizon() {
        const ChaosProfile profile = makeFullProfile();
        SplitMix64Rng rng(5150U);
        ChaosGenerator generator(rng, 5150U, profile);
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());
        for (const auto& event : schedule.value().events()) {
            QVERIFY(event.at >= 0);
            QVERIFY(event.at <= profile.horizon);
        }
    }

    void queriesAreCoherent() {
        ChaosProfile profile = makeFullProfile();
        profile.zoneFailureCount = 0;  // isolate host downtime from zone downtime

        SplitMix64Rng rng(31337U);
        ChaosGenerator generator(rng, 31337U, profile);
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());

        bool checked = false;
        for (const auto& event : schedule.value().events()) {
            if (!typeIs(event, kHostFailed)) continue;
            const HostId host = HostId::fromString(event.subject);
            QVERIFY(schedule.value().isHostDownAt(host, event.at));
            QVERIFY(!schedule.value().failuresOf(host).empty());
            // Recovery is two events later for the same host in this profile.
            const auto end = event.at + 1;  // still down a millisecond later
            QVERIFY(schedule.value().isHostDownAt(host, end));
            checked = true;
        }
        QVERIFY(checked);

        // A host that never failed reports no failures and no downtime.
        const HostId stranger = makeHost(999);
        QVERIFY(schedule.value().failuresOf(stranger).empty());
        QVERIFY(!schedule.value().isHostDownAt(stranger, 0));
    }

    void jsonDetailIsWellFormed() {
        SplitMix64Rng rng(808U);
        ChaosGenerator generator(rng, 808U, makeFullProfile());
        const auto schedule = generator.generate(makeInventory());
        QVERIFY(schedule.isOk());
        QVERIFY(!schedule.value().events().empty());
        QVERIFY(schedule.value().seed() == std::uint64_t{808U});
        QVERIFY(std::string(schedule.value().streamLabel()) == "f11.chaos");

        for (const auto& event : schedule.value().events()) {
            QVERIFY(event.detail.front() == '{');
            QVERIFY(event.detail.back() == '}');
            QVERIFY(event.detail.find("\"seed\":") != std::string::npos);
            QVERIFY(event.detail.find("\"stream\":\"f11.chaos\"") != std::string::npos);
            QVERIFY(event.detail.find("\"type\":\"" + event.type + "\"") != std::string::npos);
            QVERIFY(event.detail.find("\"subject\":") == std::string::npos);
            // Quotes must be balanced: every '"' is escaped or a real delimiter.
            int quoteCount = 0;
            for (std::size_t i = 0; i < event.detail.size(); ++i) {
                if (event.detail[i] == '\\') {
                    ++i;
                    continue;
                }
                if (event.detail[i] == '"') ++quoteCount;
            }
            QCOMPARE(quoteCount % 2, 0);
        }

        // Names containing spaces survive verbatim inside the JSON string.
        bool sawZoneWithSpace = false;
        for (const auto& event : schedule.value().events()) {
            if (typeIs(event, kZoneFailed) || typeIs(event, kHostFailed) ||
                typeIs(event, kLoadSpike)) {
                if (event.detail.find("\"zone\":\"Zone Alpha\"") != std::string::npos) {
                    sawZoneWithSpace = true;
                }
            }
        }
        QVERIFY(sawZoneWithSpace);
    }
};

QTEST_GUILESS_MAIN(TestChaosGenerator)
#include "test_chaos_generator.moc"
