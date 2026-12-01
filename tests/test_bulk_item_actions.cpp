// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The actions on a selection of items against the fake server: one write at a time in the order given, the counts of the outcome, the writes of a collection cut at the write cap, a new collection made with the first of them, what is refused without a request, and the stop when the session ends
#include "FakeJellyfin.h"

#include "api/JellyfinClient.h"
#include "models/BulkItemActions.h"
#include "models/LibraryItemsModel.h"

#include <QSignalSpy>
#include <QUrlQuery>
#include <QtTest/QtTest>

#include <utility>

using Kinefin::BulkItemActions;

// Select mode hands its whole selection to one batch
static_assert(Kinefin::LibraryItemsModel::MaxSelection == BulkItemActions::MaxItems);

namespace {
// `count` distinct valid ids, from `first` on
QStringList idsFrom(int first, int count)
{
    QStringList ids;
    for (int i = first; i < first + count; ++i)
        ids.append(QStringLiteral("a%1").arg(i, 31, 16, QLatin1Char('0')));
    return ids;
}

// The ids a captured collection add carried
QStringList idsOf(const QByteArray &route)
{
    return FakeJellyfin::capturedListingQuery(route)
        .queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded)
        .split(QLatin1Char(','), Qt::SkipEmptyParts);
}

struct Fixture {
    Fixture() { ok = server.listen() && login(client, server); }

    FakeJellyfin server;
    Kinefin::JellyfinClient client;
    BulkItemActions bulk{&client};
    bool ok = false;
};
} // namespace

