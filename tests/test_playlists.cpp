// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The list of playlists and the entries of one against the fake server: what is asked, the order, the caps, the channels and the end of a session, then the edits (moves, removals, renames, deletes, creates, adds): what is sent, in which order, and how a failure ends
#include "FakeJellyfin.h"

#include "api/JellyfinClient.h"
#include "models/PlaylistEntriesModel.h"
#include "models/PlaylistsController.h"

#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QSignalSpy>
#include <QtTest/QtTest>

#include <algorithm>
#include <functional>

using Kinefin::ItemRowModel;
using Kinefin::PlaylistEntriesModel;
using Kinefin::PlaylistsController;

namespace {
QString movieId(int number)
{
    return QStringLiteral("d1%1").arg(number, 30, 16, QLatin1Char('0'));
}

// The ids of `ids` in the order of `positions`
QStringList ordered(const QStringList &ids, std::initializer_list<int> positions)
{
    QStringList result;
    for (const int position : positions)
        result.append(ids.at(position));
    return result;
}

int requestsOf(const FakeJellyfin &server, const char *method)
{
    return int(std::count_if(server.playlistRequests.cbegin(), server.playlistRequests.cend(),
                             [method](const auto &request) { return request.method == method; }));
}

// The reads the fake saw, of playlists and of their entries
int readsOf(const FakeJellyfin &server)
{
    return requestsOf(server, "GET");
}

int writesOf(const FakeJellyfin &server)
{
    return int(server.playlistRequests.size()) - readsOf(server);
}

// The requests that are not reads, in arrival order
QList<FakeJellyfin::PlaylistRequest> writeRequests(const FakeJellyfin &server)
{
    QList<FakeJellyfin::PlaylistRequest> writes;
    for (const auto &request : server.playlistRequests) {
        if (request.method != "GET")
            writes.append(request);
    }
    return writes;
}

// The number of ids each write the fake saw carried, in arrival order (none for a create)
QList<qsizetype> writeSizes(const FakeJellyfin &server)
{
    QList<qsizetype> sizes;
    for (const auto &write : writeRequests(server))
        sizes.append(FakeJellyfin::capturedListingQuery(write.route)
                         .queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded)
                         .split(QLatin1Char(','), Qt::SkipEmptyParts)
                         .size());
    return sizes;
}

// The library whose videos an add lists; the fake's generated items answer for any parent
QString libraryId()
{
    return QStringLiteral("1b%1").arg(1, 30, 16, QLatin1Char('0'));
}

// The id the fake gives its generated item of `row`
QString generatedId(int row)
{
    return QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('0'));
}

QStringList generatedIds(int count)
{
    QStringList ids;
    for (int row = 0; row < count; ++row)
        ids.append(generatedId(row));
    return ids;
}

// The listings of the library's videos the fake saw, in arrival order
QList<QUrlQuery> libraryPages(const FakeJellyfin &server)
{
    QList<QUrlQuery> pages;
    for (const QByteArray &route : server.itemsRoutes) {
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
        if (query.queryItemValue(QStringLiteral("parentId")) == libraryId())
            pages.append(query);
    }
    return pages;
}

// `id` in the dashed 8-4-4-4-12 spelling
QString dashed(const QString &id)
{
    return id.left(8) + QLatin1Char('-') + id.mid(8, 4) + QLatin1Char('-') + id.mid(12, 4)
           + QLatin1Char('-') + id.mid(16, 4) + QLatin1Char('-') + id.mid(20);
}

// The reply of `GET /Playlists/{id}` past the 1 MiB response cap, which an add answers by reading the entries page by page: the entries themselves come from the fake's store
QByteArray readPastTheCap()
{
    return QJsonDocument(QJsonObject{{QStringLiteral("OpenAccess"), false},
                                     {QStringLiteral("Shares"), QJsonArray()},
                                     {QStringLiteral("ItemIds"), QJsonArray()},
                                     {QStringLiteral("Pad"), QString(1'100'000, QLatin1Char('x'))}})
        .toJson(QJsonDocument::Compact);
}

// The pages of entries the fake served (`GET /Playlists/{id}/Items`), in arrival order
QList<QUrlQuery> entryPages(const FakeJellyfin &server)
{
    QList<QUrlQuery> pages;
    for (const auto &request : server.playlistRequests) {
        if (request.method == "GET" && request.route.contains("/Items?"))
            pages.append(FakeJellyfin::capturedListingQuery(request.route));
    }
    return pages;
}

struct Fixture {
    Fixture() { ok = server.listen() && login(client, server); }
    // `count` movies named "M<n>" in the fake's catalogue; their ids
    QStringList movies(int count)
    {
        QStringList ids;
        for (int i = 0; i < count; ++i) {
            const QString id = movieId(i + 1);
            server.itemsById.insert(
                id, QJsonDocument(
                        QJsonObject{{QStringLiteral("Id"), id},
                                    {QStringLiteral("Name"), QStringLiteral("M%1").arg(i + 1)},
                                    {QStringLiteral("Type"), QStringLiteral("Movie")}})
                        .toJson(QJsonDocument::Compact));
            ids.append(id);
        }
        return ids;
    }
    QString rowName(const QAbstractItemModel &model, int row, int role) const
    {
        return model.data(model.index(row, 0), role).toString();
    }
    // The playlist list reads the fake has answered
    int listings() const { return int(server.listingRoutes.value(QStringLiteral("Items")).size()); }
    QStringList rowIds(const QAbstractItemModel &model) const
    {
        QStringList ids;
        for (int row = 0; row < model.rowCount(); ++row)
            ids.append(rowName(model, row, PlaylistEntriesModel::ItemIdRole));
        return ids;
    }

    FakeJellyfin server;
    Kinefin::JellyfinClient client;
    bool ok = false;
};
} // namespace

