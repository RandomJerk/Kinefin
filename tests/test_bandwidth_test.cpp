// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The measurement's steps and the cap it keeps, on a fake clock moved by the test: no network, no event loop
#include "player/BandwidthTest.h"
#include "player/BitrateFallback.h"

#include <QtTest/QtTest>

using namespace Kinefin;

namespace {
const QString kKey = QStringLiteral("server/user");
}

class TestBandwidthTest : public QObject {
    Q_OBJECT

  private:
    qint64 m_now = 0;

    // A test on the fake clock, measuring for kKey and past the server's answer that the device is outside its network
    BandwidthTest outside()
    {
        BandwidthTest test;
        test.setClock([this] { return m_now; });
        test.start(kKey);
        return test;
    }

  private Q_SLOTS:
    void init() { m_now = 1'000'000; }

    void theCapIsSeventyPercentWithinTheLadder()
    {
        QCOMPARE(measuredCap(10'000'000), 7'000'000);
        QCOMPARE(measuredCap(1'000'000), FallbackLadder.back());
        QCOMPARE(measuredCap(5'000'000'000), UnlimitedBitrate);
        QCOMPARE(measuredCap(std::nullopt), UnlimitedBitrate);
        QCOMPARE(measuredCap(0), UnlimitedBitrate);
    }

    void insideTheNetworkNothingIsDownloaded()
    {
        BandwidthTest test = outside();
        QVERIFY(test.running());
        QCOMPARE(test.networkKnown(true), 0);
        QVERIFY(!test.running());
        QCOMPARE(test.cached(kKey), std::optional<qint64>(UnlimitedBitrate));
    }

    // Each step that runs faster than its threshold asks for the next size; the last one ends the measurement
    void eachFastStepAsksForTheNextSize()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        QVERIFY(!test.cached(kKey));
        // 500 kB in 400 ms is 10 Mbit/s, over 0.5
        QCOMPARE(test.measured(500'000, 400), 1'000'000);
        // 1 MB in 200 ms is 40 Mbit/s, over 20
        QCOMPARE(test.measured(1'000'000, 200), 3'000'000);
        // 3 MB in 400 ms is 60 Mbit/s: the last step
        QCOMPARE(test.measured(3'000'000, 400), 0);
        QVERIFY(!test.running());
        QCOMPARE(test.cached(kKey), std::optional<qint64>(42'000'000));
    }

    // A rate under a step's threshold is the answer: no larger download follows
    void aSlowStepEndsTheMeasurement()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        QCOMPARE(test.measured(500'000, 400), 1'000'000);
        // 1 MB in 800 ms is 10 Mbit/s, under 20
        QCOMPARE(test.measured(1'000'000, 800), 0);
        QCOMPARE(test.cached(kKey), std::optional<qint64>(7'000'000));
        // Under half a megabit on the first step: the ladder's floor
        BandwidthTest slow = outside();
        QCOMPARE(slow.networkKnown(false), 500'000);
        QCOMPARE(slow.measured(500'000, 10'000), 0);
        QCOMPARE(slow.cached(kKey), std::optional<qint64>(FallbackLadder.back()));
    }

    // A download cut short by its time limit is the answer even above its threshold: a larger one would not finish either
    void aStepCutShortEndsTheMeasurement()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        // 400 kB in 5 s is 0.64 Mbit/s, over 0.5
        QCOMPARE(test.measured(400'000, 5'000), 0);
        QVERIFY(!test.running());
        QCOMPARE(test.cached(kKey), std::optional<qint64>(FallbackLadder.back()));
    }

    void aDownloadInNoTimeDividesByOneMillisecond()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        QCOMPARE(test.measured(500'000, 0), 1'000'000);
    }

    // A failure ends with the last rate measured, or with no cap without one; either is kept, for five minutes and not for the hour of a measurement
    void aFailureKeepsTheLastRate()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        QCOMPARE(test.measured(500'000, 400), 1'000'000);
        test.failed();
        QVERIFY(!test.running());
        QCOMPARE(test.cached(kKey), std::optional<qint64>(7'000'000));
        BandwidthTest none = outside();
        QCOMPARE(none.networkKnown(false), 500'000);
        none.failed();
        QCOMPARE(none.cached(kKey), std::optional<qint64>(UnlimitedBitrate));
        // Nothing to answer once it is over
        QCOMPARE(none.measured(500'000, 400), 0);
        QCOMPARE(none.networkKnown(false), 0);
        m_now += BandwidthTest::FailedKeepMs - 1;
        QVERIFY(test.cached(kKey));
        QVERIFY(none.cached(kKey));
        m_now += 1;
        QVERIFY(!test.cached(kKey));
        QVERIFY(!none.cached(kKey));
    }

    // A measurement that ends by itself is kept for the hour whatever came before, a failed one for five minutes: the keep follows the last result stored
    void aMeasuredCapOutlastsAFailedOne()
    {
        QVERIFY(BandwidthTest::FailedKeepMs < BandwidthTest::KeepMs);
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(false), 500'000);
        test.failed();
        m_now += BandwidthTest::FailedKeepMs;
        QVERIFY(!test.cached(kKey));
        test.start(kKey);
        QCOMPARE(test.networkKnown(false), 500'000);
        QCOMPARE(test.measured(400'000, 5'000), 0);
        m_now += BandwidthTest::FailedKeepMs;
        QVERIFY(test.cached(kKey));
        m_now += BandwidthTest::KeepMs - BandwidthTest::FailedKeepMs;
        QVERIFY(!test.cached(kKey));
    }

    void theCapIsKeptForAnHourForItsServerAndUser()
    {
        BandwidthTest test = outside();
        QCOMPARE(test.networkKnown(true), 0);
        QVERIFY(!test.cached(QStringLiteral("server/other")));
        QVERIFY(!test.cached(QString()));
        m_now += BandwidthTest::KeepMs - 1;
        QVERIFY(test.cached(kKey));
        m_now += 1;
        QVERIFY(!test.cached(kKey));
        test.store(kKey, 7'000'000);
        QCOMPARE(test.cached(kKey), std::optional<qint64>(7'000'000));
        // A network change or the account leaving forgets it, and the measurement under way
        test.start(kKey);
        test.clear();
        QVERIFY(!test.cached(kKey));
        QVERIFY(!test.running());
    }

    // The tests of the player set the rate every download counts as
    void aRateOverrideReplacesTheMeasuredOne()
    {
        BandwidthTest test = outside();
        test.setRateOverride(10'000'000);
        QCOMPARE(test.networkKnown(false), 500'000);
        QCOMPARE(test.measured(500'000, 1), 1'000'000);
        QCOMPARE(test.measured(1'000'000, 1), 0);
        QCOMPARE(test.cached(kKey), std::optional<qint64>(7'000'000));
    }
};

QTEST_GUILESS_MAIN(TestBandwidthTest)
#include "test_bandwidth_test.moc"
