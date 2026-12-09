#include <QtTest/QTest>

#include "nimbus/contracts/Clock.hpp"

using namespace nimbus::contracts;

class TestClock : public QObject {
    Q_OBJECT
private slots:
    void manualClock() {
        ManualSimClock clock(100);
        Tick observed = 0;
        clock.subscribe([&](Tick t) { observed = t; });
        clock.advance(50);
        QCOMPARE(clock.now(), Tick{150});
        QCOMPARE(observed, Tick{150});
        clock.set(10);
        QCOMPARE(clock.now(), Tick{10});
    }

    void splitMixIsDeterministic() {
        SplitMix64Rng a(99);
        SplitMix64Rng b(99);
        for (int i = 0; i < 32; ++i) QCOMPARE(a.nextUint64(), b.nextUint64());
    }

    void boundedRange() {
        SplitMix64Rng rng(5);
        for (int i = 0; i < 100; ++i) QVERIFY(rng.bounded(7) < 7);
        QCOMPARE(rng.bounded(0), std::uint32_t{0});
    }

    void labelSeedStable() {
        QCOMPARE(seedFromLabel("chaos"), seedFromLabel("chaos"));
        QVERIFY(seedFromLabel("chaos") != seedFromLabel("allocation"));
    }
};

QTEST_APPLESS_MAIN(TestClock)
#include "test_clock.moc"
