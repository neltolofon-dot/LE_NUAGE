#include <QtTest/QTest>

#include <string>
#include <vector>

#include "nimbus/f2/Ipam.hpp"

using nimbus::contracts::ErrorCode;
using nimbus::contracts::IpAllocation;
using nimbus::contracts::ResourceId;
using nimbus::contracts::Tick;
using nimbus::f2::Cidr;
using nimbus::f2::Ipam;
using nimbus::f2::IPv4Address;

namespace {

ResourceId makeOwner(unsigned char tag) {
    ResourceId::Storage storage{};
    storage[0] = tag;
    return ResourceId(storage);
}

Cidr makePool(const std::string& text) {
    auto result = Cidr::parse(text);
    Q_ASSERT(result.isOk());
    return result.value();
}

IPv4Address makeAddress(const std::string& text) {
    auto result = IPv4Address::parse(text);
    Q_ASSERT(result.isOk());
    return result.value();
}

}  // namespace

class TestIpam : public QObject {
    Q_OBJECT

private slots:
    void allocatesLowestFreeAddress() {
        Ipam ipam(makePool("10.0.0.0/24"));
        QCOMPARE(ipam.allocatedCount(), std::size_t(0));
        QCOMPARE(ipam.freeCount(), std::uint64_t(253u));

        const ResourceId a = makeOwner(1);
        const ResourceId b = makeOwner(2);
        auto first = ipam.allocate(a);
        auto second = ipam.allocate(b);
        QVERIFY(first.isOk());
        QVERIFY(second.isOk());
        // .0 network, .1 gateway, .255 broadcast are reserved.
        QCOMPARE(QString::fromStdString(first.value().address), QStringLiteral("10.0.0.2"));
        QCOMPARE(QString::fromStdString(second.value().address), QStringLiteral("10.0.0.3"));
        QVERIFY(first.value().owner == a);
        QVERIFY(second.value().owner == b);
        QCOMPARE(ipam.allocatedCount(), std::size_t(2));
    }

    void neverAllocatesReservedAddresses() {
        Ipam ipam(makePool("10.0.0.0/29"));
        // .0 network, .1 gateway, .7 broadcast -> usable .2 .. .6 (5 leases).
        for (int i = 0; i < 5; ++i) {
            auto allocation = ipam.allocate(makeOwner(static_cast<unsigned char>(i + 1)));
            QVERIFY(allocation.isOk());
        }
        const auto exhausted = ipam.allocate(makeOwner(99));
        QVERIFY(!exhausted.isOk());
        QVERIFY(exhausted.code() == ErrorCode::QuotaExceeded);
        QVERIFY(!exhausted.error().detail.empty());

        for (const char* reserved : {"10.0.0.0", "10.0.0.1", "10.0.0.7"}) {
            QVERIFY(!ipam.find(makeAddress(reserved)).isOk());
        }
    }

    void foreignReleaseDoesNotReveal() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        const ResourceId intruder = makeOwner(2);
        auto allocation = ipam.allocate(owner);
        QVERIFY(allocation.isOk());
        const IPv4Address address = makeAddress(allocation.value().address);

        const auto foreign = ipam.release(address, intruder);
        QVERIFY(!foreign.isOk());
        QVERIFY(foreign.code() == ErrorCode::NotFound);