class TestPlaylists : public QObject {
    Q_OBJECT
  private Q_SLOTS:
    void theListAsksForVideoPlaylistsByName()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.seedPlaylist(QStringLiteral("Weekend"), {});
        f.server.seedPlaylist(QStringLiteral("anime"), {});
        f.server.seedPlaylist(QStringLiteral("Christmas"), {});
        PlaylistsController playlists(&f.client);
        QAbstractItemModelTester tester(playlists.list());
        QCOMPARE(playlists.status(), PlaylistsController::Idle);
        playlists.reload();
        QCOMPARE(playlists.status(), PlaylistsController::Loading);
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        const QByteArray route = f.server.lastListingRoute.value(QStringLiteral("Items"));
        for (const QByteArray &part :
             {QByteArray("includeItemTypes=Playlist"), QByteArray("mediaTypes=Video"),
              QByteArray("recursive=true"), QByteArray("sortBy=SortName"), QByteArray("limit=100")})
            QVERIFY2(route.contains(part), route.constData());
        QCOMPARE(playlists.list()->count(), 3);
        QCOMPARE(playlists.total(), 3);
        QCOMPARE(f.rowName(*playlists.list(), 0, ItemRowModel::NameRole), QStringLiteral("anime"));
        QCOMPARE(f.rowName(*playlists.list(), 2, ItemRowModel::NameRole),
                 QStringLiteral("Weekend"));
        const QString id = f.rowName(*playlists.list(), 1, ItemRowModel::ItemIdRole);
        QCOMPARE(playlists.nameOf(id.toUpper()), QStringLiteral("Christmas"));
        QVERIFY(playlists.nameOf(movieId(9)).isEmpty());
        // The same answer again keeps the rows as they are; a changed one replaces them
        QSignalSpy resets(playlists.list(), &QAbstractItemModel::modelReset);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(resets.size(), 0);
        f.server.seedPlaylist(QStringLiteral("Zebra"), {});
        playlists.reload();
        QTRY_COMPARE(playlists.list()->count(), 4);
        QCOMPARE(resets.size(), 1);
    }

    void aFailedReadKeepsTheRowsAndASessionEndClearsThem()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.seedPlaylist(QStringLiteral("Weekend"), {});
        PlaylistsController playlists(&f.client);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        f.server.listingStatus.insert(QStringLiteral("Items"), 500);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Failed);
        QCOMPARE(playlists.list()->count(), 1);
        f.client.disconnectFromServer();
        QTRY_COMPARE(playlists.list()->count(), 0);
        QCOMPARE(playlists.status(), PlaylistsController::Idle);
    }

    void closingReleasesTheChannelAndDropsTheAnswer()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.seedPlaylist(QStringLiteral("Weekend"), {});
        PlaylistsController playlists(&f.client);
        f.server.holdListings = true;
        playlists.reload();
        QTRY_COMPARE(f.server.listingRequests, 1);
        playlists.close();
        QCOMPARE(playlists.status(), PlaylistsController::Idle);
        f.server.holdListings = false;
        f.server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(playlists.status(), PlaylistsController::Idle);
        QCOMPARE(playlists.list()->count(), 0);
    }

    void entriesComeInTheirOrderWithTheirEntryIds()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        // The copies of one item share its entry id, as on the 12.4 server
        const QString playlist =
            f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(2), ids.at(0), ids.at(2)});
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QCOMPARE(entries.status(), PlaylistEntriesModel::Loading);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(entries.count(), 3);
        QCOMPARE(entries.total(), 3);
        QCOMPARE(f.rowName(entries, 0, PlaylistEntriesModel::NameRole), QStringLiteral("M3"));
        QCOMPARE(f.rowName(entries, 1, PlaylistEntriesModel::NameRole), QStringLiteral("M1"));
        QCOMPARE(f.rowName(entries, 2, PlaylistEntriesModel::ItemIdRole), ids.at(2));
        QCOMPARE(f.rowName(entries, 0, PlaylistEntriesModel::EntryIdRole),
                 f.server.entryIdOf(playlist, ids.at(2)));
        QVERIFY(!f.rowName(entries, 1, PlaylistEntriesModel::EntryIdRole).isEmpty());
        // A new read keeps the rows on screen until it ends, and the same entries again keep them as they are
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        entries.load(playlist);
        QCOMPARE(entries.count(), 3);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(resets.size(), 0);
        // Another playlist's rows go at once
        const QString other = f.server.seedPlaylist(QStringLiteral("Other"), {ids.at(1)});
        entries.load(other);
        QCOMPARE(entries.count(), 0);
        QTRY_COMPARE(entries.count(), 1);
    }

    void aRowFollowsTheWatchedStateOfItsItem()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist =
            f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0), ids.at(1)});
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        const auto played = [&](int row) {
            return entries.data(entries.index(row, 0), PlaylistEntriesModel::PlayedRole).toBool();
        };
        QVERIFY(!played(0));
        QSignalSpy changed(&entries, &QAbstractItemModel::dataChanged);
        // The id of the user data signals has no dashes and may differ in case
        Q_EMIT f.client.itemPlayedUpdated(ids.at(0).toUpper(), true);
        QVERIFY(played(0));
        QVERIFY(!played(1));
        QCOMPARE(changed.size(), 1);
        // A saved position is not watched to the end
        Q_EMIT f.client.itemProgressUpdated(ids.at(0), 9'000'000'000, 40.0);
        QVERIFY(!played(0));
        Q_EMIT f.client.itemPlayedUpdated(ids.at(0), true);
        QVERIFY(played(0));
    }

    void entriesAreReadPageByPageUpToTheCap()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(PlaylistEntriesModel::MaxEntries + 30);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Long"), ids);
        PlaylistEntriesModel entries(&f.client);
        entries.load(playlist);
        QTRY_COMPARE_WITH_TIMEOUT(entries.status(), PlaylistEntriesModel::Ready, 15000);
        QCOMPARE(entries.count(), PlaylistEntriesModel::MaxEntries);
        QCOMPARE(entries.total(), PlaylistEntriesModel::MaxEntries + 30);
        QCOMPARE(f.rowName(entries, PlaylistEntriesModel::MaxEntries - 1,
                           PlaylistEntriesModel::ItemIdRole),
                 ids.at(PlaylistEntriesModel::MaxEntries - 1));
        const qsizetype reads =
            std::count_if(f.server.playlistRequests.cbegin(), f.server.playlistRequests.cend(),
                          [](const auto &request) { return request.method == "GET"; });
        QCOMPARE(reads, PlaylistEntriesModel::MaxEntries / PlaylistEntriesModel::PageSize);
    }

    void aFailedReadKeepsTheRowsOfThePlaylist()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        // The playlist went away on the server: its read fails, what was shown stays
        f.server.playlists.clear();
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Failed);
        QCOMPARE(entries.count(), 2);
        // The end of the session takes everything
        f.client.disconnectFromServer();
        QTRY_COMPARE(entries.count(), 0);
        QVERIFY(entries.playlistId().isEmpty());
        QCOMPARE(entries.status(), PlaylistEntriesModel::Idle);
    }

    void anInvalidPlaylistIdIsNeverAsked()
    {
        Fixture f;
        QVERIFY(f.ok);
        PlaylistEntriesModel entries(&f.client);
        entries.load(QStringLiteral("../Users"));
        QCOMPARE(entries.status(), PlaylistEntriesModel::Idle);
        QTest::qWait(100);
        QVERIFY(f.server.playlistRequests.isEmpty());
    }

    void aMoveIsAppliedAtOnceAndConfirmedByOneRead()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(4);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        QVERIFY(!entries.writing());
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        QSignalSpy moves(&entries, &QAbstractItemModel::rowsMoved);
        QSignalSpy edited(&entries, &PlaylistEntriesModel::edited);
        QSignalSpy writingChanges(&entries, &PlaylistEntriesModel::writingChanged);
        const QString entry = f.server.entryIdOf(playlist, ids.at(0));
        QVERIFY(entries.canMove(0));
        QVERIFY(entries.move(0, 2));
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 2, 0, 3}));
        QCOMPARE(moves.size(), 1);
        QCOMPARE(edited.size(), 1);
        QVERIFY(entries.writing());
        QTRY_VERIFY(!entries.writing());
        QCOMPARE(writingChanges.size(), 2);
        QTRY_COMPARE(readsOf(f.server), 2);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QTest::qWait(100);
        QCOMPARE(readsOf(f.server), 2);
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.constFirst().method, QByteArrayLiteral("POST"));
        const QByteArray suffix("/Playlists/" + playlist.toUtf8() + "/Items/" + entry.toUtf8()
                                + "/Move/2");
        QVERIFY2(writes.constFirst().route.endsWith(suffix), writes.constFirst().route.constData());
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {1, 2, 0, 3}));
        QCOMPARE(f.rowIds(entries), f.server.playlistItemIds(playlist));
        QCOMPARE(resets.size(), 0);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        QCOMPARE(entries.total(), 4);
    }

    void editsAreSentInOrderOneAtATime()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(5);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        const QString removed = f.server.entryIdOf(playlist, ids.at(2));
        f.server.holdPlaylistWrites = true;
        QVERIFY(entries.move(0, 4));
        QVERIFY(entries.move(3, 1));
        QVERIFY(entries.remove(2));
        QVERIFY(entries.move(0, 2));
        const QStringList expected = ordered(ids, {4, 3, 1, 0});
        QCOMPARE(f.rowIds(entries), expected);
        QVERIFY(entries.writing());
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 1);
        for (int step = 1; step < 4; ++step) {
            f.server.releasePlaylistWrites();
            QTRY_COMPARE(writesOf(f.server), step + 1);
            QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
            QVERIFY(entries.writing());
        }
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_VERIFY(!entries.writing());
        QCOMPARE(f.rowIds(entries), expected);
        QCOMPARE(f.server.playlistItemIds(playlist), expected);
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 4);
        QCOMPARE(writes.at(0).method, QByteArrayLiteral("POST"));
        QVERIFY2(writes.at(0).route.endsWith("/Move/4"), writes.at(0).route.constData());
        QCOMPARE(writes.at(1).method, QByteArrayLiteral("POST"));
        QVERIFY2(writes.at(1).route.endsWith("/Move/1"), writes.at(1).route.constData());
        QCOMPARE(writes.at(2).method, QByteArrayLiteral("DELETE"));
        QVERIFY2(writes.at(2).route.contains(QByteArray("entryIds=" + removed.toUtf8())),
                 writes.at(2).route.constData());
        QCOMPARE(writes.at(3).method, QByteArrayLiteral("POST"));
        QVERIFY2(writes.at(3).route.endsWith("/Move/2"), writes.at(3).route.constData());
        QTRY_COMPARE(readsOf(f.server), 2);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(resets.size(), 0);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
    }

    void theWaitingEditsAreCapped()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.holdPlaylistWrites = true;
        // One edit on its way plus MaxWaitingWrites waiting; the first two rows swap back and forth
        const int accepted = 1 + PlaylistEntriesModel::MaxWaitingWrites;
        for (int i = 0; i < accepted; ++i) {
            const bool swapped = i % 2 == 0 ? entries.move(0, 1) : entries.move(1, 0);
            QVERIFY2(swapped, qPrintable(QString::number(i)));
        }
        QVERIFY(!entries.canMove(0));
        QVERIFY(!entries.canRemove(0));
        QVERIFY(!entries.move(0, 1));
        QVERIFY(!entries.remove(0));
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 0, 2}));
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 1);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_VERIFY_WITH_TIMEOUT(!entries.writing(), 10000);
        QCOMPARE(writesOf(f.server), accepted);
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {1, 0, 2}));
        QVERIFY(entries.canMove(0));
        QVERIFY(entries.canRemove(0));
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
    }

    void aFailedWriteDropsTheWaitingEditsAndReadsTheServerOrderAgain()
    {
        const QList<std::pair<int, PlaylistEntriesModel::EditError>> failures{
            {500, PlaylistEntriesModel::EditFailed}, {403, PlaylistEntriesModel::EditForbidden}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            const QStringList ids = f.movies(4);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
            PlaylistEntriesModel entries(&f.client);
            QAbstractItemModelTester tester(&entries);
            entries.load(playlist);
            QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
            QSignalSpy errors(&entries, &PlaylistEntriesModel::editErrorChanged);
            f.server.playlistWriteStatus = failure.first;
            QVERIFY(entries.move(0, 3));
            QVERIFY(entries.move(0, 1));
            QVERIFY(entries.remove(2));
            QCOMPARE(entries.count(), 3);
            QTRY_COMPARE(entries.editError(), failure.second);
            QVERIFY(!entries.writing());
            QTRY_COMPARE(f.rowIds(entries), ids);
            QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
            QCOMPARE(entries.total(), 4);
            QTest::qWait(100);
            QCOMPARE(writesOf(f.server), 1);
            QCOMPARE(f.server.playlistItemIds(playlist), ids);
            QCOMPARE(errors.size(), 1);
            // The next accepted edit clears the error
            f.server.playlistWriteStatus = 0;
            QVERIFY(entries.canMove(0));
            QVERIFY(entries.move(0, 1));
            QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
            QCOMPARE(errors.size(), 2);
            QTRY_VERIFY(!entries.writing());
            QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {1, 0, 2, 3}));
            QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        }
    }

    void removingOneCopyRemovesEveryCopy()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(
            QStringLiteral("Evening"), {ids.at(2), ids.at(0), ids.at(2), ids.at(1)});
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(entries.count(), 4);
        QVERIFY(!entries.canMove(0));
        QVERIFY(!entries.canMove(2));
        QVERIFY(entries.canMove(1));
        QVERIFY(entries.canMove(3));
        QVERIFY(!entries.move(0, 1));
        QVERIFY(!entries.move(2, 3));
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(entries.canRemove(0));
        QVERIFY(entries.canRemove(2));
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        const QString copies = f.server.entryIdOf(playlist, ids.at(2));
        QVERIFY(entries.remove(2));
        QCOMPARE(entries.count(), 2);
        QCOMPARE(entries.total(), 2);
        QCOMPARE(f.rowIds(entries), ordered(ids, {0, 1}));
        QTRY_VERIFY(!entries.writing());
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(writes.constFirst().method, QByteArrayLiteral("DELETE"));
        const QByteArray copiesQuery("/Items?entryIds=" + copies.toUtf8());
        QVERIFY2(writes.constFirst().route.endsWith(copiesQuery),
                 writes.constFirst().route.constData());
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {0, 1}));
        QTRY_COMPARE(readsOf(f.server), 2);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(resets.size(), 0);
        QCOMPARE(entries.count(), 2);
        QCOMPARE(entries.total(), 2);
        QVERIFY(entries.canMove(0));
    }

    void anEntryWithoutAValidIdCanNeitherMoveNorGo()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        f.server.playlistById(playlist)->entries[1].entryId = QStringLiteral("../Items");
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), ids);
        QVERIFY(f.rowName(entries, 1, PlaylistEntriesModel::EntryIdRole).isEmpty());
        QVERIFY(!entries.canMove(1));
        QVERIFY(!entries.canRemove(1));
        QVERIFY(!entries.move(1, 0));
        QVERIFY(!entries.move(1, 2));
        QVERIFY(!entries.remove(1));
        QVERIFY(entries.canMove(0));
        QVERIFY(entries.canMove(2));
        QVERIFY(entries.canRemove(0));
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 0);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
    }

    void anEntryWhoseItemIsInvalidIsDroppedAndNoRowMoves()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        f.server.itemsById.insert(
            ids.at(1),
            QByteArrayLiteral("{\"Id\":\"../Items\",\"Name\":\"Broken\",\"Type\":\"Movie\"}"));
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), ordered(ids, {0, 2}));
        QCOMPARE(entries.total(), 3);
        for (int row = 0; row < entries.count(); ++row) {
            QVERIFY(!entries.canMove(row));
            QVERIFY(entries.canRemove(row));
        }
        QVERIFY(!entries.move(0, 1));
        QVERIFY(!entries.move(1, 0));
        QCOMPARE(writesOf(f.server), 0);
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        const QString entry = f.server.entryIdOf(playlist, ids.at(0));
        QVERIFY(entries.remove(0));
        QCOMPARE(f.rowIds(entries), ordered(ids, {2}));
        QCOMPARE(entries.total(), 2);
        QTRY_VERIFY(!entries.writing());
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        const QByteArray entryQuery("/Items?entryIds=" + entry.toUtf8());
        QVERIFY2(writes.constFirst().route.endsWith(entryQuery),
                 writes.constFirst().route.constData());
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {1, 2}));
        QTRY_COMPARE(readsOf(f.server), 2);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(resets.size(), 0);
        QVERIFY(!entries.canMove(0));
    }

    void editsAreRefusedUntilAReadSucceeds()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        const auto saved = *f.server.playlistById(playlist);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QCOMPARE(entries.status(), PlaylistEntriesModel::Loading);
        QVERIFY(!entries.canMove(0));
        QVERIFY(!entries.canRemove(0));
        QVERIFY(!entries.move(0, 1));
        QVERIFY(!entries.remove(0));
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QVERIFY(entries.canMove(0));
        QVERIFY(entries.canRemove(0));
        // The playlist went away on the server: the read fails and the rows stay, but nothing can be edited
        f.server.playlists.clear();
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Failed);
        QCOMPARE(entries.count(), 3);
        QVERIFY(!entries.canMove(0));
        QVERIFY(!entries.canRemove(0));
        QVERIFY(!entries.move(0, 1));
        QVERIFY(!entries.remove(0));
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 0);
        // A read that succeeds trusts the rows again
        f.server.playlists.append(saved);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QVERIFY(entries.canMove(0));
        QVERIFY(entries.move(0, 1));
        QTRY_VERIFY(!entries.writing());
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {1, 0, 2}));
    }

    void aReadOfTheSamePlaylistWaitsForTheWrites()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(readsOf(f.server), 1);
        f.server.holdPlaylistWrites = true;
        QVERIFY(entries.move(0, 1));
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        entries.load(playlist);
        QCOMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QTest::qWait(150);
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 0, 2}));
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(readsOf(f.server), 2);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QTest::qWait(100);
        QCOMPARE(readsOf(f.server), 2);
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 0, 2}));
        QVERIFY(!entries.writing());
    }

    void anEditWhileTheVisitReadIsOnItsWayDropsTheRead()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QSignalSpy resets(&entries, &QAbstractItemModel::modelReset);
        f.server.holdPlaylistWrites = true;
        entries.load(playlist);
        QCOMPARE(entries.status(), PlaylistEntriesModel::Loading);
        QVERIFY(entries.move(0, 1));
        QCOMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        // The old order is not shown while the write is on its way
        QTest::qWait(200);
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 0, 2}));
        QCOMPARE(resets.size(), 0);
        QCOMPARE(entries.status(), PlaylistEntriesModel::Ready);
        const int readsBefore = readsOf(f.server);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_VERIFY(!entries.writing());
        QTRY_VERIFY(readsOf(f.server) > readsBefore);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 0, 2}));
        QCOMPARE(resets.size(), 0);
    }

    void anotherPlaylistLetsTheWritesOfThePreviousFinish()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(4);
        const QString first = f.server.seedPlaylist(QStringLiteral("First"), ids);
        const QString second =
            f.server.seedPlaylist(QStringLiteral("Second"), {ids.at(3), ids.at(2)});
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(first);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.holdPlaylistWrites = true;
        QVERIFY(entries.move(0, 3));
        QVERIFY(entries.move(0, 2));
        QVERIFY(entries.remove(0));
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        entries.load(second);
        QVERIFY(!entries.writing());
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), (QStringList{ids.at(3), ids.at(2)}));
        // The edit of the new playlist waits behind the ones of the previous
        QVERIFY(entries.move(0, 1));
        QVERIFY(entries.writing());
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 1);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(writesOf(f.server), 4);
        QTRY_VERIFY(!entries.writing());
        QCOMPARE(f.server.playlistItemIds(first), ordered(ids, {3, 1, 0}));
        QCOMPARE(f.server.playlistItemIds(second), (QStringList{ids.at(2), ids.at(3)}));
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), f.server.playlistItemIds(second));
        const auto writes = writeRequests(f.server);
        for (int i = 0; i < 3; ++i)
            QVERIFY2(writes.at(i).route.contains(first.toUtf8()), writes.at(i).route.constData());
        QVERIFY2(writes.at(3).route.contains(second.toUtf8()), writes.at(3).route.constData());
        QCOMPARE(entries.playlistId(), second);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
    }

    void aPlaylistShownAgainWaitsForItsWriteStillOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString first = f.server.seedPlaylist(QStringLiteral("First"), ids);
        const QString second = f.server.seedPlaylist(QStringLiteral("Second"), {ids.at(0)});
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(first);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.holdPlaylistWrites = true;
        QVERIFY(entries.move(0, 2));
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        entries.load(second);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        // Back on the first playlist, a read now could still show the order before the move: it waits
        const int reads = readsOf(f.server);
        entries.load(first);
        QVERIFY(entries.writing());
        QCOMPARE(entries.status(), PlaylistEntriesModel::Loading);
        QVERIFY(!entries.canMove(0));
        QTest::qWait(100);
        QCOMPARE(readsOf(f.server), reads);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(readsOf(f.server), reads + 1);
        QCOMPARE(f.rowIds(entries), ordered(ids, {1, 2, 0}));
        QVERIFY(entries.canMove(0));
    }

    void aWriteThatFailsAfterThePageLeftReadsNothing()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.holdPlaylistWrites = true;
        f.server.playlistWriteStatus = 500;
        QVERIFY(entries.move(0, 2));
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        entries.close();
        const int reads = readsOf(f.server);
        f.server.releasePlaylistWrites();
        QTRY_VERIFY(!entries.writing());
        QTest::qWait(100);
        QCOMPARE(readsOf(f.server), reads);
        // The next visit reads the server's order, and edits wait for it
        QVERIFY(!entries.canMove(0));
        f.server.holdPlaylistWrites = false;
        f.server.playlistWriteStatus = 0;
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        QCOMPARE(f.rowIds(entries), ids);
        QVERIFY(entries.canMove(0));
    }

    void theSessionEndClearsTheWritesOnTheirWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.holdPlaylistWrites = true;
        QVERIFY(entries.move(0, 1));
        QVERIFY(entries.move(1, 2));
        QVERIFY(entries.writing());
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        f.client.disconnectFromServer();
        QTRY_COMPARE(entries.count(), 0);
        QVERIFY(!entries.writing());
        QVERIFY(entries.playlistId().isEmpty());
        QCOMPARE(entries.status(), PlaylistEntriesModel::Idle);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTest::qWait(100);
        QVERIFY(!entries.writing());
        QCOMPARE(entries.count(), 0);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        QCOMPARE(writesOf(f.server), 1);
    }

    void theSessionEndClearsAnEditError()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids);
        PlaylistEntriesModel entries(&f.client);
        QAbstractItemModelTester tester(&entries);
        entries.load(playlist);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.server.playlistWriteStatus = 500;
        QVERIFY(entries.move(0, 1));
        QTRY_COMPARE(entries.editError(), PlaylistEntriesModel::EditFailed);
        QTRY_COMPARE(entries.status(), PlaylistEntriesModel::Ready);
        f.client.disconnectFromServer();
        QTRY_COMPARE(entries.count(), 0);
        QCOMPARE(entries.editError(), PlaylistEntriesModel::NoEditError);
        QVERIFY(!entries.writing());
    }

    void renameSendsTheNormalizedNameAndReloadsTheList()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Old"), {});
        f.server.seedPlaylist(QStringLiteral("Other"), {});
        PlaylistsController playlists(&f.client);
        QAbstractItemModelTester tester(playlists.list());
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(playlists.nameOf(playlist), QStringLiteral("Old"));
        const int listed = f.listings();
        QSignalSpy renamed(&playlists, &PlaylistsController::renamed);
        QSignalSpy failed(&playlists, &PlaylistsController::renameFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        QVERIFY(!playlists.writing());
        QVERIFY(playlists.rename(playlist, QStringLiteral("  New  ")));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(renamed.size(), 1);
        QCOMPARE(renamed.constFirst().at(0).toString(), playlist);
        QCOMPARE(renamed.constFirst().at(1).toString(), QStringLiteral("New"));
        QCOMPARE(f.server.playlistById(playlist)->name, QStringLiteral("New"));
        QCOMPARE(failed.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(writes.constFirst().body)
                     .object()
                     .value(QStringLiteral("Name"))
                     .toString(),
                 QStringLiteral("New"));
        QTRY_COMPARE(f.listings(), listed + 1);
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(playlists.nameOf(playlist), QStringLiteral("New"));
    }

    void aFailedRenameSaysWhetherItWasForbidden()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {500, false}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Old"), {});
            PlaylistsController playlists(&f.client);
            playlists.reload();
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
            const int listed = f.listings();
            QSignalSpy renamed(&playlists, &PlaylistsController::renamed);
            QSignalSpy failed(&playlists, &PlaylistsController::renameFailed);
            f.server.playlistWriteStatus = failure.first;
            QVERIFY(playlists.rename(playlist, QStringLiteral("New")));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), playlist);
            QCOMPARE(failed.constFirst().at(1).toBool(), failure.second);
            QCOMPARE(renamed.size(), 0);
            QVERIFY(!playlists.writing());
            QCOMPARE(f.server.playlistById(playlist)->name, QStringLiteral("Old"));
            QTRY_COMPARE(f.listings(), listed + 1);
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
            QCOMPARE(playlists.nameOf(playlist), QStringLiteral("Old"));
        }
    }

    void anInvalidNameOrIdIsRefusedWithoutARequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Old"), {});
        PlaylistsController playlists(&f.client);
        QSignalSpy renamed(&playlists, &PlaylistsController::renamed);
        QSignalSpy failed(&playlists, &PlaylistsController::renameFailed);
        QSignalSpy deleteFailed(&playlists, &PlaylistsController::deleteFailed);
        for (const QString &name : {QString(), QStringLiteral("   "), QStringLiteral("\n"),
                                    QString(Kinefin::MaxPlaylistNameChars + 1, QLatin1Char('n'))})
            QVERIFY2(!playlists.rename(playlist, name), qPrintable(name));
        QVERIFY(!playlists.rename(QStringLiteral("../Users"), QStringLiteral("New")));
        QVERIFY(!playlists.rename(QString(), QStringLiteral("New")));
        QVERIFY(!playlists.deletePlaylist(QStringLiteral("../Users")));
        QVERIFY(!playlists.deletePlaylist(QString()));
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QVERIFY(f.server.playlistRequests.isEmpty());
        QCOMPARE(renamed.size() + failed.size() + deleteFailed.size(), 0);
        QCOMPARE(f.server.playlistById(playlist)->name, QStringLiteral("Old"));
    }

    void validNameTrimsAndRefusesEmptyNames()
    {
        Kinefin::JellyfinClient client;
        PlaylistsController playlists(&client);
        QCOMPARE(playlists.validName(QStringLiteral("  New  ")), QStringLiteral("New"));
        QCOMPARE(playlists.validName(QStringLiteral("Weekend")), QStringLiteral("Weekend"));
        QVERIFY(playlists.validName(QString()).isEmpty());
        QVERIFY(playlists.validName(QStringLiteral("   ")).isEmpty());
        QVERIFY(playlists.validName(QStringLiteral("\t\n")).isEmpty());
    }

    void deleteRemovesThePlaylistAndReloadsTheList()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString doomed = f.server.seedPlaylist(QStringLiteral("Doomed"), {});
        const QString other = f.server.seedPlaylist(QStringLiteral("Other"), {});
        PlaylistsController playlists(&f.client);
        QAbstractItemModelTester tester(playlists.list());
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(playlists.list()->count(), 2);
        const int listed = f.listings();
        QSignalSpy deleted(&playlists, &PlaylistsController::deleted);
        QSignalSpy failed(&playlists, &PlaylistsController::deleteFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        QVERIFY(playlists.deletePlaylist(doomed));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(deleted.size(), 1);
        QCOMPARE(deleted.constFirst().at(0).toString(), doomed);
        QCOMPARE(failed.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QVERIFY(!f.server.playlistById(doomed));
        QVERIFY(f.server.playlistById(other));
        QCOMPARE(requestsOf(f.server, "DELETE"), 1);
        QTRY_COMPARE(f.listings(), listed + 1);
        QTRY_COMPARE(playlists.list()->count(), 1);
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QVERIFY(playlists.nameOf(doomed).isEmpty());
        QCOMPARE(playlists.nameOf(other), QStringLiteral("Other"));
    }

    void aPlaylistTheUserMayNotDeleteStays()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Theirs"), {});
        PlaylistsController playlists(&f.client);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        const int listed = f.listings();
        QSignalSpy deleted(&playlists, &PlaylistsController::deleted);
        QSignalSpy failed(&playlists, &PlaylistsController::deleteFailed);
        f.server.playlistsDeletable = false;
        QVERIFY(playlists.deletePlaylist(playlist));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), playlist);
        QVERIFY(failed.constFirst().at(1).toBool());
        QCOMPARE(deleted.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(requestsOf(f.server, "DELETE"), 0);
        QVERIFY(f.server.playlistById(playlist));
        QTRY_COMPARE(f.listings(), listed + 1);
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(playlists.list()->count(), 1);
        QVERIFY(f.client.isAuthenticated());
    }

    void aFailedDeleteSaysWhetherItWasForbidden()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {500, false}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Mine"), {});
            PlaylistsController playlists(&f.client);
            playlists.reload();
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
            QSignalSpy deleted(&playlists, &PlaylistsController::deleted);
            QSignalSpy failed(&playlists, &PlaylistsController::deleteFailed);
            f.server.playlistWriteStatus = failure.first;
            QVERIFY(playlists.deletePlaylist(playlist));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), playlist);
            QCOMPARE(failed.constFirst().at(1).toBool(), failure.second);
            QCOMPARE(deleted.size(), 0);
            QVERIFY(!playlists.writing());
            QCOMPARE(requestsOf(f.server, "DELETE"), 1);
            QVERIFY(f.server.playlistById(playlist));
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
            QCOMPARE(playlists.list()->count(), 1);
        }
    }

    void theSessionEndClearsTheControllerWrites()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Old"), {});
        PlaylistsController playlists(&f.client);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QSignalSpy renamed(&playlists, &PlaylistsController::renamed);
        QSignalSpy failed(&playlists, &PlaylistsController::renameFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.rename(playlist, QStringLiteral("New")));
        QVERIFY(playlists.writing());
        QTRY_VERIFY(f.server.heldPlaylistCount() == 1);
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QCOMPARE(playlists.list()->count(), 0);
        QCOMPARE(playlists.status(), PlaylistsController::Idle);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTest::qWait(100);
        QCOMPARE(renamed.size() + failed.size(), 0);
        QVERIFY(!playlists.writing());
    }

    void createMakesThePlaylistWithTheItemsInOrder()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(4);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QSignalSpy failed(&playlists, &PlaylistsController::createFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        const QStringList items = ordered(ids, {2, 0, 3});
        QVERIFY(!playlists.writing());
        QVERIFY(playlists.create(QStringLiteral("  Evening  "), items));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(created.size(), 1);
        QCOMPARE(f.server.playlists.size(), 1);
        const QString madeId = f.server.playlists.constFirst().id;
        QCOMPARE(created.constFirst().at(0).toString(), madeId);
        QVERIFY(Kinefin::isValidJellyfinId(madeId));
        QVERIFY(created.constFirst().at(1).toBool());
        QCOMPARE(f.server.playlists.constFirst().name, QStringLiteral("Evening"));
        QCOMPARE(f.server.playlistItemIds(madeId), items);
        QCOMPARE(failed.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        const QJsonObject body = QJsonDocument::fromJson(writes.constFirst().body).object();
        QCOMPARE(body.value(QStringLiteral("Name")).toString(), QStringLiteral("Evening"));
        QCOMPARE(body.value(QStringLiteral("Ids")).toArray().size(), 3);
    }

    void anEmptyCreateSaysItCarriedNoItems()
    {
        Fixture f;
        QVERIFY(f.ok);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QVERIFY(playlists.create(QStringLiteral("Empty"), {}));
        QTRY_COMPARE(created.size(), 1);
        QCOMPARE(f.server.playlists.size(), 1);
        QCOMPARE(created.constFirst().at(0).toString(), f.server.playlists.constFirst().id);
        QVERIFY(!created.constFirst().at(1).toBool());
        QVERIFY(f.server.playlists.constFirst().entries.isEmpty());
        QVERIFY(!playlists.writing());
    }

    void aCreateReloadsTheListOnlyWhileAPageHoldsIt()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.seedPlaylist(QStringLiteral("Existing"), {});
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QVERIFY(playlists.create(QStringLiteral("First"), {}));
        QTRY_COMPARE(created.size(), 1);
        QTest::qWait(150);
        QCOMPARE(f.listings(), 0);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        const int listed = f.listings();
        QVERIFY(playlists.create(QStringLiteral("Second"), {}));
        QTRY_COMPARE(created.size(), 2);
        QTRY_COMPARE(f.listings(), listed + 1);
        QTRY_COMPARE(playlists.list()->count(), 3);
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        QCOMPARE(playlists.nameOf(created.at(1).at(0).toString()), QStringLiteral("Second"));
        playlists.close();
        QVERIFY(playlists.create(QStringLiteral("Third"), {}));
        QTRY_COMPARE(created.size(), 3);
        QTest::qWait(150);
        QCOMPARE(f.listings(), listed + 1);
    }

    void aFailedCreateSaysWhetherItWasForbidden()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {500, false}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            PlaylistsController playlists(&f.client);
            QSignalSpy created(&playlists, &PlaylistsController::created);
            QSignalSpy failed(&playlists, &PlaylistsController::createFailed);
            f.server.playlistWriteStatus = failure.first;
            QVERIFY(playlists.create(QStringLiteral("New"), f.movies(1)));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toBool(), failure.second);
            QCOMPARE(created.size(), 0);
            QVERIFY(!playlists.writing());
            QVERIFY(f.server.playlists.isEmpty());
        }
    }

    void aCreateAnsweredWithoutAValidIdFails()
    {
        const QList<QByteArray> bodies{
            QByteArrayLiteral("{\"Name\":\"x\"}"), QByteArrayLiteral("{\"Id\":\"../Users\"}"),
            QByteArrayLiteral("{\"Id\":7}"), QByteArrayLiteral("not json")};
        for (const QByteArray &raw : bodies) {
            Fixture f;
            QVERIFY(f.ok);
            PlaylistsController playlists(&f.client);
            QSignalSpy created(&playlists, &PlaylistsController::created);
            QSignalSpy failed(&playlists, &PlaylistsController::createFailed);
            f.server.playlistCreateRawBody = raw;
            QVERIFY(playlists.create(QStringLiteral("New"), {}));
            QTRY_COMPARE(failed.size(), 1);
            QVERIFY2(!failed.constFirst().at(0).toBool(), raw.constData());
            QCOMPARE(created.size(), 0);
            QVERIFY(!playlists.writing());
        }
    }

    void aCreateWithAnInvalidNameOrIdIsRefusedWithoutARequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QSignalSpy failed(&playlists, &PlaylistsController::createFailed);
        for (const QString &name : {QString(), QStringLiteral("   "), QStringLiteral("\n"),
                                    QString(Kinefin::MaxPlaylistNameChars + 1, QLatin1Char('n'))})
            QVERIFY2(!playlists.create(name, {}), qPrintable(name));
        QVERIFY(!playlists.create(QStringLiteral("New"), {QStringLiteral("../Users")}));
        QVERIFY(!playlists.create(QStringLiteral("New"), {movieId(1), QString()}));
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QVERIFY(f.server.playlistRequests.isEmpty());
        QCOMPARE(created.size() + failed.size(), 0);
    }

    void aSecondCreateIsRefusedWhileOneIsOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.create(QStringLiteral("First"), {}));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        QVERIFY(!playlists.create(QStringLiteral("Second"), {}));
        QVERIFY(playlists.writing());
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(created.size(), 1);
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QCOMPARE(f.server.playlists.size(), 1);
        QCOMPARE(writesOf(f.server), 1);
        QVERIFY(playlists.create(QStringLiteral("Third"), {}));
        QTRY_COMPARE(created.size(), 2);
        QCOMPARE(f.server.playlists.size(), 2);
    }

    void withoutASessionNothingIsCreatedOrAdded()
    {
        Kinefin::JellyfinClient client;
        PlaylistsController playlists(&client);
        QVERIFY(!playlists.create(QStringLiteral("New"), {}));
        QVERIFY(!playlists.add(movieId(1), {movieId(2)}));
        QVERIFY(!playlists.writing());
    }

    void anAddReadsThePlaylistThenSendsTheItemAtTheEnd()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString playlist =
            f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0), ids.at(1)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        QVERIFY(!playlists.writing());
        QVERIFY(playlists.add(playlist, {ids.at(2)}));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(0).toString(), playlist);
        QCOMPARE(added.constFirst().at(1).toInt(), 1);
        QCOMPARE(already.size() + failed.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
        QCOMPARE(f.server.playlistRequests.size(), 2);
        const auto &read = f.server.playlistRequests.at(0);
        const auto &write = f.server.playlistRequests.at(1);
        QCOMPARE(read.method, QByteArrayLiteral("GET"));
        QVERIFY2(read.route.endsWith(QByteArray("/Playlists/" + playlist.toUtf8())),
                 read.route.constData());
        QCOMPARE(write.method, QByteArrayLiteral("POST"));
        QVERIFY2(write.route.contains(QByteArray("/Playlists/" + playlist.toUtf8() + "/Items?")),
                 write.route.constData());
        QVERIFY2(write.route.contains(QByteArray("ids=" + ids.at(2).toUtf8())),
                 write.route.constData());
    }

    void anAddOfAnItemAlreadyThereSendsNothing()
    {
        const QList<std::function<QString(const QString &)>> spellings{
            [](const QString &id) { return id; }, [](const QString &id) { return id.toUpper(); },
            [](const QString &id) { return dashed(id); },
            [](const QString &id) { return dashed(id).toUpper(); }};
        for (const auto &spelling : spellings) {
            Fixture f;
            QVERIFY(f.ok);
            const QStringList ids = f.movies(3);
            const QString playlist =
                f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0), ids.at(1)});
            PlaylistsController playlists(&f.client);
            QSignalSpy added(&playlists, &PlaylistsController::added);
            QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
            QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
            QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
            const QString item = spelling(ids.at(1));
            QVERIFY(playlists.add(playlist, {item}));
            QTRY_COMPARE(already.size(), 1);
            QCOMPARE(already.constFirst().at(0).toString(), playlist);
            QVERIFY(!playlists.writing());
            QCOMPARE(writingChanges.size(), 2);
            QTest::qWait(100);
            QCOMPARE(added.size() + failed.size(), 0);
            QCOMPARE(readsOf(f.server), 1);
            QCOMPARE(writesOf(f.server), 0);
            QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {0, 1}));
        }
    }

    void aPlaylistIsReadWholeInOneRequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        // Past the thousand entries the playlist page shows
        const QStringList ids = f.movies(1051);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Long"), ids.first(1050));
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QVERIFY(playlists.add(playlist, {ids.at(1049)}));
        QTRY_COMPARE(already.size(), 1);
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(!playlists.writing());
        QVERIFY(playlists.add(playlist, {ids.at(1050)}));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(readsOf(f.server), 2);
        QCOMPARE(writesOf(f.server), 1);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
        QVERIFY(!playlists.writing());
    }

    // A playlist whose one read passes the response cap is read page by page for the ids (500 to a page, no image, user data or field, on the channel of the add), then the add goes on as if the one read had answered: an item the playlist holds, as a copy or in another spelling, is left out, and the rest goes in one write
    void aPlaylistTooLargeForOneReadIsScannedPageByPage()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(1203);
        // 1200 entries, in pages of 500, 500 and 200: the first item twice, the second one gone, the 601st in its dashed spelling
        QStringList held = ids.first(1200);
        held.replace(1, ids.at(0));
        held.replace(600, dashed(ids.at(600)));
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Long"), held);
        f.server.playlistRawBody = readPastTheCap();
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
        QSignalSpy refused(&f.client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy entries(&f.client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QVERIFY(playlists.add(playlist, {ids.at(0), ids.at(1), ids.at(600), ids.at(1199),
                                         ids.at(1200), ids.at(1201)}));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(0).toString(), playlist);
        QCOMPARE(added.constFirst().at(1).toInt(), 3);
        QCOMPARE(already.size() + failed.size() + tooLarge.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(f.server.playlistItemIds(playlist),
                 (held + QStringList{ids.at(1), ids.at(1200), ids.at(1201)}));
        // The one read failed as too large, with the status of its headers, and the pages came on the same channel
        QCOMPARE(refused.size(), 1);
        QCOMPARE(refused.constFirst().at(0).toString(), QStringLiteral("Playlist"));
        QCOMPARE(refused.constFirst().at(1).toInt(), 200);
        QCOMPARE(refused.constFirst().at(2).toString(), QString(Kinefin::PlaylistTooLargeReason));
        QCOMPARE(refused.constFirst().at(3).toInt(), PlaylistsController::CheckChannel);
        QCOMPARE(entries.size(), 3);
        for (const QList<QVariant> &page : entries) {
            QCOMPARE(page.at(1).toInt(), 1200);
            QCOMPARE(page.at(2).toInt(), PlaylistsController::CheckChannel);
        }
        const QList<QUrlQuery> pages = entryPages(f.server);
        QCOMPARE(pages.size(), 3);
        for (qsizetype i = 0; i < pages.size(); ++i) {
            const QUrlQuery &page = pages.at(i);
            QCOMPARE(page.queryItemValue(QStringLiteral("startIndex")).toInt(),
                     int(i) * Kinefin::MaxPlaylistIdPageSize);
            QCOMPARE(page.queryItemValue(QStringLiteral("limit")).toInt(),
                     Kinefin::MaxPlaylistIdPageSize);
            QCOMPARE(page.queryItemValue(QStringLiteral("enableImages")), QStringLiteral("false"));
            QCOMPARE(page.queryItemValue(QStringLiteral("enableUserData")),
                     QStringLiteral("false"));
            QVERIFY(!page.hasQueryItem(QStringLiteral("fields")));
        }
        // The read, its three pages, the write
        QCOMPARE(readsOf(f.server), 4);
        QCOMPARE(writeSizes(f.server), QList<qsizetype>{3});
        const auto &write = f.server.playlistRequests.constLast();
        QCOMPARE(FakeJellyfin::capturedListingQuery(write.route)
                     .queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded),
                 QStringList({ids.at(1), ids.at(1200), ids.at(1201)}).join(QLatin1Char(',')));

        // Items the scan finds, whatever the spelling, send nothing
        QVERIFY(playlists.add(playlist, {ids.at(1199), dashed(ids.at(600)), ids.at(0)}));
        QTRY_COMPARE(already.size(), 1);
        QCOMPARE(added.size() + failed.size() + tooLarge.size(), 1);
        QCOMPARE(writesOf(f.server), 1);
        QVERIFY(!playlists.writing());
    }

    // An add of a library goes on after the scan as after the one read: the videos the playlist holds are left out as the library is listed
    void aLibraryAddAfterAScanLeavesOutTheVideosThePlaylistHolds()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 250;
        const QStringList videos = generatedIds(250);
        // 1200 entries: two of the library's videos on the first page, then movies that are not in it
        const QStringList others = f.movies(1198);
        const QString playlist = f.server.seedPlaylist(
            QStringLiteral("Long"), QStringList{videos.at(3), videos.at(0)} + others);
        f.server.playlistRawBody = readPastTheCap();
        PlaylistsController playlists(&f.client);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).toString(), playlist);
        QCOMPARE(done.constFirst().at(1).toInt(), 248);
        QCOMPARE(done.constFirst().at(2).toInt(), 250);
        QVERIFY(!done.constFirst().at(3).toBool());
        QCOMPARE(failed.size() + tooLarge.size(), 0);
        QVERIFY(!playlists.writing());
        QStringList expected = QStringList{videos.at(3), videos.at(0)} + others;
        for (int row = 0; row < videos.size(); ++row) {
            if (row != 0 && row != 3)
                expected.append(videos.at(row));
        }
        QCOMPARE(f.server.playlistItemIds(playlist), expected);
        QCOMPARE(entryPages(f.server).size(), 3);
        QCOMPARE(libraryPages(f.server).size(), 3);
        QCOMPARE(readsOf(f.server), 4);
        QCOMPARE(writeSizes(f.server), (QList<qsizetype>{Kinefin::MaxPlaylistWriteIds,
                                                         Kinefin::MaxPlaylistWriteIds, 48}));
    }

    // A playlist the server counts past MaxScanEntries is too large for the check: the count of its first page ends the add, for items and for a library alike, with nothing written, and the next add goes through once the count is back under the bound
    void aPlaylistPastTheScanBoundIsTooLargeForTheCheck()
    {
        for (const bool library : {false, true}) {
            Fixture f;
            QVERIFY(f.ok);
            const QStringList ids = f.movies(3);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
            f.server.playlistRawBody = readPastTheCap();
            f.server.playlistPagesTotal = PlaylistsController::MaxScanEntries + 1;
            PlaylistsController playlists(&f.client);
            QSignalSpy added(&playlists, &PlaylistsController::added);
            QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
            QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
            QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
            QSignalSpy busy(&playlists, &PlaylistsController::addBusy);
            QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
            QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
            QVERIFY(library ? playlists.addLibrary(playlist, libraryId())
                            : playlists.add(playlist, {ids.at(1)}));
            QTRY_COMPARE(tooLarge.size(), 1);
            QCOMPARE(tooLarge.constFirst().at(0).toString(), playlist);
            QCOMPARE(tooLarge.constFirst().at(1).toBool(), library);
            QCOMPARE(added.size() + already.size() + done.size() + failed.size() + busy.size(), 0);
            QVERIFY(!playlists.writing());
            QCOMPARE(writingChanges.size(), 2);
            QTest::qWait(100);
            QCOMPARE(writesOf(f.server), 0);
            // Only the first page was read: the count alone ends it, and the library is never listed
            QCOMPARE(entryPages(f.server).size(), 1);
            QVERIFY(libraryPages(f.server).isEmpty());
            QCOMPARE(f.server.playlistItemIds(playlist), QStringList{ids.at(0)});
            QCOMPARE(tooLarge.size(), 1);

            f.server.playlistPagesTotal = 0;
            QVERIFY(playlists.add(playlist, {ids.at(1)}));
            QTRY_COMPARE(added.size(), 1);
            QCOMPARE(f.server.playlistItemIds(playlist), (QStringList{ids.at(0), ids.at(1)}));
            QCOMPARE(tooLarge.size(), 1);
        }
    }

    // The count and the pages must agree: a page with no entry before the count is reached fails the add as any failed read does (not as too large), and so does a count that is exactly the bound, where the entries the server holds run out first
    void anEmptyPageBeforeTheCountFailsTheScan()
    {
        struct Row {
            int stored;
            int total;
            int pages;
        };
        const Row rows[] = {{600, 1000, 3}, {1, PlaylistsController::MaxScanEntries, 2}};
        for (const bool library : {false, true}) {
            for (const Row &row : rows) {
                Fixture f;
                QVERIFY(f.ok);
                const QStringList ids = f.movies(row.stored + 1);
                const QString playlist =
                    f.server.seedPlaylist(QStringLiteral("Evening"), ids.first(row.stored));
                f.server.playlistRawBody = readPastTheCap();
                f.server.playlistPagesTotal = row.total;
                PlaylistsController playlists(&f.client);
                QSignalSpy added(&playlists, &PlaylistsController::added);
                QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
                QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
                QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
                QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
                QVERIFY(library ? playlists.addLibrary(playlist, libraryId())
                                : playlists.add(playlist, {ids.at(row.stored)}));
                QTRY_COMPARE(failed.size(), 1);
                QCOMPARE(failed.constFirst().at(0).toString(), playlist);
                QVERIFY(!failed.constFirst().at(1).toBool());
                QCOMPARE(failed.constFirst().at(2).toBool(), library);
                QCOMPARE(added.size() + already.size() + done.size() + tooLarge.size(), 0);
                QVERIFY(!playlists.writing());
                QCOMPARE(entryPages(f.server).size(), row.pages);
                QVERIFY(libraryPages(f.server).isEmpty());
                QTest::qWait(100);
                QCOMPARE(writesOf(f.server), 0);
                QCOMPARE(f.server.playlistItemIds(playlist), ids.first(row.stored));
            }
        }
    }

    // A page of the scan that fails, the first or a later one, fails the add like a failed read does: forbidden on a 403, nothing written, and the next add goes through; a 401 is the end of the session and answers nothing
    void aFailedPageOfTheScanFailsTheAdd()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {404, false}, {500, false}};
        for (const bool later : {false, true}) {
            for (const auto &failure : failures) {
                Fixture f;
                QVERIFY(f.ok);
                const QStringList ids = f.movies(601);
                const QString playlist =
                    f.server.seedPlaylist(QStringLiteral("Evening"), ids.first(600));
                f.server.playlistRawBody = readPastTheCap();
                PlaylistsController playlists(&f.client);
                QSignalSpy added(&playlists, &PlaylistsController::added);
                QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
                QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
                // The first page answers and the second one fails, or the first one fails
                QMetaObject::Connection fail;
                if (later) {
                    fail = QObject::connect(
                        &f.client, &Kinefin::JellyfinClient::playlistEntriesReady, &f.client,
                        [&f, status = failure.first](const QJsonArray &, int, int) {
                            f.server.playlistPageStatus = status;
                        });
                } else {
                    f.server.playlistPageStatus = failure.first;
                }
                QVERIFY(playlists.add(playlist, {ids.at(600)}));
                QTRY_COMPARE(failed.size(), 1);
                QCOMPARE(failed.constFirst().at(0).toString(), playlist);
                QCOMPARE(failed.constFirst().at(1).toBool(), failure.second);
                QVERIFY(!failed.constFirst().at(2).toBool());
                QCOMPARE(added.size() + tooLarge.size(), 0);
                QVERIFY(!playlists.writing());
                QCOMPARE(entryPages(f.server).size(), later ? 2 : 1);
                QTest::qWait(100);
                QCOMPARE(writesOf(f.server), 0);
                QCOMPARE(f.server.playlistItemIds(playlist), ids.first(600));
                // The next add goes through once the server answers again
                QObject::disconnect(fail);
                f.server.playlistPageStatus = 0;
                QVERIFY(playlists.add(playlist, {ids.at(600)}));
                QTRY_COMPARE(added.size(), 1);
                QCOMPARE(f.server.playlistItemIds(playlist), ids);
            }
        }
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        f.server.playlistRawBody = readPastTheCap();
        f.server.playlistPageStatus = 401;
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
        QSignalSpy expired(&f.client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QCOMPARE(added.size() + already.size() + failed.size() + tooLarge.size(), 0);
        QCOMPARE(writesOf(f.server), 0);
    }

    // The end of the session while a page of the scan is on its way drops the add with no outcome, and the late page changes nothing; an add is refused while the scan runs
    void theSessionEndClearsAScanOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(601);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), ids.first(600));
        f.server.playlistRawBody = readPastTheCap();
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy tooLarge(&playlists, &PlaylistsController::addTooLarge);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(600)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        // The one read is answered, and its first page is held in its turn
        f.server.releasePlaylistEntries();
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        QVERIFY(playlists.writing());
        QVERIFY(!playlists.add(playlist, {ids.at(600)}));
        QVERIFY(!playlists.addLibrary(playlist, libraryId()));
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTest::qWait(150);
        QCOMPARE(added.size() + already.size() + failed.size() + tooLarge.size(), 0);
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(!playlists.writing());
    }

    void anAddOfSeveralItemsSendsTheMissingOnesOnceInTheirOrder()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(4);
        const QString playlist =
            f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0), ids.at(1)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QVERIFY(playlists.add(playlist, {ids.at(3), dashed(ids.at(1)).toUpper(), ids.at(2),
                                         ids.at(3).toUpper(), ids.at(0)}));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(1).toInt(), 2);
        QCOMPARE(already.size(), 0);
        QCOMPARE(readsOf(f.server), 1);
        const auto writes = writeRequests(f.server);
        QCOMPARE(writes.size(), 1);
        QCOMPARE(FakeJellyfin::capturedListingQuery(writes.constFirst().route)
                     .queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded),
                 ids.at(3) + QLatin1Char(',') + ids.at(2));
        QCOMPARE(f.server.playlistItemIds(playlist), ordered(ids, {0, 1, 3, 2}));
        // Every one of them there already: nothing is sent
        QVERIFY(playlists.add(playlist, {ids.at(2), ids.at(0)}));
        QTRY_COMPARE(already.size(), 1);
        QCOMPARE(already.constFirst().at(0).toString(), playlist);
        QCOMPARE(writesOf(f.server), 1);
        QCOMPARE(added.size(), 1);
        QVERIFY(!playlists.writing());
    }

    void aLongAddGoesInWritesOfAtMostTheWriteCap()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(250);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        const int listed = f.listings();
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        QVERIFY(playlists.add(playlist, ids));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(1).toInt(), 249);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
        QCOMPARE(readsOf(f.server), 1);
        QList<qsizetype> sizes;
        for (const auto &write : writeRequests(f.server))
            sizes.append(FakeJellyfin::capturedListingQuery(write.route)
                             .queryItemValue(QStringLiteral("ids"), QUrl::FullyDecoded)
                             .split(QLatin1Char(','))
                             .size());
        QCOMPARE(sizes, (QList<qsizetype>{Kinefin::MaxPlaylistWriteIds,
                                          Kinefin::MaxPlaylistWriteIds, 49}));
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        // The list the page shows is read once, after the last write
        QTRY_COMPARE(f.listings(), listed + 1);
        QTest::qWait(100);
        QCOMPARE(f.listings(), listed + 1);
    }

    void aFailingSecondWriteEndsTheAddWithTheFirstApplied()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(250);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {});
        PlaylistsController playlists(&f.client);
        playlists.reload();
        QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        const int listed = f.listings();
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.add(playlist, ids));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        f.server.holdPlaylistWrites = false;
        f.server.playlistWriteStatus = 500;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), playlist);
        QVERIFY(!failed.constFirst().at(1).toBool());
        QCOMPARE(added.size(), 0);
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 2);
        QCOMPARE(f.server.playlistItemIds(playlist), ids.first(Kinefin::MaxPlaylistWriteIds));
        QTRY_COMPARE(f.listings(), listed + 1);
        // The next add reads the playlist again and sends only what is missing
        f.server.playlistWriteStatus = 0;
        QVERIFY(playlists.add(playlist, ids));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(1).toInt(), 250 - Kinefin::MaxPlaylistWriteIds);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
    }

    void aPlaylistTheUserMayNotViewFailsTheAdd()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Theirs"), {ids.at(0)});
        f.server.playlistById(playlist)->ownerId = movieId(99);
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(!failed.constFirst().at(1).toBool());
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(!playlists.writing());
        // Shared for viewing only, it can be read but the server refuses the add
        f.server.playlistById(playlist)->shares = {{f.client.userId(), false}};
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(failed.size(), 2);
        QVERIFY(failed.constLast().at(1).toBool());
        QCOMPARE(f.server.playlistItemIds(playlist), QStringList{ids.at(0)});
        QTRY_VERIFY(!playlists.writing());
        // Shared with the right to edit, it takes the item
        f.server.playlistById(playlist)->shares = {{f.client.userId(), true}};
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
    }

    void anAddIsRefusedWhileThePlaylistOfAnotherIsRead()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString first = f.server.seedPlaylist(QStringLiteral("First"), {ids.at(0)});
        const QString second = f.server.seedPlaylist(QStringLiteral("Second"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(first, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        QVERIFY(!playlists.add(second, {ids.at(2)}));
        QVERIFY(!playlists.add(first, {ids.at(2)}));
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(playlists.writing());
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTRY_COMPARE(added.size(), 1);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(writesOf(f.server), 1);
        QCOMPARE(f.server.playlistItemIds(first), ordered(ids, {0, 1}));
        QCOMPARE(f.server.playlistItemIds(second), (QStringList{ids.at(0)}));
        QVERIFY(playlists.add(second, {ids.at(2)}));
        QTRY_COMPARE(added.size(), 2);
    }

    void anAddIsRefusedWhileTheWriteOfAnotherIsOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(3);
        const QString first = f.server.seedPlaylist(QStringLiteral("First"), {ids.at(0)});
        const QString second = f.server.seedPlaylist(QStringLiteral("Second"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.add(first, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        QVERIFY(!playlists.add(second, {ids.at(2)}));
        QVERIFY(playlists.writing());
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTRY_COMPARE(added.size(), 1);
        QTest::qWait(100);
        QCOMPARE(writesOf(f.server), 1);
        QCOMPARE(f.server.playlistItemIds(second), (QStringList{ids.at(0)}));
        QVERIFY(!playlists.writing());
    }

    void anAddWithAnInvalidIdIsRefusedWithoutARequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QVERIFY(!playlists.add(QStringLiteral("../Users"), {ids.at(1)}));
        QVERIFY(!playlists.add(QString(), {ids.at(1)}));
        QVERIFY(!playlists.add(playlist, {QStringLiteral("../Users")}));
        QVERIFY(!playlists.add(playlist, {QStringLiteral("a b")}));
        QVERIFY(!playlists.add(playlist, {QString()}));
        QVERIFY(!playlists.add(playlist, {ids.at(1), QStringLiteral("a b")}));
        QVERIFY(!playlists.add(playlist, {}));
        QVERIFY(
            !playlists.add(playlist, QStringList(PlaylistsController::MaxAddIds + 1, ids.at(1))));
        QVERIFY(!playlists.writing());
        QTest::qWait(100);
        QVERIFY(f.server.playlistRequests.isEmpty());
        QCOMPARE(added.size() + already.size() + failed.size(), 0);
        QCOMPARE(f.server.playlistItemIds(playlist), (QStringList{ids.at(0)}));
    }

    void aFailedPlaylistReadFailsTheAddAndSendsNothing()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {404, false}, {500, false}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            const QStringList ids = f.movies(2);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
            PlaylistsController playlists(&f.client);
            QSignalSpy added(&playlists, &PlaylistsController::added);
            QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
            QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
            QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
            f.server.playlistEntriesStatus = failure.first;
            QVERIFY(playlists.add(playlist, {ids.at(1)}));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), playlist);
            QCOMPARE(failed.constFirst().at(1).toBool(), failure.second);
            QCOMPARE(added.size() + already.size(), 0);
            QVERIFY(!playlists.writing());
            QCOMPARE(writingChanges.size(), 2);
            QTest::qWait(100);
            QCOMPARE(writesOf(f.server), 0);
            QCOMPARE(f.server.playlistItemIds(playlist), (QStringList{ids.at(0)}));
            // The next add goes through once the server answers again
            f.server.playlistEntriesStatus = 0;
            QVERIFY(playlists.add(playlist, {ids.at(1)}));
            QTRY_COMPARE(added.size(), 1);
        }
    }

    void aFailedAddWriteSaysWhetherItWasForbidden()
    {
        const QList<std::pair<int, bool>> failures{{403, true}, {500, false}};
        for (const auto &failure : failures) {
            Fixture f;
            QVERIFY(f.ok);
            const QStringList ids = f.movies(2);
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
            PlaylistsController playlists(&f.client);
            playlists.reload();
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
            const int listed = f.listings();
            QSignalSpy added(&playlists, &PlaylistsController::added);
            QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
            f.server.playlistWriteStatus = failure.first;
            QVERIFY(playlists.add(playlist, {ids.at(1)}));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), playlist);
            QCOMPARE(failed.constFirst().at(1).toBool(), failure.second);
            QCOMPARE(added.size(), 0);
            QVERIFY(!playlists.writing());
            QCOMPARE(readsOf(f.server), 1);
            QCOMPARE(writesOf(f.server), 1);
            QCOMPARE(f.server.playlistItemIds(playlist), (QStringList{ids.at(0)}));
            QTRY_COMPARE(f.listings(), listed + 1);
            QTRY_COMPARE(playlists.status(), PlaylistsController::Ready);
        }
    }

    void theCheckOfAnEndedSessionNeverAnswersTheNextAdd()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(0)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        // A new session adds another video while the old read is still held: only its own answer counts
        QVERIFY(login(f.client, f.server));
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 2);
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTRY_COMPARE(added.size(), 1);
        QTRY_VERIFY(!playlists.writing());
        QTest::qWait(100);
        QCOMPARE(already.size(), 0);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(added.size(), 1);
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
    }

    void anAddRefusedByTheClientAfterTheCheckSaysItWasBusy()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy busy(&playlists, &PlaylistsController::addBusy);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        // Another write of the playlist (an edit of its rows) takes the client's slot meanwhile
        f.server.holdPlaylistWrites = true;
        QVERIFY(f.client.renamePlaylist(playlist, QStringLiteral("Other")));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTRY_COMPARE(busy.size(), 1);
        QCOMPARE(busy.constFirst().at(0).toString(), playlist);
        QCOMPARE(failed.size(), 0);
        QVERIFY(!playlists.writing());
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QCOMPARE(f.server.playlistItemIds(playlist), QStringList{ids.at(0)});
    }

    void theSessionEndClearsAnAddCheckOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        QVERIFY(playlists.writing());
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QVERIFY(!playlists.add(playlist, {ids.at(1)}));
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTest::qWait(100);
        QCOMPARE(added.size() + already.size() + failed.size(), 0);
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(!playlists.writing());
    }

    void theSessionEndClearsAnAddWriteOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {ids.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.add(playlist, {ids.at(1)}));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        QVERIFY(playlists.writing());
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTest::qWait(100);
        QCOMPARE(added.size() + already.size() + failed.size(), 0);
        QVERIFY(!playlists.writing());
    }

    void theSessionEndClearsACreateOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QSignalSpy failed(&playlists, &PlaylistsController::createFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        f.server.holdPlaylistWrites = true;
        QVERIFY(playlists.create(QStringLiteral("New"), {}));
        QTRY_COMPARE(f.server.heldPlaylistCount(), 1);
        QVERIFY(playlists.writing());
        f.client.disconnectFromServer();
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        f.server.holdPlaylistWrites = false;
        f.server.releasePlaylistWrites();
        QTest::qWait(100);
        QCOMPARE(created.size() + failed.size(), 0);
        QVERIFY(!playlists.writing());
    }

    // The videos of a library go in after the entries of the playlist, in the library's order and without the ones it holds: the playlist is read once, the library is listed in pages with jellyfin-web's query and no field, the rest sent in writes of at most the write cap
    void aLibraryGoesInWithoutTheVideosThePlaylistHolds()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 250;
        const QStringList videos = generatedIds(250);
        const QString playlist =
            f.server.seedPlaylist(QStringLiteral("Evening"), {videos.at(3), videos.at(0)});
        PlaylistsController playlists(&f.client);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        QSignalSpy writingChanges(&playlists, &PlaylistsController::writingChanged);
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).toString(), playlist);
        QCOMPARE(done.constFirst().at(1).toInt(), 248);
        QCOMPARE(done.constFirst().at(2).toInt(), 250);
        QVERIFY(!done.constFirst().at(3).toBool());
        QCOMPARE(added.size() + already.size() + failed.size(), 0);
        QVERIFY(!playlists.writing());
        QCOMPARE(writingChanges.size(), 2);
        QStringList expected{videos.at(3), videos.at(0)};
        for (int row = 0; row < videos.size(); ++row) {
            if (row != 0 && row != 3)
                expected.append(videos.at(row));
        }
        QCOMPARE(f.server.playlistItemIds(playlist), expected);
        const QList<QUrlQuery> pages = libraryPages(f.server);
        QCOMPARE(pages.size(), 3);
        for (qsizetype i = 0; i < pages.size(); ++i) {
            const QUrlQuery &page = pages.at(i);
            QCOMPARE(page.queryItemValue(QStringLiteral("mediaTypes")), QStringLiteral("Video"));
            QCOMPARE(page.queryItemValue(QStringLiteral("filters")), QStringLiteral("IsNotFolder"));
            QCOMPARE(page.queryItemValue(QStringLiteral("recursive")), QStringLiteral("true"));
            QCOMPARE(page.queryItemValue(QStringLiteral("isMissing")), QStringLiteral("false"));
            QCOMPARE(page.queryItemValue(QStringLiteral("sortBy"), QUrl::FullyDecoded),
                     QStringLiteral("SeriesSortName,ParentIndexNumber,IndexNumber,SortName"));
            QVERIFY(!page.hasQueryItem(QStringLiteral("fields")));
            QVERIFY(!page.hasQueryItem(QStringLiteral("enableImageTypes")));
            QCOMPARE(page.queryItemValue(QStringLiteral("startIndex")).toInt(),
                     int(i) * PlaylistsController::LibraryPageSize);
            QCOMPARE(page.queryItemValue(QStringLiteral("limit")).toInt(),
                     PlaylistsController::LibraryPageSize);
        }
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(writeSizes(f.server), (QList<qsizetype>{Kinefin::MaxPlaylistWriteIds,
                                                         Kinefin::MaxPlaylistWriteIds, 48}));
    }

    // A library past the cap goes in up to it, and the outcome says the others were left out; so does a server whose pages run out before the total it gave
    void aLibraryPastTheCapGoesInUpToIt()
    {
        {
            Fixture f;
            QVERIFY(f.ok);
            f.server.generatedItemTotal = PlaylistsController::MaxAddIds + 50;
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Long"), {});
            PlaylistsController playlists(&f.client);
            QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), 1, 15000);
            QCOMPARE(done.constFirst().at(1).toInt(), PlaylistsController::MaxAddIds);
            QCOMPARE(done.constFirst().at(2).toInt(), PlaylistsController::MaxAddIds);
            QVERIFY(done.constFirst().at(3).toBool());
            QCOMPARE(libraryPages(f.server).size(),
                     PlaylistsController::MaxAddIds / PlaylistsController::LibraryPageSize);
            QCOMPARE(f.server.playlistItemIds(playlist),
                     generatedIds(PlaylistsController::MaxAddIds));
            QCOMPARE(readsOf(f.server), 1);
            QCOMPARE(writeSizes(f.server).size(),
                     PlaylistsController::MaxAddIds / Kinefin::MaxPlaylistWriteIds);
            QVERIFY(!playlists.writing());
        }
        {
            Fixture f;
            QVERIFY(f.ok);
            f.server.generatedItemTotal = 300;
            f.server.generatedAvailable = 120;
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Short"), {});
            PlaylistsController playlists(&f.client);
            QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE(done.size(), 1);
            QCOMPARE(done.constFirst().at(1).toInt(), 120);
            QCOMPARE(done.constFirst().at(2).toInt(), 120);
            QVERIFY(done.constFirst().at(3).toBool());
            // The page that came back empty ends the listing
            QCOMPARE(libraryPages(f.server).size(), 3);
            QCOMPARE(f.server.playlistItemIds(playlist), generatedIds(120));
        }
    }

    // A library with no video, or one whose videos the playlist holds already, reads the playlist once and writes nothing
    void aLibraryAddWithNothingNewWritesNothing()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 0;
        const QStringList videos = generatedIds(2);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), videos);
        PlaylistsController playlists(&f.client);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        QSignalSpy already(&playlists, &PlaylistsController::alreadyInPlaylist);
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).toString(), playlist);
        QCOMPARE(done.constFirst().at(1).toInt(), 0);
        QCOMPARE(done.constFirst().at(2).toInt(), 0);
        QVERIFY(!done.constFirst().at(3).toBool());
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(writesOf(f.server), 0);
        QVERIFY(!playlists.writing());
        f.server.generatedItemTotal = 2;
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done.constLast().at(1).toInt(), 0);
        QCOMPARE(done.constLast().at(2).toInt(), 2);
        QVERIFY(!done.constLast().at(3).toBool());
        QCOMPARE(already.size(), 0);
        QCOMPARE(readsOf(f.server), 2);
        QCOMPARE(writesOf(f.server), 0);
        QCOMPARE(f.server.playlistItemIds(playlist), videos);
        QVERIFY(!playlists.writing());
    }

    // A listing of the library that fails, on its first page or a later one, fails the add as a library's with nothing sent, and the next add goes through; a playlist the server refuses fails it as forbidden
    void aFailedLibraryListingFailsTheAdd()
    {
        for (const int failingStart : {0, PlaylistsController::LibraryPageSize}) {
            bool failing = true;
            Fixture f;
            QVERIFY(f.ok);
            f.server.generatedItemTotal = 150;
            f.server.itemsResponder = [&failing, failingStart](const QByteArray &route) {
                const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
                if (failing && query.queryItemValue(QStringLiteral("parentId")) == libraryId()
                    && query.queryItemValue(QStringLiteral("startIndex")).toInt() == failingStart)
                    return std::pair<int, QByteArray>{500, {}};
                return std::pair<int, QByteArray>{};
            };
            const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {});
            PlaylistsController playlists(&f.client);
            QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
            QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), playlist);
            QVERIFY(!failed.constFirst().at(1).toBool());
            QVERIFY(failed.constFirst().at(2).toBool());
            QCOMPARE(done.size(), 0);
            QCOMPARE(writesOf(f.server), 0);
            QVERIFY(!playlists.writing());
            failing = false;
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE(done.size(), 1);
            QCOMPARE(done.constFirst().at(1).toInt(), 150);
            QCOMPARE(f.server.playlistItemIds(playlist), generatedIds(150));
            f.server.playlistEntriesStatus = 403;
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE(failed.size(), 2);
            QVERIFY(failed.constLast().at(1).toBool());
            QVERIFY(failed.constLast().at(2).toBool());
            QCOMPARE(done.size(), 1);
        }
    }

    // The cap counts the videos the playlist does not hold: an add that stopped at the cap is run again and goes on where it stopped, past more than the cap's worth of videos the playlist holds, until the last one
    void aLibraryAddedAgainGoesOnPastTheVideosThePlaylistHolds()
    {
        Fixture f;
        QVERIFY(f.ok);
        constexpr int total = 3 * PlaylistsController::MaxAddIds + 200;
        f.server.generatedItemTotal = total;
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Long"), {});
        PlaylistsController playlists(&f.client);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        for (int run = 0; run < 3; ++run) {
            QVERIFY(playlists.addLibrary(playlist, libraryId()));
            QTRY_COMPARE_WITH_TIMEOUT(done.size(), run + 1, 30000);
            // The cap's worth of new videos, after the ones the runs before added; every one looked at counts as listed
            QCOMPARE(done.constLast().at(1).toInt(), PlaylistsController::MaxAddIds);
            QCOMPARE(done.constLast().at(2).toInt(), (run + 1) * PlaylistsController::MaxAddIds);
            QVERIFY(done.constLast().at(3).toBool());
            QCOMPARE(f.server.playlistItemIds(playlist),
                     generatedIds((run + 1) * PlaylistsController::MaxAddIds));
        }
        // The last 200 are what is left
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 4, 30000);
        QCOMPARE(done.constLast().at(1).toInt(), 200);
        QCOMPARE(done.constLast().at(2).toInt(), total);
        QVERIFY(!done.constLast().at(3).toBool());
        QCOMPARE(f.server.playlistItemIds(playlist), generatedIds(total));
        // One more finds nothing to add
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE_WITH_TIMEOUT(done.size(), 5, 30000);
        QCOMPARE(done.constLast().at(1).toInt(), 0);
        QCOMPARE(done.constLast().at(2).toInt(), total);
        QVERIFY(!done.constLast().at(3).toBool());
        QCOMPARE(f.server.playlistItemIds(playlist), generatedIds(total));
        QVERIFY(!playlists.writing());
    }

    // An add of a library is refused without a request for an invalid id of the library or the playlist and while another add is on its way, and an add is refused while a library is listed
    void aLibraryAddIsRefusedForAnInvalidIdOrWhileAnAddIsOnItsWay()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 2;
        const QStringList ids = f.movies(1);
        const QString playlist = f.server.seedPlaylist(QStringLiteral("Evening"), {});
        PlaylistsController playlists(&f.client);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        QSignalSpy failed(&playlists, &PlaylistsController::addFailed);
        const qsizetype listings = f.server.itemsRoutes.size();
        QVERIFY(!playlists.addLibrary(playlist, QStringLiteral("../Users")));
        QVERIFY(!playlists.addLibrary(playlist, QString()));
        QVERIFY(!playlists.addLibrary(QStringLiteral("../Users"), libraryId()));
        QVERIFY(!playlists.writing());
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(0)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        QVERIFY(!playlists.addLibrary(playlist, libraryId()));
        QTest::qWait(100);
        QCOMPARE(f.server.itemsRoutes.size(), listings);
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTRY_COMPARE(added.size(), 1);
        QVERIFY(!playlists.writing());
        f.server.holdListings = true;
        QVERIFY(playlists.addLibrary(playlist, libraryId()));
        QTRY_COMPARE(f.server.itemsRoutes.size(), listings + 1);
        QVERIFY(!playlists.add(playlist, {ids.at(0)}));
        QVERIFY(!playlists.addLibrary(playlist, libraryId()));
        QVERIFY(playlists.writing());
        // The held listing is answered with no envelope: the add fails as a library's
        f.server.holdListings = false;
        f.server.releaseHeld();
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(failed.constFirst().at(2).toBool());
        QCOMPARE(done.size(), 0);
        // The read of the add before it, and the one of the library add, which came before its listing
        QCOMPARE(readsOf(f.server), 2);
        QVERIFY(!playlists.writing());
    }

    // A new playlist for a library is created empty, then the library's videos go in; an add on its way when the playlist comes leaves it empty and says the library could not be added
    void aNewPlaylistForALibraryIsCreatedEmptyThenFilled()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 150;
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QSignalSpy done(&playlists, &PlaylistsController::libraryAdded);
        QSignalSpy busy(&playlists, &PlaylistsController::addBusy);
        QVERIFY(
            !playlists.createWithLibrary(QStringLiteral("Evening"), QStringLiteral("../Users")));
        QVERIFY(!playlists.createWithLibrary(QStringLiteral(" "), libraryId()));
        QVERIFY(f.server.playlistRequests.isEmpty());
        QVERIFY(!playlists.writing());
        QVERIFY(playlists.createWithLibrary(QStringLiteral("Evening"), libraryId()));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(created.size(), 1);
        const QString playlist = created.constFirst().at(0).toString();
        QVERIFY(!created.constFirst().at(1).toBool());
        QCOMPARE(done.constFirst().at(0).toString(), playlist);
        QCOMPARE(done.constFirst().at(1).toInt(), 150);
        QVERIFY(!playlists.writing());
        // The create carries no item; the videos follow in writes after one read
        const auto writes = writeRequests(f.server);
        QVERIFY(QJsonDocument::fromJson(writes.constFirst().body)
                    .object()
                    .value(QStringLiteral("Ids"))
                    .toArray()
                    .isEmpty());
        QCOMPARE(writeSizes(f.server), (QList<qsizetype>{0, Kinefin::MaxPlaylistWriteIds, 50}));
        QCOMPARE(readsOf(f.server), 1);
        QCOMPARE(f.server.playlistItemIds(playlist), generatedIds(150));
        // An add on its way when the next new playlist comes
        const QStringList ids = f.movies(1);
        f.server.holdPlaylistEntries = true;
        QVERIFY(playlists.add(playlist, {ids.at(0)}));
        QTRY_COMPARE(f.server.heldPlaylistEntriesCount(), 1);
        QVERIFY(playlists.createWithLibrary(QStringLiteral("Late"), libraryId()));
        QTRY_COMPARE(busy.size(), 1);
        QCOMPARE(created.size(), 2);
        const QString late = created.constLast().at(0).toString();
        QCOMPARE(busy.constFirst().at(0).toString(), late);
        QVERIFY(busy.constFirst().at(1).toBool());
        QVERIFY(f.server.playlistItemIds(late).isEmpty());
        f.server.holdPlaylistEntries = false;
        f.server.releasePlaylistEntries();
        QTRY_VERIFY(!playlists.writing());
        QCOMPARE(done.size(), 1);
    }

    // The items of a selection, more than a create carries, go into a new playlist created empty and then filled by the usual add
    void aNewPlaylistForManyItemsIsCreatedEmptyThenFilled()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QStringList ids = f.movies(Kinefin::MaxPlaylistWriteIds + 30);
        PlaylistsController playlists(&f.client);
        QSignalSpy created(&playlists, &PlaylistsController::created);
        QSignalSpy added(&playlists, &PlaylistsController::added);
        QVERIFY(!playlists.createWithItems(QStringLiteral("Evening"), {}));
        QVERIFY(!playlists.createWithItems(QStringLiteral("Evening"), {QStringLiteral("a b")}));
        QVERIFY(!playlists.createWithItems(QStringLiteral(" "), ids));
        QVERIFY(f.server.playlistRequests.isEmpty());
        QVERIFY(playlists.createWithItems(QStringLiteral("Evening"), ids));
        QVERIFY(playlists.writing());
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(created.size(), 1);
        const QString playlist = created.constFirst().at(0).toString();
        QVERIFY(!created.constFirst().at(1).toBool());
        QCOMPARE(added.constFirst().at(0).toString(), playlist);
        QCOMPARE(added.constFirst().at(1).toInt(), int(ids.size()));
        QTRY_VERIFY(!playlists.writing());
        QCOMPARE(writeSizes(f.server), (QList<qsizetype>{0, Kinefin::MaxPlaylistWriteIds, 30}));
        QCOMPARE(f.server.playlistItemIds(playlist), ids);
    }
};

QTEST_GUILESS_MAIN(TestPlaylists)
#include "test_playlists.moc"
