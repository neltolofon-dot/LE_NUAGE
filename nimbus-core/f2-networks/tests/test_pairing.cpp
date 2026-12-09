#include <QtTest/QTest>

#include <string>

#include "nimbus/f2/Cidr.hpp"
#include "nimbus/f2/NetworkPairing.hpp"

using nimbus::contracts::ErrorCode;
using nimbus::contracts::TenantId;
using nimbus::f2::Cidr;
using nimbus::f2::NetworkEndpoint;
using nimbus::f2::NetworkPairing;
using nimbus::f2::PairingState;

namespace {

TenantId makeTenant(unsigned char tag) {
    TenantId::Storage storage{};
    storage[0] = tag;
    return TenantId(storage);
}

NetworkEndpoint makeEndpoint(unsigned char tenantTag, const std::string& cidrText) {
    auto cidr = Cidr::parse(cidrText);
    Q_ASSERT(cidr.isOk());
    return NetworkEndpoint{makeTenant(tenantTag), cidr.value()};
}

}  // namespace

class TestPairing : public QObject {
    Q_OBJECT

private slots:
    void validPairingAwaitsConsent() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.state() == PairingState::AwaitingConsent);
        QVERIFY(!pairing.isActive());
        QVERIFY(pairing.refusalReason().empty());
    }

    void activationRequiresBothConsents() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.hasConsent(makeTenant(1)));
        QVERIFY(!pairing.isActive());
        QVERIFY(pairing.state() == PairingState::AwaitingConsent);

        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.isActive());
        QVERIFY(pairing.state() == PairingState::Active);
        QVERIFY(pairing.hasConsent(makeTenant(2)));
    }

    void nonOwnerCannotConsent() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        const auto result = pairing.consent(makeTenant(9));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::Forbidden);
        QVERIFY(!pairing.isActive());
        QVERIFY(!pairing.hasConsent(makeTenant(9)));
    }

    void withdrawDeactivates() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.isActive());

        QVERIFY(pairing.withdraw(makeTenant(1)).isOk());
        QVERIFY(!pairing.isActive());
        QVERIFY(pairing.state() == PairingState::Deactivated);
        QVERIFY(!pairing.hasConsent(makeTenant(1)));
        QVERIFY(pairing.hasConsent(makeTenant(2)));
    }

    void withdrawWithoutConsentFails() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        const auto result = pairing.withdraw(makeTenant(1));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::NotFound);
    }

    void withdrawByNonOwnerForbidden() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        const auto result = pairing.withdraw(makeTenant(3));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::Forbidden);
    }

    void selfPairingRefused() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(1, "10.1.0.0/24"));
        QVERIFY(pairing.state() == PairingState::Refused);
        QVERIFY(!pairing.isActive());
        QVERIFY(!pairing.refusalReason().empty());
    }

    void overlappingCidrsRefused() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/16"), makeEndpoint(2, "10.0.5.0/24"));
        QVERIFY(pairing.state() == PairingState::Refused);
        QVERIFY(!pairing.isActive());
        QVERIFY(pairing.refusalReason().find("overlap") != std::string::npos);
    }

    void consentOnRefusedIsConflict() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/16"), makeEndpoint(2, "10.0.5.0/24"));
        const auto result = pairing.consent(makeTenant(1));
        QVERIFY(!result.isOk());
        QVERIFY(result.code() == ErrorCode::Conflict);
        QVERIFY(!pairing.isActive());
    }

    void canReactivateAfterWithdraw() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.withdraw(makeTenant(2)).isOk());
        QVERIFY(!pairing.isActive());
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.isActive());
    }

    void consentIsIdempotent() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(!pairing.isActive());
        QCOMPARE(static_cast<int>(pairing.state()), static_cast<int>(PairingState::AwaitingConsent));
    }

    void adjacentCidrsMayBePaired() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/25"), makeEndpoint(2, "10.0.0.128/25"));
        QVERIFY(pairing.state() == PairingState::AwaitingConsent);
        QVERIFY(pairing.refusalReason().empty());
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.isActive());
    }

    void equalCidrsAreRefused() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.0.0.0/24"));
        QVERIFY(pairing.state() == PairingState::Refused);
        QVERIFY(!pairing.isActive());
    }

    void withdrawKeepsTheOtherConsent() {
        NetworkPairing pairing(makeEndpoint(1, "10.0.0.0/24"), makeEndpoint(2, "10.1.0.0/24"));
        QVERIFY(pairing.consent(makeTenant(1)).isOk());
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.withdraw(makeTenant(2)).isOk());
        QVERIFY(pairing.hasConsent(makeTenant(1)));
        QVERIFY(!pairing.hasConsent(makeTenant(2)));
        // Re-consent alone is not enough: the other owner must still consent.
        QVERIFY(pairing.consent(makeTenant(2)).isOk());
        QVERIFY(pairing.isActive());
    }
};

QTEST_GUILESS_MAIN(TestPairing)
#include "test_pairing.moc"
