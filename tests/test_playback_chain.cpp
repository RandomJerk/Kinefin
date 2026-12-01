// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "models/ItemDetailsModel.h"
#include "player/PlaybackChain.h"

#include <QtTest/QtTest>

using Kinefin::PlaybackChain;

// Play Trailer plays every trailer file the details page lists, in one chain
static_assert(Kinefin::ItemDetailsModel::MaxLocalTrailers == PlaybackChain::MaxItems);

namespace {
QString id(int number)
{
    return QStringLiteral("%1").arg(number, 32, 16, QLatin1Char('a'));
}
} // namespace

class TestPlaybackChain : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void aFeatureAloneHasNowhereToGo()
    {
        PlaybackChain chain;
        QVERIFY(chain.isEmpty());
        QVERIFY(!chain.current());
        QVERIFY(!chain.hasNext() && !chain.advance());
        chain.startFeature(id(1));
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.featureId(), id(1));
        QVERIFY(!chain.hasNext() && !chain.hasPrevious());
        QCOMPARE(chain.partCount(), 0);
        QCOMPARE(chain.partNumber(), 0);
        chain.clear();
        QVERIFY(chain.isEmpty() && chain.featureId().isEmpty());
    }

    void thePartsFollowTheFeatureInTheGivenOrder()
    {
        PlaybackChain chain;
        chain.startFeature(id(1));
        // The feature itself, a repeat, an invalid id and another case of an id already there are left out
        QVERIFY(chain.appendParts({id(3), id(1), QStringLiteral("../x"), id(2), id(3).toUpper()}));
        QCOMPARE(chain.partCount(), 3);
        QCOMPARE(chain.partNumber(), 1);
        QVERIFY(chain.hasNext() && !chain.hasPrevious());
        QVERIFY(chain.advance());
        QCOMPARE(chain.current()->id, id(3));
        QVERIFY(chain.current()->kind == PlaybackChain::Kind::Part);
        QVERIFY(!chain.onFeature());
        QCOMPARE(chain.partNumber(), 2);
        QVERIFY(chain.advance());
        QCOMPARE(chain.current()->id, id(2));
        QCOMPARE(chain.partNumber(), 3);
        QVERIFY(!chain.hasNext() && !chain.advance());
        QCOMPARE(chain.featureId(), id(1));
        QVERIFY(chain.back());
        QCOMPARE(chain.partNumber(), 2);
        // Repeat One starts from the feature, the parts kept
        chain.restartFeature();
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.partCount(), 3);
        // The parts come once
        QVERIFY(!chain.appendParts({id(4)}));
        QCOMPARE(chain.partCount(), 3);
    }

    void introsPlayBeforeTheFeatureOnly()
    {
        PlaybackChain chain;
        chain.startFeature(id(1));
        chain.setFeatureStreams(id(9), 1, 2);
        QVERIFY(chain.prependIntros({id(2), id(3), id(1)}));
        QCOMPARE(chain.introCount(), 2);
        QCOMPARE(chain.introNumber(), 1);
        QCOMPARE(chain.current()->id, id(2));
        QVERIFY(chain.current()->kind == PlaybackChain::Kind::Intro);
        QCOMPARE(chain.featureId(), id(1));
        QVERIFY(!chain.onFeature());
        QVERIFY(!chain.hasPrevious());
        QVERIFY(chain.advance());
        QCOMPARE(chain.introNumber(), 2);
        QVERIFY(chain.hasPrevious());
        QVERIFY(chain.advance());
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.introNumber(), 0);
        // The feature keeps what the play asked for
        QCOMPARE(chain.current()->sourceId, id(9));
        QCOMPARE(chain.current()->audio, 1);
        QCOMPARE(chain.current()->subtitle, 2);
        // Back from the feature never reaches its intros
        QVERIFY(!chain.hasPrevious() && !chain.back());
        // Its parts follow it, and Repeat One starts from it
        QVERIFY(chain.appendParts({id(4)}));
        QCOMPARE(chain.partCount(), 2);
        QCOMPARE(chain.partNumber(), 1);
        QVERIFY(chain.advance());
        QCOMPARE(chain.partNumber(), 2);
        chain.restartFeature();
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.introNumber(), 0);
        // Intros come once, only before the feature, and never before a sequence
        QVERIFY(!chain.prependIntros({id(5)}));
        PlaybackChain parted;
        parted.startFeature(id(1));
        QVERIFY(parted.appendParts({id(4)}));
        QVERIFY(!parted.prependIntros({id(5)}));
        QVERIFY(!PlaybackChain().prependIntros({id(5)}));
        PlaybackChain sequence;
        QVERIFY(sequence.startSequence({id(6)}));
        QVERIFY(!sequence.prependIntros({id(5)}));
        QCOMPARE(sequence.introCount(), 0);
    }

    void aServerListIsCut()
    {
        PlaybackChain chain;
        chain.startFeature(id(0));
        QStringList many;
        for (int i = 1; i <= 40; ++i)
            many.append(id(i));
        QVERIFY(chain.appendParts(many));
        QCOMPARE(chain.partCount(), PlaybackChain::MaxItems + 1);
        QVERIFY(!PlaybackChain().appendParts({id(1)}));
        QVERIFY(!chain.appendParts({}));
    }

    void aSequencePlaysItsItemsInOrderWithoutParts()
    {
        PlaybackChain chain;
        QVERIFY(!chain.startSequence({QStringLiteral("not an id")}));
        QVERIFY(chain.isEmpty());
        QVERIFY(chain.startSequence({id(5), id(6), id(5)}));
        QCOMPARE(chain.ids(), (QStringList{id(5), id(6)}));
        QCOMPARE(chain.featureId(), id(5));
        QVERIFY(!chain.onFeature());
        QCOMPARE(chain.partCount(), 0);
        QVERIFY(!chain.appendParts({id(7)}));
        QVERIFY(chain.advance());
        QCOMPARE(chain.current()->id, id(6));
        QVERIFY(!chain.hasNext());
        QCOMPARE(chain.partNumber(), 0);
        chain.restartFeature();
        QCOMPARE(chain.current()->id, id(5));
    }
};

QTEST_GUILESS_MAIN(TestPlaybackChain)
#include "test_playback_chain.moc"
