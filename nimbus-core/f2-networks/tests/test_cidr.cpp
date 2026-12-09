#include <QtTest/QTest>

#include <optional>
#include <string>
#include <vector>

#include "nimbus/f2/Cidr.hpp"

using nimbus::contracts::ErrorCode;
using nimbus::f2::Cidr;
using nimbus::f2::IPv4Address;

namespace {

std::optional<Cidr> parseCidr(const std::string& text) {
    auto result = Cidr::parse(text);
    if (!result.isOk()) return std::nullopt;
    return result.value();
}

std::optional<IPv4Address> parseAddress(const std::string& text) {
    auto result = IPv4Address::parse(text);
    if (!result.isOk()) return std::nullopt;
    return result.value();
}

}  // namespace

class TestCidr : public QObject {
    Q_OBJECT

private slots:
    void parsesValidBlock() {
        auto c = parseCidr("192.168.1.128/25");
        QVERIFY(c.has_value());
        QCOMPARE(QString::fromStdString(c->toString()), QStringLiteral("192.168.1.128/25"));
        QCOMPARE(QString::fromStdString(IPv4Address(c->network()).toString()),
                 QStringLiteral("192.168.1.128"));
        QCOMPARE(QString::fromStdString(IPv4Address(c->broadcast()).toString()),
                 QStringLiteral("192.168.1.255"));
        QCOMPARE(static_cast<int>(c->prefixLength()), 25);
    }

    void canonicalizesHostBits() {
        auto c = parseCidr("10.20.30.40/8");
        QVERIFY(c.has_value());
        QCOMPARE(QString::fromStdString(c->toString()), QStringLiteral("10.0.0.0/8"));
        QCOMPARE(QString::fromStdString(c->address().toString()), QStringLiteral("10.20.30.40"));
        QCOMPARE(c->network(), std::uint32_t(0x0A000000u));
    }

