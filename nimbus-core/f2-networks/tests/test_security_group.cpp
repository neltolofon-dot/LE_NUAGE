#include <QtTest/QTest>

#include <string>

#include "nimbus/contracts/Resources.hpp"
#include "nimbus/f2/Cidr.hpp"
#include "nimbus/f2/SecurityGroup.hpp"

using nimbus::contracts::ErrorCode;
using nimbus::contracts::SecurityGroupRule;
using nimbus::contracts::Tick;
using nimbus::f2::IPv4Address;
using nimbus::f2::SecurityGroup;

namespace {

IPv4Address makeAddress(const std::string& text) {
    auto result = IPv4Address::parse(text);
    Q_ASSERT(result.isOk());
    return result.value();
}

SecurityGroupRule makeRule(bool ingress, const std::string& protocol, std::uint16_t from,
                           std::uint16_t to, const std::string& cidr) {
    SecurityGroupRule rule;
    rule.ingress = ingress;
    rule.protocol = protocol;
    rule.portFrom = from;
    rule.portTo = to;
    rule.cidr = cidr;
    return rule;
}

}  // namespace

class TestSecurityGroup : public QObject {
    Q_OBJECT

private slots:
    void defaultRefuses() {
        SecurityGroup group;
        QVERIFY(!group.isAllowed(true, "tcp", 22, makeAddress("10.0.0.5"), 0));
        QVERIFY(!group.isAllowed(false, "tcp", 22, makeAddress("10.0.0.5"), 0));
    }