class TestBulkItemActions : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void theWatchedStateGoesOneItemAtATimeInOrder()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = idsFrom(1, 3);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        f.server.holdPlayedWrites = true;
        // An id given twice is acted on once
        QVERIFY(f.bulk.setPlayed({ids.at(0), ids.at(1), ids.at(0), ids.at(2)}, true));
        QVERIFY(f.bulk.busy());
        QVERIFY(!f.bulk.setFavorite(ids, true));
        for (int i = 0; i < ids.size(); ++i) {
            QTRY_COMPARE(f.server.playedWrites.size(), i + 1);
            QTest::qWait(50);
            QCOMPARE(f.server.playedWrites.size(), i + 1);
            QCOMPARE(f.server.playedWrites.constLast().method, QByteArrayLiteral("POST"));
            QVERIFY(f.server.playedWrites.constLast().route.contains(ids.at(i).toLatin1()));
            QCOMPARE(f.server.heldCount(), 1);
            f.server.releaseHeld();
        }
        QTRY_COMPARE(finished.size(), 1);
        QVERIFY(!f.bulk.busy());
        QCOMPARE(finished.constFirst().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::MarkWatched);
        QCOMPARE(finished.constFirst().at(1).toInt(), 3);
        QCOMPARE(finished.constFirst().at(2).toInt(), 0);
        QVERIFY(!finished.constFirst().at(3).toBool());

        // Unwatched is the DELETE of the same route
        f.server.holdPlayedWrites = false;
        QVERIFY(f.bulk.setPlayed({ids.at(0)}, false));
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::MarkUnwatched);
        QCOMPARE(f.server.playedWrites.constLast().method, QByteArrayLiteral("DELETE"));
    }

    void refusalsAreCountedAndAForbiddenOneIsTold()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = idsFrom(1, 2);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        f.server.favoriteWriteStatus = 403;
        QVERIFY(f.bulk.setFavorite(ids, true));
        QTRY_COMPARE(finished.size(), 1);
        // Every item is still asked for after a refusal
        QCOMPARE(f.server.favoriteWrites.size(), 2);
        QCOMPARE(finished.constFirst().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::AddFavorite);
        QCOMPARE(finished.constFirst().at(1).toInt(), 0);
        QCOMPARE(finished.constFirst().at(2).toInt(), 2);
        QVERIFY(finished.constFirst().at(3).toBool());
        f.server.favoriteWriteStatus = 500;
        QVERIFY(f.bulk.setFavorite(ids, false));
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::RemoveFavorite);
        QCOMPARE(finished.constLast().at(2).toInt(), 2);
        QVERIFY(!finished.constLast().at(3).toBool());
        QVERIFY(f.client.isAuthenticated());
    }

    void aCollectionTakesTheItemsInWritesOfTheWriteCap()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString collection = QStringLiteral("cccc1111dddd2222eeee3333ffff4444");
        const QStringList ids = idsFrom(1, 2 * Kinefin::MaxPlaylistWriteIds + 50);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        QVERIFY(f.bulk.addToCollection(collection, ids));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::AddToCollection);
        QCOMPARE(finished.constFirst().at(1).toInt(), int(ids.size()));
        QCOMPARE(finished.constFirst().at(2).toInt(), 0);
        QCOMPARE(f.server.collectionAdds.size(), 3);
        QStringList sent;
        for (const QByteArray &route : std::as_const(f.server.collectionAdds)) {
            QVERIFY(route.contains(collection.toLatin1()));
            QVERIFY(idsOf(route).size() <= Kinefin::MaxPlaylistWriteIds);
            sent += idsOf(route);
        }
        QCOMPARE(sent, ids);

        // A refused write counts its items; the next ones still go
        f.server.collectionAddStatus = 403;
        QVERIFY(f.bulk.addToCollection(collection, idsFrom(1, Kinefin::MaxPlaylistWriteIds + 1)));
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(2).toInt(), Kinefin::MaxPlaylistWriteIds + 1);
        QVERIFY(finished.constLast().at(3).toBool());
        QCOMPARE(f.server.collectionAdds.size(), 5);
    }

    void aNewCollectionHoldsTheFirstWriteAndTakesTheRest()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = idsFrom(1, Kinefin::MaxPlaylistWriteIds + 20);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        QVERIFY(f.bulk.createCollection(QStringLiteral("  Saga  "), ids));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(1).toInt(), int(ids.size()));
        QCOMPARE(f.server.collectionCreates.size(), 1);
        const QJsonObject created =
            QJsonDocument::fromJson(f.server.collectionCreates.constFirst()).object();
        QCOMPARE(created.value(QStringLiteral("Name")).toString(), QStringLiteral("Saga"));
        QCOMPARE(int(created.value(QStringLiteral("Ids")).toArray().size()),
                 Kinefin::MaxPlaylistWriteIds);
        // The rest goes into the collection the server made
        QCOMPARE(f.server.collectionAdds.size(), 1);
        QVERIFY(f.server.collectionAdds.constFirst().contains("11112222333344445555666677778888"));
        QCOMPARE(idsOf(f.server.collectionAdds.constFirst()),
                 ids.mid(Kinefin::MaxPlaylistWriteIds));

        // A collection that could not be made takes nothing: every item fails
        f.server.collectionCreateStatus = 500;
        QVERIFY(f.bulk.createCollection(QStringLiteral("Other"), ids));
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(1).toInt(), 0);
        QCOMPARE(finished.constLast().at(2).toInt(), int(ids.size()));
        QCOMPARE(f.server.collectionAdds.size(), 1);
    }

    void aRefreshGoesItemByItemForAnAdministrator()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = idsFrom(1, 2);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        QVERIFY(f.bulk.refresh(ids, Kinefin::JellyfinClient::RefreshMode::Scan, true, true));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(0).value<BulkItemActions::Action>(),
                 BulkItemActions::Refresh);
        QCOMPARE(finished.constFirst().at(1).toInt(), 2);
        QCOMPARE(f.server.refreshRequests.size(), 2);
        for (int i = 0; i < ids.size(); ++i) {
            const QByteArray &route = f.server.refreshRequests.at(i);
            QVERIFY(route.contains(ids.at(i).toLatin1()));
            // A scan replaces nothing, whatever was asked
            QCOMPARE(FakeJellyfin::capturedListingQuery(route).queryItemValue(
                         QStringLiteral("metadataRefreshMode")),
                     QStringLiteral("Default"));
            QCOMPARE(FakeJellyfin::capturedListingQuery(route).queryItemValue(
                         QStringLiteral("replaceAllImages")),
                     QStringLiteral("false"));
        }
        // Not for a user who is no administrator
        f.client.forgetSession();
        f.server.administrator = false;
        QVERIFY(login(f.client, f.server));
        QVERIFY(!f.bulk.refresh(ids, Kinefin::JellyfinClient::RefreshMode::Missing, false, false));
    }

    void refusedInputSendsNothing()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString collection = QStringLiteral("cccc1111dddd2222eeee3333ffff4444");
        QVERIFY(!f.bulk.setPlayed({}, true));
        QVERIFY(!f.bulk.setPlayed(idsFrom(1, BulkItemActions::MaxItems + 1), true));
        QVERIFY(!f.bulk.setFavorite({idsFrom(1, 1).constFirst(), QStringLiteral("../x")}, true));
        QVERIFY(!f.bulk.addToCollection(QStringLiteral("a b"), idsFrom(1, 2)));
        QVERIFY(!f.bulk.createCollection(QStringLiteral("   "), idsFrom(1, 2)));
        f.client.forgetSession();
        f.server.canManageCollections = false;
        QVERIFY(login(f.client, f.server));
        QVERIFY(!f.bulk.addToCollection(collection, idsFrom(1, 2)));
        QVERIFY(!f.bulk.createCollection(QStringLiteral("Saga"), idsFrom(1, 2)));
        f.client.forgetSession();
        QVERIFY(!f.bulk.setPlayed(idsFrom(1, 2), true));
        QVERIFY(!f.bulk.busy());
        QVERIFY(f.server.playedWrites.isEmpty() && f.server.favoriteWrites.isEmpty()
                && f.server.collectionAdds.isEmpty() && f.server.collectionCreates.isEmpty());
    }

    // The writes on their way go with the session, and so does the batch, with no outcome
    void theEndOfTheSessionStopsTheBatch()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        QSignalSpy busy(&f.bulk, &BulkItemActions::busyChanged);
        f.server.holdPlayedWrites = true;
        QVERIFY(f.bulk.setPlayed(idsFrom(1, 3), true));
        QTRY_COMPARE(f.server.playedWrites.size(), 1);
        f.client.forgetSession();
        QVERIFY(!f.bulk.busy());
        QCOMPARE(busy.size(), 2);
        f.server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(finished.size(), 0);
        QCOMPARE(f.server.playedWrites.size(), 1);
        // A new session starts a new batch
        f.server.holdPlayedWrites = false;
        QVERIFY(login(f.client, f.server));
        QVERIFY(f.bulk.setPlayed(idsFrom(1, 1), true));
        QTRY_COMPARE(finished.size(), 1);
    }

    // An item another part of the app has a write on its way for is refused without a request and counted as failed: alone it ends the batch at once, among others they still go
    void anItemWithAWriteOnItsWayCountsAsFailed()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = idsFrom(1, 2);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        f.server.holdPlayedWrites = true;
        QVERIFY(f.client.setItemPlayed(ids.at(0), true));
        QTRY_COMPARE(f.server.playedWrites.size(), 1);
        QVERIFY(f.bulk.setPlayed({ids.at(0)}, true));
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(1).toInt(), 0);
        QCOMPARE(finished.constFirst().at(2).toInt(), 1);
        QVERIFY(!finished.constFirst().at(3).toBool());
        QVERIFY(!f.bulk.busy());
        QCOMPARE(f.server.playedWrites.size(), 1);

        QVERIFY(f.bulk.setPlayed(ids, true));
        QVERIFY(f.bulk.busy());
        QTRY_COMPARE(f.server.playedWrites.size(), 2);
        QVERIFY(f.server.playedWrites.constLast().route.contains(ids.at(1).toLatin1()));
        QCOMPARE(finished.size(), 1);
        f.server.releaseHeld();
        QTRY_COMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(1).toInt(), 1);
        QCOMPARE(finished.constLast().at(2).toInt(), 1);
        QVERIFY(!finished.constLast().at(3).toBool());
        QCOMPARE(f.server.playedWrites.size(), 2);
    }

    // A collection write refused without a request, as another one for it is on its way, counts every item of the refused chunk as failed, and a new collection that cannot be created fails the rest too
    void aCollectionWriteOnItsWayFailsTheItemsOfTheRefusedWrites()
    {
        Fixture f;
        QVERIFY(f.ok);
        QSignalSpy finished(&f.bulk, &BulkItemActions::finished);
        f.server.holdCollectionWrites = true;
        QVERIFY(f.client.createCollection(QStringLiteral("First"), idsFrom(1, 2)));
        QTRY_COMPARE(f.server.collectionCreates.size(), 1);
        const QStringList ids = idsFrom(1, Kinefin::MaxPlaylistWriteIds + 20);
        QVERIFY(f.bulk.createCollection(QStringLiteral("Other"), ids));
        QCOMPARE(finished.size(), 1);
        QCOMPARE(finished.constLast().at(1).toInt(), 0);
        QCOMPARE(finished.constLast().at(2).toInt(), int(ids.size()));
        QVERIFY(!f.bulk.busy());
        QCOMPARE(f.server.collectionCreates.size(), 1);

        const QString collection = QStringLiteral("cccc1111dddd2222eeee3333ffff4444");
        QVERIFY(f.client.addToCollection(collection, idsFrom(1, 2)));
        QTRY_COMPARE(f.server.collectionAdds.size(), 1);
        const QStringList many = idsFrom(1, 2 * Kinefin::MaxPlaylistWriteIds + 50);
        QVERIFY(f.bulk.addToCollection(collection, many));
        QCOMPARE(finished.size(), 2);
        QCOMPARE(finished.constLast().at(1).toInt(), 0);
        QCOMPARE(finished.constLast().at(2).toInt(), int(many.size()));
        QVERIFY(!f.bulk.busy());
        QCOMPARE(f.server.collectionAdds.size(), 1);
    }
};

QTEST_GUILESS_MAIN(TestBulkItemActions)
#include "test_bulk_item_actions.moc"