    void rejectsInvalidInput_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("octet over 255") << "256.0.0.1/24";
        QTest::newRow("leading zero") << "010.0.0.1/24";
        QTest::newRow("missing octet") << "10.0.0/24";
        QTest::newRow("extra octet") << "10.0.0.0.1/24";
        QTest::newRow("junk") << "10.0.0.1abc/24";
        QTest::newRow("prefix too big") << "10.0.0.0/33";
        QTest::newRow("no prefix") << "10.0.0.0";
        QTest::newRow("empty") << "";
        QTest::newRow("empty octet") << "10..0.1/24";
        QTest::newRow("prefix leading zero") << "10.0.0.0/08";
        QTest::newRow("negative prefix") << "10.0.0.0/-1";
        QTest::newRow("double slash") << "10.0.0.0/8/8";
    }

    void rejectsInvalidInput() {
        QFETCH(QString, text);
        const auto result = Cidr::parse(text.toStdString());
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::InvalidArgument);
    }

    void rejectsInvalidAddresses_data() {
        QTest::addColumn<QString>("text");
        QTest::newRow("empty") << "";
        QTest::newRow("three octets") << "1.2.3";
        QTest::newRow("five octets") << "1.2.3.4.5";
        QTest::newRow("leading zero") << "1.2.3.04";
        QTest::newRow("non digit") << "1.2.x.4";
        QTest::newRow("too large") << "1.2.3.256";
    }

    void rejectsInvalidAddresses() {
        QFETCH(QString, text);
        QVERIFY(!IPv4Address::parse(text.toStdString()).isOk());
    }

    void handlesEdgeBlocks() {
        auto zero = parseCidr("0.0.0.0/0");
        QVERIFY(zero.has_value());
        QCOMPARE(zero->network(), std::uint32_t(0u));
        QCOMPARE(zero->broadcast(), std::uint32_t(0xFFFFFFFFu));
        QCOMPARE(zero->usableHostCount(), std::uint64_t(0xFFFFFFFEull));

        auto single = parseCidr("255.255.255.255/32");
        QVERIFY(single.has_value());
        QCOMPARE(single->network(), std::uint32_t(0xFFFFFFFFu));
        QCOMPARE(single->broadcast(), std::uint32_t(0xFFFFFFFFu));
        QCOMPARE(single->usableHostCount(), std::uint64_t(1u));
        QCOMPARE(QString::fromStdString(single->firstUsable().toString()),
                 QStringLiteral("255.255.255.255"));
        QCOMPARE(QString::fromStdString(single->lastUsable().toString()),
                 QStringLiteral("255.255.255.255"));

        auto ten = parseCidr("10.0.0.0/8");
        QVERIFY(ten.has_value());
        QCOMPARE(ten->broadcast(), std::uint32_t(0x0AFFFFFFu));
        QCOMPARE(ten->usableHostCount(), std::uint64_t(0xFFFFFEull));
    }

    void usableHostConventions() {
        auto slash24 = parseCidr("192.168.1.0/24");
        QVERIFY(slash24.has_value());
        QCOMPARE(slash24->usableHostCount(), std::uint64_t(254u));
        QCOMPARE(QString::fromStdString(slash24->firstUsable().toString()),
                 QStringLiteral("192.168.1.1"));
        QCOMPARE(QString::fromStdString(slash24->lastUsable().toString()),
                 QStringLiteral("192.168.1.254"));

        auto slash31 = parseCidr("192.168.1.0/31");
        QVERIFY(slash31.has_value());
        QCOMPARE(slash31->usableHostCount(), std::uint64_t(2u));
        QCOMPARE(QString::fromStdString(slash31->firstUsable().toString()),
                 QStringLiteral("192.168.1.0"));
        QCOMPARE(QString::fromStdString(slash31->lastUsable().toString()),
                 QStringLiteral("192.168.1.1"));

        auto slash32 = parseCidr("192.168.1.7/32");
        QVERIFY(slash32.has_value());
        QCOMPARE(slash32->usableHostCount(), std::uint64_t(1u));
    }

    void containsAddress() {
        auto c = parseCidr("10.0.0.0/8");
        QVERIFY(c.has_value());
        auto inside = parseAddress("10.42.7.9");
        auto outside = parseAddress("11.0.0.1");
        QVERIFY(inside.has_value());
        QVERIFY(outside.has_value());
        QVERIFY(c->contains(*inside));
        QVERIFY(!c->contains(*outside));
    }

    void containsAndOverlapsNested() {
        auto parent = parseCidr("10.0.0.0/8");
        auto child = parseCidr("10.1.2.0/24");
        auto sibling = parseCidr("10.2.0.0/16");
        auto other = parseCidr("192.168.0.0/16");
        QVERIFY(parent && child && sibling && other);
        QVERIFY(parent->contains(*child));
        QVERIFY(!child->contains(*parent));
        QVERIFY(parent->overlaps(*child));
        QVERIFY(child->overlaps(*parent));
        QVERIFY(!child->overlaps(*sibling));
        QVERIFY(!child->overlaps(*other));
        QVERIFY(!other->overlaps(*parent));
    }

    void comparesBlocks() {
        auto a = parseCidr("10.0.0.0/8");
        auto b = parseCidr("10.0.0.0/8");
        auto c = parseCidr("10.0.0.0/16");
        auto d = parseCidr("11.0.0.0/8");
        QVERIFY(a && b && c && d);
        QVERIFY(*a == *b);
        QVERIFY(*a != *c);
        QVERIFY(*a < *c);
        QVERIFY(*c < *d);
        QVERIFY(!(*d < *a));
    }

    void subnetsAscending() {
        auto parent = parseCidr("10.0.0.0/24");
        QVERIFY(parent.has_value());
        auto children = parent->subnets(26);
        QVERIFY(children.isOk());
        const auto& list = children.value();
        QCOMPARE(list.size(), std::size_t(4));
        QCOMPARE(QString::fromStdString(list[0].toString()), QStringLiteral("10.0.0.0/26"));
        QCOMPARE(QString::fromStdString(list[1].toString()), QStringLiteral("10.0.0.64/26"));
        QCOMPARE(QString::fromStdString(list[2].toString()), QStringLiteral("10.0.0.128/26"));
        QCOMPARE(QString::fromStdString(list[3].toString()), QStringLiteral("10.0.0.192/26"));
        for (const auto& child : list) QVERIFY(parent->contains(child));
    }

    void subnetsRejectsShorterPrefix() {
        auto parent = parseCidr("10.0.0.0/24");
        QVERIFY(parent.has_value());
        const auto result = parent->subnets(16);
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::InvalidArgument);
    }

    void subnetsRefusesExplosion() {
        auto parent = parseCidr("10.0.0.0/8");
        QVERIFY(parent.has_value());
        // /8 -> /25 would produce 131072 children, above the 65536 cap.
        const auto result = parent->subnets(25);
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::InvalidArgument);
        QVERIFY(!result.error().detail.empty());
    }

    void subnetsAtCapIsAllowed() {
        auto parent = parseCidr("10.0.0.0/8");
        QVERIFY(parent.has_value());
        // /8 -> /24 yields exactly 65536 children.
        const auto result = parent->subnets(24);
        QVERIFY(result.isOk());
        QCOMPARE(result.value().size(), std::size_t(65536));
    }

    void subnetsRejectsPrefixAbove32() {
        auto parent = parseCidr("10.0.0.0/24");
        QVERIFY(parent.has_value());
        const auto result = parent->subnets(33);
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::InvalidArgument);
    }

    void subnetsWithSamePrefixReturnsItself() {
        auto parent = parseCidr("10.0.0.0/24");
        QVERIFY(parent.has_value());
        const auto result = parent->subnets(24);
        QVERIFY(result.isOk());
        QCOMPARE(result.value().size(), std::size_t(1));
        QVERIFY(result.value().front() == *parent);
    }

    void adjacentBlocksDoNotOverlap() {
        auto lower = parseCidr("10.0.0.0/25");
        auto upper = parseCidr("10.0.0.128/25");
        auto parent = parseCidr("10.0.0.0/24");
        QVERIFY(lower && upper && parent);
        QVERIFY(!lower->overlaps(*upper));
        QVERIFY(!upper->overlaps(*lower));
        QVERIFY(parent->contains(*lower));
        QVERIFY(parent->contains(*upper));
    }

    void zeroBlockContainsEveryAddress() {
        auto everything = parseCidr("0.0.0.0/0");
        QVERIFY(everything.has_value());
        auto lowest = parseAddress("0.0.0.0");
        auto highest = parseAddress("255.255.255.255");
        QVERIFY(lowest && highest);
        QVERIFY(everything->contains(*lowest));
        QVERIFY(everything->contains(*highest));
        QVERIFY(everything->contains(*parseCidr("192.168.1.0/24")));
    }

    void containsRespectsBoundaries() {
        auto block = parseCidr("10.0.0.0/24");
        QVERIFY(block.has_value());
        for (const char* inside : {"10.0.0.0", "10.0.0.255"}) {
            auto address = parseAddress(inside);
            QVERIFY(address.has_value());
            QVERIFY(block->contains(*address));
        }
        for (const char* outside : {"9.255.255.255", "10.0.1.0"}) {
            auto address = parseAddress(outside);
            QVERIFY(address.has_value());
            QVERIFY(!block->contains(*address));
        }
    }
};

QTEST_GUILESS_MAIN(TestCidr)
#include "test_cidr.moc"
