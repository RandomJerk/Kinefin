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

    void aRestoredPartIsPartialAndPlaysWithoutACount()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        QVERIFY(chain.partial());
        QCOMPARE(chain.ids(), (QStringList{id(1), id(3)}));
        QCOMPARE(chain.featureId(), id(1));
        QCOMPARE(chain.current()->id, id(3));
        QVERIFY(chain.onPart() && !chain.onFeature());
        QVERIFY(chain.current()->kind == PlaybackChain::Kind::Part);
        // The other parts are not listed yet: no count, no number, nothing after it
        QCOMPARE(chain.partCount(), 0);
        QCOMPARE(chain.partNumber(), 0);
        QVERIFY(!chain.hasNext() && !chain.advance());
        QVERIFY(chain.hasPrevious());
        // Intros and a parts list of a whole chain are not taken
        QVERIFY(!chain.appendParts({id(4)}));
        QVERIFY(!chain.prependIntros({id(5)}));
        QCOMPARE(chain.ids(), (QStringList{id(1), id(3)}));
    }

    void onPartIsTrueOnAPartOnly()
    {
        PlaybackChain chain;
        QVERIFY(!chain.onPart());
        chain.startFeature(id(1));
        QVERIFY(!chain.onPart());
        QVERIFY(chain.appendParts({id(2)}));
        QVERIFY(!chain.onPart());
        QVERIFY(chain.advance());
        QVERIFY(chain.onPart());
        chain.restartFeature();
        QVERIFY(!chain.onPart());
        PlaybackChain intros;
        intros.startFeature(id(1));
        QVERIFY(intros.prependIntros({id(5)}));
        QVERIFY(!intros.onPart());
        PlaybackChain sequence;
        QVERIFY(sequence.startSequence({id(6), id(7)}));
        QVERIFY(!sequence.onPart());
    }

    void aRestoredPartNeedsTwoValidDistinctIds()
    {
        PlaybackChain chain;
        chain.startFeature(id(9));
        QVERIFY(!chain.restorePart(QStringLiteral("../x"), id(3)));
        QVERIFY(!chain.restorePart(id(1), QStringLiteral("../x")));
        QVERIFY(!chain.restorePart(QString(), id(3)));
        QVERIFY(!chain.restorePart(id(1), QString()));
        QVERIFY(!chain.restorePart(id(1), id(1)));
        QVERIFY(!chain.restorePart(id(1), id(1).toUpper()));
        // A refusal leaves the chain as it was
        QVERIFY(!chain.partial());
        QCOMPARE(chain.ids(), (QStringList{id(9)}));
        QVERIFY(chain.onFeature());
        // An accepted one replaces it
        QVERIFY(chain.restorePart(id(1), id(3)));
        QCOMPARE(chain.ids(), (QStringList{id(1), id(3)}));
    }

    void startingAgainOrClearingEndsThePartialState()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        chain.startFeature(id(2));
        QVERIFY(!chain.partial());
        QCOMPARE(chain.ids(), (QStringList{id(2)}));
        QVERIFY(chain.appendParts({id(4)}));
        QCOMPARE(chain.partCount(), 2);
        QVERIFY(chain.restorePart(id(1), id(3)));
        chain.clear();
        QVERIFY(!chain.partial() && chain.isEmpty());
        QVERIFY(chain.restorePart(id(1), id(3)));
        QVERIFY(chain.startSequence({id(5), id(6)}));
        QVERIFY(!chain.partial());
        QCOMPARE(chain.ids(), (QStringList{id(5), id(6)}));
    }

    void theListOfPartsMakesAPartialChainWhole()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        QVERIFY(chain.setParts({id(2), id(3), id(4)}));
        QVERIFY(!chain.partial());
        QCOMPARE(chain.ids(), (QStringList{id(1), id(2), id(3), id(4)}));
        // The restored part plays on, at its place in the list
        QCOMPARE(chain.current()->id, id(3));
        QVERIFY(chain.onPart());
        QCOMPARE(chain.partCount(), 4);
        QCOMPARE(chain.partNumber(), 3);
        QVERIFY(chain.hasNext() && chain.hasPrevious());
        QVERIFY(chain.back());
        QCOMPARE(chain.current()->id, id(2));
        QCOMPARE(chain.partNumber(), 2);
        QVERIFY(chain.back());
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.partNumber(), 1);
        QVERIFY(!chain.hasPrevious());
        // The list comes once: the chain is not partial any more
        QVERIFY(!chain.setParts({id(5)}));
        QCOMPARE(chain.partCount(), 4);
    }

    void theRestoredPartCanBeFirstOrLastOfTheList()
    {
        PlaybackChain first;
        QVERIFY(first.restorePart(id(1), id(2)));
        QVERIFY(first.setParts({id(2), id(3)}));
        QCOMPARE(first.current()->id, id(2));
        QCOMPARE(first.partNumber(), 2);
        QCOMPARE(first.partCount(), 3);
        QVERIFY(first.hasNext());
        PlaybackChain last;
        QVERIFY(last.restorePart(id(1), id(3)));
        QVERIFY(last.setParts({id(2), id(3)}));
        QCOMPARE(last.current()->id, id(3));
        QCOMPARE(last.partNumber(), 3);
        QCOMPARE(last.partCount(), 3);
        QVERIFY(!last.hasNext());
    }

    void thePartsListSkipsInvalidAndRepeatedIdsAndTheFeature()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        // The feature itself, a repeat, an invalid id and another case of an id already there are left out
        QVERIFY(chain.setParts({id(1), id(2), QStringLiteral("../x"), id(2), id(3), id(3).toUpper(),
                                id(4), id(2).toUpper()}));
        QCOMPARE(chain.ids(), (QStringList{id(1), id(2), id(3), id(4)}));
        QCOMPARE(chain.current()->id, id(3));
        QCOMPARE(chain.partNumber(), 3);
        QCOMPARE(chain.partCount(), 4);
    }

    void thePartsListIsCutLikeAnyServerList()
    {
        // The restored part is inside the cut
        PlaybackChain inside;
        QVERIFY(inside.restorePart(id(0), id(5)));
        QStringList many;
        for (int i = 1; i <= 40; ++i)
            many.append(id(i));
        QVERIFY(inside.setParts(many));
        QCOMPARE(inside.partCount(), PlaybackChain::MaxItems + 1);
        QCOMPARE(inside.ids().size(), PlaybackChain::MaxItems + 1);
        QCOMPARE(inside.current()->id, id(5));
        QCOMPARE(inside.partNumber(), 6);
        // The same count as the list of a chain that began on its feature
        PlaybackChain whole;
        whole.startFeature(id(0));
        QVERIFY(whole.appendParts(many));
        QCOMPARE(inside.ids(), whole.ids());
        // The last one that fits
        PlaybackChain edge;
        QVERIFY(edge.restorePart(id(0), id(PlaybackChain::MaxItems)));
        QVERIFY(edge.setParts(many));
        QCOMPARE(edge.current()->id, id(PlaybackChain::MaxItems));
        QCOMPARE(edge.partNumber(), PlaybackChain::MaxItems + 1);
    }

    void aListThatLacksTheRestoredPartLeavesTheEntriesAsTheyWere()
    {
        // Cut before the restored part
        PlaybackChain cut;
        QVERIFY(cut.restorePart(id(0), id(30)));
        QStringList many;
        for (int i = 1; i <= 40; ++i)
            many.append(id(i));
        QVERIFY(!cut.setParts(many));
        QCOMPARE(cut.ids(), (QStringList{id(0), id(30)}));
        QCOMPARE(cut.current()->id, id(30));
        QVERIFY(cut.onPart());
        // The list was the last word: the chain is whole, a second list is not taken
        QVERIFY(!cut.partial());
        QVERIFY(!cut.setParts({id(30), id(31)}));
        QCOMPARE(cut.ids(), (QStringList{id(0), id(30)}));
        // A list of other parts, an empty one, and one of invalid ids
        PlaybackChain other;
        QVERIFY(other.restorePart(id(1), id(3)));
        QVERIFY(!other.setParts({id(2), id(4)}));
        QCOMPARE(other.ids(), (QStringList{id(1), id(3)}));
        QVERIFY(!other.partial());
        PlaybackChain empty;
        QVERIFY(empty.restorePart(id(1), id(3)));
        QVERIFY(!empty.setParts({}));
        QCOMPARE(empty.ids(), (QStringList{id(1), id(3)}));
        QVERIFY(!empty.partial());
        PlaybackChain invalid;
        QVERIFY(invalid.restorePart(id(1), id(3)));
        QVERIFY(!invalid.setParts({QStringLiteral("../x"), id(1)}));
        QCOMPARE(invalid.ids(), (QStringList{id(1), id(3)}));
        QVERIFY(!invalid.partial());
    }

    void aWholeOrEmptyChainTakesNoPartsList()
    {
        PlaybackChain empty;
        QVERIFY(!empty.setParts({id(1), id(2)}));
        QVERIFY(empty.isEmpty());
        PlaybackChain feature;
        feature.startFeature(id(1));
        QVERIFY(!feature.setParts({id(1), id(2)}));
        QCOMPARE(feature.ids(), (QStringList{id(1)}));
        QCOMPARE(feature.partCount(), 0);
        PlaybackChain parted;
        parted.startFeature(id(1));
        QVERIFY(parted.appendParts({id(2)}));
        QVERIFY(!parted.setParts({id(2), id(3)}));
        QCOMPARE(parted.ids(), (QStringList{id(1), id(2)}));
    }

    void previousBeforeTheListStaysOnTheFeatureWhenTheListComes()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        // Previous before the list is known goes to the feature
        QVERIFY(chain.hasPrevious());
        QVERIFY(chain.back());
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.current()->id, id(1));
        QVERIFY(chain.hasNext() && !chain.hasPrevious());
        QVERIFY(chain.partial());
        QCOMPARE(chain.partNumber(), 0);
        // The list does not move it: it plays on at the feature, with the parts after it
        QVERIFY(chain.setParts({id(2), id(3), id(4)}));
        QCOMPARE(chain.current()->id, id(1));
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.ids(), (QStringList{id(1), id(2), id(3), id(4)}));
        QCOMPARE(chain.partNumber(), 1);
        QCOMPARE(chain.partCount(), 4);
        QVERIFY(chain.advance());
        QCOMPARE(chain.current()->id, id(2));
        QCOMPARE(chain.partNumber(), 2);
    }

    void aListThatLacksThePartAfterPreviousKeepsTheFeatureAndTheEntries()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        QVERIFY(chain.back());
        QVERIFY(!chain.setParts({id(2), id(4)}));
        QCOMPARE(chain.ids(), (QStringList{id(1), id(3)}));
        QVERIFY(chain.onFeature());
        QVERIFY(!chain.partial());
        QVERIFY(chain.hasNext());
    }

    void theFeatureStreamsOfARestoredChainSurviveTheList()
    {
        PlaybackChain chain;
        QVERIFY(chain.restorePart(id(1), id(3)));
        chain.setFeatureStreams(id(9), 1, 2);
        QVERIFY(chain.setParts({id(2), id(3)}));
        chain.restartFeature();
        QVERIFY(chain.onFeature());
        QCOMPARE(chain.current()->sourceId, id(9));
        QCOMPARE(chain.current()->audio, 1);
        QCOMPARE(chain.current()->subtitle, 2);
    }
};

QTEST_GUILESS_MAIN(TestPlaybackChain)
#include "test_playback_chain.moc"