        const auto stillThere = ipam.find(address);
        QVERIFY(stillThere.isOk());
        QVERIFY(stillThere.value().owner == owner);
    }

    void releaseRequiresOwnerAndIsNotDouble() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        auto allocation = ipam.allocate(owner);
        QVERIFY(allocation.isOk());
        const IPv4Address address = makeAddress(allocation.value().address);

        QVERIFY(ipam.release(address, owner).isOk());
        QVERIFY(!ipam.find(address).isOk());

        const auto twice = ipam.release(address, owner);
        QVERIFY(!twice.isOk());
        QVERIFY(twice.code() == ErrorCode::NotFound);
    }

    void reusesFreedLowestAddress() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        auto first = ipam.allocate(owner);
        auto second = ipam.allocate(makeOwner(2));
        QVERIFY(first.isOk());
        QVERIFY(second.isOk());
        QCOMPARE(QString::fromStdString(first.value().address), QStringLiteral("10.0.0.2"));

        QVERIFY(ipam.release(makeAddress("10.0.0.2"), owner).isOk());
        auto again = ipam.allocate(makeOwner(3));
        QVERIFY(again.isOk());
        QCOMPARE(QString::fromStdString(again.value().address), QStringLiteral("10.0.0.2"));
    }

    void noLeakAfterAllocateReleaseCycles() {
        Ipam ipam(makePool("10.0.0.0/29"));
        const std::uint64_t capacity = ipam.capacity();
        QCOMPARE(capacity, std::uint64_t(5u));

        for (int cycle = 0; cycle < 3; ++cycle) {
            std::vector<IPv4Address> leases;
            for (std::uint64_t i = 0; i < capacity; ++i) {
                auto allocation = ipam.allocate(makeOwner(static_cast<unsigned char>(i + 1)));
                QVERIFY(allocation.isOk());
                auto parsed = IPv4Address::parse(allocation.value().address);
                QVERIFY(parsed.isOk());
                leases.push_back(parsed.value());
            }
            QCOMPARE(ipam.allocatedCount(), static_cast<std::size_t>(capacity));
            QCOMPARE(ipam.freeCount(), std::uint64_t(0u));
            QVERIFY(!ipam.allocate(makeOwner(200)).isOk());

            for (std::size_t i = 0; i < leases.size(); ++i) {
                QVERIFY(ipam.release(leases[i], makeOwner(static_cast<unsigned char>(i + 1))).isOk());
            }
            QCOMPARE(ipam.allocatedCount(), std::size_t(0));
            QCOMPARE(ipam.freeCount(), capacity);
        }
    }

    void supportsExpiringLeases() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        auto allocation = ipam.allocate(owner, 100);
        QVERIFY(allocation.isOk());
        QVERIFY(allocation.value().reserved);
        QCOMPARE(allocation.value().reservedUntil, Tick(100));

        const IPv4Address address = makeAddress(allocation.value().address);
        auto found = ipam.find(address);
        QVERIFY(found.isOk());
        QVERIFY(found.value().reserved);
        QCOMPARE(found.value().reservedUntil, Tick(100));

        QCOMPARE(ipam.releaseExpired(99), std::size_t(0));
        QVERIFY(ipam.find(address).isOk());

        QCOMPARE(ipam.releaseExpired(100), std::size_t(1));
        QVERIFY(!ipam.find(address).isOk());
    }

    void permanentLeaseIsNotExpired() {
        Ipam ipam(makePool("10.0.0.0/24"));
        auto allocation = ipam.allocate(makeOwner(1));
        QVERIFY(allocation.isOk());
        QVERIFY(!allocation.value().reserved);
        QCOMPARE(ipam.releaseExpired(1000000), std::size_t(0));
        QCOMPARE(ipam.allocatedCount(), std::size_t(1));
    }

    void slash31PoolHasNoAllocatableAddress() {
        Ipam ipam(makePool("10.0.0.0/31"));
        QCOMPARE(ipam.capacity(), std::uint64_t(0u));
        const auto result = ipam.allocate(makeOwner(1));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::QuotaExceeded);
    }

    void slash32PoolHasNoAllocatableAddress() {
        Ipam ipam(makePool("10.0.0.7/32"));
        QCOMPARE(ipam.capacity(), std::uint64_t(0u));
        QVERIFY(!ipam.allocate(makeOwner(1)).isOk());
        QVERIFY(!ipam.reserve(makeAddress("10.0.0.7"), makeOwner(1)).isOk());
    }

    void reserveRestoresPersistedLease() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        QVERIFY(ipam.reserve(makeAddress("10.0.0.2"), owner).isOk());

        auto found = ipam.find(makeAddress("10.0.0.2"));
        QVERIFY(found.isOk());
        QVERIFY(found.value().owner == owner);
        QCOMPARE(ipam.allocatedCount(), std::size_t(1));
        QCOMPARE(ipam.freeCount(), std::uint64_t(252u));

        // The reserved address is skipped, the next one is handed out.
        auto next = ipam.allocate(makeOwner(2));
        QVERIFY(next.isOk());
        QCOMPARE(QString::fromStdString(next.value().address), QStringLiteral("10.0.0.3"));
    }

    void reserveRejectsSpecialAndDuplicateAddresses() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);

        for (const char* reserved : {"10.0.0.0", "10.0.0.1", "10.0.0.255"}) {
            const auto result = ipam.reserve(makeAddress(reserved), owner);
            QVERIFY(!result.isOk());
            QVERIFY(result.code() == ErrorCode::InvalidArgument);
        }

        const auto outside = ipam.reserve(makeAddress("10.0.1.2"), owner);
        QVERIFY(!outside.isOk());
        QVERIFY(outside.code() == ErrorCode::InvalidArgument);

        QVERIFY(ipam.reserve(makeAddress("10.0.0.9"), owner).isOk());
        const auto duplicate = ipam.reserve(makeAddress("10.0.0.9"), makeOwner(2));
        QVERIFY(!duplicate.isOk());
        QVERIFY(duplicate.code() == ErrorCode::Conflict);
    }

    void releaseUnknownAddressIsNotFound() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const auto result = ipam.release(makeAddress("10.0.0.42"), makeOwner(1));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::NotFound);
        QCOMPARE(ipam.allocatedCount(), std::size_t(0));
    }

    void fullPoolStaysOrderedAndReusesReleasedGap() {
        Ipam ipam(makePool("10.0.0.0/24"));
        std::vector<IPv4Address> leases;
        std::vector<ResourceId> owners;
        for (std::uint64_t i = 0; i < ipam.capacity(); ++i) {
            const ResourceId owner = makeOwner(static_cast<unsigned char>(i + 1));
            auto allocation = ipam.allocate(owner);
            QVERIFY(allocation.isOk());
            auto parsed = IPv4Address::parse(allocation.value().address);
            QVERIFY(parsed.isOk());
            leases.push_back(parsed.value());
            owners.push_back(owner);
        }
        QCOMPARE(leases.size(), std::size_t(253));
        QCOMPARE(QString::fromStdString(leases.front().toString()), QStringLiteral("10.0.0.2"));
        QCOMPARE(QString::fromStdString(leases.back().toString()), QStringLiteral("10.0.0.254"));
        QCOMPARE(ipam.freeCount(), std::uint64_t(0u));

        // Freeing a hole in the middle makes it the next allocation again.
        const std::size_t holeIndex = 98;  // 10.0.0.100
        QCOMPARE(QString::fromStdString(leases[holeIndex].toString()), QStringLiteral("10.0.0.100"));
        QVERIFY(ipam.release(leases[holeIndex], owners[holeIndex]).isOk());
        auto reused = ipam.allocate(makeOwner(7));
        QVERIFY(reused.isOk());
        QCOMPARE(QString::fromStdString(reused.value().address), QStringLiteral("10.0.0.100"));
        QCOMPARE(ipam.freeCount(), std::uint64_t(0u));
    }

    void expiredLeaseIsReused() {
        Ipam ipam(makePool("10.0.0.0/24"));
        const ResourceId owner = makeOwner(1);
        auto allocation = ipam.allocate(owner, 10);
        QVERIFY(allocation.isOk());
        QCOMPARE(QString::fromStdString(allocation.value().address), QStringLiteral("10.0.0.2"));

        auto second = ipam.allocate(makeOwner(2));
        QVERIFY(second.isOk());
        QCOMPARE(QString::fromStdString(second.value().address), QStringLiteral("10.0.0.3"));

        QCOMPARE(ipam.releaseExpired(10), std::size_t(1));
        auto reused = ipam.allocate(makeOwner(3));
        QVERIFY(reused.isOk());
        QCOMPARE(QString::fromStdString(reused.value().address), QStringLiteral("10.0.0.2"));
    }
};

QTEST_GUILESS_MAIN(TestIpam)
#include "test_ipam.moc"