    void explicitAllowMatches() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        QVERIFY(group.isAllowed(true, "tcp", 22, makeAddress("10.0.0.5"), 0));
        // Wrong remote address.
        QVERIFY(!group.isAllowed(true, "tcp", 22, makeAddress("192.168.0.5"), 0));
        // Wrong port.
        QVERIFY(!group.isAllowed(true, "tcp", 23, makeAddress("10.0.0.5"), 0));
        // Wrong direction: no egress rule and no tracked flow for this remote
        // (a response to the allowed flow above is legitimately stateful, see
        // statefulResponseAllowed).
        QVERIFY(!group.isAllowed(false, "tcp", 22, makeAddress("10.0.0.6"), 0));
        // Wrong protocol.
        QVERIFY(!group.isAllowed(true, "udp", 22, makeAddress("10.0.0.5"), 0));
    }

    void portRangeBoundaries() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 8000, 8100, "10.0.0.0/8")).isOk());
        QVERIFY(group.isAllowed(true, "tcp", 8000, makeAddress("10.1.2.3"), 0));
        QVERIFY(group.isAllowed(true, "tcp", 8100, makeAddress("10.1.2.3"), 0));
        QVERIFY(group.isAllowed(true, "tcp", 8050, makeAddress("10.1.2.3"), 0));
        QVERIFY(!group.isAllowed(true, "tcp", 7999, makeAddress("10.1.2.3"), 0));
        QVERIFY(!group.isAllowed(true, "tcp", 8101, makeAddress("10.1.2.3"), 0));
    }

    void icmpWithoutPorts() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "icmp", 0, 0, "0.0.0.0/0")).isOk());
        QVERIFY(group.isAllowed(true, "icmp", 0, makeAddress("10.1.2.3"), 0));
    }

    void rejectsInvalidRules() {
        SecurityGroup group;

        auto badProtocol = group.addRule(makeRule(true, "gre", 0, 0, "10.0.0.0/8"));
        QVERIFY(!badProtocol.isOk());
        QVERIFY(badProtocol.code() == ErrorCode::InvalidArgument);

        auto badPorts = group.addRule(makeRule(true, "tcp", 100, 50, "10.0.0.0/8"));
        QVERIFY(!badPorts.isOk());
        QVERIFY(badPorts.code() == ErrorCode::InvalidArgument);

        auto icmpPorts = group.addRule(makeRule(true, "icmp", 8, 8, "10.0.0.0/8"));
        QVERIFY(!icmpPorts.isOk());
        QVERIFY(icmpPorts.code() == ErrorCode::InvalidArgument);

        auto badCidr = group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/99"));
        QVERIFY(!badCidr.isOk());
        QVERIFY(badCidr.code() == ErrorCode::InvalidArgument);

        QCOMPARE(group.ruleCount(), std::size_t(0));
    }

    void statefulResponseAllowed() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");

        QVERIFY(group.isAllowed(true, "tcp", 22, remote, 0));
        // Reverse flow: same protocol, same remote, local port = inbound destination.
        QVERIFY(group.isAllowed(false, "tcp", 22, remote, 0));

        // Unrelated egress traffic stays refused.
        QVERIFY(!group.isAllowed(false, "tcp", 80, remote, 0));
        QVERIFY(!group.isAllowed(false, "tcp", 22, makeAddress("10.0.0.9"), 0));
    }

    void expiredConnectionDoesNotGrantAccess() {
        SecurityGroup group;
        group.setConnectionTimeout(100);
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");

        QVERIFY(group.isAllowed(true, "tcp", 22, remote, 0));
        QCOMPARE(group.activeConnections(50), std::size_t(1));

        group.expireConnections(100);
        QCOMPARE(group.activeConnections(100), std::size_t(0));
        QVERIFY(!group.isAllowed(false, "tcp", 22, remote, 100));
    }

    void closedConnectionDoesNotGrantAccess() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");

        QVERIFY(group.isAllowed(true, "tcp", 22, remote, 0));
        QVERIFY(group.isAllowed(false, "tcp", 22, remote, 0));

        group.closeConnection("tcp", 22, remote);
        QVERIFY(!group.isAllowed(false, "tcp", 22, remote, 0));
    }

    void unrelatedInboundRefused() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        QVERIFY(group.isAllowed(true, "tcp", 22, makeAddress("10.0.0.5"), 0));
        QVERIFY(!group.isAllowed(true, "tcp", 23, makeAddress("10.0.0.5"), 0));
        QVERIFY(!group.isAllowed(true, "tcp", 22, makeAddress("203.0.113.5"), 0));
    }

    void egressRuleWorksIndependently() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(false, "udp", 53, 53, "10.0.0.0/8")).isOk());
        QVERIFY(group.isAllowed(false, "udp", 53, makeAddress("10.9.9.9"), 0));
        QVERIFY(!group.isAllowed(false, "udp", 54, makeAddress("10.9.9.9"), 0));
    }

    void egressRuleDoesNotOpenInbound() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(false, "udp", 53, 53, "10.0.0.0/8")).isOk());
        QVERIFY(group.isAllowed(false, "udp", 53, makeAddress("10.9.9.9"), 0));
        QCOMPARE(group.activeConnections(0), std::size_t(0));
        QVERIFY(!group.isAllowed(true, "udp", 53, makeAddress("10.9.9.9"), 0));
    }

    void nonStatefulRuleTracksNothing() {
        SecurityGroup group;
        SecurityGroupRule rule = makeRule(true, "tcp", 22, 22, "10.0.0.0/24");
        rule.stateful = false;
        QVERIFY(group.addRule(rule).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");
        QVERIFY(group.isAllowed(true, "tcp", 22, remote, 0));
        QCOMPARE(group.activeConnections(0), std::size_t(0));
        QVERIFY(!group.isAllowed(false, "tcp", 22, remote, 0));
    }

    void portBoundariesAreInclusive() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "tcp", 0, 0, "10.0.0.0/8")).isOk());
        QVERIFY(group.addRule(makeRule(true, "tcp", 65535, 65535, "10.0.0.0/8")).isOk());
        QVERIFY(group.isAllowed(true, "tcp", 0, makeAddress("10.1.1.1"), 0));
        QVERIFY(group.isAllowed(true, "tcp", 65535, makeAddress("10.1.1.1"), 0));
        QVERIFY(!group.isAllowed(true, "tcp", 1, makeAddress("10.1.1.1"), 0));
    }

    void icmpResponseIsStateful() {
        SecurityGroup group;
        QVERIFY(group.addRule(makeRule(true, "icmp", 0, 0, "10.0.0.0/24")).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");
        QVERIFY(group.isAllowed(true, "icmp", 0, remote, 0));
        QVERIFY(group.isAllowed(false, "icmp", 0, remote, 0));
        group.closeConnection("icmp", 0, remote);
        QVERIFY(!group.isAllowed(false, "icmp", 0, remote, 0));
    }

    void connectionTimeoutIsClampedToPositive() {
        SecurityGroup group;
        group.setConnectionTimeout(0);
        QVERIFY(group.addRule(makeRule(true, "tcp", 22, 22, "10.0.0.0/24")).isOk());
        const IPv4Address remote = makeAddress("10.0.0.5");
        QVERIFY(group.isAllowed(true, "tcp", 22, remote, 0));
        QCOMPARE(group.activeConnections(0), std::size_t(1));
        QCOMPARE(group.activeConnections(1), std::size_t(0));
    }
};

QTEST_GUILESS_MAIN(TestSecurityGroup)
#include "test_security_group.moc"
