// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "FakeJellyfin.h"
#include "api/DeviceProfile.h"
#include "api/DisplayName.h"
#include "api/JellyfinClient.h"
#include "models/LibraryFilterState.h"
#include "models/LibraryItemsModel.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QHostAddress>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QSet>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTimeZone>
#include <QUrlQuery>
#include <QtTest>

#include <functional>

namespace {

const QString kAliceId = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
const QString kBobId = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");

// Connects to the fake and signs `name` in (a QTRY_* macro cannot live in a helper that returns a value)
bool loginAs(Kinefin::JellyfinClient &client, const FakeJellyfin &server, const QString &name)
{
    QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
    QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
    if (!prepare(client, server) || !QTest::qWaitFor([&] { return ready.size() == 1; }, 5000))
        return false;
    return client.authenticate(name, QStringLiteral("x"))
           && QTest::qWaitFor([&] { return loggedIn.size() == 1; }, 5000);
}

using PlaylistOp = Kinefin::JellyfinClient::PlaylistOp;

// An item as 12.4 answers GET /Items/{id}?userId=, with fields the metadata editor does not touch
QByteArray editableItem(const QString &id)
{
    QJsonObject item;
    item.insert(QStringLiteral("Id"), id);
    item.insert(QStringLiteral("Name"), QStringLiteral("Arcturus"));
    item.insert(QStringLiteral("OriginalTitle"), QStringLiteral("Arktur"));
    item.insert(QStringLiteral("Overview"), QStringLiteral("A ship far from home"));
    item.insert(QStringLiteral("ProductionYear"), 2012);
    item.insert(QStringLiteral("OfficialRating"), QStringLiteral("PG-13"));
    item.insert(QStringLiteral("CommunityRating"), 7.5);
    item.insert(QStringLiteral("IndexNumber"), 3);
    item.insert(QStringLiteral("ParentIndexNumber"), 1);
    item.insert(QStringLiteral("LockData"), true);
    item.insert(QStringLiteral("Genres"), QJsonArray{QStringLiteral("Drama")});
    item.insert(QStringLiteral("ProviderIds"),
                QJsonObject{{QStringLiteral("Tmdb"), QStringLiteral("123")}});
    item.insert(QStringLiteral("People"),
                QJsonArray{QJsonObject{{QStringLiteral("Name"), QStringLiteral("Ada")}}});
    return QJsonDocument(item).toJson(QJsonDocument::Compact);
}

const QString kItemA = QStringLiteral("aaaa0000aaaa0000aaaa0000aaaa0001");
const QString kItemB = QStringLiteral("bbbb0000bbbb0000bbbb0000bbbb0002");
const QString kItemC = QStringLiteral("cccc0000cccc0000cccc0000cccc0003");
const QString kDashedItem = QStringLiteral("11111111-2222-3333-4444-555555555555");

// `count` distinct valid ids
QStringList manyIds(int count)
{
    QStringList ids;
    for (int i = 1; i <= count; ++i)
        ids.append(QString::number(i, 16).rightJustified(32, QLatin1Char('d')));
    return ids;
}

// The PlaylistItemId of every item of a page, in order
QStringList entryIdsOf(const QJsonArray &items)
{
    QStringList ids;
    for (const QJsonValue &item : items)
        ids.append(item.toObject().value(QStringLiteral("PlaylistItemId")).toString());
    return ids;
}

// The full-size URLs of the remote_images fixture, by entry (empty for an entry without one)
QStringList remoteImageFixtureUrls()
{
    QStringList urls;
    const QJsonArray images = QJsonDocument::fromJson(fixture(QStringLiteral("remote_images")))
                                  .object()
                                  .value(QStringLiteral("Images"))
                                  .toArray();
    for (const QJsonValue &image : images)
        urls.append(image.toObject().value(QStringLiteral("Url")).toString());
    return urls;
}

// A RemoteImages reply of `count` provider images
QByteArray remoteImagesBodyOf(int count, int total)
{
    QJsonArray images;
    for (int i = 0; i < count; ++i)
        images.append(
            QJsonObject{{QStringLiteral("ProviderName"), QStringLiteral("TheMovieDb")},
                        {QStringLiteral("Url"),
                         QStringLiteral("https://image.tmdb.org/t/p/original/p%1.jpg").arg(i)}});
    return QJsonDocument(QJsonObject{{QStringLiteral("Images"), images},
                                     {QStringLiteral("TotalRecordCount"), total}})
        .toJson(QJsonDocument::Compact);
}

// The offer id of one image of a remoteImagesReady emission
quint32 offerOf(const QList<QVariant> &emission, int row)
{
    return emission.at(3).toList().at(row).toMap().value(QStringLiteral("offerId")).toUInt();
}

// The Download request line a fake saw for `itemId`, `type` and the full-size `url`
QByteArray remoteImageDownloadRoute(const QString &itemId, const QString &type, const QString &url)
{
    return "/jellyfin/Items/" + itemId.toLatin1() + "/RemoteImages/Download?type=" + type.toLatin1()
           + "&imageUrl=" + QUrl::toPercentEncoding(url);
}

// The item id of one row of a page
QString idAt(const QJsonArray &items, int row)
{
    return items.at(row).toObject().value(QStringLiteral("Id")).toString();
}

// Whether every recorded playlist request carries the session token in its header and nowhere else (not in the request line, not in the body)
bool tokenOnlyInTheHeader(const FakeJellyfin &server)
{
    for (const auto &request : server.playlistRequests) {
        if (!request.authorization.contains(kTokenField) || request.route.contains(kFixtureToken)
            || request.body.contains(kFixtureToken))
            return false;
    }
    return !server.playlistRequests.isEmpty();
}

// The DELETE /Items/{id} requests the fake saw
int deleteRequests(const FakeJellyfin &server)
{
    int count = 0;
    for (const auto &request : server.playlistRequests)
        count += request.method == "DELETE" && request.route.contains("/Items/")
                 && !request.route.contains("/Playlists/");
    return count;
}

// One code point as a string
// Built by hand: QString::fromUcs4 drops a leading U+FEFF as a byte order mark
QString codePoint(char32_t cp)
{
    if (QChar::requiresSurrogates(cp)) {
        const QChar pair[2]{QChar(QChar::highSurrogate(cp)), QChar(QChar::lowSurrogate(cp))};
        return QString(pair, 2);
    }
    return QString(QChar(char16_t(cp)));
}

// `count` copies of one code point
QString repeated(char32_t cp, int count)
{
    QString result;
    for (int i = 0; i < count; ++i)
        result += codePoint(cp);
    return result;
}

// The tail a name gets when no key is given: the end of the SHA-256 of its raw spelling
QString hashTail(const QString &rawName)
{
    return QString::fromLatin1(
        QCryptographicHash::hash(rawName.toUtf8(), QCryptographicHash::Sha256).toHex().right(4));
}

QJsonObject publicEntry(const QString &id, const QString &name, const QString &tag = {})
{
    QJsonObject entry{{QStringLiteral("Id"), id}, {QStringLiteral("Name"), name}};
    if (!tag.isEmpty())
        entry.insert(QStringLiteral("PrimaryImageTag"), tag);
    return entry;
}

} // namespace

class TestJellyfinClient : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void bootstrapLoginAndViews()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QSignalSpy views(&client, &Kinefin::JellyfinClient::userViewsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(client.serverId(), QStringLiteral("9c076c52ba5340d59f6baf5b57cf0a5e"));
        QCOMPARE(client.serverUrl(), server.url(QStringLiteral("/jellyfin")));
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.isAuthenticated());
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(views.size(), 1);
        const QList<QVariant> result = views.takeFirst();
        QCOMPARE(result.at(0).value<QJsonArray>().size(), 3);
        QCOMPARE(result.at(1).toInt(), 3);
        QCOMPARE(server.viewRequests, 1);
        QVERIFY(!server.lastLoginAuth.contains("Token="));
        QVERIFY(server.lastViewsAuth.contains("Token="));
        // The libraries hidden from Home are libraries too: 12.4 leaves them out without the flag
        QVERIFY(server.lastViewsRoute.contains("includeHidden=true"));
        QCOMPARE(failures.size(), 0);
        client.disconnectFromServer();
        QVERIFY(!client.isAuthenticated());
        QVERIFY(client.userId().isEmpty());
    }

    void mediaSegmentsFilterInvalidAndUnsupportedServers()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.mediaSegmentsBody =
            QJsonDocument(
                QJsonObject{
                    {QStringLiteral("Items"),
                     QJsonArray{QJsonObject{{QStringLiteral("Type"), QStringLiteral("Intro")},
                                            {QStringLiteral("StartTicks"), qint64(10'000'000)},
                                            {QStringLiteral("EndTicks"), qint64(30'000'000)}},
                                QJsonObject{{QStringLiteral("Type"), QStringLiteral("Recap")},
                                            {QStringLiteral("StartTicks"), qint64(-1)},
                                            {QStringLiteral("EndTicks"), qint64(30'000'000)}},
                                QJsonObject{{QStringLiteral("Type"), QStringLiteral("Invalid")},
                                            {QStringLiteral("StartTicks"), qint64(0)},
                                            {QStringLiteral("EndTicks"), qint64(30'000'000)}}}}})
                .toJson();
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy segments(&client, &Kinefin::JellyfinClient::mediaSegmentsReady);
        QVERIFY(client.fetchMediaSegments(kPlayItem));
        QTRY_COMPARE(segments.size(), 1);
        const auto rows = segments.takeFirst().at(1).toJsonArray();
        QCOMPARE(rows.size(), 1);
        QCOMPARE(rows.first().toObject().value(QStringLiteral("type")).toString(),
                 QStringLiteral("Intro"));
        QVERIFY(server.mediaSegmentsAuth.contains(kTokenField));
        server.mediaSegmentsStatus = 404;
        QVERIFY(client.fetchMediaSegments(kPlayItem));
        QTRY_COMPARE(server.mediaSegmentsRequests, 2);
        QCOMPARE(segments.size(), 0);
        QVERIFY(!client.fetchMediaSegments(QStringLiteral("a/b")));
    }

    void refreshUserDataReportsWhatTheServerHasAndSkipsAPendingWrite()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const auto row = [](const QString &id, bool played, qint64 position, bool favorite) {
            return QJsonDocument(
                       QJsonObject{{QStringLiteral("Id"), id},
                                   {QStringLiteral("Name"), QStringLiteral("Item")},
                                   {QStringLiteral("Type"), QStringLiteral("Movie")},
                                   {QStringLiteral("UserData"),
                                    QJsonObject{{QStringLiteral("Played"), played},
                                                {QStringLiteral("PlaybackPositionTicks"), position},
                                                {QStringLiteral("IsFavorite"), favorite}}}})
                .toJson(QJsonDocument::Compact);
        };
        server.itemsById.insert(kItemA, row(kItemA, false, 3'000'000'000, true));
        server.itemsById.insert(kItemB, row(kItemB, true, 0, false));
        server.itemsById.insert(kItemC, row(kItemC, true, 0, false));
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy favorite(&client, &Kinefin::JellyfinClient::itemFavoriteUpdated);
        QSignalSpy played(&client, &Kinefin::JellyfinClient::itemPlayedUpdated);
        QSignalSpy progress(&client, &Kinefin::JellyfinClient::itemProgressUpdated);

        // An id that is not one, a repeat (another spelling too) and an id with a write pending are left out
        server.holdPlayedWrites = true;
        QVERIFY(client.setItemPlayed(kItemC, true));
        QVERIFY(client.refreshUserData(
            {kItemA, kItemB, kItemA.toUpper(), kItemC, QStringLiteral("../x")}));
        QTRY_COMPARE(played.size(), 2);
        QCOMPARE(played.at(0).at(0).toString(), kItemA);
        QCOMPARE(played.at(0).at(1).toBool(), false);
        QCOMPARE(played.at(1).at(0).toString(), kItemB);
        QCOMPARE(played.at(1).at(1).toBool(), true);
        // A saved position follows the played flag, and only an item that has one
        QCOMPARE(progress.size(), 1);
        QCOMPARE(progress.constFirst().at(0).toString(), kItemA);
        QCOMPARE(progress.constFirst().at(1).toLongLong(), qint64(3'000'000'000));
        QCOMPARE(favorite.size(), 2);
        QCOMPARE(favorite.at(0).at(1).toBool(), true);
        QCOMPARE(favorite.at(1).at(1).toBool(), false);
        const QString route = QString::fromUtf8(server.itemsRoutes.constLast());
        QVERIFY(route.contains(kItemA));
        QVERIFY(route.contains(kItemB));
        QVERIFY(!route.contains(kItemC));
        QVERIFY(!route.contains(QStringLiteral("..")));
        server.holdPlayedWrites = false;
        server.releaseHeld();

        // Nothing to ask: no request
        const int asked = server.itemsRoutes.size();
        QVERIFY(!client.refreshUserData({}));
        QVERIFY(!client.refreshUserData({QStringLiteral("../bad"), QString()}));
        QCOMPARE(server.itemsRoutes.size(), asked);
    }

    // The server names an episode together with its season and not the series: the series is read as well, once
    void refreshUserDataAlsoReadsTheSeriesOfAnEpisodeOnce()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString series = kItemB;
        const auto row = [&series](const QString &id, const QString &type, bool played) {
            QJsonObject item{
                {QStringLiteral("Id"), id},
                {QStringLiteral("Type"), type},
                {QStringLiteral("UserData"), QJsonObject{{QStringLiteral("Played"), played},
                                                         {QStringLiteral("IsFavorite"), false}}}};
            if (type != QLatin1String("Series"))
                item.insert(QStringLiteral("SeriesId"), series);
            return QJsonDocument(item).toJson(QJsonDocument::Compact);
        };
        server.itemsById.insert(kItemA, row(kItemA, QStringLiteral("Episode"), true));
        server.itemsById.insert(kItemC, row(kItemC, QStringLiteral("Season"), false));
        server.itemsById.insert(series, row(series, QStringLiteral("Series"), false));
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy played(&client, &Kinefin::JellyfinClient::itemPlayedUpdated);
        QVERIFY(client.refreshUserData({kItemA, kItemC}));
        QTRY_COMPARE(played.size(), 3);
        QCOMPARE(played.at(0).at(0).toString(), kItemA);
        QCOMPARE(played.at(1).at(0).toString(), kItemC);
        // The episode and the season share one series: one more request, for it
        QCOMPARE(played.at(2).at(0).toString(), series);
        QCOMPARE(server.itemsRoutes.size(), 2);
        QVERIFY(server.itemsRoutes.constLast().contains(series.toUtf8()));
        // A series row names no series: nothing more is asked
        QTest::qWait(200);
        QCOMPARE(server.itemsRoutes.size(), 2);
        // A series that the answer already holds is not asked for again
        played.clear();
        QVERIFY(client.refreshUserData({kItemA, series}));
        QTRY_COMPARE(played.size(), 2);
        QCOMPARE(server.itemsRoutes.size(), 3);
    }

    // A series or a season says how many episodes are left, in a refresh and in the answer of a write
    void theUnplayedCountOfASeriesComesWithItsUserData()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const auto row = [](const QString &id, double unplayed) {
            return QJsonDocument(
                       QJsonObject{{QStringLiteral("Id"), id},
                                   {QStringLiteral("Type"), QStringLiteral("Series")},
                                   {QStringLiteral("UserData"),
                                    QJsonObject{{QStringLiteral("Played"), false},
                                                {QStringLiteral("UnplayedItemCount"), unplayed}}}})
                .toJson(QJsonDocument::Compact);
        };
        server.itemsById.insert(kItemA, row(kItemA, 7));
        server.itemsById.insert(kItemB, row(kItemB, -3));
        server.itemsById.insert(kItemC, row(kItemC, 1'000'001));
        server.itemsById.insert(kDashedItem, row(kDashedItem, 2.5));
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy counts(&client, &Kinefin::JellyfinClient::itemUnplayedCountUpdated);
        QVERIFY(client.refreshUserData({kItemA, kItemB, kItemC, kDashedItem}));
        QTRY_COMPARE(counts.size(), 1);
        // A negative, a too large and a fractional count are not counts
        QTest::qWait(200);
        QCOMPARE(counts.size(), 1);
        QCOMPARE(counts.constFirst().at(0).toString(), kItemA);
        QCOMPARE(counts.constFirst().at(1).toInt(), 7);

        // The answer of a watched write carries it too
        server.playedWriteRawBody = QByteArrayLiteral("{\"Played\":true,\"UnplayedItemCount\":0}");
        QVERIFY(client.setItemPlayed(kItemC, true));
        QTRY_COMPARE(counts.size(), 2);
        QCOMPARE(counts.constLast().at(0).toString(), kItemC);
        QCOMPARE(counts.constLast().at(1).toInt(), 0);
    }

    // An expired session ends the session, as every other request does
    void refreshUserDataEndsTheSessionOnA401()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        QSignalSpy played(&client, &Kinefin::JellyfinClient::itemPlayedUpdated);
        server.denyListings = true;
        QVERIFY(client.refreshUserData({kItemA}));
        QTRY_COMPARE(cleared.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(played.size(), 0);
    }

    void refreshUserDataAsksInChunksAndAFailureEmitsNothing()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy played(&client, &Kinefin::JellyfinClient::itemPlayedUpdated);
        // 250 ids make three requests, which the server does not know: nothing comes back
        server.itemsById.insert(kItemA, "{}");
        const QStringList ids = manyIds(250);
        server.itemsById.insert(
            ids.first(),
            QJsonDocument(QJsonObject{{QStringLiteral("Id"), ids.first()},
                                      {QStringLiteral("Type"), QStringLiteral("Movie")},
                                      {QStringLiteral("UserData"),
                                       QJsonObject{{QStringLiteral("Played"), true}}}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(client.refreshUserData(ids));
        QTRY_COMPARE(server.itemsRoutes.size(), 3);
        QTRY_COMPARE(played.size(), 1);
        QCOMPARE(played.constFirst().at(0).toString(), ids.first());
        for (const QByteArray &route : std::as_const(server.itemsRoutes))
            QVERIFY(route.count(',') <= Kinefin::JellyfinClient::UserDataChunk - 1);
        // A failed answer reports nothing
        server.listingStatus.insert(QStringLiteral("Items"), 500);
        const int before = played.size();
        QVERIFY(client.refreshUserData({kItemA}));
        QTest::qWait(300);
        QCOMPARE(played.size(), before);
    }

    void subtitleDownloadRequiresSameOriginAndNeverFollowsRedirect()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QUrl allowed = server.url(
            QStringLiteral("/jellyfin/Videos/%1/Subtitles/3/0/Stream.srt").arg(kPlayItem));
        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::externalSubtitleDownloaded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::externalSubtitleFailed);
        QVERIFY(client.downloadExternalSubtitle(allowed));
        QTRY_COMPARE(downloaded.size(), 1);
        QCOMPARE(downloaded.takeFirst().at(1).toByteArray(), server.subtitleDownloadBody);
        QVERIFY(server.subtitleDownloadAuth.contains(kTokenField));
        const int count = server.subtitleDownloadRequests;
        QVERIFY(!client.downloadExternalSubtitle(
            QUrl(QStringLiteral("https://evil.invalid/Videos/id/Subtitles/0/Stream.srt"))));
        QVERIFY(!client.downloadExternalSubtitle(server.url(QStringLiteral("/jellyfin/Users/Me"))));
        QCOMPARE(server.subtitleDownloadRequests, count);
        server.redirectSubtitleDownload = true;
        QVERIFY(client.downloadExternalSubtitle(allowed));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(downloaded.size(), 0);
        QCOMPARE(server.subtitleDownloadRequests, count + 1);
    }

    // A subtitle font comes only from the server's own attachment route, never through a redirect, and within its size cap
    void attachmentDownloadStaysOnTheServer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QUrl allowed = server.url(
            QStringLiteral("/jellyfin/Videos/%1/%2/Attachments/3").arg(kPlayItem, kPlayVersion));
        server.attachmentBodies.insert(3, QByteArray::fromHex("00010000") + QByteArray(60, 'f'));
        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::attachmentDownloaded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::attachmentFailed);
        QVERIFY(client.downloadAttachment(allowed));
        QTRY_COMPARE(downloaded.size(), 1);
        QCOMPARE(downloaded.constFirst().at(0).toUrl(), allowed);
        QCOMPARE(downloaded.constFirst().at(1).toByteArray(), server.attachmentBodies.value(3));
        QCOMPARE(server.attachmentRoutes.size(), 1);
        QVERIFY(server.attachmentAuthorizations.constFirst().contains(kTokenField));
        // Another host, a query, a path outside the attachments or the server's videos: no request
        QVERIFY(!client.downloadAttachment(
            QUrl(QStringLiteral("https://evil.invalid/jellyfin/Videos/a/b/Attachments/3"))));
        QUrl withQuery = allowed;
        withQuery.setQuery(QStringLiteral("api_key=x"));
        QVERIFY(!client.downloadAttachment(withQuery));
        QVERIFY(!client.downloadAttachment(
            server.url(QStringLiteral("/jellyfin/Videos/%1/%2/Subtitles/3/0/Stream.ass")
                           .arg(kPlayItem, kPlayVersion))));
        QVERIFY(!client.downloadAttachment(
            server.url(QStringLiteral("/jellyfin/Users/Attachments/3"))));
        QCOMPARE(server.attachmentRoutes.size(), 1);
        server.redirectAttachments = true;
        QVERIFY(client.downloadAttachment(allowed));
        QTRY_COMPARE(failed.size(), 1);
        server.redirectAttachments = false;
        server.attachmentBodies.insert(
            3, QByteArray(Kinefin::JellyfinClient::MaxAttachmentBytes + 1, 'f'));
        QVERIFY(client.downloadAttachment(allowed));
        QTRY_COMPARE(failed.size(), 2);
        server.attachmentBodies.remove(3);
        QVERIFY(client.downloadAttachment(allowed));
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(downloaded.size(), 1);
        // A newer download replaces one still on its way, which then says nothing
        server.holdAttachments = true;
        QVERIFY(client.downloadAttachment(allowed));
        QVERIFY(client.downloadAttachment(allowed));
        client.cancelAttachment();
        QTest::qWait(300);
        QCOMPARE(failed.size(), 3);
        QCOMPARE(downloaded.size(), 1);
        // A 401 ends the session
        server.holdAttachments = false;
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        server.attachmentStatus = 401;
        QVERIFY(client.downloadAttachment(allowed));
        QTRY_COMPARE(cleared.size(), 1);
        QCOMPARE(failed.size(), 3);
        QVERIFY(!client.downloadAttachment(allowed));
    }

    // The server's view of this device's network: JSON booleans only, anything else is a failure
    void endpointInfoTakesBooleansOnly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::endpointInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::endpointInfoFailed);
        server.endpointInNetwork = false;
        QVERIFY(client.fetchEndpointInfo());
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(0).toBool(), false);
        QCOMPARE(ready.constFirst().at(1).toBool(), false);
        QCOMPARE(server.endpointRoutes.size(), 1);
        QVERIFY(server.endpointRoutes.constFirst().endsWith("/jellyfin/System/Endpoint"));
        QVERIFY(server.endpointAuthorizations.constFirst().contains(kTokenField));
        server.endpointRawBody = QByteArrayLiteral("{\"IsLocal\":\"false\",\"IsInNetwork\":1}");
        QVERIFY(client.fetchEndpointInfo());
        QTRY_COMPARE(failed.size(), 1);
        server.endpointRawBody.clear();
        server.endpointStatus = 500;
        QVERIFY(client.fetchEndpointInfo());
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(ready.size(), 1);
        // A 401 ends the session with no signal of its own
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        server.endpointStatus = 401;
        QVERIFY(client.fetchEndpointInfo());
        QTRY_COMPARE(cleared.size(), 1);
        QCOMPARE(failed.size(), 2);
        QVERIFY(!client.fetchEndpointInfo());
    }

    // The bit rate test's body is counted as it arrives, a little longer than asked as the server's pooled buffer sends it, and never parsed
    void aBitrateTestCountsTheBody()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy measured(&client, &Kinefin::JellyfinClient::downloadMeasured);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::downloadMeasureFailed);
        QVERIFY(!client.measureDownload(0));
        QVERIFY(!client.measureDownload(Kinefin::JellyfinClient::MaxBitrateTestBytes + 1));
        QCOMPARE(server.bitrateTestRoutes.size(), 0);
        server.bitrateTestExtra = 24'288;
        QVERIFY(client.measureDownload(500'000));
        QTRY_COMPARE(measured.size(), 1);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(measured.constFirst().at(0).toLongLong(), qint64(524'288));
        QVERIFY(measured.constFirst().at(1).toLongLong() >= 0);
        QCOMPARE(server.bitrateTestRoutes, QList<QByteArray>{QByteArrayLiteral(
                                               "/jellyfin/Playback/BitrateTest?size=500000")});
        QVERIFY(server.bitrateTestAuthorizations.constFirst().contains(kTokenField));
    }

    // A body shorter than asked, one longer than twice the size, a server error and one that never ends all fail; a newer test drops the older one silently
    void aBitrateTestFailsOnAWrongBody()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy measured(&client, &Kinefin::JellyfinClient::downloadMeasured);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::downloadMeasureFailed);
        server.bitrateTestExtra = -1;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 1);
        server.bitrateTestExtra = 100'000 + 64 * 1024 + 1;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 2);
        server.bitrateTestExtra = 0;
        server.bitrateTestStatus = 500;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 3);
        server.bitrateTestStatus = 0;
        server.holdBitrateTest = true;
        client.setBandwidthStepTimeout(300);
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 4);
        // Superseded or cancelled: no signal for it
        QVERIFY(client.measureDownload(100'000));
        QVERIFY(client.measureDownload(100'000));
        client.cancelBandwidthTest();
        QTest::qWait(600);
        QCOMPARE(failed.size(), 4);
        QCOMPARE(measured.size(), 0);
    }

    // A step that runs out of time measures the part of the body that arrived once it ran for a second: a connection too slow for the step gets a rate, not a failure, while a step cut sooner says nothing of the connection (the first burst alone would read as a fast one)
    void aBitrateTestThatRunsOutOfTimeMeasuresWhatArrived()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy measured(&client, &Kinefin::JellyfinClient::downloadMeasured);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::downloadMeasureFailed);
        server.bitrateTestStallAfter = 40'000;
        client.setBandwidthStepTimeout(1600);
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE_WITH_TIMEOUT(measured.size(), 1, 8000);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(measured.constFirst().at(0).toLongLong(), qint64(40'000));
        QVERIFY(measured.constFirst().at(1).toLongLong() >= 1000);
        // Out of time before that second: a failed measurement, whatever arrived
        client.setBandwidthStepTimeout(300);
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(measured.size(), 1);
        // The headers alone measure nothing
        server.bitrateTestStallAfter = 0;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(measured.size(), 1);
    }

    // A step the caller ends early (the open's own time budget) measures what arrived once it ran for a second, as the step's own time limit does: a shorter run, only the headers, or no answer yet measure nothing
    void aBitrateTestStepCutByTheCallerMeasuresWhatArrived()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy measured(&client, &Kinefin::JellyfinClient::downloadMeasured);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::downloadMeasureFailed);
        QVERIFY(!client.cutBandwidthStep());
        server.bitrateTestStallAfter = 40'000;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(server.bitrateTestRoutes.size(), 1);
        QTest::qWait(1500);
        QVERIFY(client.cutBandwidthStep());
        QTRY_COMPARE(measured.size(), 1);
        QCOMPARE(measured.constFirst().at(0).toLongLong(), qint64(40'000));
        QVERIFY(measured.constFirst().at(1).toLongLong() >= 1000);
        QCOMPARE(failed.size(), 0);
        // Nothing is left to cut
        QVERIFY(!client.cutBandwidthStep());
        // Cut after less than a second: the burst that arrived is no measurement
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(server.bitrateTestRoutes.size(), 2);
        QTest::qWait(300);
        QVERIFY(client.cutBandwidthStep());
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(measured.size(), 1);
        // The headers alone
        server.bitrateTestStallAfter = 0;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(server.bitrateTestRoutes.size(), 3);
        QTest::qWait(300);
        QVERIFY(client.cutBandwidthStep());
        QTRY_COMPARE(failed.size(), 2);
        // No answer at all
        server.holdBitrateTest = true;
        QVERIFY(client.measureDownload(100'000));
        QTRY_COMPARE(server.bitrateTestRoutes.size(), 4);
        QVERIFY(client.cutBandwidthStep());
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(measured.size(), 1);
        // A step cancelled is not cut
        QVERIFY(client.measureDownload(100'000));
        client.cancelBandwidthTest();
        QVERIFY(!client.cutBandwidthStep());
        QTest::qWait(200);
        QCOMPARE(failed.size(), 3);
        QCOMPARE(measured.size(), 1);
    }

    void aBitrateTestEndsTheSessionOnA401()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::downloadMeasureFailed);
        server.bitrateTestStatus = 401;
        QVERIFY(client.measureDownload(500'000));
        QTRY_COMPARE(cleared.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(failed.size(), 0);
        QVERIFY(!client.measureDownload(500'000));
    }

    void remoteSearchRejectsAnOversizedReply()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        // One byte over the response cap: the client must refuse before parsing it
        server.remoteSearchResults = QByteArray(1'048'577, ' ');
        server.remoteSearchResults[0] = '[';
        server.remoteSearchResults[1'048'576] = ']';
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::remoteSearchFailed);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(finished.size(), 0);
    }

    void newWritesReportRefusals()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTemporaryDir dir;
        const QString image = dir.filePath(QStringLiteral("poster.png"));
        QFile imageFile(image);
        QVERIFY(imageFile.open(QIODevice::WriteOnly));
        imageFile.write(QByteArray::fromHex("89504e470d0a1a0a00000000"));
        imageFile.close();
        QSignalSpy imageFailed(&client, &Kinefin::JellyfinClient::itemImageUpdateFailed);
        server.imageWriteStatus = 403;
        QVERIFY(client.uploadImage(kPlayItem, QStringLiteral("Primary"), -1,
                                   QUrl::fromLocalFile(image)));
        QTRY_COMPARE(imageFailed.size(), 1);
        QCOMPARE(imageFailed.constFirst().at(3).toInt(), 403);

        const QString subtitle = dir.filePath(QStringLiteral("track.srt"));
        QFile subtitleFile(subtitle);
        QVERIFY(subtitleFile.open(QIODevice::WriteOnly));
        subtitleFile.write("1\n00:00:01,000 --> 00:00:02,000\nHello\n");
        subtitleFile.close();
        QSignalSpy subtitleFailed(&client, &Kinefin::JellyfinClient::itemSubtitleUpdateFailed);
        server.subtitleWriteStatus = 403;
        QVERIFY(client.uploadSubtitle(kPlayItem, QUrl::fromLocalFile(subtitle),
                                      QStringLiteral("ita"), false));
        QTRY_COMPARE(subtitleFailed.size(), 1);
        QCOMPARE(subtitleFailed.constFirst().at(1).toInt(), 403);

        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::itemRefreshFinished);
        server.refreshStatus = 403;
        QVERIFY(client.refreshItem(kPlayItem));
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(refreshed.constFirst().at(1).toBool(), false);

        QSignalSpy updateFailed(&client, &Kinefin::JellyfinClient::itemUpdateFailed);
        server.editableItems.insert(kPlayItem, editableItem(kPlayItem));
        server.itemUpdateStatus = 403;
        QVERIFY(client.updateItem(
            kPlayItem, QVariantMap{{QStringLiteral("Name"), QStringLiteral("Refused")}}));
        QTRY_COMPARE(updateFailed.size(), 1);
        QCOMPARE(updateFailed.constFirst().at(1).toInt(), 403);
    }

    // Each choice of the Refresh Metadata dialog sends jellyfin-web's query; a scan replaces no image whatever is asked, and one refresh is in flight at a time
    void refreshItemSendsTheQueryOfEachMode()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::itemRefreshFinished);
        using Mode = Kinefin::JellyfinClient::RefreshMode;
        struct Case {
            Mode mode = Mode::Missing;
            bool replaceImages = false;
            bool regenerateTrickplay = false;
            QString refreshMode;
            QString replaceAllMetadata;
            QString replaceAllImages;
            QString trickplay;
        };
        const QString yes = QStringLiteral("true");
        const QString no = QStringLiteral("false");
        const QString full = QStringLiteral("FullRefresh");
        const QList<Case> cases{
            {Mode::Scan, true, true, QStringLiteral("Default"), no, no, no},
            {Mode::Missing, false, false, full, no, no, no},
            {Mode::Missing, true, false, full, no, yes, no},
            {Mode::ReplaceAll, false, true, full, yes, no, yes},
        };
        for (const Case &each : cases) {
            const qsizetype before = refreshed.size();
            QVERIFY(client.refreshItem(kPlayItem, each.mode, each.replaceImages,
                                       each.regenerateTrickplay));
            QVERIFY(!client.refreshItem(kPlayItem));
            QTRY_COMPARE(refreshed.size(), before + 1);
            QCOMPARE(refreshed.constLast().at(0).toString(), kPlayItem);
            QVERIFY(refreshed.constLast().at(1).toBool());
            const QByteArray route = server.refreshRequests.constLast();
            QVERIFY(route.contains(QByteArray("/Items/" + kPlayItem.toUtf8() + "/Refresh?")));
            const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
            QCOMPARE(query.queryItemValue(QStringLiteral("metadataRefreshMode")), each.refreshMode);
            QCOMPARE(query.queryItemValue(QStringLiteral("imageRefreshMode")), each.refreshMode);
            QCOMPARE(query.queryItemValue(QStringLiteral("replaceAllMetadata")),
                     each.replaceAllMetadata);
            QCOMPARE(query.queryItemValue(QStringLiteral("replaceAllImages")),
                     each.replaceAllImages);
            QCOMPARE(query.queryItemValue(QStringLiteral("regenerateTrickplay")), each.trickplay);
        }
        QCOMPARE(server.refreshRequests.size(), cases.size());
    }

    // 12.4 copies every field of the posted item, a missing one as empty: the update reads the item through the documented route and posts it whole, edits merged in and People left out
    void metadataUpdatePostsTheWholeItemWithTheEdits()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QByteArray stored = editableItem(kPlayItem);
        server.editableItems.insert(kPlayItem, stored);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::itemUpdateFailed);
        QVariantMap edits;
        edits.insert(QStringLiteral("Overview"), QStringLiteral("A new overview"));
        edits.insert(QStringLiteral("Genres"), QVariantList{QStringLiteral("Sci-Fi")});
        QVERIFY(client.updateItem(kPlayItem, edits));
        // One update in flight per item, the read included
        QVERIFY(!client.updateItem(
            kPlayItem, QVariantMap{{QStringLiteral("Name"), QStringLiteral("Second")}}));
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(server.editableItemReads.size(), 1);
        const QByteArray read = server.editableItemReads.constFirst();
        QVERIFY(read.contains(QByteArray("/jellyfin/Items/" + kPlayItem.toUtf8() + "?")));
        QVERIFY(read.contains(QByteArray("userId=" + client.userId().toUtf8())));
        QVERIFY(!read.contains("/Users/"));
        QCOMPARE(server.itemUpdates.size(), 1);
        QJsonObject expected = QJsonDocument::fromJson(stored).object();
        expected.remove(QStringLiteral("People"));
        expected.insert(QStringLiteral("Overview"), QStringLiteral("A new overview"));
        expected.insert(QStringLiteral("Genres"), QJsonArray{QStringLiteral("Sci-Fi")});
        QCOMPARE(QJsonDocument::fromJson(server.itemUpdates.constFirst()).object(), expected);
    }

    // A read that fails, or that answers another item, posts nothing, and the update fails with the read's status
    void metadataUpdatePostsNothingWhenTheReadFails()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::itemUpdateFailed);
        const QVariantMap edit{{QStringLiteral("Name"), QStringLiteral("Renamed")}};
        server.editableItems.insert(kPlayItem, editableItem(kPlayItem));
        server.editableItemStatus = 500;
        QVERIFY(client.updateItem(kPlayItem, edit));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(failed.constFirst().at(1).toInt(), 500);
        server.editableItemStatus = 0;
        server.editableItems.insert(kPlayItem, editableItem(kPlayVersion));
        QVERIFY(client.updateItem(kPlayItem, edit));
        QTRY_COMPARE(failed.size(), 2);
        server.editableItems.insert(kPlayItem, QByteArrayLiteral("not json"));
        QVERIFY(client.updateItem(kPlayItem, edit));
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(server.editableItemReads.size(), 3);
        QVERIFY(server.itemUpdates.isEmpty());
        QCOMPARE(updated.size(), 0);
        // The lock is released after each failure: a good read goes on to the post
        server.editableItems.insert(kPlayItem, editableItem(kPlayItem));
        QVERIFY(client.updateItem(kPlayItem, edit));
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(server.itemUpdates.size(), 1);
    }

    void remoteSearchTreatsNoContentAsNoMatches()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        server.remoteSearchStatus = 204;
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::remoteSearchFailed);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(1).toList().size(), 0);
        QCOMPARE(failed.size(), 0);
    }

    void remoteSearchSkipsEntriesThatAreNotObjects()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QByteArray entries =
            server.remoteSearchResults.mid(1, server.remoteSearchResults.size() - 2);
        server.remoteSearchResults = QByteArrayLiteral("[null,") + entries + QByteArrayLiteral("]");
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(finished.constFirst().at(1).toList().size(), 1);
    }

    // A result name with a bidirectional override or a line break is dropped, so is a provider name with one, and a name past 512 characters
    void remoteSearchDropsTextThatWouldShowReordered()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const auto entry = [](const QString &name, const QString &provider, const QString &id) {
            return QJsonObject{
                {QStringLiteral("Name"), name},
                {QStringLiteral("SearchProviderName"), provider},
                {QStringLiteral("ProviderIds"), QJsonObject{{QStringLiteral("Tmdb"), id}}}};
        };
        const QString reversed = QStringLiteral("Good") + QChar(0x202E) + QStringLiteral("daB");
        server.remoteSearchResults =
            QJsonDocument(
                QJsonArray{entry(reversed, QStringLiteral("TMDB"), QStringLiteral("1")),
                           entry(QStringLiteral("Two\nLines"), QStringLiteral("TMDB"),
                                 QStringLiteral("2")),
                           entry(QString(513, QLatin1Char('a')), QStringLiteral("TMDB"),
                                 QStringLiteral("3")),
                           entry(QStringLiteral(" Kept "),
                                 QStringLiteral("TM") + QChar(0x202E) + QStringLiteral("DB"),
                                 QStringLiteral("4"))})
                .toJson(QJsonDocument::Compact);
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE(finished.size(), 1);
        const QVariantList results = finished.constFirst().at(1).toList();
        QCOMPARE(results.size(), 1);
        QCOMPARE(results.constFirst().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Kept"));
        QVERIFY(
            results.constFirst().toMap().value(QStringLiteral("provider")).toString().isEmpty());
    }

    // A result name keeps the format characters scripts need (joiners, direction marks, the soft hyphen) as the provider sent them, and the row of a name with one that reorders or hides text is dropped, those past the Basic Multilingual Plane (tag characters, the musical beam controls) and the four Hangul fillers included; applying a result sends the provider's name back as it is
    void remoteSearchKeepsTheCharactersScriptsNeedAndDropsTheOthers()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString persian = QStringLiteral("می") + codePoint(0x200c) + QStringLiteral("خواهم");
        const QString family = codePoint(0x1f468) + codePoint(0x200d) + codePoint(0x1f469);
        const QString hebrew = QStringLiteral("שלום") + codePoint(0x200f) + QStringLiteral("!");
        const QString marked = QStringLiteral("ab") + codePoint(0x200e) + QStringLiteral("cd");
        const QString soft = QStringLiteral("co") + codePoint(0x00ad) + QStringLiteral("operate");
        const QStringList kept{persian, family, hebrew, marked, soft};
        const QList<char32_t> refused{0x202a, 0x202b,  0x202c,  0x202d,  0x202e,  0x2066,
                                      0x2067, 0x2068,  0x2069,  0x200b,  0x2060,  0xfeff,
                                      0x061c, 0xe0001, 0xe0020, 0xe007f, 0x1d173, 0x1d17a,
                                      0x115f, 0x1160,  0x3164,  0xffa0};
        QJsonArray entries;
        int id = 0;
        const auto add = [&entries, &id](const QString &name) {
            entries.append(
                QJsonObject{{QStringLiteral("Name"), name},
                            {QStringLiteral("ProviderIds"),
                             QJsonObject{{QStringLiteral("Tmdb"), QString::number(++id)}}}});
        };
        for (const QString &name : kept)
            add(name);
        for (const char32_t cp : refused)
            add(QStringLiteral("Bad") + codePoint(cp) + QStringLiteral("name"));
        server.remoteSearchResults = QJsonDocument(entries).toJson(QJsonDocument::Compact);
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("x"), 0));
        QTRY_COMPARE(finished.size(), 1);
        const QVariantList results = finished.constFirst().at(1).toList();
        QStringList names;
        for (const QVariant &result : results)
            names.append(result.toMap().value(QStringLiteral("name")).toString());
        QCOMPARE(names, kept);
        // The result goes back as the provider sent it
        QSignalSpy applied(&client, &Kinefin::JellyfinClient::remoteSearchApplied);
        QVERIFY(client.applyRemoteSearch(kPlayItem, results.constFirst().toMap()));
        QTRY_COMPARE(applied.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(server.remoteSearchApplies.constFirst())
                     .object()
                     .value(QStringLiteral("Name"))
                     .toString(),
                 persian);
    }

    void providerArtworkUrlsAreNarrowlyAllowed()
    {
        const QList<QUrl> allowed = {
            QUrl(QStringLiteral("https://image.tmdb.org/t/p/w300/x.jpg")),
            QUrl(QStringLiteral("https://artwork.thetvdb.com/x.jpg")),
            QUrl(QStringLiteral("https://img.omdbapi.com/?apikey=x&i=tt1")),
            QUrl(QStringLiteral("https://assets.fanart.tv/x.jpg")),
            QUrl(QStringLiteral("https://coverartarchive.org/x.jpg")),
        };
        for (const QUrl &url : allowed)
            QVERIFY2(Kinefin::JellyfinClient::isProviderImageUrl(url), qPrintable(url.toString()));
        const QList<QUrl> refused = {
            QUrl(QStringLiteral("http://image.tmdb.org/x.jpg")),
            QUrl(QStringLiteral("https://evil.invalid/x.jpg")),
            QUrl(QStringLiteral("https://image.tmdb.org.evil.invalid/x.jpg")),
            QUrl(QStringLiteral("https://user:pass@image.tmdb.org/x.jpg")),
            QUrl(QStringLiteral("https://image.tmdb.org:8443/x.jpg")),
            QUrl(QStringLiteral("https://image.tmdb.org/x.jpg#frag")),
        };
        for (const QUrl &url : refused)
            QVERIFY2(!Kinefin::JellyfinClient::isProviderImageUrl(url), qPrintable(url.toString()));
    }

    void remoteSearchKeepsOnlyProviderArtwork()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        server.remoteSearchResults = QByteArrayLiteral(
            "[{\"Name\":\"Good\",\"ProductionYear\":2012,\"SearchProviderName\":\"TMDB\","
            "\"ProviderIds\":{\"Tmdb\":\"1\"},"
            "\"ImageUrl\":\"https://image.tmdb.org/t/p/w300/x.jpg\"},"
            "{\"Name\":\"Bad\",\"ProductionYear\":2012,\"SearchProviderName\":\"TMDB\","
            "\"ProviderIds\":{\"Tmdb\":\"2\"},"
            "\"ImageUrl\":\"https://evil.invalid/x.jpg\"}]");
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE(finished.size(), 1);
        const QVariantList results = finished.constFirst().at(1).toList();
        QCOMPARE(results.size(), 2);
        QVERIFY(results.at(0).toMap().value(QStringLiteral("imageUrl")).toUrl().isValid());
        QCOMPARE(results.at(0).toMap().value(QStringLiteral("imageUrl")).toUrl().host(),
                 QStringLiteral("image.tmdb.org"));
        QVERIFY(!results.at(1).toMap().value(QStringLiteral("imageUrl")).toUrl().isValid());
    }

    void remoteSearchPostsToTheRouteOfTheType_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<bool>("sendsYear");
        QTest::newRow("movie") << QStringLiteral("Movie") << true;
        QTest::newRow("series") << QStringLiteral("Series") << true;
        QTest::newRow("collection") << QStringLiteral("BoxSet") << false;
        QTest::newRow("person") << QStringLiteral("Person") << false;
    }

    // Each kind of item has its own route, and only a movie or a series is searched by year
    void remoteSearchPostsToTheRouteOfTheType()
    {
        QFETCH(QString, type);
        QFETCH(bool, sendsYear);
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(kPlayItem, type, QStringLiteral("Arcturus"), 2012));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(server.remoteSearchRoutes,
                 QList<QByteArray>{"/jellyfin/Items/RemoteSearch/" + type.toLatin1()});
        const QJsonObject body =
            QJsonDocument::fromJson(server.remoteSearchBodies.constLast()).object();
        const QJsonObject info = body.value(QStringLiteral("SearchInfo")).toObject();
        QCOMPARE(info.value(QStringLiteral("Name")).toString(), QStringLiteral("Arcturus"));
        QCOMPARE(info.contains(QStringLiteral("Year")), sendsYear);
        QVERIFY(!info.contains(QStringLiteral("ProviderIds")));
        QCOMPARE(body.value(QStringLiteral("ItemId")).toString(), kPlayItem);
    }

    // An episode, a season or no type at all has no search, and nothing reaches the server
    void remoteSearchRefusesAnotherType()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        for (const QString &type : {QStringLiteral("Episode"), QStringLiteral("Season"),
                                    QStringLiteral("Video"), QString()})
            QVERIFY2(!client.remoteSearch(kPlayItem, type, QStringLiteral("Arcturus"), 2012),
                     qPrintable(type));
        QTest::qWait(100);
        QVERIFY(server.remoteSearchRoutes.isEmpty());
    }

    // The ids typed for the providers go into SearchInfo as they are, next to the name
    void remoteSearchSendsTheProviderIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(
            kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"), 2012,
            QVariantMap{{QStringLiteral("Imdb"), QStringLiteral("tt0123456")}}));
        QTRY_COMPARE(finished.size(), 1);
        const QJsonObject info = QJsonDocument::fromJson(server.remoteSearchBodies.constLast())
                                     .object()
                                     .value(QStringLiteral("SearchInfo"))
                                     .toObject();
        QCOMPARE(info.value(QStringLiteral("ProviderIds")).toObject(),
                 (QJsonObject{{QStringLiteral("Imdb"), QStringLiteral("tt0123456")}}));
        QCOMPARE(info.value(QStringLiteral("Name")).toString(), QStringLiteral("Arcturus"));
    }

    // A search by provider id needs no name, and then sends none; with neither there is no search
    void remoteSearchWithAnIdNeedsNoName()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(!client.remoteSearch(kPlayItem, QStringLiteral("Person"), QStringLiteral("  "), 0));
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Person"), QStringLiteral("  "), 0,
                                    QVariantMap{{QStringLiteral("Tmdb"), QStringLiteral("31")}}));
        QTRY_COMPARE(finished.size(), 1);
        QCOMPARE(server.remoteSearchBodies.size(), 1);
        const QJsonObject info = QJsonDocument::fromJson(server.remoteSearchBodies.constLast())
                                     .object()
                                     .value(QStringLiteral("SearchInfo"))
                                     .toObject();
        QVERIFY(!info.contains(QStringLiteral("Name")));
        QCOMPARE(info.value(QStringLiteral("ProviderIds")).toObject().value(QStringLiteral("Tmdb")),
                 QJsonValue(QStringLiteral("31")));
    }

    // A provider key the server could not have sent, an empty or overlong id and too many ids are refused without a request
    void remoteSearchRefusesBadProviderIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVariantMap many;
        for (int i = 0; i < 9; ++i)
            many.insert(QStringLiteral("P%1").arg(i), QStringLiteral("1"));
        const QList<QVariantMap> refused{
            QVariantMap{{QStringLiteral("x y"), QStringLiteral("1")}},
            QVariantMap{{QStringLiteral("Imdb"), QString(129, QLatin1Char('1'))}},
            QVariantMap{{QStringLiteral("Imdb"), QString()}},
            many,
        };
        for (const QVariantMap &ids : refused)
            QVERIFY(!client.remoteSearch(kPlayItem, QStringLiteral("Movie"),
                                         QStringLiteral("Arcturus"), 2012, ids));
        QTest::qWait(100);
        QVERIFY(server.remoteSearchRoutes.isEmpty());
        // At the limits the search goes out
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QVERIFY(client.remoteSearch(
            kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"), 2012,
            QVariantMap{{QStringLiteral("Imdb"), QString(128, QLatin1Char('1'))}}));
        QTRY_COMPARE(finished.size(), 1);
    }

    // The ratings keep the server's order without duplicates, and a name that is empty, too long or not one line is dropped; the providers need a valid key once each, and a kind outside the video ones reads as none
    void parsesTheMetadataEditorOptions()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::metadataEditorReady);
        QVERIFY(!client.fetchMetadataEditor(QStringLiteral("bad/id")));
        QVERIFY(client.fetchMetadataEditor(kPlayItem));
        // One read per item in flight
        QVERIFY(!client.fetchMetadataEditor(kPlayItem));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(server.metadataEditorRequests,
                 QList<QByteArray>{"/jellyfin/Items/" + kPlayItem.toLatin1() + "/MetadataEditor"});
        QCOMPARE(ready.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(ready.constFirst().at(1).toStringList(),
                 (QStringList{QStringLiteral("G"), QStringLiteral("PG"), QStringLiteral("R"),
                              QStringLiteral("NC-17")}));
        const QVariantList providers = ready.constFirst().at(2).toList();
        QCOMPARE(providers.size(), 4);
        const auto provider = [&providers](int index, const char *field) {
            return providers.at(index).toMap().value(QString::fromLatin1(field)).toString();
        };
        QCOMPARE(provider(0, "key"), QStringLiteral("Tmdb"));
        QCOMPARE(provider(0, "name"), QStringLiteral("TheMovieDb"));
        QCOMPARE(provider(0, "type"), QStringLiteral("Movie"));
        QCOMPARE(provider(1, "key"), QStringLiteral("Imdb"));
        QCOMPARE(provider(1, "type"), QString());
        QCOMPARE(provider(2, "key"), QStringLiteral("TmdbCollection"));
        QCOMPARE(provider(2, "type"), QStringLiteral("BoxSet"));
        QCOMPARE(provider(3, "key"), QStringLiteral("MusicBrainzAlbum"));
        QCOMPARE(provider(3, "type"), QString());
        // The caps hold on a long list
        QJsonArray ratings;
        QJsonArray infos;
        for (int i = 0; i < Kinefin::MaxRatingOptions + 10; ++i) {
            ratings.append(QJsonObject{{QStringLiteral("Name"), QStringLiteral("R%1").arg(i)}});
            infos.append(QJsonObject{{QStringLiteral("Name"), QStringLiteral("P%1").arg(i)},
                                     {QStringLiteral("Key"), QStringLiteral("P%1").arg(i)}});
        }
        server.metadataEditorBody =
            QJsonDocument(QJsonObject{{QStringLiteral("ParentalRatingOptions"), ratings},
                                      {QStringLiteral("ExternalIdInfos"), infos}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchMetadataEditor(kPlayItem));
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(ready.constLast().at(1).toStringList().size(), Kinefin::MaxRatingOptions);
        QCOMPARE(ready.constLast().at(2).toList().size(), Kinefin::MaxProviderOptions);
    }

    void metadataEditorIsNotRequestedWithoutAdministrator()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.isAdministrator());
        QVERIFY(!client.fetchMetadataEditor(kPlayItem));
        QTest::qWait(100);
        QVERIFY(server.metadataEditorRequests.isEmpty());
    }

    // A refusal, a server error and a reply that is no object fail; a 401 ends the session instead
    void aFailedMetadataEditorReadFails()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::metadataEditorReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::metadataEditorFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        for (const int status : {403, 500}) {
            server.metadataEditorStatus = status;
            QVERIFY(client.fetchMetadataEditor(kPlayItem));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).toString(), kPlayItem);
            QCOMPARE(failed.takeFirst().at(1).toInt(), status);
        }
        server.metadataEditorStatus = 200;
        server.metadataEditorBody = QByteArrayLiteral("[]");
        QVERIFY(client.fetchMetadataEditor(kPlayItem));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.takeFirst().at(1).toInt(), 200);
        QCOMPARE(ready.size(), 0);
        QVERIFY(client.isAuthenticated());
        server.metadataEditorStatus = 401;
        QVERIFY(client.fetchMetadataEditor(kPlayItem));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(failed.size(), 0);
        QCOMPARE(ready.size(), 0);
    }

    // Split Versions deletes the item's alternate sources, one version write at a time; a refusal carries its status and a 401 ends the session
    void splitVersionsDeletesTheAlternateSources()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy split(&client, &Kinefin::JellyfinClient::versionsSplit);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::versionsSplitFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(!client.splitVersions(QStringLiteral("bad/id")));
        QVERIFY(client.splitVersions(kPlayItem));
        QVERIFY(!client.splitVersions(kPlayVersion));
        QTRY_COMPARE(split.size(), 1);
        QCOMPARE(split.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(server.versionWrites,
                 QList<QByteArray>{"DELETE /jellyfin/Videos/" + kPlayItem.toLatin1()
                                   + "/AlternateSources"});
        server.versionWriteStatus = 403;
        QVERIFY(client.splitVersions(kPlayItem));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(failed.constFirst().at(1).toInt(), 403);
        QVERIFY(client.isAuthenticated());
        server.versionWriteStatus = 401;
        QVERIFY(client.splitVersions(kPlayItem));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(split.size(), 1);
    }

    // Group Versions posts 2 to 8 ids in one comma-separated query, shares the one version write with Split Versions, and refuses a list it could not send whole
    void mergeVersionsPostsTheIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy merged(&client, &Kinefin::JellyfinClient::versionsMerged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::versionsMergeFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QStringList nine;
        for (int i = 0; i < Kinefin::MaxMergeVersions + 1; ++i)
            nine << QString::number(i + 1).rightJustified(32, QLatin1Char('0'));
        const QString dashed = QStringLiteral("c7dd3b1a-c7dd-3b1a-9d42-f2ab74f8a1b9");
        const QList<QStringList> refused{
            QStringList{kPlayItem},
            nine,
            QStringList{kPlayItem, dashed},
            QStringList{kPlayItem, QStringLiteral("bad/id")},
            QStringList{},
        };
        for (const QStringList &ids : refused)
            QVERIFY2(!client.mergeVersions(ids), qPrintable(ids.join(QLatin1Char(','))));
        const QStringList pair{kPlayItem, kPlayVersion};
        QVERIFY(client.mergeVersions(pair));
        // One version write at a time, a split included
        QVERIFY(!client.splitVersions(kPlayItem));
        QVERIFY(!client.mergeVersions(nine.mid(0, 2)));
        QTRY_COMPARE(merged.size(), 1);
        QCOMPARE(merged.constFirst().at(0).toStringList(), pair);
        QCOMPARE(server.versionWrites.size(), 1);
        QVERIFY(
            server.versionWrites.constFirst().startsWith("POST /jellyfin/Videos/MergeVersions?"));
        const QUrl route(QString::fromLatin1(server.versionWrites.constFirst().mid(5)));
        QCOMPARE(QUrlQuery(route).queryItemValue(QStringLiteral("ids")),
                 pair.join(QLatin1Char(',')));
        // At the limit the call goes out; the server's 400 (fewer than two videos) is a failure with its status
        server.versionWriteStatus = 400;
        QVERIFY(client.mergeVersions(nine.mid(0, Kinefin::MaxMergeVersions)));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toStringList().size(), Kinefin::MaxMergeVersions);
        QCOMPARE(failed.constFirst().at(1).toInt(), 400);
        server.versionWriteStatus = 401;
        QVERIFY(client.mergeVersions(pair));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(merged.size(), 1);
        QVERIFY(!client.mergeVersions(pair));
    }

    void mergeVersionsNeedsAnAdministrator()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.mergeVersions(QStringList{kPlayItem, kPlayVersion}));
        QTest::qWait(100);
        QVERIFY(server.versionWrites.isEmpty());
    }

    void splitVersionsNeedsAnAdministrator()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.splitVersions(kPlayItem));
        QTest::qWait(100);
        QVERIFY(server.versionWrites.isEmpty());
    }

    void remoteImageProvidersAreValidated()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImageProvidersReady);
        QVERIFY(!client.fetchRemoteImageProviders(QStringLiteral("bad/id"), 91000));
        QVERIFY(client.fetchRemoteImageProviders(kPlayItem, 91000));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(ready.constFirst().at(2).toInt(), 91000);
        QCOMPARE(server.remoteImageProviderRoutes.size(), 1);
        QCOMPARE(server.remoteImageProviderRoutes.constFirst(),
                 "/jellyfin/Items/" + kPlayItem.toLatin1() + "/RemoteImages/Providers");
        // The nameless provider is dropped, and so is an image type that is repeated or unknown
        const QVariantList providers = ready.constFirst().at(1).toList();
        QCOMPARE(providers.size(), 2);
        QCOMPARE(providers.at(0).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("TheMovieDb"));
        QCOMPARE(providers.at(0).toMap().value(QStringLiteral("supportedImages")).toStringList(),
                 (QStringList{QStringLiteral("Primary"), QStringLiteral("Backdrop"),
                              QStringLiteral("Logo")}));
        QCOMPARE(providers.at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Fanart"));

        QJsonArray many;
        for (int i = 0; i < Kinefin::MaxRemoteImageProviders + 8; ++i)
            many.append(QJsonObject{{QStringLiteral("Name"), QStringLiteral("Provider %1").arg(i)},
                                    {QStringLiteral("SupportedImages"), QJsonArray()}});
        many.append(QJsonObject{{QStringLiteral("Name"), QString(129, QLatin1Char('x'))}});
        server.remoteImageProvidersBody = QJsonDocument(many).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchRemoteImageProviders(kPlayItem, 91000));
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(ready.constLast().at(1).toList().size(), Kinefin::MaxRemoteImageProviders);
    }

    void remoteImagesKeepOnlyProviderThumbnails()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91001));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(ready.constFirst().at(1).toString(), QStringLiteral("Primary"));
        QCOMPARE(ready.constFirst().at(2).toInt(), 0);
        QCOMPARE(ready.constFirst().at(4).toInt(), 57);
        QCOMPARE(ready.constFirst().at(5).toStringList(),
                 (QStringList{QStringLiteral("TheMovieDb"), QStringLiteral("TheTVDB"),
                              QStringLiteral("Fanart")}));
        QCOMPARE(ready.constFirst().at(6).toInt(), 91001);
        // The entry without a URL and the one that is no object are dropped
        const QVariantList images = ready.constFirst().at(3).toList();
        QCOMPARE(images.size(), 5);
        const auto thumbnail = [&images](int row) {
            return images.at(row).toMap().value(QStringLiteral("thumbnailUrl")).toString();
        };
        QCOMPARE(thumbnail(0), QStringLiteral("https://image.tmdb.org/t/p/w154/poster-a.jpg"));
        // Not https, and a host that is no provider
        QVERIFY(thumbnail(1).isEmpty());
        QVERIFY(thumbnail(2).isEmpty());
        QCOMPARE(
            thumbnail(3),
            QStringLiteral("https://assets.fanart.tv/preview/movies/603/movieposter/poster-d.jpg"));
        // No thumbnail of its own: the image itself stands in, as it is on a provider domain
        QCOMPARE(thumbnail(4), QStringLiteral("https://image.tmdb.org/t/p/original/poster-e.jpg"));
        for (int row = 0; row < images.size(); ++row) {
            if (!thumbnail(row).isEmpty())
                QVERIFY2(Kinefin::JellyfinClient::isProviderImageUrl(QUrl(thumbnail(row))),
                         qPrintable(thumbnail(row)));
        }
    }

    void remoteImageFieldsAreBounded()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QVERIFY(
            client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, true, 91002));
        QTRY_COMPARE(ready.size(), 1);
        const QVariantList images = ready.constFirst().at(3).toList();
        QCOMPARE(images.size(), 5);
        const QVariantMap first = images.at(0).toMap();
        QCOMPARE(first.keys(), (QStringList{QStringLiteral("height"), QStringLiteral("language"),
                                            QStringLiteral("offerId"), QStringLiteral("provider"),
                                            QStringLiteral("rating"), QStringLiteral("ratingType"),
                                            QStringLiteral("thumbnailUrl"),
                                            QStringLiteral("voteCount"), QStringLiteral("width")}));
        QCOMPARE(first.value(QStringLiteral("provider")).toString(), QStringLiteral("TheMovieDb"));
        QCOMPARE(first.value(QStringLiteral("width")).toInt(), 2000);
        QCOMPARE(first.value(QStringLiteral("height")).toInt(), 3000);
        QCOMPARE(first.value(QStringLiteral("language")).toString(), QStringLiteral("en"));
        QCOMPARE(first.value(QStringLiteral("rating")).toDouble(), 5.4);
        QCOMPARE(first.value(QStringLiteral("voteCount")).toInt(), 12);
        QCOMPARE(first.value(QStringLiteral("ratingType")).toString(), QStringLiteral("Score"));
        const QVariantMap likes = images.at(2).toMap();
        QCOMPARE(likes.value(QStringLiteral("language")).toString(), QStringLiteral("pt-BR"));
        QCOMPARE(likes.value(QStringLiteral("ratingType")).toString(), QStringLiteral("Likes"));
        // No rating type, no language
        const QVariantMap plain = images.at(3).toMap();
        QVERIFY(plain.value(QStringLiteral("ratingType")).toString().isEmpty());
        QVERIFY(plain.value(QStringLiteral("language")).toString().isEmpty());
        // A provider name over the cap, a language with other characters, a rating past 10, a negative count, an unknown rating type and a size past 65535
        const QVariantMap odd = images.at(4).toMap();
        QVERIFY(odd.value(QStringLiteral("provider")).toString().isEmpty());
        QVERIFY(odd.value(QStringLiteral("language")).toString().isEmpty());
        QCOMPARE(odd.value(QStringLiteral("rating")).toDouble(), 10.0);
        QCOMPARE(odd.value(QStringLiteral("voteCount")).toInt(), 0);
        QVERIFY(odd.value(QStringLiteral("ratingType")).toString().isEmpty());
        QCOMPARE(odd.value(QStringLiteral("width")).toInt(), 65535);
        QCOMPARE(odd.value(QStringLiteral("height")).toInt(), 0);
        QSet<quint32> offers;
        for (const QVariant &image : images)
            offers.insert(image.toMap().value(QStringLiteral("offerId")).toUInt());
        QCOMPARE(offers.size(), images.size());
        QVERIFY(!offers.contains(0));
    }

    void aCountOfLikesIsNotAScore()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        const auto image = [](const QString &ratingType, double rating) {
            return QJsonObject{
                {QStringLiteral("ProviderName"), QStringLiteral("Fanart")},
                {QStringLiteral("Url"), QStringLiteral("https://assets.fanart.tv/fanart/a.jpg")},
                {QStringLiteral("RatingType"), ratingType},
                {QStringLiteral("CommunityRating"), rating}};
        };
        server.remoteImagesBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Images"),
                                       QJsonArray{image(QStringLiteral("Likes"), 57.9),
                                                  image(QStringLiteral("Likes"), 5e9),
                                                  image(QStringLiteral("Score"), 57.9)}},
                                      {QStringLiteral("TotalRecordCount"), 3}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91030));
        QTRY_COMPARE(ready.size(), 1);
        const QVariantList images = ready.constFirst().at(3).toList();
        QCOMPARE(images.size(), 3);
        const auto rating = [&images](int row) {
            return images.at(row).toMap().value(QStringLiteral("rating")).toDouble();
        };
        // A whole count of likes, held to a bound; a score stays within 10
        QCOMPARE(rating(0), 57.0);
        QCOMPARE(rating(1), 1e6);
        QCOMPARE(rating(2), 10.0);
    }

    void remoteImagesHandNoUrlToTheCaller()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91003));
        QTRY_COMPARE(ready.size(), 1);
        const QStringList urls = remoteImageFixtureUrls();
        const QVariantList images = ready.constFirst().at(3).toList();
        // The first four entries have a thumbnail of their own: their full-size file is named nowhere
        for (int row = 0; row < 4; ++row) {
            const QVariantMap image = images.at(row).toMap();
            QVERIFY(!image.contains(QStringLiteral("url")));
            QVERIFY(!image.contains(QStringLiteral("imageUrl")));
            const QString path = QUrl(urls.at(row)).path();
            for (const QVariant &value : image)
                QVERIFY2(!value.toString().contains(path), qPrintable(value.toString()));
        }
    }

    void remoteImageFetchesCarryTheirQuery()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        const QByteArray path = "/jellyfin/Items/" + kPlayItem.toLatin1() + "/RemoteImages?";
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Backdrop"), 30, 100,
                                         QStringLiteral("The+Movie&Db"), true, 91004));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(2).toInt(), 30);
        // The page is cut to MaxRemoteImagesPerPage and the provider name is percent-encoded in full
        QByteArray expected =
            path + "type=Backdrop&startIndex=30&limit=30&includeAllLanguages=true";
        expected += "&providerName=The%2BMovie%26Db";
        QCOMPARE(server.remoteImageRoutes.constFirst(), expected);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 12, {}, false,
                                         91004));
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(server.remoteImageRoutes.constLast(),
                 path + "type=Primary&startIndex=0&limit=12&includeAllLanguages=false");

        // Refused without a request: an id that is none, a type that is none, a negative start, no page, a provider name past the cap
        const QString primary = QStringLiteral("Primary");
        const QString tooLong(Kinefin::MaxRemoteImageNameChars + 1, QLatin1Char('x'));
        QVERIFY(
            !client.fetchRemoteImages(QStringLiteral("bad/id"), primary, 0, 30, {}, false, 91004));
        QVERIFY(!client.fetchRemoteImages(kPlayItem, QStringLiteral("NotAType"), 0, 30, {}, false,
                                          91004));
        QVERIFY(!client.fetchRemoteImages(kPlayItem, primary, -1, 30, {}, false, 91004));
        QVERIFY(!client.fetchRemoteImages(kPlayItem, primary, 0, 0, {}, false, 91004));
        QVERIFY(!client.fetchRemoteImages(kPlayItem, primary, 0, 30, tooLong, false, 91004));
        QTest::qWait(100);
        QCOMPARE(server.remoteImageRoutes.size(), 2);
    }

    void remoteImageRepliesAreCapped()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::listingFailed);
        QJsonObject reply = QJsonDocument::fromJson(remoteImagesBodyOf(45, 45)).object();
        QJsonArray names;
        for (int i = 0; i < Kinefin::MaxRemoteImageProviders + 8; ++i)
            names.append(QStringLiteral("Provider %1").arg(i));
        reply.insert(QStringLiteral("Providers"), names);
        server.remoteImagesBody = QJsonDocument(reply).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91005));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(3).toList().size(), Kinefin::MaxRemoteImagesPerPage);
        QCOMPARE(ready.constFirst().at(4).toInt(), 45);
        QCOMPARE(ready.constFirst().at(5).toStringList().size(), Kinefin::MaxRemoteImageProviders);

        // A total below the entries received, no list of images, no total, and a refusal of the server
        const QList<QByteArray> unusable{remoteImagesBodyOf(5, 2), "{\"TotalRecordCount\":0}",
                                         "{\"Images\":[]}", "[]"};
        for (const QByteArray &body : unusable) {
            server.remoteImagesBody = body;
            const int expected = failed.size() + 1;
            QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                             91005));
            QTRY_COMPARE(failed.size(), expected);
            QCOMPARE(failed.constLast().at(0).toString(), QStringLiteral("RemoteImages"));
            QCOMPARE(failed.constLast().at(3).toInt(), 91005);
        }
        server.remoteImagesBody.clear();
        server.remoteImagesStatus = 500;
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91005));
        QTRY_COMPARE(failed.size(), 5);
        QCOMPARE(failed.constLast().at(1).toInt(), 500);
        QCOMPARE(ready.size(), 1);
    }

    void downloadSendsOnlyAnOfferedUrl()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy offered(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemImageUpdated);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91006));
        QTRY_COMPARE(offered.size(), 1);
        // The entry whose URL carries a '&', a '+' and a percent sequence
        const quint32 offer = offerOf(offered.constFirst(), 3);
        const QString url = remoteImageFixtureUrls().at(3);

        // Refused without a request: an offer never made, one made for another item or type, and input that is none
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), 0));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer + 1000));
        QVERIFY(!client.downloadRemoteImage(kItemA, QStringLiteral("Primary"), offer));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Backdrop"), offer));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("NotAType"), offer));
        QVERIFY(!client.downloadRemoteImage(QStringLiteral("bad/id"), QStringLiteral("Primary"),
                                            offer));
        QTest::qWait(100);
        QVERIFY(server.remoteImageDownloads.isEmpty());

        QVERIFY(client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        // One write per item and type in flight
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(updated.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(updated.constFirst().at(1).toString(), QStringLiteral("Primary"));
        QCOMPARE(updated.constFirst().at(2).toInt(), -1);
        // The wire value is the offered URL percent-encoded in full, and no provider name rides along
        QCOMPARE(server.remoteImageDownloads.size(), 1);
        const QByteArray route = server.remoteImageDownloads.constFirst();
        QCOMPARE(route, remoteImageDownloadRoute(kPlayItem, QStringLiteral("Primary"), url));
        QVERIFY(route.endsWith("%26b%3Dx%2By%2520z"));
        QVERIFY(!route.contains("providerName"));
        QCOMPARE(FakeJellyfin::capturedListingQuery(route).queryItemValue(
                     QStringLiteral("imageUrl"), QUrl::FullyDecoded),
                 url);

        // The offer outlives a download, and the id may be spelled with dashes
        const QString dashed = QStringLiteral("c7dd3b1a-c7dd-3b1a-9d42-f2ab74f8a1b9");
        QVERIFY(client.downloadRemoteImage(dashed, QStringLiteral("Primary"), offer));
        QTRY_COMPARE(updated.size(), 2);
        QCOMPARE(server.remoteImageDownloads.size(), 2);

        // A session that ended takes its offers along, and the ids of the next one are new
        client.forgetSession();
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        QVERIFY(login(client, server));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91006));
        QTRY_COMPARE(offered.size(), 2);
        const quint32 next = offerOf(offered.constLast(), 3);
        QVERIFY(next != offer);
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        client.disconnectFromServer();
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), next));
        QTest::qWait(100);
        QCOMPARE(server.remoteImageDownloads.size(), 2);
    }

    void remoteImageOffersAreBounded()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        server.remoteImagesBody = remoteImagesBodyOf(Kinefin::MaxRemoteImagesPerPage, 1000);
        // 34 pages of 30 images: 1020 offers, of which the oldest 20 are dropped
        for (int page = 1; page <= 34; ++page) {
            QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                             91007));
            QTRY_COMPARE(ready.size(), page);
        }
        const auto offerAt = [&ready](int page, int row) { return offerOf(ready.at(page), row); };
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offerAt(0, 0)));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offerAt(0, 19)));
        QVERIFY(client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offerAt(0, 20)));
        QTRY_COMPARE(server.remoteImageDownloads.size(), 1);
    }

    void imageWritesNeedAnAdministrator()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.isAdministrator());
        QSignalSpy offered(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91008));
        QTRY_COMPARE(offered.size(), 1);
        const quint32 offer = offerOf(offered.constFirst(), 0);
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        QVERIFY(!client.deleteImage(kPlayItem, QStringLiteral("Primary"), -1));
        QTest::qWait(100);
        QVERIFY(server.remoteImageDownloads.isEmpty());
        QVERIFY(server.imageDeletes.isEmpty());
    }

    void downloadMapsStatusErrors()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy offered(&client, &Kinefin::JellyfinClient::remoteImagesReady);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemImageUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::itemImageUpdateFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91009));
        QTRY_COMPARE(offered.size(), 1);
        const quint32 offer = offerOf(offered.constFirst(), 0);
        // The lock of a failed write is released, so the same offer can be tried again
        for (const int status : {403, 500}) {
            server.remoteImageDownloadStatus = status;
            QVERIFY(client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
            QTRY_VERIFY(!failed.isEmpty() && failed.constLast().at(3).toInt() == status);
            QCOMPARE(failed.constLast().at(0).toString(), kPlayItem);
            QCOMPARE(failed.constLast().at(1).toString(), QStringLiteral("Primary"));
            QCOMPARE(failed.constLast().at(2).toInt(), -1);
        }
        QCOMPARE(failed.size(), 2);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(expired.size(), 0);
        QVERIFY(client.isAuthenticated());

        server.remoteImageDownloadStatus = 401;
        QVERIFY(client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(failed.size(), 2);
        // The new session does not know the offers of the expired one
        QVERIFY(login(client, server));
        QVERIFY(!client.downloadRemoteImage(kPlayItem, QStringLiteral("Primary"), offer));
    }

    void releaseListingChannelDropsRemoteImageFamilies()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy images(&client, &JellyfinClient::remoteImagesReady);
        QSignalSpy providers(&client, &JellyfinClient::remoteImageProvidersReady);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        server.holdRemoteImages = true;
        QVERIFY(client.fetchRemoteImageProviders(kPlayItem, 91010));
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91010));
        // Another channel of the same family is not touched
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91011));
        QTRY_COMPARE(server.remoteImageProviderRoutes.size(), 1);
        QTRY_COMPARE(server.remoteImageRoutes.size(), 2);
        client.releaseListingChannel(91010);
        server.holdRemoteImages = false;
        server.releaseHeld();
        // The fake's empty answer to the held request of the other channel is reported as its failure, and only that
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("RemoteImages"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 91011);
        QTest::qWait(200);
        QCOMPARE(failures.size(), 1);
        QCOMPARE(images.size(), 0);
        QCOMPARE(providers.size(), 0);
        // The released channel is usable again
        QVERIFY(client.fetchRemoteImages(kPlayItem, QStringLiteral("Primary"), 0, 30, {}, false,
                                         91010));
        QTRY_COMPARE(images.size(), 1);
        QVERIFY(client.fetchRemoteImageProviders(kPlayItem, 91010));
        QTRY_COMPARE(providers.size(), 1);
    }

    void itemImagesListOnlyWhatTheEditorCanAddress()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemImagesReady);
        QVERIFY(!client.fetchItemImages(QStringLiteral("bad/id"), 91020));
        QVERIFY(client.fetchItemImages(kPlayItem, 91020));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(ready.constFirst().at(2).toInt(), 91020);
        QCOMPARE(server.itemImageRoutes.size(), 1);
        QCOMPARE(server.itemImageRoutes.constFirst(),
                 "/jellyfin/Items/" + kPlayItem.toLatin1() + "/Images");
        // The chapter image, the unknown type and the backdrop without an index are dropped
        const QVariantList images = ready.constFirst().at(1).toList();
        QCOMPARE(images.size(), 6);
        const auto field = [&images](int row, const char *name) {
            return images.at(row).toMap().value(QString::fromLatin1(name));
        };
        QCOMPARE(field(0, "imageType").toString(), QStringLiteral("Primary"));
        QCOMPARE(field(0, "imageIndex").toInt(), -1);
        QCOMPARE(field(0, "imageTag").toString(),
                 QStringLiteral("aaaa1111aaaa1111aaaa1111aaaa1111"));
        QCOMPARE(field(0, "width").toInt(), 2000);
        QCOMPARE(field(0, "height").toInt(), 3000);
        QCOMPARE(field(0, "size").toLongLong(), 482113LL);
        QCOMPARE(field(2, "imageType").toString(), QStringLiteral("Backdrop"));
        QCOMPARE(field(2, "imageIndex").toInt(), 1);
        QCOMPARE(field(5, "imageType").toString(), QStringLiteral("Box"));
        // The path of the file on the server never reaches the caller
        for (const QVariant &image : images)
            QVERIFY(!image.toMap().contains(QStringLiteral("path")));
    }

    void itemImageEntriesAreValidated()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemImagesReady);
        const QJsonArray odd{
            QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Logo")},
                        {QStringLiteral("ImageTag"), QStringLiteral("not a tag/../")},
                        {QStringLiteral("Width"), -5},
                        {QStringLiteral("Height"), 1e12},
                        {QStringLiteral("Size"), -1}},
            QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Backdrop")},
                        {QStringLiteral("ImageIndex"), Kinefin::MaxImageIndex + 1}},
            QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Backdrop")},
                        {QStringLiteral("ImageIndex"), 1.5}},
            QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Backdrop")},
                        {QStringLiteral("ImageIndex"), QStringLiteral("2")}},
            QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Screenshot")},
                        {QStringLiteral("ImageIndex"), Kinefin::MaxImageIndex}}};
        server.itemImagesBody = QJsonDocument(odd).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchItemImages(kPlayItem, 91021));
        QTRY_COMPARE(ready.size(), 1);
        const QVariantList images = ready.constFirst().at(1).toList();
        QCOMPARE(images.size(), 2);
        const QVariantMap logo = images.at(0).toMap();
        QCOMPARE(logo.value(QStringLiteral("imageTag")).toString(), QString());
        QCOMPARE(logo.value(QStringLiteral("width")).toInt(), 0);
        QCOMPARE(logo.value(QStringLiteral("height")).toInt(), 65535);
        QCOMPARE(logo.value(QStringLiteral("size")).toLongLong(), 0LL);
        QCOMPARE(images.at(1).toMap().value(QStringLiteral("imageType")).toString(),
                 QStringLiteral("Screenshot"));
        QCOMPARE(images.at(1).toMap().value(QStringLiteral("imageIndex")).toInt(),
                 Kinefin::MaxImageIndex);

        // An entry that is no object makes the list malformed: nothing is delivered
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::listingFailed);
        server.itemImagesBody = QByteArrayLiteral("[7]");
        QVERIFY(client.fetchItemImages(kPlayItem, 91021));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(ready.size(), 1);

        // The list is capped
        QJsonArray many;
        for (int i = 0; i < Kinefin::MaxItemImages + 20; ++i)
            many.append(QJsonObject{{QStringLiteral("ImageType"), QStringLiteral("Logo")}});
        server.itemImagesBody = QJsonDocument(many).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchItemImages(kPlayItem, 91021));
        QTRY_COMPARE(ready.size(), 2);
        QCOMPARE(ready.constLast().at(1).toList().size(), Kinefin::MaxItemImages);
    }

    void itemImageFailuresAreListingFailures()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemImagesReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.itemImagesStatus = 500;
        QVERIFY(client.fetchItemImages(kPlayItem, 91022));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), QStringLiteral("ItemImages"));
        QCOMPARE(failed.constFirst().at(1).toInt(), 500);
        QCOMPARE(failed.constFirst().at(3).toInt(), 91022);
        // An object where the list belongs is no list
        server.itemImagesStatus = 200;
        server.itemImagesBody = QByteArrayLiteral("{\"Images\":[]}");
        QVERIFY(client.fetchItemImages(kPlayItem, 91022));
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(ready.size(), 0);
        QVERIFY(client.isAuthenticated());
        server.itemImagesStatus = 401;
        QVERIFY(client.fetchItemImages(kPlayItem, 91022));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(!client.fetchItemImages(kPlayItem, 91022));
    }

    void itemImagesNeedAnAdministrator()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.isAdministrator());
        QVERIFY(!client.fetchItemImages(kPlayItem, 91023));
        QVERIFY(!client.moveImage(kPlayItem, QStringLiteral("Backdrop"), 0, 1));
        QTest::qWait(100);
        QVERIFY(server.itemImageRoutes.isEmpty());
        QVERIFY(server.imageMoves.isEmpty());
    }

    void releaseListingChannelDropsItemImages()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemImagesReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::listingFailed);
        server.holdItemImages = true;
        QVERIFY(client.fetchItemImages(kPlayItem, 91024));
        QTRY_COMPARE(server.itemImageRoutes.size(), 1);
        client.releaseListingChannel(91024);
        server.holdItemImages = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(ready.size(), 0);
        QCOMPARE(failed.size(), 0);
        // The released channel is usable again
        QVERIFY(client.fetchItemImages(kPlayItem, 91024));
        QTRY_COMPARE(ready.size(), 1);
    }

    void movingAnImageSendsBothIndexes()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemImageUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::itemImageUpdateFailed);
        const QString backdrop = QStringLiteral("Backdrop");
        // Refused without a request: a type with one image, equal or out of range indexes, a bad id
        QVERIFY(!client.moveImage(kPlayItem, QStringLiteral("Primary"), 0, 1));
        QVERIFY(!client.moveImage(kPlayItem, backdrop, 1, 1));
        QVERIFY(!client.moveImage(kPlayItem, backdrop, -1, 1));
        QVERIFY(!client.moveImage(kPlayItem, backdrop, 0, -1));
        QVERIFY(!client.moveImage(kPlayItem, backdrop, 0, Kinefin::MaxImageIndex + 1));
        QVERIFY(!client.moveImage(kPlayItem, QStringLiteral("NotAType"), 0, 1));
        QVERIFY(!client.moveImage(QStringLiteral("bad/id"), backdrop, 0, 1));
        QTest::qWait(100);
        QVERIFY(server.imageMoves.isEmpty());

        QVERIFY(client.moveImage(kPlayItem, backdrop, 2, 0));
        // The indexes of the type change under a write: nothing else of it goes while one is in flight
        QVERIFY(!client.moveImage(kPlayItem, backdrop, 1, 0));
        QVERIFY(!client.deleteImage(kPlayItem, backdrop, 2));
        QVERIFY(!client.deleteImage(kPlayItem, backdrop, 0));
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(updated.constFirst().at(0).toString(), kPlayItem);
        QCOMPARE(updated.constFirst().at(1).toString(), backdrop);
        QCOMPARE(updated.constFirst().at(2).toInt(), 0);
        QCOMPARE(server.imageMoves.size(), 1);
        const QByteArray images = "/jellyfin/Items/" + kPlayItem.toLatin1() + "/Images/";
        QCOMPARE(server.imageMoves.constFirst(), images + "Backdrop/2/Index?newIndex=0");
        // The lock is gone with the answer, and a screenshot moves the same way
        QVERIFY(client.moveImage(kPlayItem, QStringLiteral("Screenshot"), 0, 3));
        QTRY_COMPARE(updated.size(), 2);
        QVERIFY(server.imageMoves.constLast().endsWith("/Images/Screenshot/0/Index?newIndex=3"));
        // The dashed spelling of the id is the same item
        QVERIFY(client.moveImage(QStringLiteral("c7dd3b1a-c7dd-3b1a-9d42-f2ab74f8a1b9"), backdrop,
                                 0, 1));
        QVERIFY(!client.moveImage(kPlayItem, backdrop, 5, 6));
        QTRY_COMPARE(updated.size(), 3);

        server.imageWriteStatus = 403;
        QVERIFY(client.moveImage(kPlayItem, backdrop, 4, 1));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toString(), backdrop);
        // A failure names the image that did not move
        QCOMPARE(failed.constFirst().at(2).toInt(), 4);
        QCOMPARE(failed.constFirst().at(3).toInt(), 403);
        QCOMPARE(updated.size(), 3);

        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.imageWriteStatus = 401;
        QVERIFY(client.moveImage(kPlayItem, backdrop, 1, 0));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failed.size(), 1);
    }

    void backdropsAreAddedByAppendingAndDeletedByIndex()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTemporaryDir dir;
        const QString image = dir.filePath(QStringLiteral("backdrop.png"));
        QFile imageFile(image);
        QVERIFY(imageFile.open(QIODevice::WriteOnly));
        imageFile.write(QByteArray::fromHex("89504e470d0a1a0a00000000"));
        imageFile.close();
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemImageUpdated);
        const QUrl file = QUrl::fromLocalFile(image);
        const QString backdrop = QStringLiteral("Backdrop");
        // Without an index the server adds the image after the others, as the web client's upload does
        QVERIFY(client.uploadImage(kPlayItem, backdrop, -1, file));
        QTRY_COMPARE(updated.size(), 1);
        const QByteArray images = "/jellyfin/Items/" + kPlayItem.toLatin1() + "/Images/";
        QVERIFY(server.imageUploads.constLast().startsWith(QByteArray(images + "Backdrop|")));
        QVERIFY(client.uploadImage(kPlayItem, backdrop, 12, file));
        QTRY_COMPARE(updated.size(), 2);
        QVERIFY(server.imageUploads.constLast().contains("/Images/Backdrop/12|"));
        // Only an upload may append: a delete names its image, a type with one image takes no index, an index is capped
        QVERIFY(!client.deleteImage(kPlayItem, backdrop, -1));
        QVERIFY(!client.uploadImage(kPlayItem, QStringLiteral("Logo"), 0, file));
        QVERIFY(!client.uploadImage(kPlayItem, backdrop, Kinefin::MaxImageIndex + 1, file));
        QVERIFY(client.deleteImage(kPlayItem, QStringLiteral("Screenshot"), 3));
        QTRY_COMPARE(updated.size(), 3);
        QVERIFY(server.imageDeletes.constLast().endsWith("/Images/Screenshot/3"));
        QVERIFY(client.deleteImage(kPlayItem, QStringLiteral("Box"), -1));
        QTRY_COMPARE(updated.size(), 4);
        QVERIFY(server.imageDeletes.constLast().endsWith("/Images/Box"));
    }

    // 12.4 reads the body of an image POST as base64 (GetFromBase64Stream): the fake decodes it strictly and answers 400 to raw bytes
    void imageUploadsSendTheFileAsBase64()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTemporaryDir dir;
        const auto fileWith = [&](const QString &name, const QByteArray &bytes) {
            const QString path = dir.filePath(name);
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
                return QUrl();
            return QUrl::fromLocalFile(path);
        };
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::itemImageUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::itemImageUpdateFailed);
        const QString primary = QStringLiteral("Primary");
        const QByteArray jpeg = QByteArray::fromHex("ffd8ffe000104a46494600010100");
        const QByteArray webp = QByteArray("RIFF\x10\x00\x00\x00WEBPVP8 ", 16);
        const QList<std::pair<QByteArray, QByteArray>> files{
            {kTinyPng, "image/png"}, {jpeg, "image/jpeg"}, {webp, "image/webp"}};
        for (const auto &[bytes, type] : files) {
            const qsizetype sent = server.imageUploadBodies.size();
            const QUrl file = fileWith(QString::fromLatin1(type).section(u'/', 1), bytes);
            QVERIFY(client.uploadImage(kPlayItem, primary, -1, file));
            QTRY_COMPARE(updated.size(), sent + 1);
            QCOMPARE(server.imageUploadBodies.size(), sent + 1);
            QCOMPARE(server.imageUploadBodies.constLast(), bytes);
            // The type stays the image's own, and the body on the wire is its base64 text
            QVERIFY(server.imageUploads.constLast().endsWith(
                QByteArray('|' + type + '|' + QByteArray::number(bytes.toBase64().size()))));
        }
        QCOMPARE(failed.size(), 0);

        // Refused with no request: no image signature, an empty file, one byte over 20 MiB, a missing file, a remote URL
        const qsizetype requests = server.imageUploads.size();
        const QUrl notAnImage = fileWith(QStringLiteral("notes.png"), "not an image");
        const QUrl empty = fileWith(QStringLiteral("empty.png"), {});
        const QUrl oversized = fileWith(QStringLiteral("huge.png"), kTinyPng);
        QVERIFY(!notAnImage.isEmpty() && !empty.isEmpty() && !oversized.isEmpty());
        QVERIFY(QFile::resize(oversized.toLocalFile(), 20LL * 1024 * 1024 + 1));
        const QUrl missing = QUrl::fromLocalFile(dir.filePath(QStringLiteral("gone.png")));
        const QUrl remote(QStringLiteral("https://example.invalid/poster.png"));
        for (const QUrl &refused : {notAnImage, empty, oversized, missing, remote})
            QVERIFY(!client.uploadImage(kPlayItem, primary, -1, refused));
        QTest::qWait(100);
        QCOMPARE(server.imageUploads.size(), requests);
        QCOMPARE(failed.size(), 0);
    }

    void imageUrlsPickOneImageOfATypeByQuery()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(prepare(client, server));
        const QUrl base = client.serverUrl();
        const QString backdrop = QStringLiteral("Backdrop");
        const QUrl indexed =
            client.imageUrl(kPlayItem, backdrop, 512, QStringLiteral("abc123"), 90, {}, 2);
        QVERIFY(indexed.isValid());
        QCOMPARE(QUrlQuery(indexed).queryItemValue(QStringLiteral("imageIndex")),
                 QStringLiteral("2"));
        // The path is the one of every image, so the fetcher's allowlist takes it as it is
        QVERIFY(indexed.path().endsWith(QStringLiteral("/Images/Backdrop")));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(base, indexed));
        QVERIFY(!QUrlQuery(client.imageUrl(kPlayItem, backdrop, 512, QStringLiteral("abc123")))
                     .hasQueryItem(QStringLiteral("imageIndex")));
        QVERIFY(client.imageUrl(kPlayItem, backdrop, 512, {}, 90, {}, -2).isEmpty());
        QVERIFY(client.imageUrl(kPlayItem, backdrop, 512, {}, 90, {}, Kinefin::MaxImageIndex + 1)
                    .isEmpty());
    }

    void trickplayMetadataAndTileAreAuthenticated()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QJsonObject thumbnail{
            {QStringLiteral("Width"), 320},         {QStringLiteral("Height"), 180},
            {QStringLiteral("TileWidth"), 5},       {QStringLiteral("TileHeight"), 4},
            {QStringLiteral("ThumbnailCount"), 40}, {QStringLiteral("Interval"), 10000}};
        const QJsonObject widths{{QStringLiteral("320"), thumbnail}};
        const QJsonObject indexed{{kPlayItem, widths}};
        server.trickplayMetadataBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Trickplay"), indexed}}).toJson();
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy info(&client, &Kinefin::JellyfinClient::playbackItemReady);
        QSignalSpy tile(&client, &Kinefin::JellyfinClient::trickplayTileReady);
        QVERIFY(client.fetchPlaybackItem(kPlayItem));
        QTRY_COMPARE(info.size(), 1);
        QVERIFY(info.takeFirst().at(1).toJsonObject().contains(QStringLiteral("Trickplay")));
        QVERIFY(client.fetchTrickplayTile(kPlayItem, kPlayItem, 320, 2));
        QTRY_COMPARE(tile.size(), 1);
        QCOMPARE(tile.takeFirst().at(3).toByteArray(), server.trickplayTileBody);
        QVERIFY(server.trickplayTileAuth.contains(kTokenField));
        QVERIFY(!client.fetchTrickplayTile(kPlayItem, QStringLiteral("id?bad"), 320, 2));
        QVERIFY(!client.fetchTrickplayTile(kPlayItem, kPlayItem, 5000, 2));
        QCOMPARE(server.trickplayTileRequests, 1);
    }

    void rejectsUnsafeAddressesAndIdentityHeaders()
    {
        Kinefin::JellyfinClient client;
        QVERIFY(!client.connectToServer(QUrl(QStringLiteral("file:///etc/passwd"))));
        QVERIFY(!client.connectToServer(QUrl(QStringLiteral("http://user:pass@example.com"))));
        QVERIFY(!client.connectToServer(QUrl(QStringLiteral("https://example.com/?secret=123"))));
        QVERIFY(!client.setDeviceIdentity(QStringLiteral("bad\r\nInjected: x"),
                                          QStringLiteral("id"), QStringLiteral("0.0.1")));
        QVERIFY(!client.setDeviceIdentity(QStringLiteral("bad\""), QStringLiteral("id"),
                                          QStringLiteral("0.0.1")));
    }

    void followsSafeSameHostPublicRedirect()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.relocatePublicOnSameHost = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(client.serverUrl(), server.url(QStringLiteral("/jellyfin-proxy")));
    }

    void rejectsPublicRedirectToDifferentHost()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.redirectPublicOffHost = true;
        Kinefin::JellyfinClient client;
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(ready.size(), 0);
        QVERIFY(client.serverUrl().isEmpty());
    }

    void rejectsInvalidServerIdentity()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.invalidIdentity = true;
        Kinefin::JellyfinClient client;
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(failures.size(), 1);
        QVERIFY(client.serverId().isEmpty());
    }

    void failedLoginDoesNotAuthenticate()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.denyLogin = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"), QStringLiteral("wrong")));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.takeFirst().at(0).toInt(), 401);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(!client.fetchUserViews());
    }

    void emptyPasswordSignsIn()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(!client.authenticate(QString(), QString()));
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"), QString()));
        QTRY_COMPARE(loggedIn.size(), 1);
        const QJsonObject body = QJsonDocument::fromJson(server.lastLoginBody).object();
        QVERIFY(body.value(QStringLiteral("Pw")).isString());
        QCOMPARE(body.value(QStringLiteral("Pw")).toString(), QString());
        QCOMPARE(body.value(QStringLiteral("Username")).toString(), QStringLiteral("fixture-user"));
        QVERIFY(client.isAuthenticated());
    }

    void unauthorizedLibraryResponseInvalidatesSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.denyViews = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(client.userId().isEmpty());
        QVERIFY(!client.fetchUserViews());
    }

    void authRequestNeverFollowsRedirect()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.redirectViewsOffHost = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(server.viewRequests, 1);
        QVERIFY(client.isAuthenticated());
    }

    void quickConnectApprovalAuthorizesTheSameDevice()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy waiting(&client, &Kinefin::JellyfinClient::quickConnectAwaitingApproval);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QSignalSpy views(&client, &Kinefin::JellyfinClient::userViewsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QVERIFY(client.isQuickConnectPending());
        QTRY_COMPARE(code.size(), 1);
        QCOMPARE(code.constFirst().constFirst().toString(), QStringLiteral("AB12CD"));
        QVERIFY(!code.constFirst().constFirst().toString().contains(
            QStringLiteral("fixture-quick-secret")));
        QCOMPARE(server.quickInitiationRequests, 1);
        QVERIFY(!client.authenticate(QStringLiteral("another"), QStringLiteral("password")));
        QVERIFY(!client.fetchUserViews());
        QVERIFY(client.pollQuickConnect());
        QTRY_COMPARE(waiting.size(), 1);
        QCOMPARE(server.quickStatusRequests, 1);
        QCOMPARE(server.lastQuickPollSecret, QStringLiteral("fixture-quick-secret"));
        QVERIFY(server.lastQuickPollAuth.isEmpty());
        server.approveQuickConnect = true;
        QVERIFY(client.pollQuickConnect());
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.isAuthenticated());
        QVERIFY(!client.isQuickConnectPending());
        QCOMPARE(server.quickExchangeRequests, 1);
        QCOMPARE(QJsonDocument::fromJson(server.lastQuickExchangeBody)
                     .object()
                     .value(QStringLiteral("Secret"))
                     .toString(),
                 QStringLiteral("fixture-quick-secret"));
        QVERIFY(server.lastQuickExchangeAuth.contains("DeviceId=\"stable-test-id\""));
        QVERIFY(!server.lastQuickExchangeAuth.contains("Token="));
        QVERIFY(!client.pollQuickConnect());
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(views.size(), 1);
        QVERIFY(server.lastViewsAuth.contains("Token="));
        QCOMPARE(failures.size(), 0);
        client.disconnectFromServer();
        QVERIFY(!client.isAuthenticated());
    }

    void quickConnectDisabledCanFallbackToPassword()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.disableQuickConnect = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.takeFirst().at(0).toInt(), 401);
        QVERIFY(!client.isQuickConnectPending());
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
    }

    // `GET /QuickConnect/Enabled` answers a bare boolean without credentials: only a clear `true` turns Quick Connect on, a failed request or any other body reads as off
    void quickConnectEnabledIsABareBoolean()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy enabled(&client, &Kinefin::JellyfinClient::quickConnectEnabledReady);
        QVERIFY(!client.fetchQuickConnectEnabled());
        QVERIFY(prepare(client, server));
        QVERIFY(!client.fetchQuickConnectEnabled());
        QTRY_COMPARE(ready.size(), 1);
        const auto answer = [&] {
            enabled.clear();
            return client.fetchQuickConnectEnabled()
                   && QTest::qWaitFor([&] { return enabled.size() == 1; }, 5000)
                   && enabled.constFirst().constFirst().toBool();
        };
        QVERIFY(answer());
        QCOMPARE(server.quickEnabledRequests, 1);
        QVERIFY(!server.lastQuickEnabledAuth.contains("Token="));
        server.disableQuickConnect = true;
        QVERIFY(!answer());
        QCOMPARE(enabled.size(), 1);
        for (const QByteArray &body : {QByteArray("  true\n"), QByteArray("true")}) {
            server.quickConnectEnabledRawBody = body;
            QVERIFY(answer());
        }
        for (const QByteArray &body :
             {QByteArray("\"true\""), QByteArray("True"), QByteArray("{\"Enabled\":true}"),
              QByteArray("true true"), QByteArray("1"), QByteArray(QByteArray(17, ' ') + "true")}) {
            server.quickConnectEnabledRawBody = body;
            QVERIFY2(!answer(), body.constData());
            QCOMPARE(enabled.size(), 1);
        }
        server.quickConnectEnabledRawBody.clear();
        server.disableQuickConnect = false;
        server.quickConnectEnabledStatus = 500;
        QVERIFY(!answer());
        QCOMPARE(enabled.size(), 1);
        server.quickConnectEnabledStatus = 200;

        // A newer call supersedes a pending one: only its answer arrives
        server.holdQuickConnectEnabled = true;
        enabled.clear();
        QVERIFY(client.fetchQuickConnectEnabled());
        QTRY_COMPARE(server.heldCount(), 1);
        server.holdQuickConnectEnabled = false;
        QVERIFY(client.fetchQuickConnectEnabled());
        QTRY_COMPARE(enabled.size(), 1);
        QVERIFY(enabled.constFirst().constFirst().toBool());
        server.releaseHeld();
        QTest::qWait(100);
        QCOMPARE(enabled.size(), 1);

        // Signed in it still asks without the token; a disconnect ends it without a signal
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_VERIFY(client.isAuthenticated());
        QVERIFY(answer());
        QVERIFY(!server.lastQuickEnabledAuth.contains("Token="));
        enabled.clear();
        QVERIFY(client.fetchQuickConnectEnabled());
        client.disconnectFromServer();
        QTest::qWait(100);
        QCOMPARE(enabled.size(), 0);
        QVERIFY(!client.fetchQuickConnectEnabled());
    }

    // Approving another device's code sends the digits alone, with the token in the header and no userId (the server takes the caller); a code that is not 6 to 16 digits never leaves, and one approval is out at a time
    void quickConnectAuthorizeSendsOnlyTheDigits()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.authorizeQuickConnect(QStringLiteral("123456")));
        QVERIFY(login(client, server));
        QSignalSpy authorized(&client, &Kinefin::JellyfinClient::quickConnectAuthorized);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::quickConnectAuthorizeFailed);
        for (const QString &bad :
             {QString(), QStringLiteral("12345"), QStringLiteral("12345678901234567"),
              QStringLiteral("12345a"), QStringLiteral("123-456"), QStringLiteral("１２３４５６"),
              QStringLiteral("123456&userId=x")})
            QVERIFY2(!client.authorizeQuickConnect(bad), qPrintable(bad));
        QVERIFY(client.authorizeQuickConnect(QStringLiteral(" 123 456\t")));
        QVERIFY(!client.authorizeQuickConnect(QStringLiteral("654321")));
        QTRY_COMPARE(authorized.size(), 1);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(server.quickConnectAuthorizeRoutes,
                 QList<QByteArray>{"/jellyfin/QuickConnect/Authorize?code=123456"});
        QVERIFY(client.isAuthenticated());

        // A 200 that is not a bare true is no approval
        for (const QByteArray &body : {QByteArray("false"), QByteArray("{\"ok\":true}")}) {
            server.quickConnectAuthorizeRawBody = body;
            failed.clear();
            QVERIFY(client.authorizeQuickConnect(QStringLiteral("123456")));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().constFirst().toInt(), 200);
        }
        QCOMPARE(authorized.size(), 1);
        server.quickConnectAuthorizeRawBody.clear();
        // An unknown code, one used already, a user who may not: failures with their status, the session stays
        for (const int status : {403, 404, 500}) {
            server.quickConnectAuthorizeStatus = status;
            failed.clear();
            QVERIFY(client.authorizeQuickConnect(QStringLiteral("123456")));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().constFirst().toInt(), status);
            QVERIFY(client.isAuthenticated());
        }
        // The session ending drops an approval in flight without a signal
        server.quickConnectAuthorizeStatus = 200;
        failed.clear();
        QVERIFY(client.authorizeQuickConnect(QStringLiteral("123456")));
        client.disconnectFromServer();
        QTest::qWait(100);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(authorized.size(), 1);
    }

    // 12.4 answers 401 to an approval while Quick Connect is off: the session is checked again and ends only when `/Users/Me` refuses the token too
    void quickConnectAuthorizeUnauthorizedRechecksTheSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::quickConnectAuthorizeFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.disableQuickConnect = true;
        const int checks = server.usersMeRequests;
        QVERIFY(client.authorizeQuickConnect(QStringLiteral("123456")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().constFirst().toInt(), 401);
        QTRY_COMPARE(server.usersMeRequests, checks + 1);
        QTest::qWait(100);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(expired.size(), 0);
        // The token is gone on the server: the check ends the session
        server.denyUsersMe = true;
        QVERIFY(client.authorizeQuickConnect(QStringLiteral("123456")));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failed.size(), 2);
        QVERIFY(!client.isAuthenticated());
    }

    // Forgot password before sign-in: the name, then the PIN, each sent with the device identity and no token; the PIN is trimmed and otherwise sent as typed, and the users it reset come back
    void forgotPasswordGoesFromTheNameToThePin()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.requestPasswordReset(QStringLiteral("demo")));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy started(&client, &Kinefin::JellyfinClient::passwordResetStarted);
        QSignalSpy startFailed(&client, &Kinefin::JellyfinClient::passwordResetStartFailed);
        QSignalSpy redeemed(&client, &Kinefin::JellyfinClient::passwordResetPinRedeemed);
        QSignalSpy pinFailed(&client, &Kinefin::JellyfinClient::passwordResetPinFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        for (const QString &bad : {QString(), QStringLiteral("  "), QString(129, QLatin1Char('a'))})
            QVERIFY(!client.requestPasswordReset(bad));
        QVERIFY(client.requestPasswordReset(QStringLiteral("demo")));
        QVERIFY(!client.requestPasswordReset(QStringLiteral("demo")));
        QVERIFY(!client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
        QTRY_COMPARE(started.size(), 1);
        QCOMPARE(startFailed.size(), 0);
        QCOMPARE(started.constFirst().at(0).toString(), QStringLiteral("PinCode"));
        QCOMPARE(started.constFirst().at(1).toString(),
                 QStringLiteral("/var/lib/jellyfin/"
                                "passwordreset9f3a2c1e-5b7d-4e60-8a19-2d4c6f8e0b13.json"));
        QCOMPARE(started.constFirst().at(2).toDateTime(),
                 QDateTime(QDate(2026, 11, 30), QTime(12, 30), QTimeZone::UTC));
        QCOMPARE(server.forgotPasswordBodies,
                 QList<QByteArray>{QByteArray("{\"EnteredUsername\":\"demo\"}")});
        QVERIFY(server.lastPasswordResetAuth.contains("DeviceId=\"stable-test-id\""));
        QVERIFY(!server.lastPasswordResetAuth.contains("Token="));

        for (const QString &bad : {QString(), QStringLiteral("   "), QString(65, QLatin1Char('1')),
                                   QStringLiteral("1A-2B\n3C-4D")})
            QVERIFY2(!client.redeemPasswordResetPin(bad), qPrintable(bad));
        QVERIFY(client.redeemPasswordResetPin(QStringLiteral("1a-2b-3c-4d")));
        QTRY_COMPARE(pinFailed.size(), 1);
        QCOMPARE(pinFailed.constFirst().constFirst().toInt(), 404);
        QVERIFY(client.redeemPasswordResetPin(QStringLiteral("  1A-2B-3C-4D ")));
        QTRY_COMPARE(redeemed.size(), 1);
        QCOMPARE(redeemed.constFirst().constFirst().toStringList(),
                 QStringList{QStringLiteral("demo")});
        QCOMPARE(server.resetPinBodies.constLast(), QByteArray("{\"Pin\":\"1A-2B-3C-4D\"}"));
        QVERIFY(!server.lastPasswordResetAuth.contains("Token="));
        QVERIFY(!client.isAuthenticated());

        // The users reset: names that are not valid are dropped and the list is capped; none at all, an unclear answer or Success false is a failure
        QJsonArray names{QStringLiteral("bad\nname")};
        for (int i = 0; i < 25; ++i)
            names.append(QStringLiteral("user%1").arg(i));
        server.resetPinRawBody = QJsonDocument(QJsonObject{{QStringLiteral("Success"), true},
                                                           {QStringLiteral("UsersReset"), names}})
                                     .toJson(QJsonDocument::Compact);
        QVERIFY(client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
        QTRY_COMPARE(redeemed.size(), 2);
        const QStringList capped = redeemed.constLast().constFirst().toStringList();
        QCOMPARE(capped.size(), Kinefin::JellyfinClient::MaxResetUsers);
        QCOMPARE(capped.constFirst(), QStringLiteral("user0"));
        QCOMPARE(redeemed.constLast().at(1).toStringList().size(),
                 Kinefin::JellyfinClient::MaxResetUsers);
        // The names shown and the names the sign-in sends: a joiner stays in both, an override is U+FFFD in the first and stays in the second
        const QString joined = QStringLiteral("می") + QChar(0x200c) + QStringLiteral("خواهم");
        const QString reversed = QStringLiteral("bob") + QChar(0x202e) + QStringLiteral("nimda");
        server.resetPinRawBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Success"), true},
                                      {QStringLiteral("UsersReset"), QJsonArray{joined, reversed}}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
        QTRY_COMPARE(redeemed.size(), 3);
        QCOMPARE(redeemed.constLast().at(0).toStringList(),
                 (QStringList{joined, QStringLiteral("bob") + codePoint(0xfffd)
                                          + QStringLiteral("nimda")}));
        QCOMPARE(redeemed.constLast().at(1).toStringList(), (QStringList{joined, reversed}));
        const QList<std::pair<QByteArray, int>> failures{
            {"{\"Success\":false,\"UsersReset\":[]}", 404},
            {"{\"Success\":true,\"UsersReset\":[]}", 200},
            {"{\"UsersReset\":[\"demo\"]}", 200},
            {"[\"demo\"]", 200}};
        for (const auto &[body, status] : failures) {
            server.resetPinRawBody = body;
            pinFailed.clear();
            QVERIFY(client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
            QTRY_COMPARE(pinFailed.size(), 1);
            QCOMPARE(pinFailed.constFirst().constFirst().toInt(), status);
        }
        QCOMPARE(redeemed.size(), 3);

        // Signed in, neither call goes out
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_VERIFY(client.isAuthenticated());
        QVERIFY(!client.requestPasswordReset(QStringLiteral("demo")));
        QVERIFY(!client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
    }

    // What the server says to do comes through only as one of the three actions: an unknown one, a PinCode without a usable path (too long, with a control character, or an address that would be opened) and every other answer fail closed
    void forgotPasswordAnswersFailClosed()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy started(&client, &Kinefin::JellyfinClient::passwordResetStarted);
        QSignalSpy startFailed(&client, &Kinefin::JellyfinClient::passwordResetStartFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        const auto answer = [](const QJsonObject &reply) {
            return QJsonDocument(reply).toJson(QJsonDocument::Compact);
        };
        const auto pinCode = [&](const QString &path) {
            return answer({{QStringLiteral("Action"), QStringLiteral("PinCode")},
                           {QStringLiteral("PinFile"), path},
                           {QStringLiteral("PinExpirationDate"), QStringLiteral("soon")}});
        };
        const QList<std::pair<QByteArray, QString>> cases{
            {answer({{QStringLiteral("Action"), QStringLiteral("ContactAdmin")}}),
             QStringLiteral("ContactAdmin")},
            {answer({{QStringLiteral("Action"), QStringLiteral("InNetworkRequired")}}),
             QStringLiteral("InNetworkRequired")},
            {answer({{QStringLiteral("Action"), QStringLiteral("OpenThis")}}),
             QStringLiteral("ContactAdmin")},
            {answer({{QStringLiteral("Action"), 1}}), QStringLiteral("ContactAdmin")},
            {pinCode(QStringLiteral("https://reset.example.org/pin")),
             QStringLiteral("ContactAdmin")},
            {pinCode(QStringLiteral("HTTP://reset.example.org/pin")),
             QStringLiteral("ContactAdmin")},
            {pinCode(QString(1025, QLatin1Char('a'))), QStringLiteral("ContactAdmin")},
            {pinCode(QStringLiteral("/tmp/pin\t.json")), QStringLiteral("ContactAdmin")},
            {pinCode(QStringLiteral("/tmp/") + QChar(0x202E) + QStringLiteral("nosj.nip")),
             QStringLiteral("ContactAdmin")},
            {pinCode(QString()), QStringLiteral("ContactAdmin")},
            {pinCode(QStringLiteral("C:\\ProgramData\\Jellyfin\\pin.json")),
             QStringLiteral("PinCode")}};
        for (const auto &[body, action] : cases) {
            server.forgotPasswordRawBody = body;
            started.clear();
            QVERIFY(client.requestPasswordReset(QStringLiteral("demo")));
            QTRY_COMPARE(started.size(), 1);
            QCOMPARE(started.constFirst().at(0).toString(), action);
            if (action != QLatin1String("PinCode"))
                QVERIFY(started.constFirst().at(1).toString().isEmpty());
            // An expiry that does not parse is no expiry
            QVERIFY(!started.constFirst().at(2).toDateTime().isValid());
        }
        QCOMPARE(started.constFirst().at(1).toString(),
                 QStringLiteral("C:\\ProgramData\\Jellyfin\\pin.json"));
        QCOMPARE(startFailed.size(), 0);
        server.forgotPasswordRawBody = "[]";
        QVERIFY(client.requestPasswordReset(QStringLiteral("demo")));
        QTRY_COMPARE(startFailed.size(), 1);
        QCOMPARE(startFailed.constFirst().constFirst().toInt(), 200);
        server.forgotPasswordStatus = 500;
        QVERIFY(client.requestPasswordReset(QStringLiteral("demo")));
        QTRY_COMPARE(startFailed.size(), 2);
        QCOMPARE(startFailed.constLast().constFirst().toInt(), 500);
    }

    // The PIN becomes a password: like a sign-in, neither call goes out over plain HTTP to another host without the user's opt-in
    void forgotPasswordNeedsATransportThatMayCarryCredentials()
    {
        const QHostAddress lan = otherHostAddress();
        if (lan.isNull())
            QSKIP("no non-loopback IPv4 address on this machine");
        FakeJellyfin server;
        QVERIFY(server.listen(QHostAddress::AnyIPv4));
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy started(&client, &Kinefin::JellyfinClient::passwordResetStarted);
        QVERIFY(client.setDeviceIdentity(QStringLiteral("Kinefin test"),
                                         QStringLiteral("stable-test-id"),
                                         QStringLiteral("0.0.1")));
        QVERIFY(client.connectToServer(QUrl(
            QStringLiteral("http://%1:%2/jellyfin").arg(lan.toString()).arg(server.url().port()))));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(!client.requestPasswordReset(QStringLiteral("demo")));
        QVERIFY(!client.redeemPasswordResetPin(QStringLiteral("1A-2B-3C-4D")));
        QVERIFY(server.forgotPasswordBodies.isEmpty() && server.resetPinBodies.isEmpty());
        client.setAllowInsecureHttp(true);
        QVERIFY(client.requestPasswordReset(QStringLiteral("demo")));
        QTRY_COMPARE(started.size(), 1);
    }

    // A password change names the own user, so the server checks the current password of an administrator too, and sends both values in the body only; a 403 (a wrong current password) keeps the session, a 401 ends it
    void changePasswordSendsTheOwnUserAndBothPasswords()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.changePassword(QStringLiteral("old"), QStringLiteral("new")));
        QVERIFY(login(client, server));
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::passwordChanged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::passwordChangeFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(client.changePassword(QStringLiteral("old pw"), QStringLiteral("n3w&pw")));
        QVERIFY(!client.changePassword(QStringLiteral("old pw"), QStringLiteral("n3w&pw")));
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(server.passwordChanges.size(), 1);
        QCOMPARE(server.passwordChanges.constFirst().first,
                 QByteArray("/jellyfin/Users/Password?userId=d5ed5d4e2e5447b58e9f2b6f7bd5c96a"));
        const QJsonObject body =
            QJsonDocument::fromJson(server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QStringLiteral("old pw"));
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QStringLiteral("n3w&pw"));
        QCOMPARE(body.size(), 2);
        QVERIFY(!server.passwordChanges.constFirst().first.contains("pw"));

        for (const int status : {400, 403, 404}) {
            server.passwordChangeStatus = status;
            failed.clear();
            QVERIFY(client.changePassword(QStringLiteral("wrong"), QStringLiteral("new")));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().constFirst().toInt(), status);
            QVERIFY(client.isAuthenticated());
        }
        // A 200 is no 204
        server.passwordChangeStatus = 200;
        failed.clear();
        QVERIFY(client.changePassword(QStringLiteral("old"), QStringLiteral("new")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(expired.size(), 0);
        server.passwordChangeStatus = 401;
        failed.clear();
        QVERIFY(client.changePassword(QStringLiteral("old"), QStringLiteral("new")));
        QTRY_COMPARE(expired.size(), 1);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().constFirst().toInt(), 401);
        QVERIFY(!client.isAuthenticated());
    }

    // Who may change the password: an administrator, or a user with EnableUserPreferenceAccess; an administrator needs a new password, and a value past the cap never leaves
    void changePasswordFollowsThePolicy()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        server.canEditProfile = false;
        server.hasPasswordRaw = QJsonValue(QJsonValue::Undefined);
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.canEditProfile());
        // Absent, the user is taken to have a password
        QVERIFY(client.hasPassword());
        QVERIFY(!client.changePassword(QStringLiteral("old"), QStringLiteral("new")));

        // The flag and the password state come with every re-check of the session
        server.canEditProfile = true;
        server.hasPasswordRaw.reset();
        server.hasPassword = false;
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(client.canEditProfile());
        QVERIFY(!client.hasPassword());
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::passwordChanged);
        // A user that is not an administrator may set an empty password
        QVERIFY(client.changePassword(QString(), QString()));
        QTRY_COMPARE(changed.size(), 1);
        const QString tooLong(Kinefin::JellyfinClient::MaxPasswordChars + 1, QLatin1Char('x'));
        QVERIFY(!client.changePassword(QString(), tooLong));
        QVERIFY(!client.changePassword(tooLong, QStringLiteral("new")));

        // An administrator without the flag may, but not to an empty password
        server.administrator = true;
        server.canEditProfile = false;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 2);
        QVERIFY(client.isAdministrator());
        QVERIFY(!client.canEditProfile());
        QVERIFY(!client.changePassword(QStringLiteral("old"), QString()));
        QVERIFY(client.changePassword(QStringLiteral("old"), QStringLiteral("new")));
        QTRY_COMPARE(changed.size(), 2);
        QCOMPARE(server.passwordChanges.size(), 2);

        // Gone with the session
        client.forgetSession();
        QVERIFY(!client.canEditProfile());
        QVERIFY(client.hasPassword());
        QVERIFY(!client.changePassword(QStringLiteral("old"), QStringLiteral("new")));
    }

    // A change that went through tells whether the user has a password now (an empty new password removes it); a refused one changes nothing
    void aPasswordChangeUpdatesWhetherTheUserHasOne()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        server.hasPassword = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QVERIFY(!client.hasPassword());
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::passwordChanged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::passwordChangeFailed);
        QVERIFY(client.changePassword(QString(), QStringLiteral("set")));
        QTRY_COMPARE(changed.size(), 1);
        QVERIFY(client.hasPassword());
        server.passwordChangeStatus = 403;
        QVERIFY(client.changePassword(QStringLiteral("wrong"), QString()));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(client.hasPassword());
        server.passwordChangeStatus = 204;
        QVERIFY(client.changePassword(QStringLiteral("set"), QString()));
        QTRY_COMPARE(changed.size(), 2);
        QVERIFY(!client.hasPassword());
    }

    // The own picture goes up as the base64 of the file with its image type, to the own user, and comes down again; each write is followed by a session check that brings the new avatar tag
    void userImageUploadSendsBase64AndRefreshesTheTag()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.userImageTag().isEmpty());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("me.png")));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(kTinyPng) == kTinyPng.size());
        file.close();
        const QUrl picture = QUrl::fromLocalFile(file.fileName());
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::userImageChanged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::userImageChangeFailed);
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.uploadUserImage(picture));
        QVERIFY(!client.uploadUserImage(picture));
        QVERIFY(!client.deleteUserImage());
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(server.userImageWrites, QList<QByteArray>{"POST /jellyfin/UserImage?userId="
                                                           + kAliceId.toLatin1() + "|image/png"});
        QCOMPARE(server.userImageUploadBodies, QList<QByteArray>{kTinyPng});
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(refreshed.constFirst().at(2).toString(), QStringLiteral("avatar1"));
        QCOMPARE(client.userImageTag(), QStringLiteral("avatar1"));

        QVERIFY(client.deleteUserImage());
        QTRY_COMPARE(changed.size(), 2);
        QCOMPARE(server.userImageWrites.constLast(),
                 "DELETE /jellyfin/UserImage?userId=" + kAliceId.toLatin1() + '|');
        QTRY_COMPARE(refreshed.size(), 2);
        QVERIFY(client.userImageTag().isEmpty());
        QCOMPARE(failed.size(), 0);
    }

    // What is not a local JPEG, PNG or WebP never leaves, nor does any write without the right to change the profile; a refusal keeps the picture and a 401 ends the session
    void userImageWritesAreCheckedAndFailuresKeepThePicture()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.administrator = false;
        server.canEditProfile = false;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QFile file(dir.filePath(name));
            if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size())
                return QUrl();
            return QUrl::fromLocalFile(file.fileName());
        };
        const QUrl picture = write(QStringLiteral("me.png"), kTinyPng);
        QVERIFY(!picture.isEmpty());
        QVERIFY(!client.uploadUserImage(picture));
        QVERIFY(!client.deleteUserImage());

        server.canEditProfile = true;
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        for (const QUrl &bad :
             {write(QStringLiteral("notes.png"), QByteArray("not an image at all")),
              write(QStringLiteral("empty.png"), QByteArray()),
              QUrl::fromLocalFile(dir.filePath(QStringLiteral("missing.png"))),
              QUrl(QStringLiteral("https://example.org/me.png"))})
            QVERIFY2(!client.uploadUserImage(bad), qPrintable(bad.toString()));
        QVERIFY(server.userImageWrites.isEmpty());

        QSignalSpy changed(&client, &Kinefin::JellyfinClient::userImageChanged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::userImageChangeFailed);
        server.userImageWriteStatus = 500;
        QVERIFY(client.uploadUserImage(picture));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().constFirst().toInt(), 500);
        QVERIFY(server.userImageTag.isEmpty());
        QCOMPARE(changed.size(), 0);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.userImageWriteStatus = 401;
        QVERIFY(client.deleteUserImage());
        QTRY_COMPARE(expired.size(), 1);
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.constLast().constFirst().toInt(), 401);
        QVERIFY(!client.isAuthenticated());
    }

    // A session check that left before the write cannot carry the new tag: one more follows once it lands
    void userImageRechecksAfterACheckOnItsWay()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QFile file(dir.filePath(QStringLiteral("me.png")));
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(kTinyPng) == kTinyPng.size());
        file.close();
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::userImageChanged);
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        server.holdUsersMe = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(server.heldCount(), 1);
        server.holdUsersMe = false;
        const int checks = server.usersMeRequests;
        QVERIFY(client.uploadUserImage(QUrl::fromLocalFile(file.fileName())));
        QTRY_COMPARE(changed.size(), 1);
        QTest::qWait(100);
        QCOMPARE(server.usersMeRequests, checks);
        QCOMPARE(refreshed.size(), 0);
        // The held check answers with the user as the server had it when the check arrived, without the picture: the one more check puts it back
        server.releaseHeld();
        QTRY_COMPARE(refreshed.size(), 2);
        QCOMPARE(server.usersMeRequests, checks + 1);
        QCOMPARE(client.userImageTag(), QStringLiteral("avatar1"));
    }

    void malformedQuickConnectCodeFailsClosed()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.invalidQuickConnectCode = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(failures.size(), 1);
        QVERIFY(!client.isQuickConnectPending());
        QCOMPARE(code.size(), 0);
        QCOMPARE(server.quickStatusRequests, 0);
    }

    void mismatchedQuickConnectSecretCancelsPairing()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.mismatchQuickConnectSecret = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(code.size(), 1);
        QVERIFY(client.pollQuickConnect());
        QTRY_COMPARE(failures.size(), 1);
        QVERIFY(!client.isQuickConnectPending());
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(server.quickExchangeRequests, 0);
    }

    void quickConnectExpiredStatusCancelsPairing()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.rejectQuickConnectStatus = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(code.size(), 1);
        QVERIFY(client.pollQuickConnect());
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toInt(), 404);
        QVERIFY(!client.isQuickConnectPending());
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(server.quickExchangeRequests, 0);
    }

    void quickConnectExchange401DoesNotLogIn()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.approveQuickConnect = true;
        server.denyQuickConnectExchange = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(code.size(), 1);
        QVERIFY(client.pollQuickConnect());
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toInt(), 401);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(!client.isQuickConnectPending());
        QCOMPARE(loggedIn.size(), 0);
        QCOMPARE(server.quickExchangeRequests, 1);
    }

    void cancellingPendingQuickConnectSuppressesLateReplies()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdQuickConnectPoll = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy code(&client, &Kinefin::JellyfinClient::quickConnectCodeReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.initiateQuickConnect());
        QTRY_COMPARE(code.size(), 1);
        QVERIFY(client.pollQuickConnect());
        QVERIFY(!client.pollQuickConnect()); // prevent overlapping polls
        QTRY_COMPARE(server.quickStatusRequests, 1);
        client.cancelQuickConnect();
        QVERIFY(!client.isQuickConnectPending());
        QVERIFY(!client.pollQuickConnect());
        QTest::qWait(40);
        QCOMPARE(loggedIn.size(), 0);
        QCOMPARE(failures.size(), 0);
        QVERIFY(client.initiateQuickConnect()); // reconnect is not required
        QTRY_COMPARE(code.size(), 2);
        client.disconnectFromServer();
        QVERIFY(!client.isAuthenticated());
        QVERIFY(!client.isQuickConnectPending());
    }

    void disconnectCancelsOutstandingRequests()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdViews = true;
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QSignalSpy views(&client, &Kinefin::JellyfinClient::userViewsReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(server.viewRequests, 1);
        client.disconnectFromServer();
        QTest::qWait(40);
        QCOMPARE(views.size(), 0);
        QVERIFY(!client.isAuthenticated());
    }

    void playbackInfoDirect()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 1234567890, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(failed.size(), 0);

        // Everything is in the body: no query string, UserId, ticks, bitrate and the golden profile
        QCOMPARE(server.lastPlaybackInfoRoute,
                 QByteArray("/jellyfin/Items/" + kPlayItem.toLatin1() + "/PlaybackInfo"));
        QVERIFY(server.lastPlaybackInfoContentType.startsWith("application/json"));
        QVERIFY(server.lastPlaybackInfoAuth.contains(kTokenField));
        const QJsonObject body = QJsonDocument::fromJson(server.lastPlaybackInfoBody).object();
        QCOMPARE(body.value(QStringLiteral("UserId")).toString(), client.userId());
        QCOMPARE(body.value(QStringLiteral("StartTimeTicks")).toVariant().toLongLong(), 1234567890);
        QCOMPARE(body.value(QStringLiteral("MaxStreamingBitrate")).toVariant().toLongLong(),
                 Kinefin::JellyfinClient::DefaultMaxStreamingBitrate);
        QCOMPARE(
            body.value(QStringLiteral("DeviceProfile")).toObject(),
            QJsonDocument::fromJson(fixture(QStringLiteral("device_profile_default"))).object());

        const auto source = ready.takeFirst().at(0).value<Kinefin::PlaybackSource>();
        QCOMPARE(source.method, Kinefin::PlaybackSource::Method::Direct);
        QCOMPARE(source.itemId, kPlayItem);
        QCOMPARE(source.url.path(), QStringLiteral("/jellyfin/Videos/%1/stream").arg(kPlayItem));
        QCOMPARE(source.url.host(), QStringLiteral("127.0.0.1"));
        QVERIFY(!source.url.toString().contains(QString::fromLatin1(kFixtureToken)));
        QVERIFY(client.streamAuthorization().contains(kTokenField));
    }

    // A lowered stream asks for the same source and streams at its cap; out-of-range choices are refused before any request
    void playbackInfoBodyCarriesTheCapAndTheStreams()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        Kinefin::JellyfinClient::StreamChoice streams;
        streams.mediaSourceId = QStringLiteral("c1b2a3d4e5f6071829304a5b6c7d8e9f");
        streams.audioStreamIndex = 2;
        streams.subtitleStreamIndex = -1;
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 50, Kinefin::buildDeviceProfile({}),
                                           10'000'000, streams));
        QTRY_COMPARE(server.playbackInfoRequests, 1);
        const QJsonObject body = QJsonDocument::fromJson(server.lastPlaybackInfoBody).object();
        QCOMPARE(body.value(QStringLiteral("MaxStreamingBitrate")).toVariant().toLongLong(),
                 10'000'000);
        QCOMPARE(body.value(QStringLiteral("MediaSourceId")).toString(), streams.mediaSourceId);
        QCOMPARE(body.value(QStringLiteral("AudioStreamIndex")).toInt(), 2);
        QCOMPARE(body.value(QStringLiteral("SubtitleStreamIndex")).toInt(), -1);
        // The default request carries none of them
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(server.playbackInfoRequests, 2);
        const QJsonObject plain = QJsonDocument::fromJson(server.lastPlaybackInfoBody).object();
        QVERIFY(!plain.contains(QStringLiteral("MediaSourceId")));
        QVERIFY(!plain.contains(QStringLiteral("AudioStreamIndex")));
        QVERIFY(!plain.contains(QStringLiteral("SubtitleStreamIndex")));
        Kinefin::JellyfinClient::StreamChoice bad;
        bad.mediaSourceId = QStringLiteral("../x");
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({}),
                                            10'000'000, bad));
        bad = {};
        bad.audioStreamIndex = -1;
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({}),
                                            10'000'000, bad));
        bad = {};
        bad.subtitleStreamIndex = -2;
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({}),
                                            10'000'000, bad));
    }

    // A version asked for is the one that opens; a resume opens the version listed first (the one in progress) before another that direct-plays
    void playbackInfoOpensTheVersionAskedFor()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        server.playbackInfoRawBody = twoVersionsPlaybackInfo();
        Kinefin::JellyfinClient::StreamChoice version;
        version.mediaSourceId = kPlayVersion;
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({}),
                                           10'000'000, version));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(server.lastPlaybackInfoBody)
                     .object()
                     .value(QStringLiteral("MediaSourceId"))
                     .toString(),
                 kPlayVersion);
        QCOMPARE(ready.takeFirst().at(0).value<Kinefin::PlaybackSource>().mediaSourceId,
                 kPlayVersion);

        // From the start, the first version that direct-plays
        server.playbackInfoRawBody = twoVersionsPlaybackInfo(true);
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        const auto fromStart = ready.takeFirst().at(0).value<Kinefin::PlaybackSource>();
        QCOMPARE(fromStart.mediaSourceId, kPlayVersion);
        QCOMPARE(fromStart.method, Kinefin::PlaybackSource::Method::Direct);
        QVERIFY(fromStart.media.severalVersions);
        // A resume: the first version, transcoded
        QVERIFY(
            client.requestPlaybackInfo(kPlayItem, 600'000'000, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        const auto resumed = ready.takeFirst().at(0).value<Kinefin::PlaybackSource>();
        QCOMPARE(resumed.mediaSourceId, kPlayItem);
        QCOMPARE(resumed.method, Kinefin::PlaybackSource::Method::Transcode);
        QVERIFY(!QJsonDocument::fromJson(server.lastPlaybackInfoBody)
                     .object()
                     .contains(QStringLiteral("MediaSourceId")));

        // A version the item no longer lists: the 12.4 reply has no source and NoCompatibleStream
        server.playbackInfoRawBody = R"({"MediaSources":[],"ErrorCode":"NoCompatibleStream"})";
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({}),
                                           10'000'000, version));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.at(0).at(2).toString(), QStringLiteral("Version not available"));
        QCOMPARE(ready.size(), 0);
    }

    void playbackInfoTranscode()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.playbackInfoFixture = QStringLiteral("playbackinfo_transcode");
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        const auto source = ready.takeFirst().at(0).value<Kinefin::PlaybackSource>();
        QCOMPARE(source.method, Kinefin::PlaybackSource::Method::Transcode);
        // The server base path is kept and the ApiKey the fixture embeds is gone
        QVERIFY(source.url.path().startsWith(QStringLiteral("/jellyfin/videos/")));
        QVERIFY(!source.url.toString().contains(QString::fromLatin1(kFixtureToken)));
        QVERIFY(!QUrlQuery(source.url).hasQueryItem(QStringLiteral("ApiKey")));
    }

    void playbackInfo401ExpiresSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.playbackInfoStatus = 401;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(expired.size(), 1);
        QCOMPARE(failed.takeFirst().at(1).toInt(), 401);
        QCOMPARE(ready.size(), 0);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(client.streamAuthorization().isEmpty());
    }

    void playbackInfoFailuresKeepTheSession()
    {
        // 400 is what a 12.4 server answers for an unknown item (observed), 404 is the documented code
        for (const int status : {400, 404, 500, 302}) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.playbackInfoStatus = status == 302 ? 0 : status;
            server.redirectPlaybackInfo = status == 302;
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
            QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
            QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
            QTRY_COMPARE(failed.size(), 1);
            const QList<QVariant> result = failed.takeFirst();
            QCOMPARE(result.at(0).toString(), kPlayItem);
            QCOMPARE(result.at(1).toInt(), status);
            QCOMPARE(result.at(2).toString(), QStringLiteral("Playback request failed"));
            QCOMPARE(expired.size(), 0);
            QVERIFY(client.isAuthenticated());
        }
    }

    void malformedPlaybackInfoFailsClosed()
    {
        const QByteArray oversized = paddedPlaybackInfo(1'100'000);
        const QList<QPair<QByteArray, QString>> cases{
            {"not json", QStringLiteral("Invalid playback response")},
            {"[]", QStringLiteral("Invalid playback response")},
            {oversized, QStringLiteral("Invalid playback response")},
            {"{\"MediaSources\":[]}", QStringLiteral("Invalid playback response")},
            {"{\"MediaSources\":[],\"PlaySessionId\":\"b6c7d8e9f0a1b2c3\"}",
             QStringLiteral("Invalid playback response")},
            {"{\"MediaSources\":[{\"Id\":\"a1\"}],\"PlaySessionId\":\"b6c7d8e9f0a1b2c3\"}",
             QStringLiteral("No playable media source")},
            {"{\"MediaSources\":[],\"PlaySessionId\":\"x\",\"ErrorCode\":\"NotAllowed\"}",
             QStringLiteral("Playback is not allowed")}};
        for (const auto &[body, reason] : cases) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.playbackInfoRawBody = body;
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
            QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
            QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
            QTRY_COMPARE(failed.size(), 1);
            const QString got = failed.takeFirst().at(2).toString();
            // A body past the response cap is cut off while it arrives or refused by the parser, whichever the transfer allows
            if (body == oversized)
                QVERIFY2(got == reason || got == QStringLiteral("Playback request failed"),
                         qPrintable(got));
            else
                QCOMPARE(got, reason);
            QCOMPARE(ready.size(), 0);
            QVERIFY(client.isAuthenticated());
        }
    }

    void newPlaybackRequestSupersedesTheHeldOne()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdPlaybackInfo = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        QVERIFY(
            client.requestPlaybackInfo(QStringLiteral("aaaa"), 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(server.playbackInfoRequests, 1);
        server.holdPlaybackInfo = false;
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        QTest::qWait(200);
        QCOMPARE(ready.size(), 1);
        QCOMPARE(failed.size(), 0);
        QCOMPARE(ready.takeFirst().at(0).value<Kinefin::PlaybackSource>().itemId, kPlayItem);
    }

    void cancelAndDisconnectSuppressPlaybackReplies()
    {
        for (const bool disconnect : {false, true}) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.holdPlaybackInfo = true;
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
            QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
            QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
            QTRY_COMPARE(server.playbackInfoRequests, 1);
            if (disconnect) {
                client.disconnectFromServer();
                QVERIFY(client.streamAuthorization().isEmpty());
            } else {
                client.cancelPlaybackInfo();
                QVERIFY(client.isAuthenticated());
            }
            QTest::qWait(200);
            QCOMPARE(ready.size(), 0);
            QCOMPARE(failed.size(), 0);
        }
    }

    void playbackInfoResponseSizeCap()
    {
        for (const bool oversize : {false, true}) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.playbackInfoRawBody = paddedPlaybackInfo(oversize ? 1'100'000 : 900'000);
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
            QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
            QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
            QTRY_COMPARE(ready.size() + failed.size(), 1);
            QCOMPARE(ready.size(), oversize ? 0 : 1);
        }
    }

    // A 401 on another call ends a held negotiation with sessionExpired and nothing else
    void sessionLostElsewhereEndsPendingPlaybackInfoQuietly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdPlaybackInfo = true;
        server.denyViews = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(server.playbackInfoRequests, 1);
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(expired.size(), 1);
        QTest::qWait(200);
        QCOMPARE(ready.size(), 0);
        QCOMPARE(failed.size(), 0);
        QVERIFY(client.streamAuthorization().isEmpty());
    }

    void playbackInfoMayBeRequestedFromAFailureSlot()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.playbackInfoStatus = 500;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playbackInfoReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playbackInfoFailed);
        int retries = 0;
        QObject::connect(&client, &Kinefin::JellyfinClient::playbackInfoFailed, &client, [&] {
            if (retries++ > 0)
                return;
            server.playbackInfoStatus = 0;
            QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        });
        QVERIFY(client.requestPlaybackInfo(kPlayItem, 0, Kinefin::buildDeviceProfile({})));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(failed.size(), 1);
    }

    void capabilitiesAreSentAfterLogin()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QTRY_COMPARE(server.capabilitiesRequests, 1);
        QCOMPARE(QJsonDocument::fromJson(server.lastCapabilitiesBody).object(),
                 QJsonDocument::fromJson(fixture(QStringLiteral("client_capabilities_request")))
                     .object());
        QVERIFY(server.lastCapabilitiesAuth.contains(kTokenField));
        // Sent again only on request, never retried by itself
        QVERIFY(client.reportCapabilities());
        QTRY_COMPARE(server.capabilitiesRequests, 2);
    }

    void reportsGoOutInOrderWithTheHeaderOnly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        const QStringList goldens{QStringLiteral("playback_start_request"),
                                  QStringLiteral("playback_progress_request"),
                                  QStringLiteral("playback_stopped_request")};
        const QByteArrayList routes{"/jellyfin/Sessions/Playing",
                                    "/jellyfin/Sessions/Playing/Progress",
                                    "/jellyfin/Sessions/Playing/Stopped"};
        for (int i = 0; i < 3; ++i) {
            Kinefin::PlaybackReport report;
            report.kind = i == 0   ? Kinefin::PlaybackReport::Kind::Start
                          : i == 1 ? Kinefin::PlaybackReport::Kind::Progress
                                   : Kinefin::PlaybackReport::Kind::Stopped;
            report.itemId = kPlayItem;
            report.mediaSourceId = QStringLiteral("c1b2a3d4e5f6071829304a5b6c7d8e9f");
            report.playSessionId = QStringLiteral("b6c7d8e9f0a1b2c3");
            report.positionTicks = i == 0 ? 600000000 : i == 1 ? 123456789 : 100540000000;
            report.isPaused = i == 1;
            report.method = i == 1 ? Kinefin::PlaybackSource::Method::Transcode
                                   : Kinefin::PlaybackSource::Method::Direct;
            QVERIFY(client.reportPlayback(report));
            QTRY_COMPARE(server.reportLog.size(), i + 1);
            QTRY_COMPARE(settled.size(), i + 1);
        }
        for (int i = 0; i < 3; ++i) {
            const auto &entry = server.reportLog.at(i);
            QCOMPARE(entry.route, routes.at(i));
            QVERIFY(entry.contentType.startsWith("application/json"));
            QVERIFY(entry.auth.contains(kTokenField));
            QVERIFY(!entry.body.contains(kFixtureToken));
            QCOMPARE(QJsonDocument::fromJson(entry.body).object(),
                     QJsonDocument::fromJson(fixture(goldens.at(i))).object());
        }
        QVERIFY(!client.hasPendingPlaybackReports());
    }

    void progressCoalescesBehindTheReportInFlight()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdReports = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        const auto send = [&](Kinefin::PlaybackReport::Kind kind, qint64 ticks,
                              const QString &session) {
            Kinefin::PlaybackReport report;
            report.kind = kind;
            report.itemId = kPlayItem;
            report.mediaSourceId = QStringLiteral("aaaa");
            report.playSessionId = session;
            report.positionTicks = ticks;
            return client.reportPlayback(report);
        };
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Start, 0, QStringLiteral("s1")));
        QTRY_COMPARE(server.reportLog.size(), 1);
        for (qint64 ticks : {1, 2, 3})
            QVERIFY(send(Kinefin::PlaybackReport::Kind::Progress, ticks, QStringLiteral("s1")));
        // One request at a time: nothing else left while the Start is unanswered
        QTest::qWait(100);
        QCOMPARE(server.reportLog.size(), 1);
        server.holdReports = false;
        server.releaseHeld();
        QTRY_COMPARE(settled.size(), 1);
        QCOMPARE(server.reportLog.size(), 2);
        QCOMPARE(QJsonDocument::fromJson(server.reportLog.at(1).body)
                     .object()
                     .value(QStringLiteral("PositionTicks"))
                     .toVariant()
                     .toLongLong(),
                 3);
    }

    void stoppedDropsQueuedProgressAndKeepsOrderAcrossSessions()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdReports = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        const auto send = [&](Kinefin::PlaybackReport::Kind kind, const QString &session) {
            Kinefin::PlaybackReport report;
            report.kind = kind;
            report.itemId = kPlayItem;
            report.mediaSourceId = QStringLiteral("aaaa");
            report.playSessionId = session;
            return client.reportPlayback(report);
        };
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Start, QStringLiteral("s1")));
        QTRY_COMPARE(server.reportLog.size(), 1);
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Progress, QStringLiteral("s1")));
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Stopped, QStringLiteral("s1")));
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Start, QStringLiteral("s2")));
        server.holdReports = false;
        server.releaseHeld();
        QTRY_COMPARE(settled.size(), 1);
        // The old session's Stopped precedes the new session's Start; the queued Progress is gone
        QStringList sequence;
        for (const auto &entry : server.reportLog) {
            sequence << QString::fromLatin1(entry.route.mid(entry.route.lastIndexOf('/') + 1))
                            + QLatin1Char(':')
                            + QJsonDocument::fromJson(entry.body)
                                  .object()
                                  .value(QStringLiteral("PlaySessionId"))
                                  .toString();
        }
        QCOMPARE(sequence, (QStringList{QStringLiteral("Playing:s1"), QStringLiteral("Stopped:s1"),
                                        QStringLiteral("Playing:s2")}));
    }

    void onlyStoppedIsRetriedAndOnlyOnce()
    {
        const auto run = [](Kinefin::PlaybackReport::Kind kind, int status, bool onlyFirst) {
            FakeJellyfin server;
            if (!server.listen())
                return -1;
            server.reportStatus = onlyFirst ? 204 : status;
            server.firstStoppedStatus = onlyFirst ? status : 0;
            Kinefin::JellyfinClient client;
            client.setPlaybackReportRetryDelay(std::chrono::milliseconds(30));
            if (!login(client, server))
                return -1;
            QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
            Kinefin::PlaybackReport report;
            report.kind = kind;
            report.itemId = kPlayItem;
            report.mediaSourceId = QStringLiteral("aaaa");
            report.playSessionId = QStringLiteral("s1");
            if (!client.reportPlayback(report)
                || !QTest::qWaitFor([&] { return settled.size() == 1; }, 5000))
                return -2;
            QTest::qWait(150); // a stray second retry would show up here
            return int(server.reportLog.size());
        };
        using Kind = Kinefin::PlaybackReport::Kind;
        QCOMPARE(run(Kind::Stopped, 503, true), 2);  // 503 once: retried and delivered
        QCOMPARE(run(Kind::Stopped, 503, false), 2); // 503 forever: one retry, then dropped
        QCOMPARE(run(Kind::Stopped, 502, true), 2);
        QCOMPARE(run(Kind::Stopped, 504, true), 2);
        QCOMPARE(run(Kind::Stopped, 400, false), 1); // not a transient status
        QCOMPARE(run(Kind::Stopped, 500, false), 1);
        QCOMPARE(run(Kind::Start, 503, false), 1);    // Start would count a second play
        QCOMPARE(run(Kind::Progress, 503, false), 1); // the next Progress replaces it
    }

    void reportRedirectIsNotFollowedOrRetried()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.redirectReports = true;
        Kinefin::JellyfinClient client;
        client.setPlaybackReportRetryDelay(std::chrono::milliseconds(30));
        QVERIFY(login(client, server));
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        Kinefin::PlaybackReport report;
        report.kind = Kinefin::PlaybackReport::Kind::Stopped;
        report.itemId = kPlayItem;
        report.mediaSourceId = QStringLiteral("aaaa");
        report.playSessionId = QStringLiteral("s1");
        QVERIFY(client.reportPlayback(report));
        QTRY_COMPARE(settled.size(), 1);
        QTest::qWait(150);
        QCOMPARE(server.reportLog.size(), 1);
        QVERIFY(client.isAuthenticated());
    }

    void report401ExpiresTheSessionAndDropsTheQueue()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdReports = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        const auto send = [&](Kinefin::PlaybackReport::Kind kind) {
            Kinefin::PlaybackReport report;
            report.kind = kind;
            report.itemId = kPlayItem;
            report.mediaSourceId = QStringLiteral("aaaa");
            report.playSessionId = QStringLiteral("s1");
            return client.reportPlayback(report);
        };
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Start));
        QTRY_COMPARE(server.reportLog.size(), 1);
        QVERIFY(send(Kinefin::PlaybackReport::Kind::Progress));
        server.reportStatus = 401;
        server.holdReports = false;
        server.releaseHeld();
        QTRY_COMPARE(expired.size(), 1);
        QTest::qWait(100);
        QCOMPARE(server.reportLog.size(), 1); // the queued Progress never went out
        QVERIFY(!client.hasPendingPlaybackReports());
        QCOMPARE(settled.size(), 0);
        QVERIFY(!client.isAuthenticated());
    }

    void disconnectDropsPendingReportsQuietly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdReports = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy settled(&client, &Kinefin::JellyfinClient::playbackReportsSettled);
        Kinefin::PlaybackReport report;
        report.kind = Kinefin::PlaybackReport::Kind::Start;
        report.itemId = kPlayItem;
        report.mediaSourceId = QStringLiteral("aaaa");
        report.playSessionId = QStringLiteral("s1");
        QVERIFY(client.reportPlayback(report));
        QTRY_COMPARE(server.reportLog.size(), 1);
        report.kind = Kinefin::PlaybackReport::Kind::Progress;
        QVERIFY(client.reportPlayback(report));
        QVERIFY(client.hasPendingPlaybackReports());
        client.disconnectFromServer();
        QVERIFY(!client.hasPendingPlaybackReports());
        server.holdReports = false;
        server.releaseHeld();
        QTest::qWait(150);
        QCOMPARE(settled.size(), 0);
        QCOMPARE(server.reportLog.size(), 1);
    }

    void reportsAreRefusedWithoutARequest()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        Kinefin::PlaybackReport report;
        report.itemId = kPlayItem;
        report.mediaSourceId = QStringLiteral("aaaa");
        report.playSessionId = QStringLiteral("s1");
        QVERIFY(!client.reportPlayback(report)); // not authenticated
        QVERIFY(!client.reportCapabilities());
        QVERIFY(login(client, server));
        report.positionTicks = -1;
        QVERIFY(!client.reportPlayback(report));
        report.positionTicks = 0;
        report.itemId = QStringLiteral("a/b");
        QVERIFY(!client.reportPlayback(report));
        QTest::qWait(100);
        QCOMPARE(server.reportLog.size(), 0);
    }

    void playbackInfoRejectsBadInputWithoutARequest()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        const QJsonObject profile = Kinefin::buildDeviceProfile({});
        // Not authenticated yet
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, profile));
        QVERIFY(client.streamAuthorization().isEmpty());
        QVERIFY(login(client, server));
        QVERIFY(!client.requestPlaybackInfo(QStringLiteral("a/b"), 0, profile));
        QVERIFY(!client.requestPlaybackInfo(QString(), 0, profile));
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, -1, profile));
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, {}));
        QVERIFY(!client.requestPlaybackInfo(kPlayItem, 0, profile, 0));
        QTest::qWait(100);
        QCOMPARE(server.playbackInfoRequests, 0);
    }

    void webSocketRequestDerivation()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(prepare(client, server));
        // Without a session there is no socket request at all, not even a URL to leak
        QVERIFY(client.webSocketRequest().url().isEmpty());
        QVERIFY(login(client, server));
        const QNetworkRequest socketRequest = client.webSocketRequest();
        // The loopback transport keeps plain ws for the /socket path of the base; the token travels only in the header
        const QUrl expected = QUrl(QStringLiteral("ws://127.0.0.1:%1%2")
                                       .arg(server.url().port())
                                       .arg(QStringLiteral("/jellyfin/socket")));
        QCOMPARE(socketRequest.url(), expected);
        QVERIFY(socketRequest.url().query().isEmpty());
        QVERIFY(socketRequest.rawHeader(QByteArray("Authorization")).contains(kTokenField));
        client.disconnectFromServer();
        QVERIFY(client.webSocketRequest().url().isEmpty());
        QVERIFY(!client.webSocketRequest().hasRawHeader(QByteArray("Authorization")));
    }

    void verifySession401Expires()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        // Anything but a 401 stays silent
        QVERIFY(client.verifySession());
        QTRY_COMPARE(server.usersMeRequests, 1);
        QVERIFY(server.lastUsersMeAuth.contains(kTokenField));
        QVERIFY(client.isAuthenticated());
        QCOMPARE(expired.count(), 0);
        // The 401 expires the session and forgets the token
        server.denyUsersMe = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(expired.count(), 1);
        QCOMPARE(cleared.count(), 1);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(client.userId().isEmpty());
        // Without a session the re-check cannot even be sent
        QVERIFY(!client.verifySession());
        QVERIFY(client.webSocketRequest().url().isEmpty());
    }

    void credentialsClearedOnEveryTokenLoss()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        // Loss 1: a 401 on an authenticated route
        server.denyViews = true;
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(cleared.count(), 1);
        // Loss 2: an explicit logout
        QVERIFY(login(client, server));
        QCOMPARE(cleared.count(), 1); // the fresh login had nothing left to forget
        client.disconnectFromServer();
        QCOMPARE(cleared.count(), 2);
        // Loss 3: destruction while a token is still held
        bool destroyedClear = false;
        connect(&client, &Kinefin::JellyfinClient::credentialsCleared, this,
                [&destroyedClear] { destroyedClear = true; });
        {
            Kinefin::JellyfinClient dying;
            connect(&dying, &Kinefin::JellyfinClient::credentialsCleared, this,
                    [&destroyedClear] { destroyedClear = true; });
            QVERIFY(login(dying, server));
        }
        QVERIFY(destroyedClear);
    }

    // --- listings (browse, home rows, series, search, sessions) ---

    void browseEnvelopeFailuresFailClosed()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        // Pagination: a TotalRecordCount smaller than Items.size() is refused, the exact failure fetchUserViews enforces
        server.listingRawBody.insert(
            QStringLiteral("Items"),
            QByteArrayLiteral("{\"Items\":[{\"Id\":\"t1\"}],\"TotalRecordCount\":0}"));
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(2).toString(),
                 QStringLiteral("Invalid listing pagination"));
        QCOMPARE(ready.size(), 0);
        // Malformed payload: an array where the envelope must be
        server.listingRawBody.insert(QStringLiteral("Items"), QByteArrayLiteral("[1,2]"));
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(2).toString(), QStringLiteral("Invalid listing response"));
        QCOMPARE(ready.size(), 0);
        // A 401 expires the session; the listing failure signal carries fixed English
        server.denyListings = true;
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failures.size(), 3);
        QCOMPARE(failures.constLast().at(1).toInt(), 401);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(ready.size(), 0);
        // A redirect is never followed: the identity stays on the resolved base
        QVERIFY(login(client, server));
        server.redirectListings = true;
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(failures.size(), 4);
        QCOMPARE(failures.constLast().at(1).toInt(), 302);
        QCOMPARE(ready.size(), 0);
    }

    void browseSupersedeKeepsOneOutstandingReply()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        // The second listing is held after it fully transmitted; the third one supersedes it by aborting the held reply. (Superseding a request during its connect phase queues Qt network internals out of the test's control, so the superseded reply is always one that already went out)
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(ready.size(), 1); // the unheld first answer
        server.holdFirstListings = 1;
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(server.listingRequests, 2); // the held request fully sent
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(ready.size(), 2); // the third, immediate answer
        server.releaseHeld();
        QTest::qWait(100);
        QCOMPARE(ready.size(), 2); // the late aborted reply stays silent
        QCOMPARE(failures.size(), 0);
        // A different family is not superseded by an Items call: both stay answerable
        QSignalSpy sessions(&client, &Kinefin::JellyfinClient::sessionsReady);
        QVERIFY(client.fetchSessions(false));
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(sessions.size(), 1);
        QTRY_COMPARE(ready.size(), 3); // a new Items listing is not superseded
    }

    void browseDisconnectCancelsListingsQuietly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        server.holdListings = true;
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QVERIFY(client.fetchSessions(false));
        client.disconnectFromServer();
        server.releaseHeld();
        QTest::qWait(100);
        QCOMPARE(ready.size(), 0);
        QCOMPARE(failures.size(), 0);
        // Nothing can be listed while disconnected
        QVERIFY(!client.fetchItems(Kinefin::ItemQuery()));
        QVERIFY(!client.fetchSessions(false));
    }

    void homeRowsResumeLatestNextUp()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy resume(&client, &Kinefin::JellyfinClient::resumeItemsReady);
        QSignalSpy latest(&client, &Kinefin::JellyfinClient::latestItemsReady);
        QSignalSpy nextUp(&client, &Kinefin::JellyfinClient::nextUpReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        // Continue Watching: /UserItems/Resume with the video media type, upstream shape
        QVERIFY(client.fetchResumeItems(12));
        QTRY_COMPARE(resume.size(), 1);
        QJsonArray items = resume.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(1).toObject().value(QStringLiteral("SeriesId")).toString(),
                 QStringLiteral("aa11bb22cc33dd44ee55ff6677889900"));
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Resume")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("mediaTypes")), QStringLiteral("Video"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("12"));
        QVERIFY(wire.queryItemValue(QStringLiteral("userId"))
                    .contains(QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a")));
        // Recently Added: the bare-array /Items/Latest, per library
        QVERIFY(client.fetchLatestItems(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 8));
        QTRY_COMPARE(latest.size(), 1);
        items = latest.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 3);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Type")).toString(),
                 QStringLiteral("Series")); // upstream's groupItems shape: series first
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Latest")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")),
                 QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("8"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("isPlayed")));
        // The optional played filter rides as given, on its own channel
        QVERIFY(client.fetchLatestItems(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 8, 0,
                                        false));
        QTRY_COMPARE(latest.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Latest")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("isPlayed")), QStringLiteral("false"));
        // Next Up: /Shows/NextUp with the rewatch and cutoff knobs
        QVERIFY(client.fetchNextUp({}, {}, QStringLiteral("2025-11-10"), false, 15));
        QTRY_COMPARE(nextUp.size(), 1);
        items = nextUp.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("IndexNumber")).toInt(), 6);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("NextUp")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("nextUpDateCutoff")),
                 QStringLiteral("2025-11-10"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("enableRewatching")), QStringLiteral("false"));
        QVERIFY(wire.queryItemValue(QStringLiteral("seriesId")).isEmpty());
        QCOMPARE(failures.size(), 0);
    }

    void browseItemsComposeAndAnswer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        Kinefin::ItemQuery query;
        query.parentId = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        query.includeItemTypes = QStringLiteral("Movie,Series");
        query.sortBy = QStringLiteral("SortName");
        query.sortOrder = QStringLiteral("Descending");
        query.startIndex = 24;
        query.limit = 12;
        query.searchTerm = QStringLiteral("hollow interval");
        query.recursive = true;
        query.fields = {QStringLiteral("PrimaryImageAspectRatio"), QStringLiteral("Path"),
                        QStringLiteral("MediaSourceCount")};
        QVERIFY(client.fetchItems(query));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(failures.size(), 0);
        const QJsonArray items = ready.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(ready.constFirst().at(1).toInt(), 42);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Type")).toString(),
                 QStringLiteral("Movie"));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Items")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")),
                 QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("includeItemTypes")),
                 QStringLiteral("Movie,Series"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("sortBy")), QStringLiteral("SortName"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("sortOrder")), QStringLiteral("Descending"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("24"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("12"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("recursive")), QStringLiteral("true"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("searchTerm")),
                 QStringLiteral("hollow interval"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("fields")),
                 QStringLiteral("PrimaryImageAspectRatio,Path,MediaSourceCount"));
        QVERIFY(server.lastListingAuth.value(QStringLiteral("Items")).contains(kTokenField));
        // The auth header never rides in the URL
        QVERIFY(!QString::fromUtf8(server.lastListingRoute.value(QStringLiteral("Items")))
                     .contains(QLatin1String("Token")));
    }

    void browseItemsRefuseInvalidQueries()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        Kinefin::ItemQuery good;
        QVERIFY(client.fetchItems(good));
        QTRY_COMPARE(ready.size(), 1);
        // Bad parentId / id shapes, an unknown field and an unknown type are refused without a request; the server never sees a URL it would answer 400 with
        const auto run = [&](const Kinefin::ItemQuery &query) {
            const int before = server.listingRequests;
            QVERIFY(!client.fetchItems(query));
            QCOMPARE(server.listingRequests, before);
        };
        Kinefin::ItemQuery badParent = good;
        badParent.parentId = QStringLiteral("../etc/passwd");
        run(badParent);
        Kinefin::ItemQuery badType = good;
        badType.includeItemTypes = QStringLiteral("Movie,EvilType");
        run(badType);
        Kinefin::ItemQuery badField = good;
        badField.fields = {QStringLiteral("Path"), QStringLiteral("UserData")};
        run(badField); // UserData is not an ItemFields token on 12.4
        Kinefin::ItemQuery badSortOrder = good;
        badSortOrder.sortBy = QStringLiteral("SortName");
        badSortOrder.sortOrder = QStringLiteral("sideways");
        run(badSortOrder);
        Kinefin::ItemQuery badSortBy = good;
        badSortBy.sortBy = QStringLiteral("Sort,Na~me");
        run(badSortBy);
        Kinefin::ItemQuery badFilters = good;
        badFilters.filters = QStringLiteral("IsResumable,IsHaunted");
        run(badFilters);
        // The ids= form still checks every member against the id shape rule (a URL-safety guard, not a GUID checker): a space is refused without a request
        Kinefin::ItemQuery badIds = good;
        badIds.itemIds = {QStringLiteral("bad id")};
        run(badIds);
        QCOMPARE(failures.size(), 0);
        QCOMPARE(ready.size(), 1);
    }

    void browseItemsResolveIdsAndDropTheRest()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        server.listingFixtures.insert(QStringLiteral("Items"), QStringLiteral("movie_item"));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        Kinefin::ItemQuery query;
        query.parentId = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        query.searchTerm = QStringLiteral("arcturus");
        query.sortBy = QStringLiteral("SortName");
        query.itemIds = {QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                         QStringLiteral("9a8b7c6d5e4f3827160594a3b2c1d0e1")};
        query.limit = 5;
        QVERIFY(client.fetchItems(query));
        QTRY_COMPARE(ready.size(), 1);
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Items")));
        QCOMPARE(
            wire.queryItemValue(QStringLiteral("ids")),
            QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f,9a8b7c6d5e4f3827160594a3b2c1d0e1"));
        // The ids= form carries the fields only: the other members must not reach the wire
        QVERIFY(wire.queryItemValue(QStringLiteral("parentId")).isEmpty());
        QVERIFY(wire.queryItemValue(QStringLiteral("searchTerm")).isEmpty());
        QVERIFY(wire.queryItemValue(QStringLiteral("sortBy")).isEmpty());
        QVERIFY(wire.queryItemValue(QStringLiteral("limit")).isEmpty());
    }

    void seriesNavigationSeasonsAndEpisodes()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy seasons(&client, &Kinefin::JellyfinClient::seasonsReady);
        QSignalSpy episodes(&client, &Kinefin::JellyfinClient::episodesReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchSeasons(QStringLiteral("aa11bb22cc33dd44ee55ff6677889900")));
        QTRY_COMPARE(seasons.size(), 1);
        QCOMPARE(seasons.constFirst().constFirst().value<QJsonArray>().size(), 3);
        QCOMPARE(seasons.constFirst().at(1).toInt(), 3);
        QCOMPARE(seasons.constFirst().at(2).toInt(), 0); // the default channel
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Seasons")));
        QVERIFY(
            server.lastListingRoute.value(QStringLiteral("Seasons"))
                .contains(QByteArrayLiteral("/Shows/aa11bb22cc33dd44ee55ff6677889900/Seasons?")));
        QVERIFY(wire.queryItemValue(QStringLiteral("userId"))
                    .contains(QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a")));
        QVERIFY(wire.queryItemValue(QStringLiteral("enableImageTypes"))
                    .contains(QStringLiteral("Primary")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("imageTypeLimit")), QStringLiteral("1"));
        QVERIFY(client.fetchEpisodes(QStringLiteral("aa11bb22cc33dd44ee55ff6677889900"),
                                     QStringLiteral("11aa22bb33cc44dd55ee66ff778899aa"), 6, 40));
        QTRY_COMPARE(episodes.size(), 1);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Episodes")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("seasonId")),
                 QStringLiteral("11aa22bb33cc44dd55ee66ff778899aa"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("6"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("40"));
        // Only the field the rows show beyond the defaults, and the image types the cards use
        QCOMPARE(wire.queryItemValue(QStringLiteral("fields")), QStringLiteral("Overview"));
        QVERIFY(wire.queryItemValue(QStringLiteral("enableImageTypes"))
                    .contains(QStringLiteral("Backdrop")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("imageTypeLimit")), QStringLiteral("1"));
        // An empty seasonId asks for every season, unpaged:
        QVERIFY(
            client.fetchEpisodes(QStringLiteral("aa11bb22cc33dd44ee55ff6677889900"), {}, -1, -1));
        QTRY_COMPARE(episodes.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Episodes")));
        QVERIFY(wire.queryItemValue(QStringLiteral("seasonId")).isEmpty());
        QVERIFY(wire.queryItemValue(QStringLiteral("limit")).isEmpty());
        // Bad ids are refused without a request (the id shape rule, not a GUID check); a 401 expires the session
        QVERIFY(!client.fetchSeasons(QStringLiteral("no no")));
        QVERIFY(!client.fetchEpisodes(QStringLiteral("aa11bb22cc33dd44ee55ff6677889900"),
                                      QStringLiteral("../x"), 0, 10));
        QCOMPARE(failures.size(), 0);
        server.denyListings = true;
        QVERIFY(client.fetchSeasons(QStringLiteral("aa11bb22cc33dd44ee55ff6677889900")));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constLast().at(1).toInt(), 401);
        QTRY_COMPARE(seasons.size(), 1); // no new ready signal
        QVERIFY(!client.isAuthenticated());
    }

    // The episodes the server only knows of (missing and unaired, LocationType Virtual) are asked away from every listing of episodes, and let in only when a list asks for them or a filter does
    void virtualEpisodesAreLeftOutUnlessAskedFor()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString series = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
        QSignalSpy episodes(&client, &Kinefin::JellyfinClient::episodesReady);
        QSignalSpy items(&client, &Kinefin::JellyfinClient::itemsReady);
        const auto wire = [&server](const QString &family) {
            return FakeJellyfin::capturedListingQuery(server.lastListingRoute.value(family));
        };
        const QString isMissing = QStringLiteral("isMissing");
        // The route of a series lists them for every user: playback, queues and downloads never want them
        QVERIFY(client.fetchEpisodes(series, {}, 0, 10));
        QTRY_COMPARE(episodes.size(), 1);
        QCOMPARE(wire(QStringLiteral("Episodes")).queryItemValue(isMissing),
                 QStringLiteral("false"));
        QVERIFY(client.fetchEpisodes(series, {}, 0, 10, 0, true));
        QTRY_COMPARE(episodes.size(), 2);
        QCOMPARE(wire(QStringLiteral("Episodes")).queryItemValue(isMissing),
                 QStringLiteral("false"));
        // A list that asks for them gets them, and says so in no other way than the missing parameter
        QVERIFY(client.fetchEpisodes(series, {}, 0, 10, 0, false, true));
        QTRY_COMPARE(episodes.size(), 3);
        QVERIFY(!wire(QStringLiteral("Episodes")).hasQueryItem(isMissing));

        // The general listing leaves them out of any query that names the Episode type
        Kinefin::ItemQuery query;
        query.includeItemTypes = QStringLiteral("Movie,Episode");
        int sent = 0;
        const auto fetch = [&](const Kinefin::ItemQuery &q) {
            const bool ok = client.fetchItems(q);
            ++sent;
            return ok && QTest::qWaitFor([&] { return items.size() == sent; }, 5000);
        };
        QVERIFY(fetch(query));
        QCOMPARE(wire(QStringLiteral("Items")).queryItemValue(isMissing), QStringLiteral("false"));
        // A filter that asks for them wins
        Kinefin::ItemQuery missing;
        missing.includeItemTypes = QStringLiteral("Episode");
        missing.isMissing = true;
        QVERIFY(fetch(missing));
        QCOMPARE(wire(QStringLiteral("Items")).queryItemValue(isMissing), QStringLiteral("true"));
        Kinefin::ItemQuery unaired;
        unaired.includeItemTypes = QStringLiteral("Episode");
        unaired.isUnaired = true;
        QVERIFY(fetch(unaired));
        QVERIFY(!wire(QStringLiteral("Items")).hasQueryItem(isMissing));
        QCOMPARE(wire(QStringLiteral("Items")).queryItemValue(QStringLiteral("isUnaired")),
                 QStringLiteral("true"));
        // A listing of other types, and one by ids, is left as it is
        Kinefin::ItemQuery movies;
        movies.includeItemTypes = QStringLiteral("Movie,Series");
        QVERIFY(fetch(movies));
        QVERIFY(!wire(QStringLiteral("Items")).hasQueryItem(isMissing));
        // Videos of any type, as a library's Shuffle asks for, can be episodes
        Kinefin::ItemQuery videos;
        videos.parentId = series;
        videos.mediaTypes = QStringLiteral("Video");
        QVERIFY(fetch(videos));
        QCOMPARE(wire(QStringLiteral("Items")).queryItemValue(isMissing), QStringLiteral("false"));
        Kinefin::ItemQuery byIds;
        byIds.itemIds = {series};
        byIds.includeItemTypes = QStringLiteral("Episode");
        QVERIFY(fetch(byIds));
        QVERIFY(!wire(QStringLiteral("Items")).hasQueryItem(isMissing));

        // A cleared session forgets the saved option
        client.setDisplayMissingEpisodes(true);
        QVERIFY(client.displayMissingEpisodes());
        server.denyListings = true;
        QVERIFY(client.fetchSeasons(series));
        QTRY_VERIFY(!client.isAuthenticated());
        QVERIFY(!client.displayMissingEpisodes());
    }

    void seasonsAndEpisodesKeepOneRequestPerChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString series = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
        QSignalSpy seasons(&client, &Kinefin::JellyfinClient::seasonsReady);
        QSignalSpy episodes(&client, &Kinefin::JellyfinClient::episodesReady);
        // Two channels of one family are two requests in flight, each answered with its own channel
        QVERIFY(client.fetchSeasons(series, 80001));
        QVERIFY(client.fetchSeasons(series, 80002));
        QVERIFY(client.fetchEpisodes(series, {}, 0, 10, 80001));
        QTRY_COMPARE(seasons.size(), 2);
        QTRY_COMPARE(episodes.size(), 1);
        QSet<int> channels;
        for (const QList<QVariant> &arguments : seasons)
            channels.insert(arguments.at(2).toInt());
        QCOMPARE(channels, (QSet<int>{80001, 80002}));
        QCOMPARE(episodes.constFirst().at(2).toInt(), 80001);
        // A released channel emits nothing for the request it still had
        seasons.clear();
        server.holdListings = true;
        QVERIFY(client.fetchSeasons(series, 80003));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Seasons")).size(), 3);
        client.releaseListingChannel(80003);
        server.holdListings = false;
        QTest::qWait(200);
        QCOMPARE(seasons.size(), 0);
    }

    void genreIdsRideCommaDelimitedAndBadOnesAreRefused()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        const QString sciFi = QStringLiteral("aa00000000000000000000000000ff01");
        const QString mystery = QStringLiteral("bb00000000000000000000000000ff02");
        Kinefin::ItemQuery query;
        query.genreIds = {sciFi, mystery};
        QVERIFY(client.fetchItems(query));
        QTRY_COMPARE(ready.size(), 1);
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Items")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("genreIds"), QUrl::FullyDecoded),
                 sciFi + QLatin1Char(',') + mystery);
        const auto run = [&](const QStringList &ids) {
            const int before = server.listingRequests;
            Kinefin::ItemQuery bad;
            bad.genreIds = ids;
            QVERIFY(!client.fetchItems(bad));
            QCOMPARE(server.listingRequests, before);
        };
        run({sciFi, QStringLiteral("Science Fiction")});
        run({QStringLiteral("a|b")});
        QStringList tooMany;
        for (int i = 0; i < Kinefin::MaxGenreIds + 1; ++i)
            tooMany.append(QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('e')));
        run(tooMany);
    }

    void genresAndFiltersCarryTheItemKindsOfALibrary()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy genres(&client, &Kinefin::JellyfinClient::genresReady);
        QSignalSpy filters(&client, &Kinefin::JellyfinClient::filtersReady);
        const QString library = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        QVERIFY(client.fetchGenres(library, 0, 20, QStringLiteral("Series")));
        QTRY_COMPARE(genres.size(), 1);
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Genres")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("includeItemTypes")), QStringLiteral("Series"));
        QVERIFY(client.fetchFilters(library, QStringLiteral("Movie")));
        QTRY_COMPARE(filters.size(), 1);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Filters")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("includeItemTypes")), QStringLiteral("Movie"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("recursive")), QStringLiteral("true"));
        const int before = server.listingRequests;
        QVERIFY(!client.fetchGenres(library, 0, 20, QStringLiteral("Movie,EvilType")));
        QVERIFY(!client.fetchFilters(library, QStringLiteral("Movie,EvilType")));
        QCOMPARE(server.listingRequests, before);
    }

    void filtersAndGenresCarryTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy genres(&client, &Kinefin::JellyfinClient::genresReady);
        QSignalSpy filters(&client, &Kinefin::JellyfinClient::filtersReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        // Two channels of one family are two requests in flight, an empty parent sends none
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Series"), 1028));
        QVERIFY(client.fetchFilters({}, QStringLiteral("Movie"), 6));
        QVERIFY(client.fetchFilters({}, QStringLiteral("Series"), 7));
        QTRY_COMPARE(genres.size(), 2);
        QTRY_COMPARE(filters.size(), 2);
        QCOMPARE(QSet<int>({genres.at(0).at(2).toInt(), genres.at(1).at(2).toInt()}),
                 (QSet<int>{1027, 1028}));
        QCOMPARE(QSet<int>({filters.at(0).at(1).toInt(), filters.at(1).at(1).toInt()}),
                 (QSet<int>{6, 7}));
        for (const QByteArray &route : server.listingRoutes.value(QStringLiteral("Genres"))
                                           + server.listingRoutes.value(QStringLiteral("Filters")))
            QVERIFY2(!route.contains("parentId="), route.constData());
        // The same channel again supersedes the pending request of that channel only
        genres.clear();
        server.holdFirstListings = 1;
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Genres")).size(), 3);
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QTRY_COMPARE(genres.size(), 1);
        QCOMPARE(genres.constFirst().at(2).toInt(), 1027);
        // A failure names its channel
        server.listingStatus.insert(QStringLiteral("Filters"), 500);
        QVERIFY(client.fetchFilters({}, QStringLiteral("Movie"), 7));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Filters"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 7);
        server.listingStatus.clear();
        server.listingStatus.insert(QStringLiteral("Genres"), 500);
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("Genres"));
        QCOMPARE(failures.constLast().at(3).toInt(), 1027);
    }

    void releaseDropsGenresAndFilters()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy genres(&client, &Kinefin::JellyfinClient::genresReady);
        QSignalSpy filters(&client, &Kinefin::JellyfinClient::filtersReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        server.holdListings = true;
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QVERIFY(client.fetchFilters({}, QStringLiteral("Movie"), 1027));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Genres")).size(), 1);
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Filters")).size(), 1);
        client.releaseListingChannel(1027);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(genres.size(), 0);
        QCOMPARE(filters.size(), 0);
        QCOMPARE(failures.size(), 0);
        // The channel is usable again
        QVERIFY(client.fetchGenres({}, 0, 20, QStringLiteral("Movie"), 1027));
        QTRY_COMPARE(genres.size(), 1);
    }

    void similarGenresFiltersSessions()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy similar(&client, &Kinefin::JellyfinClient::similarItemsReady);
        QSignalSpy genres(&client, &Kinefin::JellyfinClient::genresReady);
        QSignalSpy filters(&client, &Kinefin::JellyfinClient::filtersReady);
        QSignalSpy sessions(&client, &Kinefin::JellyfinClient::sessionsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchSimilarItems(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 12));
        QTRY_COMPARE(similar.size(), 1);
        QCOMPARE(similar.constFirst().at(1).toInt(), 2);
        QVERIFY(
            server.lastListingRoute.value(QStringLiteral("Similar"))
                .contains(QByteArrayLiteral("/Items/f0e1d2c3b4a5968778695a4b3c2d1e0f/Similar?")));
        QVERIFY(!client.fetchSimilarItems(QStringLiteral("bad id"), 10));
        QVERIFY(client.fetchGenres(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 0, 30));
        QTRY_COMPARE(genres.size(), 1);
        const QJsonArray genreItems = genres.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(genreItems.size(), 3);
        QCOMPARE(genreItems.at(0).toObject().value(QStringLiteral("Name")).toString(),
                 QStringLiteral("Science Fiction"));
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Genres")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("30"));
        QVERIFY(client.fetchFilters(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01")));
        QTRY_COMPARE(filters.size(), 1);
        const QJsonObject filterObject = filters.constFirst().constFirst().value<QJsonObject>();
        QCOMPARE(filterObject.value(QStringLiteral("Genres")).toArray().size(), 3);
        QCOMPARE(filterObject.value(QStringLiteral("Tags")).toArray().size(), 3);
        QCOMPARE(filterObject.value(QStringLiteral("AudioLanguages")).toArray().size(), 2);
        QCOMPARE(filterObject.value(QStringLiteral("SubtitleLanguages")).toArray().size(), 1);
        QVERIFY(client.fetchSessions(true));
        QTRY_COMPARE(sessions.size(), 1);
        const QJsonArray sessionItems = sessions.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(sessionItems.size(), 2);
        QVERIFY(server.lastListingRoute.value(QStringLiteral("Sessions"))
                    .contains(QByteArrayLiteral("controllableByUserId=")));
        QVERIFY(client.fetchSessions(false));
        QTRY_COMPARE(sessions.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Sessions")));
        QVERIFY(wire.queryItemValue(QStringLiteral("controllableByUserId")).isEmpty());
        // The bare-array validation refuses an object or a nested array
        server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("{\"x\":1}"));
        QVERIFY(client.fetchSessions(false));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(sessions.size(), 2);
        server.listingRawBody.insert(QStringLiteral("Sessions"),
                                     QByteArrayLiteral("[{},{\"a\":[]},1]"));
        QVERIFY(client.fetchSessions(false));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(sessions.size(), 2);
    }

    void listingChannelsRunSideBySideAndSupersedePerChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy latest(&client, &Kinefin::JellyfinClient::latestItemsReady);
        // Two channels of one family are two requests in flight, each answered with its own channel
        QVERIFY(client.fetchLatestItems(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 5, 1));
        QVERIFY(client.fetchLatestItems(QStringLiteral("7f1b8f4b3e2148c5a8f2b7c9d0e1f2a3"), 5, 2));
        QTRY_COMPARE(latest.size(), 2);
        QSet<int> channels;
        for (const QList<QVariant> &arguments : latest)
            channels.insert(arguments.at(1).toInt());
        QCOMPARE(channels, (QSet<int>{1, 2}));
        QCOMPARE(server.listingRoutes.value(QStringLiteral("Latest")).size(), 2);

        // The same channel again supersedes the pending request and emits only once
        latest.clear();
        server.holdFirstListings = 1;
        QVERIFY(client.fetchLatestItems(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 5, 1));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Latest")).size(), 3);
        QVERIFY(client.fetchLatestItems(QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"), 5, 1));
        QTRY_COMPARE(latest.size(), 1);
        QCOMPARE(latest.constFirst().at(1).toInt(), 1);
        QTest::qWait(200);
        QCOMPARE(latest.size(), 1);
    }

    void similarItemsTakeAChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy similar(&client, &Kinefin::JellyfinClient::similarItemsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(
            client.fetchSimilarItems(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 5, 70000));
        QVERIFY(
            client.fetchSimilarItems(QStringLiteral("c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7"), 5, 70001));
        QTRY_COMPARE(similar.size(), 2);
        QSet<int> channels;
        for (const QList<QVariant> &arguments : similar)
            channels.insert(arguments.at(2).toInt());
        QCOMPARE(channels, (QSet<int>{70000, 70001}));
        server.listingStatus.insert(QStringLiteral("Similar"), 500);
        QVERIFY(
            client.fetchSimilarItems(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 5, 70002));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Similar"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 70002);
    }

    void specialFeaturesAreABareArrayOnTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy extras(&client, &Kinefin::JellyfinClient::specialFeaturesReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(
            client.fetchSpecialFeatures(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 70000));
        QTRY_COMPARE(extras.size(), 1);
        QCOMPARE(extras.constFirst().at(1).toInt(), 70000);
        const QJsonArray items = extras.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("ExtraType")).toString(),
                 QStringLiteral("BehindTheScenes"));
        // The route of the item, with the user and nothing else: the server pages nothing here
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("SpecialFeatures"));
        QVERIFY(route.contains(
            QByteArrayLiteral("/Items/f0e1d2c3b4a5968778695a4b3c2d1e0f/SpecialFeatures?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 1);
        QVERIFY(!wire.queryItemValue(QStringLiteral("userId")).isEmpty());
        QVERIFY(!client.fetchSpecialFeatures(QStringLiteral("bad id")));
        // An envelope is not the bare array the route answers
        server.listingRawBody.insert(QStringLiteral("SpecialFeatures"),
                                     QByteArrayLiteral("{\"Items\":[]}"));
        QVERIFY(
            client.fetchSpecialFeatures(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 70002));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("SpecialFeatures"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 70002);
        QCOMPARE(extras.size(), 1);
        // A released channel answers nobody
        server.listingRawBody.remove(QStringLiteral("SpecialFeatures"));
        server.holdListings = true;
        QVERIFY(
            client.fetchSpecialFeatures(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"), 70004));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("SpecialFeatures")).size(), 3);
        client.releaseListingChannel(70004);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(extras.size(), 1);
        QCOMPARE(failures.size(), 1);
    }

    void itemCollectionsAreAnEnvelopeOnTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.listingFixtures.insert(QStringLiteral("ItemCollections"),
                                      QStringLiteral("item_collections"));
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy collections(&client, &Kinefin::JellyfinClient::itemCollectionsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QString movie = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
        QVERIFY(client.fetchItemCollections(movie, 100, 70000));
        QTRY_COMPARE(collections.size(), 1);
        QCOMPARE(collections.constFirst().at(1).toInt(), 2);
        QCOMPARE(collections.constFirst().at(2).toInt(), 70000);
        const QJsonArray items = collections.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Type")).toString(),
                 QStringLiteral("BoxSet"));
        // The route of the item, with the cap and the user and nothing else
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("ItemCollections"));
        QVERIFY(route.contains(
            QByteArray(QByteArrayLiteral("/Items/") + movie.toLatin1() + "/Collections?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 2);
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(!route.contains("token"));
        QVERIFY(!client.fetchItemCollections(QStringLiteral("bad id"), 100, 70000));
        QVERIFY(!client.fetchItemCollections(movie, 0, 70000));

        // A bare array is not the envelope the route answers, and a failed request names its family and channel
        server.listingRawBody.insert(QStringLiteral("ItemCollections"), QByteArrayLiteral("[]"));
        QVERIFY(client.fetchItemCollections(movie, 100, 70002));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("ItemCollections"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 70002);
        server.listingRawBody.remove(QStringLiteral("ItemCollections"));
        server.listingStatus.insert(QStringLiteral("ItemCollections"), 404);
        QVERIFY(client.fetchItemCollections(movie, 100, 70002));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("ItemCollections"));
        QCOMPARE(failures.constLast().at(1).toInt(), 404);
        QCOMPARE(collections.size(), 1);

        // A released channel answers nobody
        server.listingStatus.remove(QStringLiteral("ItemCollections"));
        server.holdListings = true;
        QVERIFY(client.fetchItemCollections(movie, 100, 70004));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("ItemCollections")).size(), 4);
        client.releaseListingChannel(70004);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(collections.size(), 1);
        QCOMPARE(failures.size(), 2);
    }

    void additionalPartsAreAnEnvelopeOnTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy parts(&client, &Kinefin::JellyfinClient::additionalPartsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QString movie = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
        QVERIFY(client.fetchAdditionalParts(movie, 4097));
        QTRY_COMPARE(parts.size(), 1);
        QCOMPARE(parts.constFirst().at(1).toInt(), 1);
        QCOMPARE(parts.constFirst().at(2).toInt(), 4097);
        const QJsonArray items = parts.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 1);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Id")).toString(),
                 QStringLiteral("a2b2c2d2e2f20212223242526272829a"));
        // The route of the item, with the user and nothing else
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("AdditionalParts"));
        QVERIFY(route.contains(
            QByteArray(QByteArrayLiteral("/Videos/") + movie.toLatin1() + "/AdditionalParts?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 1);
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(!client.fetchAdditionalParts(QStringLiteral("bad id"), 4097));

        // A bare array is not the envelope the route answers, and a failed request names its family and channel
        server.listingRawBody.insert(QStringLiteral("AdditionalParts"), QByteArrayLiteral("[]"));
        QVERIFY(client.fetchAdditionalParts(movie, 4097));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("AdditionalParts"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 4097);

        // A released channel answers nobody
        server.listingRawBody.remove(QStringLiteral("AdditionalParts"));
        server.holdListings = true;
        QVERIFY(client.fetchAdditionalParts(movie, 4097));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("AdditionalParts")).size(), 3);
        client.releaseListingChannel(4097);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(parts.size(), 1);
        QCOMPARE(failures.size(), 1);
    }

    void introsAreAnEnvelopeOnTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy intros(&client, &Kinefin::JellyfinClient::introsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QString movie = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
        // A server without an intros plugin answers an empty list
        QVERIFY(client.fetchIntros(movie, 4097));
        QTRY_COMPARE(intros.size(), 1);
        QCOMPARE(intros.constFirst().at(1).toInt(), 0);
        QVERIFY(intros.constFirst().constFirst().value<QJsonArray>().isEmpty());
        server.listingFixtures.insert(QStringLiteral("Intros"), QStringLiteral("intros"));
        QVERIFY(client.fetchIntros(movie, 4097));
        QTRY_COMPARE(intros.size(), 2);
        QCOMPARE(intros.constLast().at(1).toInt(), 2);
        QCOMPARE(intros.constLast().at(2).toInt(), 4097);
        const QJsonArray items = intros.constLast().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Id")).toString(),
                 QStringLiteral("d5e5f5a5b5c50515253545556575859d"));
        // The route of the item, with the user and nothing else
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("Intros"));
        QVERIFY(route.contains(
            QByteArray(QByteArrayLiteral("/Items/") + movie.toLatin1() + "/Intros?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 1);
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(!client.fetchIntros(QStringLiteral("bad id"), 4097));

        // A bare array is not the envelope the route answers
        server.listingRawBody.insert(QStringLiteral("Intros"), QByteArrayLiteral("[]"));
        QVERIFY(client.fetchIntros(movie, 4097));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Intros"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 4097);
        QCOMPARE(intros.size(), 2);
    }

    // The themes of an item come inherited and shuffled, as one object parsed into ids and owners on the caller's channel
    void themeMediaAsksForInheritedShuffledThemes()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.fetchThemeMedia(QStringLiteral("11aa22bb33cc44dd55ee66ff778899aa"), 4098));
        QVERIFY(login(client, server));
        QSignalSpy themes(&client, &Kinefin::JellyfinClient::themeMediaReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QString season = QStringLiteral("11aa22bb33cc44dd55ee66ff778899aa");
        const QString series = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
        QVERIFY(client.fetchThemeMedia(season, 4098));
        QTRY_COMPARE(themes.size(), 1);
        QCOMPARE(themes.constFirst().at(0).toString(), season);
        QCOMPARE(themes.constFirst().at(2).toInt(), 4098);
        const auto media = themes.constFirst().at(1).value<Kinefin::ThemeMedia>();
        QCOMPARE(media.songIds, (QStringList{QStringLiteral("f8a8b8c8d8e80818283848586878889f"),
                                             QStringLiteral("09b9c9d9e9f90919293949596979899a")}));
        QCOMPARE(media.songOwnerId, series);
        QCOMPARE(media.videoIds, QStringList{QStringLiteral("a7b7c7d7e7f70717273747576777879a")});
        QCOMPARE(media.videoOwnerId, series);
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("ThemeMedia"));
        QVERIFY(route.contains(
            QByteArray(QByteArrayLiteral("/Items/") + season.toLatin1() + "/ThemeMedia?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 3);
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QCOMPARE(wire.queryItemValue(QStringLiteral("inheritFromParent")), QStringLiteral("true"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("sortBy")), QStringLiteral("Random"));
        QVERIFY(!client.fetchThemeMedia(QStringLiteral("bad id"), 4098));

        // An array is not the object the route answers, and a failed request names its family and channel
        server.listingRawBody.insert(QStringLiteral("ThemeMedia"), QByteArrayLiteral("[]"));
        QVERIFY(client.fetchThemeMedia(season, 4098));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("ThemeMedia"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 4098);
        QCOMPARE(themes.size(), 1);

        // A released channel answers nobody
        server.listingRawBody.remove(QStringLiteral("ThemeMedia"));
        server.holdListings = true;
        QVERIFY(client.fetchThemeMedia(season, 4098));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("ThemeMedia")).size(), 3);
        client.releaseListingChannel(4098);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(themes.size(), 1);
        QCOMPARE(failures.size(), 1);
    }

    // The parser keeps distinct valid ids up to the cap and an owner only when it is a valid id
    void parseThemeMediaKeepsValidIdsAndOwners()
    {
        const QString owner = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
        QJsonArray songs{QJsonObject{{QStringLiteral("Id"), QStringLiteral("../escape")}},
                         QJsonObject{{QStringLiteral("Id"), 42}}, QStringLiteral("not an object")};
        for (int i = 0; i < Kinefin::MaxThemeMediaIds + 10; ++i) {
            const QString id = QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('0'));
            songs.append(QJsonObject{{QStringLiteral("Id"), id}});
            songs.append(QJsonObject{{QStringLiteral("Id"), id}});
        }
        const QJsonObject reply{
            {QStringLiteral("ThemeSongsResult"),
             QJsonObject{{QStringLiteral("Items"), songs}, {QStringLiteral("OwnerId"), owner}}},
            {QStringLiteral("ThemeVideosResult"),
             QJsonObject{{QStringLiteral("Items"), QJsonArray{}},
                         {QStringLiteral("OwnerId"), QStringLiteral("not an id")}}}};
        const Kinefin::ThemeMedia media = Kinefin::parseThemeMedia(reply);
        QCOMPARE(media.songIds.size(), Kinefin::MaxThemeMediaIds);
        QCOMPARE(media.songIds.constFirst(), QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('0')));
        QCOMPARE(media.songIds.constLast(),
                 QStringLiteral("%1").arg(Kinefin::MaxThemeMediaIds, 32, 16, QLatin1Char('0')));
        QCOMPARE(media.songOwnerId, owner);
        QVERIFY(media.videoIds.isEmpty());
        QVERIFY(media.videoOwnerId.isEmpty());
        // A reply without the results has no themes
        const Kinefin::ThemeMedia none = Kinefin::parseThemeMedia(QJsonObject{});
        QVERIFY(none.songIds.isEmpty() && none.videoIds.isEmpty());
        QVERIFY(none.songOwnerId.isEmpty() && none.videoOwnerId.isEmpty());
    }

    void localTrailersAreABareArrayOnTheirChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy trailers(&client, &Kinefin::JellyfinClient::localTrailersReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QString movie = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
        QVERIFY(client.fetchLocalTrailers(movie, 70000));
        QTRY_COMPARE(trailers.size(), 1);
        QCOMPARE(trailers.constFirst().at(1).toInt(), 70000);
        const QJsonArray items = trailers.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(items.size(), 2);
        QCOMPARE(items.at(0).toObject().value(QStringLiteral("Id")).toString(),
                 QStringLiteral("b3c3d3e3f3a30313233343536373839b"));
        // The route of the item, with the user and nothing else
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("LocalTrailers"));
        QVERIFY(route.contains(
            QByteArray(QByteArrayLiteral("/Items/") + movie.toLatin1() + "/LocalTrailers?")));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 1);
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(!client.fetchLocalTrailers(QStringLiteral("bad id"), 70000));

        // An envelope is not the bare array the route answers, and a failed request names its family and channel
        server.listingRawBody.insert(QStringLiteral("LocalTrailers"),
                                     QByteArrayLiteral("{\"Items\":[],\"TotalRecordCount\":0}"));
        QVERIFY(client.fetchLocalTrailers(movie, 70002));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("LocalTrailers"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 70002);

        // A released channel answers nobody
        server.listingRawBody.remove(QStringLiteral("LocalTrailers"));
        server.holdListings = true;
        QVERIFY(client.fetchLocalTrailers(movie, 70004));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("LocalTrailers")).size(), 3);
        client.releaseListingChannel(70004);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(trailers.size(), 1);
        QCOMPARE(failures.size(), 1);
    }

    void sessionListingsOnTwoChannelsLeaveEachOtherAlone()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy sessions(&client, &Kinefin::JellyfinClient::sessionsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        // The Remote Sessions dialog's request waits while the Cast dialog's is answered
        server.holdFirstListings = 1;
        QVERIFY(client.fetchSessions(true));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Sessions")).size(), 1);
        QVERIFY(client.fetchSessions(true, 6656));
        QTRY_COMPARE(sessions.size(), 1);
        QCOMPARE(sessions.constFirst().at(1).toInt(), 6656);
        // The first one was not superseded: its (empty) answer still arrives, on its own channel
        server.releaseHeld();
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Sessions"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 0);
    }

    void startingAnItemOnAnotherSessionSendsOnlyQueryParameters()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy succeeded(&client, &Kinefin::JellyfinClient::sessionPlaySucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::sessionPlayFailed);
        const QString session = QStringLiteral("11111111222233334444555566667777");
        const QString item = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
        const QString source = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f90");
        QVERIFY(client.sendSessionPlay(session, item, 2'340'000'000, source, 1, -1));
        QTRY_COMPARE(succeeded.size(), 1);
        QCOMPARE(succeeded.constFirst().at(0).toString(), session);
        QCOMPARE(server.sessionPlayRoutes.size(), 1);
        const QByteArray route = server.sessionPlayRoutes.constFirst();
        QVERIFY2(
            route.startsWith(QByteArray(QByteArrayLiteral("/jellyfin/Sessions/")
                                        + session.toLatin1() + QByteArrayLiteral("/Playing?"))),
            route.constData());
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItems().size(), 6);
        QCOMPARE(wire.queryItemValue(QStringLiteral("playCommand")), QStringLiteral("PlayNow"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("itemIds")), item);
        QCOMPARE(wire.queryItemValue(QStringLiteral("startPositionTicks")),
                 QStringLiteral("2340000000"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("mediaSourceId")), source);
        QCOMPARE(wire.queryItemValue(QStringLiteral("audioStreamIndex")), QStringLiteral("1"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("subtitleStreamIndex")), QStringLiteral("-1"));
        // The token rides in the header, never in the URL
        QVERIFY(server.sessionPlayAuthorizations.constFirst().contains(kTokenField));
        QVERIFY(!route.contains(kFixtureToken));
        QVERIFY(!route.toLower().contains("api_key"));

        // The defaults leave the position, the version and the tracks to the session
        QVERIFY(client.sendSessionPlay(session, item));
        QTRY_COMPARE(succeeded.size(), 2);
        const QUrlQuery bare = FakeJellyfin::capturedListingQuery(server.sessionPlayRoutes.at(1));
        QCOMPARE(bare.queryItems().size(), 2);
        QCOMPARE(bare.queryItemValue(QStringLiteral("itemIds")), item);

        // Refused without a request: a bad session, item or version id, a negative position, an index below "none"
        QVERIFY(!client.sendSessionPlay(QStringLiteral("../bad"), item));
        QVERIFY(!client.sendSessionPlay(session, QStringLiteral("bad id")));
        QVERIFY(!client.sendSessionPlay(session, item, -1));
        QVERIFY(!client.sendSessionPlay(session, item, 0, QStringLiteral("x/y")));
        QVERIFY(!client.sendSessionPlay(session, item, 0, {}, -2));
        QVERIFY(!client.sendSessionPlay(session, item, 0, {}, -1, -3));
        QTest::qWait(100);
        QCOMPARE(server.sessionPlayRoutes.size(), 2);

        // A refusal of the server is a failure with its status
        server.sessionPlayStatus = 404;
        QVERIFY(client.sendSessionPlay(session, item));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toString(), session);
        QCOMPARE(failed.constFirst().at(1).toInt(), 404);
        QCOMPARE(succeeded.size(), 2);
    }

    void sessionCommandsSendStringArgumentsAndOnlyAllowedNames()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy succeeded(&client, &Kinefin::JellyfinClient::sessionCommandSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::sessionCommandFailed);
        const QString session = QStringLiteral("11111111222233334444555566667777");
        QVERIFY(client.sendSessionCommand(session, QStringLiteral("SetSubtitleStreamIndex"),
                                          {{QStringLiteral("Index"), -1}}));
        QTRY_COMPARE(succeeded.size(), 1);
        QCOMPARE(succeeded.constFirst().at(0).toString(), session);
        QCOMPARE(succeeded.constFirst().at(1).toString(), QStringLiteral("SetSubtitleStreamIndex"));
        const QByteArray route = server.sessionCommandRoutes.constFirst();
        QCOMPARE(route, QByteArray(QByteArrayLiteral("/jellyfin/Sessions/") + session.toLatin1()
                                   + QByteArrayLiteral("/Command")));
        // The arguments are strings, as the server's GeneralCommand has them
        QCOMPARE(QJsonDocument::fromJson(server.sessionCommandBodies.constFirst()).object(),
                 (QJsonObject{{QStringLiteral("Name"), QStringLiteral("SetSubtitleStreamIndex")},
                              {QStringLiteral("Arguments"),
                               QJsonObject{{QStringLiteral("Index"), QStringLiteral("-1")}}}}));
        // The token rides in the header, never in the URL or the body
        QVERIFY(server.sessionCommandAuthorizations.constFirst().contains(kTokenField));
        QVERIFY(!route.contains(kFixtureToken));
        QVERIFY(!server.sessionCommandBodies.constFirst().contains(kFixtureToken));

        QVERIFY(client.sendSessionCommand(session, QStringLiteral("VolumeUp")));
        QTRY_COMPARE(succeeded.size(), 2);
        QCOMPARE(QJsonDocument::fromJson(server.sessionCommandBodies.at(1)).object(),
                 (QJsonObject{{QStringLiteral("Name"), QStringLiteral("VolumeUp")},
                              {QStringLiteral("Arguments"), QJsonObject()}}));

        // Refused without a request: a name off the list, a bad id, an argument a command does not take, an index out of range or missing
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("DisplayMessage")));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("SendString")));
        QVERIFY(!client.sendSessionCommand(QStringLiteral("../bad"), QStringLiteral("Mute")));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("Mute"),
                                           {{QStringLiteral("Index"), 1}}));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("SetAudioStreamIndex")));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("SetAudioStreamIndex"),
                                           {{QStringLiteral("Index"), -1}}));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("SetAudioStreamIndex"),
                                           {{QStringLiteral("Index"), 1025}}));
        QVERIFY(!client.sendSessionCommand(session, QStringLiteral("SetSubtitleStreamIndex"),
                                           {{QStringLiteral("Index"), -2}}));
        QVERIFY(!client.sendSessionCommand(
            session, QStringLiteral("SetAudioStreamIndex"),
            {{QStringLiteral("Index"), 1}, {QStringLiteral("Volume"), 5}}));
        QTest::qWait(100);
        QCOMPARE(server.sessionCommandRoutes.size(), 2);

        // A refusal of the server is a failure with its status
        server.sessionCommandStatus = 403;
        QVERIFY(client.sendSessionCommand(session, QStringLiteral("ToggleFullscreen")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toString(), QStringLiteral("ToggleFullscreen"));
        QCOMPARE(failed.constFirst().at(2).toInt(), 403);
        QVERIFY(client.isAuthenticated());
    }

    void aMessageForAnotherSessionCarriesTheUserNameAndTheTrimmedText()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy sent(&client, &Kinefin::JellyfinClient::sessionMessageSent);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::sessionMessageFailed);
        const QString session = QStringLiteral("11111111222233334444555566667777");
        QVERIFY(!client.userName().isEmpty());
        QVERIFY(client.sendSessionMessage(session, QStringLiteral("  Dinner is ready \n")));
        QTRY_COMPARE(sent.size(), 1);
        QCOMPARE(sent.constFirst().at(0).toString(), session);
        QCOMPARE(server.sessionMessageRoutes.constFirst(),
                 QByteArray(QByteArrayLiteral("/jellyfin/Sessions/") + session.toLatin1()
                            + QByteArrayLiteral("/Message")));
        // The header names the sender; no timeout, so the other app keeps it until dismissed
        QCOMPARE(QJsonDocument::fromJson(server.sessionMessageBodies.constFirst()).object(),
                 (QJsonObject{{QStringLiteral("Header"), client.userDisplayName()},
                              {QStringLiteral("Text"), QStringLiteral("Dinner is ready")}}));

        // The longest text goes; a longer one, a blank one or a bad id never leaves
        QVERIFY(client.sendSessionMessage(session, QString(500, QLatin1Char('a'))));
        QTRY_COMPARE(sent.size(), 2);
        QVERIFY(!client.sendSessionMessage(session, QString(501, QLatin1Char('a'))));
        QVERIFY(!client.sendSessionMessage(session, QStringLiteral(" \n\t ")));
        QVERIFY(!client.sendSessionMessage(QStringLiteral("../bad"), QStringLiteral("Hi")));
        QTest::qWait(100);
        QCOMPARE(server.sessionMessageRoutes.size(), 2);

        server.sessionMessageStatus = 404;
        QVERIFY(client.sendSessionMessage(session, QStringLiteral("Hi")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toInt(), 404);
    }

    void aUserWhoWatchesAlongIsAddedAndRemovedOnTheSessionsUserRoute()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy changed(&client, &Kinefin::JellyfinClient::sessionUserChanged);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::sessionUserChangeFailed);
        const QString session = QStringLiteral("11111111222233334444555566667777");
        const QString user = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
        const QByteArray route =
            QByteArray(QByteArrayLiteral("/jellyfin/Sessions/") + session.toLatin1()
                       + QByteArrayLiteral("/User/") + user.toLatin1());
        QVERIFY(client.setSessionUser(session, user, true));
        QTRY_COMPARE(changed.size(), 1);
        QCOMPARE(changed.constFirst().at(0).toString(), session);
        QCOMPARE(changed.constFirst().at(1).toString(), user);
        QVERIFY(changed.constFirst().at(2).toBool());
        QVERIFY(client.setSessionUser(session, user, false));
        QTRY_COMPARE(changed.size(), 2);
        QVERIFY(!changed.at(1).at(2).toBool());
        QCOMPARE(server.sessionUserRequests,
                 (QList<QByteArray>{QByteArrayLiteral("POST ") + route,
                                    QByteArrayLiteral("DELETE ") + route}));

        // Neither id reaches the path unless it is a Jellyfin id
        QVERIFY(!client.setSessionUser(QStringLiteral("../bad"), user, true));
        QVERIFY(!client.setSessionUser(session, QStringLiteral("x/y"), true));
        QVERIFY(!client.setSessionUser(session, QString(), false));
        QTest::qWait(100);
        QCOMPARE(server.sessionUserRequests.size(), 2);

        // A refusal is a failure with its status; a 403 keeps the session
        server.sessionUserStatus = 403;
        QVERIFY(client.setSessionUser(session, user, true));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(3).toInt(), 403);
        QVERIFY(client.isAuthenticated());
    }

    void aRemoteSeekCarriesItsPositionInTheQueryOnly()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy succeeded(&client, &Kinefin::JellyfinClient::sessionPlaystateSucceeded);
        const QString session = QStringLiteral("11111111222233334444555566667777");
        QVERIFY(client.sendSessionPlaystate(session, QStringLiteral("Seek"), 1'234'500'000));
        QTRY_COMPARE(succeeded.size(), 1);
        QCOMPARE(succeeded.constFirst().at(1).toString(), QStringLiteral("Seek"));
        const QByteArray route = server.remoteCommandRoutes.constFirst();
        QCOMPARE(route,
                 QByteArray(QByteArrayLiteral("/jellyfin/Sessions/") + session.toLatin1()
                            + QByteArrayLiteral("/Playing/Seek?seekPositionTicks=1234500000")));
        QVERIFY(server.remoteCommandAuthorizations.constFirst().contains(kTokenField));
        QVERIFY(client.sendSessionPlaystate(session, QStringLiteral("FastForward")));
        QTRY_COMPARE(succeeded.size(), 2);
        QVERIFY(server.remoteCommandRoutes.at(1).endsWith("/Playing/FastForward"));

        // A Seek needs a position within a day, and nothing else takes one
        QVERIFY(!client.sendSessionPlaystate(session, QStringLiteral("Seek")));
        QVERIFY(!client.sendSessionPlaystate(session, QStringLiteral("Seek"),
                                             Kinefin::JellyfinClient::MaxSessionSeekTicks + 1));
        QVERIFY(!client.sendSessionPlaystate(session, QStringLiteral("Pause"), 0));
        QVERIFY(!client.sendSessionPlaystate(session, QStringLiteral("PlayPause")));
        QTest::qWait(100);
        QCOMPARE(server.remoteCommandRoutes.size(), 2);
    }

    void aTypedTermReachesTheServerPercentEncoded()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        Kinefin::ItemQuery query;
        query.searchTerm = QStringLiteral("C++ & #1 100% é");
        query.cardImages = true;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QVERIFY(client.fetchItems(query, 5));
        QTRY_COMPARE(ready.size(), 1);
        const QString route = QString::fromUtf8(server.itemsRoutes.constFirst());
        // A '+' would be read as a space by the server, and & # % would cut or break the query
        QVERIFY2(
            route.contains(QStringLiteral("searchTerm=C%2B%2B%20%26%20%231%20100%25%20%C3%A9")),
            qPrintable(route));
        QVERIFY(!route.contains(QLatin1Char('+')));
        // A typed %25 or %00 is text, not an escape: the percent sign itself is encoded
        Kinefin::ItemQuery escapes;
        escapes.searchTerm = QStringLiteral("100%25 ab%00 %0D%0A");
        QVERIFY(client.fetchItems(escapes, 5));
        QTRY_COMPARE(ready.size(), 2);
        const QString escaped = QString::fromUtf8(server.itemsRoutes.constLast());
        QVERIFY2(escaped.contains(QStringLiteral("searchTerm=100%2525%20ab%2500%20%250D%250A")),
                 qPrintable(escaped));
        // The server decodes it back to the typed term
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(server.itemsRoutes.constFirst());
        QCOMPARE(wire.queryItemValue(QStringLiteral("searchTerm"), QUrl::FullyDecoded),
                 query.searchTerm);
        // Card images ask for one tag of each image type
        QCOMPARE(wire.queryItemValue(QStringLiteral("imageTypeLimit")), QStringLiteral("1"));
        QVERIFY(wire.queryItemValue(QStringLiteral("enableImageTypes"))
                    .contains(QStringLiteral("Primary")));
    }

    void thePeopleSearchAsksPersonsWithAnEncodedTerm()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy persons(&client, &JellyfinClient::personsReady);
        QSignalSpy items(&client, &JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        const QString term = QStringLiteral("C++ & Mira 100%");
        QVERIFY(client.fetchPersons(term, 24, 6149));
        QTRY_COMPARE(persons.size(), 1);
        QCOMPARE(persons.constFirst().at(1).toInt(), 3);
        QCOMPARE(persons.constFirst().at(2).toInt(), 6149);
        QCOMPARE(persons.constFirst().constFirst().value<QJsonArray>().size(), 3);
        QCOMPARE(items.size(), 0);
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("Persons"));
        QVERIFY2(route.contains("/Persons?"), route.constData());
        // A '+' would be read as a space by the server, and & % would cut or break the query
        QVERIFY2(route.contains("searchTerm=C%2B%2B%20%26%20Mira%20100%25"), route.constData());
        QVERIFY(!route.contains('+'));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("searchTerm"), QUrl::FullyDecoded), term);
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("24"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("fields")),
                 QStringLiteral("PrimaryImageAspectRatio"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("enableImages")), QStringLiteral("true"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("enableImageTypes")),
                 QStringLiteral("Primary"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("imageTypeLimit")), QStringLiteral("1"));
        QVERIFY(wire.hasQueryItem(QStringLiteral("userId")));
        // Refused without a request: no term, a term over 512 characters, a limit outside 1 to 100
        const int before = server.listingRequests;
        QVERIFY(!client.fetchPersons({}, 24, 6149));
        QVERIFY(!client.fetchPersons(QString(513, QLatin1Char('a')), 24, 6149));
        QVERIFY(!client.fetchPersons(QStringLiteral("mira"), 0, 6149));
        QVERIFY(!client.fetchPersons(QStringLiteral("mira"), 101, 6149));
        QCOMPARE(server.listingRequests, before);
        // A failure names its family and channel
        server.listingStatus.insert(QStringLiteral("Persons"), 500);
        QVERIFY(client.fetchPersons(QStringLiteral("mira"), 24, 6149));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Persons"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 6149);
        // A released channel drops its request in flight without a signal
        server.listingStatus.clear();
        server.holdListings = true;
        QVERIFY(client.fetchPersons(QStringLiteral("mira"), 24, 6149));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Persons")).size(), 3);
        client.releaseListingChannel(6149);
        server.holdListings = false;
        server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(persons.size(), 1);
        QCOMPARE(failures.size(), 1);
    }

    void libraryStatusAndFeatureRowsReachTheWire()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        ItemQuery base;
        base.includeItemTypes = QStringLiteral("Movie");
        base.recursive = true;
        const auto send = [&](const LibraryFilterState &state, LibraryScope scope,
                              const ItemQuery &from) {
            const auto query = composeLibraryQuery(from, scope, state, LibrarySort{});
            const int expected = ready.size() + 1;
            if (!query || !client.fetchItems(*query)
                || !QTest::qWaitFor([&] { return ready.size() == expected; }, 5000))
                return QUrlQuery();
            return FakeJellyfin::capturedListingQuery(server.itemsRoutes.constLast());
        };
        const auto value = [](const QUrlQuery &wire, const char *name) {
            return wire.queryItemValue(QLatin1String(name), QUrl::FullyDecoded);
        };

        // Played and Unplayed are alternatives, Resumable and Favorites join either
        LibraryFilterState state;
        state.played = PlayedState::Played;
        QUrlQuery wire = send(state, LibraryScope::Movies, base);
        QCOMPARE(value(wire, "filters"), QStringLiteral("IsPlayed"));
        state.played = PlayedState::Unplayed;
        state.resumable = true;
        state.favorites = true;
        wire = send(state, LibraryScope::Movies, base);
        QCOMPARE(value(wire, "filters"), QStringLiteral("IsUnplayed,IsResumable,IsFavorite"));
        // The Favorites tab's fixed constraint merges without a duplicate
        ItemQuery favoritesTab = base;
        favoritesTab.filters = QStringLiteral("IsFavorite");
        state = {};
        state.favorites = true;
        state.played = PlayedState::Played;
        wire = send(state, LibraryScope::Movies, favoritesTab);
        QCOMPARE(value(wire, "filters"), QStringLiteral("IsFavorite,IsPlayed"));
        // An empty state adds nothing to the base query
        wire = send({}, LibraryScope::Movies, base);
        for (const char *name :
             {"filters", "hasSubtitles", "hasTrailer", "hasSpecialFeature", "hasThemeSong",
              "hasThemeVideo", "isHd", "is4K", "is3D", "videoTypes", "seriesStatus", "genreIds",
              "tags", "officialRatings", "years", "parentIndexNumber", "isMissing", "isUnaired",
              "studioIds"})
            QVERIFY2(!wire.hasQueryItem(QLatin1String(name)), name);

        // The five features are independent
        const QList<std::pair<LibraryFeature, const char *>> features{
            {LibraryFeature::Subtitles, "hasSubtitles"},
            {LibraryFeature::Trailer, "hasTrailer"},
            {LibraryFeature::SpecialFeatures, "hasSpecialFeature"},
            {LibraryFeature::ThemeSong, "hasThemeSong"},
            {LibraryFeature::ThemeVideo, "hasThemeVideo"}};
        for (const auto &[feature, name] : features) {
            state = {};
            state.features = feature;
            wire = send(state, LibraryScope::Movies, base);
            QCOMPARE(value(wire, name), QStringLiteral("true"));
            for (const auto &other : features) {
                if (other.second != name)
                    QVERIFY2(!wire.hasQueryItem(QLatin1String(other.second)), other.second);
            }
        }
        state = {};
        state.features = LibraryFeature::Subtitles | LibraryFeature::ThemeSong;
        wire = send(state, LibraryScope::Movies, base);
        QCOMPARE(value(wire, "hasSubtitles"), QStringLiteral("true"));
        QCOMPARE(value(wire, "hasThemeSong"), QStringLiteral("true"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("hasTrailer")));
    }

    void libraryQualityAndVideoRowsReachTheWire()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        ItemQuery base;
        base.includeItemTypes = QStringLiteral("Movie");
        const auto send = [&](const LibraryFilterState &state) {
            const auto query = composeLibraryQuery(base, LibraryScope::Movies, state, {});
            const int expected = ready.size() + 1;
            if (!query || !client.fetchItems(*query)
                || !QTest::qWaitFor([&] { return ready.size() == expected; }, 5000))
                return QUrlQuery();
            return FakeJellyfin::capturedListingQuery(server.itemsRoutes.constLast());
        };

        // HD and SD are one choice
        LibraryFilterState state;
        state.quality = VideoQuality::HD;
        QUrlQuery wire = send(state);
        QCOMPARE(wire.queryItemValue(QStringLiteral("isHd")), QStringLiteral("true"));
        state.quality = VideoQuality::SD;
        wire = send(state);
        QCOMPARE(wire.queryItemValue(QStringLiteral("isHd")), QStringLiteral("false"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("is4K")));
        // 4K drops SD (a contradiction), keeps HD
        state.is4K = true;
        wire = send(state);
        QVERIFY(!wire.hasQueryItem(QStringLiteral("isHd")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("is4K")), QStringLiteral("true"));
        state.quality = VideoQuality::HD;
        wire = send(state);
        QCOMPARE(wire.queryItemValue(QStringLiteral("isHd")), QStringLiteral("true"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("is4K")), QStringLiteral("true"));
        state = {};
        state.is3D = true;
        wire = send(state);
        QCOMPARE(wire.queryItemValue(QStringLiteral("is3D")), QStringLiteral("true"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("isHd")));
        // The video types are one OR list, comma-separated
        state = {};
        state.videoTypes = {QStringLiteral("BluRay"), QStringLiteral("Dvd")};
        wire = send(state);
        QCOMPARE(wire.queryItemValue(QStringLiteral("videoTypes"), QUrl::FullyDecoded),
                 QStringLiteral("BluRay,Dvd"));

        // The client refuses what the composer would never build: SD with 4K, Played with Unplayed
        const int before = server.listingRequests;
        ItemQuery contradictory = base;
        contradictory.isHd = false;
        contradictory.is4K = true;
        QVERIFY(!client.fetchItems(contradictory));
        contradictory = base;
        contradictory.filters = QStringLiteral("IsPlayed,IsUnplayed");
        QVERIFY(!client.fetchItems(contradictory));
        QCOMPARE(server.listingRequests, before);
    }

    void libraryListFiltersComposeWithAndOrAndEscape()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        ItemQuery base;
        base.parentId = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        base.includeItemTypes = QStringLiteral("Movie");
        base.recursive = true;
        LibraryFilterState state;
        state.genreIds = {QStringLiteral("aa00000000000000000000000000ff01"),
                          QStringLiteral("bb00000000000000000000000000ff02")};
        state.tags = {QStringLiteral("C++"), QStringLiteral("100% pure"), QStringLiteral("a,b"),
                      QStringLiteral("café")};
        state.officialRatings = {QStringLiteral("PG-13"), QStringLiteral("R")};
        state.years = {2023, 2024};
        state.played = PlayedState::Unplayed;
        state.features = LibraryFeature::Subtitles;
        state.quality = VideoQuality::HD;
        state.videoTypes = {QStringLiteral("Dvd")};
        const auto query = composeLibraryQuery(base, LibraryScope::Movies, state, {});
        QVERIFY(query);
        QVERIFY(client.fetchItems(*query));
        QTRY_COMPARE(ready.size(), 1);
        const QString route = QString::fromUtf8(server.itemsRoutes.constFirst());
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(server.itemsRoutes.constFirst());
        const auto decoded = [&wire](const char *name) {
            return wire.queryItemValue(QLatin1String(name), QUrl::FullyDecoded);
        };
        // Different sections are different parameters (AND), the values of a list are one parameter (OR); ids take commas, texts pipes
        QCOMPARE(
            decoded("genreIds"),
            QStringLiteral("aa00000000000000000000000000ff01,bb00000000000000000000000000ff02"));
        QCOMPARE(decoded("tags"), QStringLiteral("C++|100% pure|a,b|café"));
        QCOMPARE(decoded("officialRatings"), QStringLiteral("PG-13|R"));
        QCOMPARE(decoded("years"), QStringLiteral("2023,2024"));
        QCOMPARE(decoded("filters"), QStringLiteral("IsUnplayed"));
        QCOMPARE(decoded("hasSubtitles"), QStringLiteral("true"));
        QCOMPARE(decoded("isHd"), QStringLiteral("true"));
        QCOMPARE(decoded("videoTypes"), QStringLiteral("Dvd"));
        QCOMPARE(decoded("parentId"), QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01"));
        QCOMPARE(decoded("includeItemTypes"), QStringLiteral("Movie"));
        // Texts are encoded once: a '+' is %2B (never a space), a '%' is %25, a comma inside a tag %2C, the delimiter between tags %7C
        QVERIFY2(route.contains(QStringLiteral("tags=C%2B%2B%7C100%25%20pure%7Ca%2Cb%7Ccaf%C3%A9")),
                 qPrintable(route));
        QVERIFY(!route.contains(QLatin1Char('+')));
    }

    void libraryScopeDecidesWhichSectionsApply()
    {
        using namespace Kinefin;
        LibraryFilterState all;
        all.played = PlayedState::Played;
        all.resumable = true;
        all.favorites = true;
        all.features = LibraryFeature::Subtitles | LibraryFeature::Trailer;
        all.quality = VideoQuality::HD;
        all.is4K = true;
        all.is3D = true;
        all.videoTypes = {QStringLiteral("BluRay")};
        all.genreIds = {QStringLiteral("aa00000000000000000000000000ff01")};
        all.tags = {QStringLiteral("t")};
        all.officialRatings = {QStringLiteral("R")};
        all.years = {2020};
        all.seriesStatus = {QStringLiteral("Ended")};
        all.episodeKind = EpisodeKind::Specials;
        QVERIFY(!all.isEmpty());
        QVERIFY(LibraryFilterState{}.isEmpty());

        const auto compose = [&all](LibraryScope scope) {
            return composeLibraryQuery({}, scope, all, LibrarySort{}).value();
        };
        ItemQuery movies = compose(LibraryScope::Movies);
        QCOMPARE(movies.filters, QStringLiteral("IsPlayed,IsResumable,IsFavorite"));
        QVERIFY(movies.is4K && movies.is3D && movies.isHd == true);
        QCOMPARE(movies.videoTypes, QStringList{QStringLiteral("BluRay")});
        QVERIFY(movies.seriesStatus.isEmpty());
        QCOMPARE(movies.parentIndexNumber, -1);

        // A series grid has no video quality or type, no Resumable, no episode kind; the series status is its own
        ItemQuery series = compose(LibraryScope::Series);
        QCOMPARE(series.filters, QStringLiteral("IsPlayed,IsFavorite"));
        QVERIFY(!series.is4K && !series.is3D && !series.isHd.has_value());
        QVERIFY(series.videoTypes.isEmpty());
        QCOMPARE(series.seriesStatus, QStringList{QStringLiteral("Ended")});
        QVERIFY(series.hasSubtitles && series.hasTrailer);
        QCOMPARE(series.parentIndexNumber, -1);
        QCOMPARE(series.genreIds.size(), 1);
        QCOMPARE(series.years, QList<int>{2020});

        // Episodes keep quality and type and own the episode kind, no series status
        ItemQuery episodes = compose(LibraryScope::Episodes);
        QCOMPARE(episodes.filters, QStringLiteral("IsPlayed,IsFavorite"));
        QVERIFY(episodes.is4K && episodes.is3D);
        QCOMPARE(episodes.videoTypes.size(), 1);
        QVERIFY(episodes.seriesStatus.isEmpty());
        QCOMPARE(episodes.parentIndexNumber, 0);

        // Collections keep the status, genres, tags, ratings and years only
        ItemQuery collections = compose(LibraryScope::Collections);
        QCOMPARE(collections.filters, QStringLiteral("IsPlayed,IsFavorite"));
        QVERIFY(!collections.hasSubtitles && !collections.hasTrailer);
        QVERIFY(!collections.is4K && !collections.isHd.has_value());
        QVERIFY(collections.videoTypes.isEmpty() && collections.seriesStatus.isEmpty());
        QCOMPARE(collections.tags.size(), 1);
        QCOMPARE(collections.officialRatings.size(), 1);

        // The other episode kinds map to their own parameter
        LibraryFilterState kind;
        kind.episodeKind = EpisodeKind::Missing;
        ItemQuery query = composeLibraryQuery({}, LibraryScope::Episodes, kind, {}).value();
        QVERIFY(query.isMissing && !query.isUnaired && query.parentIndexNumber == -1);
        kind.episodeKind = EpisodeKind::Unaired;
        query = composeLibraryQuery({}, LibraryScope::Episodes, kind, {}).value();
        QVERIFY(query.isUnaired && !query.isMissing && query.parentIndexNumber == -1);
        // and is ignored outside the episode view
        query = composeLibraryQuery({}, LibraryScope::Movies, kind, {}).value();
        QVERIFY(!query.isUnaired && !query.isMissing);
    }

    void librarySortKeysPerTabAndRandomIsOnePage()
    {
        using namespace Kinefin;
        // Movies, series and collections have the lists of jellyfin-web 12.4, in its order
        QCOMPARE(librarySortKeys(LibraryScope::Movies),
                 (QStringList{QStringLiteral("SortName"), QStringLiteral("Random"),
                              QStringLiteral("CommunityRating"), QStringLiteral("CriticRating"),
                              QStringLiteral("DateCreated"), QStringLiteral("DatePlayed"),
                              QStringLiteral("OfficialRating"), QStringLiteral("PlayCount"),
                              QStringLiteral("PremiereDate"), QStringLiteral("Runtime")}));
        QCOMPARE(
            librarySortKeys(LibraryScope::Series),
            (QStringList{QStringLiteral("SortName"), QStringLiteral("Random"),
                         QStringLiteral("CommunityRating"), QStringLiteral("DateCreated"),
                         QStringLiteral("DateLastContentAdded"), QStringLiteral("SeriesDatePlayed"),
                         QStringLiteral("OfficialRating"), QStringLiteral("PremiereDate")}));
        QCOMPARE(librarySortKeys(LibraryScope::Collections),
                 (QStringList{QStringLiteral("SortName"), QStringLiteral("CommunityRating"),
                              QStringLiteral("DateCreated"), QStringLiteral("OfficialRating"),
                              QStringLiteral("PremiereDate")}));
        QCOMPARE(librarySortKeys(LibraryScope::Episodes).size(), 7);
        QCOMPARE(librarySortKeys(LibraryScope::Episodes).constFirst(),
                 QStringLiteral("AiredEpisodeOrder"));
        for (const LibraryScope scope : {LibraryScope::Movies, LibraryScope::Series,
                                         LibraryScope::Episodes, LibraryScope::Collections}) {
            const QStringList keys = librarySortKeys(scope);
            QCOMPARE(QSet<QString>(keys.cbegin(), keys.cend()).size(), keys.size());
            QCOMPARE(keys.contains(QStringLiteral("Random")), scope != LibraryScope::Collections);
        }
        // The keys jellyfin-web does not list are gone, and a Random page is refused where it is not offered
        QVERIFY(!librarySortKeys(LibraryScope::Movies).contains(QStringLiteral("ProductionYear")));
        QVERIFY(!librarySortKeys(LibraryScope::Series).contains(QStringLiteral("DatePlayed")));
        QVERIFY(!librarySortKeys(LibraryScope::Series).contains(QStringLiteral("PlayCount")));
        QVERIFY(
            !composeLibraryQuery({}, LibraryScope::Collections, {}, {QStringLiteral("Random")}));
        // A key of another tab is not offered
        QVERIFY(
            !composeLibraryQuery({}, LibraryScope::Series, {}, {QStringLiteral("CriticRating")}));
        QVERIFY(
            !composeLibraryQuery({}, LibraryScope::Collections, {}, {QStringLiteral("Runtime")}));
        QVERIFY(!composeLibraryQuery({}, LibraryScope::Movies, {}, {QStringLiteral("sortname")}));

        // Name sorts alone, the others keep SortName as the tie-break; the direction applies to the whole
        ItemQuery query =
            composeLibraryQuery({}, LibraryScope::Movies, {}, {QStringLiteral("SortName"), true})
                .value();
        QCOMPARE(query.sortBy, QStringLiteral("SortName"));
        QCOMPARE(query.sortOrder, QStringLiteral("Descending"));
        query = composeLibraryQuery({}, LibraryScope::Series, {},
                                    {QStringLiteral("DateLastContentAdded"), false}, 24, 12)
                    .value();
        QCOMPARE(query.sortBy, QStringLiteral("DateLastContentAdded,SortName"));
        QCOMPARE(query.sortOrder, QStringLiteral("Ascending"));
        QCOMPARE(query.startIndex, 24);
        QCOMPARE(query.limit, 12);

        // Random: first page only, at most RandomPageSize, whatever the caller asked
        const LibrarySort random{QStringLiteral("Random"), true};
        query = composeLibraryQuery({}, LibraryScope::Movies, {}, random).value();
        QCOMPARE(query.sortBy, QStringLiteral("Random"));
        QCOMPARE(query.sortOrder, QStringLiteral("Ascending"));
        QCOMPARE(query.startIndex, 0);
        QCOMPARE(query.limit, RandomPageSize);
        QCOMPARE(RandomPageSize, 100);
        query = composeLibraryQuery({}, LibraryScope::Movies, {}, random, 0, 500).value();
        QCOMPARE(query.limit, 100);
        query = composeLibraryQuery({}, LibraryScope::Movies, {}, random, 0, 24).value();
        QCOMPARE(query.limit, 24);
        QVERIFY(!composeLibraryQuery({}, LibraryScope::Movies, {}, random, 100, 100));
        QVERIFY(!composeLibraryQuery({}, LibraryScope::Movies, {}, random, 1, 24));
    }

    void randomReachesTheWire()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        ItemQuery base;
        base.includeItemTypes = QStringLiteral("Series");
        const auto send = [&](const LibrarySort &sort, int start, int limit) {
            const auto query =
                composeLibraryQuery(base, LibraryScope::Series, {}, sort, start, limit);
            const int expected = ready.size() + 1;
            if (!query || !client.fetchItems(*query)
                || !QTest::qWaitFor([&] { return ready.size() == expected; }, 5000))
                return QUrlQuery();
            return FakeJellyfin::capturedListingQuery(server.itemsRoutes.constLast());
        };

        const QUrlQuery wire = send({QStringLiteral("Random"), false}, -1, -1);
        QCOMPARE(wire.queryItemValue(QStringLiteral("sortBy")), QStringLiteral("Random"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
    }

    void libraryFilterValuesAreRefusedWithoutARequest()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        ItemQuery good;
        good.includeItemTypes = QStringLiteral("Movie");
        QVERIFY(client.fetchItems(good));
        QTRY_COMPARE(ready.size(), 1);
        const auto refuse = [&](const char *what, const std::function<void(ItemQuery &)> &mutate) {
            ItemQuery query = good;
            mutate(query);
            const int before = server.listingRequests;
            QVERIFY2(!client.fetchItems(query), what);
            QCOMPARE(server.listingRequests, before);
        };
        const auto many = [](int count, const QString &text) { return QStringList(count, text); };
        refuse("tag with the delimiter", [](ItemQuery &q) { q.tags = {QStringLiteral("a|b")}; });
        refuse("empty tag", [](ItemQuery &q) { q.tags = {QString()}; });
        refuse("control character in a tag",
               [](ItemQuery &q) { q.tags = {QStringLiteral("a\nb")}; });
        refuse("oversized tag", [](ItemQuery &q) { q.tags = {QString(129, QLatin1Char('a'))}; });
        refuse("too many tags", [&](ItemQuery &q) { q.tags = many(51, QStringLiteral("t")); });
        refuse("rating with the delimiter",
               [](ItemQuery &q) { q.officialRatings = {QStringLiteral("PG|R")}; });
        refuse("too many ratings",
               [&](ItemQuery &q) { q.officialRatings = many(51, QStringLiteral("R")); });
        refuse("year zero", [](ItemQuery &q) { q.years = {0}; });
        refuse("year past 9999", [](ItemQuery &q) { q.years = {10000}; });
        refuse("too many years", [](ItemQuery &q) {
            for (int year = 2000; year <= 2050; ++year)
                q.years.append(year);
        });
        refuse("unknown video type",
               [](ItemQuery &q) { q.videoTypes = {QStringLiteral("Floppy")}; });
        refuse("video type list injection",
               [](ItemQuery &q) { q.videoTypes = {QStringLiteral("Dvd,BluRay")}; });
        refuse("unknown series status",
               [](ItemQuery &q) { q.seriesStatus = {QStringLiteral("x")}; });
        refuse("bad studio id", [](ItemQuery &q) { q.studioIds = {QStringLiteral("../x")}; });
        refuse("too many studio ids", [&](ItemQuery &q) {
            q.studioIds = many(51, QStringLiteral("aa00000000000000000000000000ff11"));
        });
        refuse("genre id with the delimiter",
               [](ItemQuery &q) { q.genreIds = {QStringLiteral("aa|bb")}; });
        refuse("negative parent index", [](ItemQuery &q) { q.parentIndexNumber = -2; });
        // Each text is valid, the whole URL is too long: refused, and the pending request of the channel survives
        server.holdFirstListings = 1;
        QVERIFY(client.fetchItems(good, 9));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Items")).size(), 2);
        ItemQuery huge = good;
        huge.tags = many(50, QString(128, QChar(0x00e9)));
        const int before = server.listingRequests;
        QVERIFY(!client.fetchItems(huge, 9));
        QCOMPARE(server.listingRequests, before);
        // The held request was not superseded by the refused call: the fake's empty answer to it is reported as a failure of its channel
        server.releaseHeld();
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(3).toInt(), 9);
        QCOMPARE(ready.size(), 1);
    }

    void theItemsQueryLengthIsTheBoundFetchItemsEnforces()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::itemsReady);
        ItemQuery query;
        query.includeItemTypes = QStringLiteral("Movie");
        const int base = client.itemsQueryChars(query);
        QVERIFY(base > 0 && base < MaxItemsQueryChars);
        // The count is of the wire form: a '+' goes as %2B and a three-byte character as nine characters
        ItemQuery plus = query;
        plus.searchTerm = QStringLiteral("C++");
        ItemQuery plain = query;
        plain.searchTerm = QStringLiteral("Cab");
        QCOMPARE(client.itemsQueryChars(plus), client.itemsQueryChars(plain) + 4);

        // Tags are added up to the last one that fits: the client sends that query and refuses the next
        QStringList tags;
        const auto tagAt = [](int index) {
            return QString(125, QChar(0x00e9))
                   + QStringLiteral("%1").arg(index, 3, 10, QLatin1Char('0'));
        };
        for (int i = 0; i < MaxFilterValues; ++i) {
            tags.append(tagAt(i));
            query.tags = tags;
            if (client.itemsQueryChars(query) > MaxItemsQueryChars)
                break;
        }
        QVERIFY(tags.size() > 1 && tags.size() <= MaxFilterValues);
        QVERIFY(client.itemsQueryChars(query) > MaxItemsQueryChars);
        const int before = server.listingRequests;
        QVERIFY(!client.fetchItems(query));
        QCOMPARE(server.listingRequests, before);
        tags.removeLast();
        query.tags = tags;
        QVERIFY(client.itemsQueryChars(query) <= MaxItemsQueryChars);
        QVERIFY(client.fetchItems(query));
        QTRY_COMPARE(ready.size(), 1);
    }

    void legacyFiltersHaveTheirOwnFamilyAndSignals()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::legacyFiltersReady);
        QSignalSpy failed(&client, &JellyfinClient::legacyFiltersFailed);
        QSignalSpy filters2(&client, &JellyfinClient::filtersReady);
        QSignalSpy listingFailures(&client, &JellyfinClient::listingFailed);
        const QString library = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        QVERIFY(client.fetchLegacyFilters(library, QStringLiteral("Movie"), 3079));
        QVERIFY(client.fetchFilters(library, QStringLiteral("Movie"), 3079));
        QTRY_COMPARE(ready.size(), 1);
        QTRY_COMPARE(filters2.size(), 1);
        QCOMPARE(ready.constFirst().at(1).toInt(), 3079);
        const QJsonObject object = ready.constFirst().constFirst().value<QJsonObject>();
        QCOMPARE(object.value(QStringLiteral("OfficialRatings")).toArray().size(), 3);
        const QByteArray route = server.lastListingRoute.value(QStringLiteral("FiltersLegacy"));
        QVERIFY2(route.contains("/Items/Filters?"), route.constData());
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")), library);
        QCOMPARE(wire.queryItemValue(QStringLiteral("includeItemTypes")), QStringLiteral("Movie"));
        QVERIFY(wire.hasQueryItem(QStringLiteral("userId")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("recursive")));
        QVERIFY(
            server.lastListingAuth.value(QStringLiteral("FiltersLegacy")).contains(kTokenField));

        // The bounded facets: bad entries dropped, no duplicates, the server's order
        const LegacyFacets facets = legacyFacetsFrom(object);
        QCOMPARE(facets.officialRatings,
                 (QStringList{QStringLiteral("PG"), QStringLiteral("PG-13"), QStringLiteral("R")}));
        QCOMPARE(facets.years, (QList<int>{2024, 2019, 2012}));
        QJsonArray ratings{QStringLiteral("R"), QStringLiteral("R"),    QStringLiteral("a|b"),
                           QStringLiteral(""),  QStringLiteral("x\ny"), 5};
        QJsonArray years{2020, 2020, 0, 10000, QStringLiteral("2021"), 1999.5, 1999};
        for (int i = 0; i < 400; ++i) {
            ratings.append(QStringLiteral("r%1").arg(i));
            years.append(1000 + i);
        }
        const LegacyFacets bounded = legacyFacetsFrom(QJsonObject{
            {QStringLiteral("OfficialRatings"), ratings}, {QStringLiteral("Years"), years}});
        QCOMPARE(bounded.officialRatings.size(), MaxFacetOptions);
        QCOMPARE(bounded.officialRatings.constFirst(), QStringLiteral("R"));
        QCOMPARE(bounded.officialRatings.at(1), QStringLiteral("r0"));
        QCOMPARE(bounded.years.size(), MaxFacetOptions);
        QCOMPARE(bounded.years.at(0), 2020);
        QVERIFY(!bounded.years.contains(0) && !bounded.years.contains(10000));
        QVERIFY(legacyFacetsFrom({}).officialRatings.isEmpty());
        QVERIFY(legacyFacetsFrom({}).years.isEmpty());

        // A server without the endpoint: its own failure, with the status, and no generic listing failure
        server.listingStatus.insert(QStringLiteral("FiltersLegacy"), 404);
        QVERIFY(client.fetchLegacyFilters({}, QStringLiteral("Series"), 3080));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toInt(), 404);
        QCOMPARE(failed.constFirst().at(2).toInt(), 3080);
        QVERIFY(!FakeJellyfin::capturedListingQuery(
                     server.lastListingRoute.value(QStringLiteral("FiltersLegacy")))
                     .hasQueryItem(QStringLiteral("parentId")));
        server.listingStatus.insert(QStringLiteral("FiltersLegacy"), 500);
        QVERIFY(client.fetchLegacyFilters({}, {}, 3080));
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.constLast().at(0).toInt(), 500);
        QCOMPARE(listingFailures.size(), 0);
        server.listingStatus.clear();
        server.listingRawBody.insert(QStringLiteral("FiltersLegacy"), "[1, 2]");
        QVERIFY(client.fetchLegacyFilters({}, {}, 3080));
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(ready.size(), 1);
        server.listingRawBody.clear();

        // Invalid input is refused without a request
        const int before = server.listingRequests;
        QVERIFY(!client.fetchLegacyFilters(QStringLiteral("../x"), {}, 3079));
        QVERIFY(!client.fetchLegacyFilters(library, QStringLiteral("Movie,EvilType"), 3079));
        QCOMPARE(server.listingRequests, before);

        // A 401 expires the session
        server.denyListings = true;
        QVERIFY(client.fetchLegacyFilters({}, {}, 3079));
        QTRY_COMPARE(failed.size(), 4);
        QCOMPARE(failed.constLast().at(0).toInt(), 401);
        QVERIFY(!client.isAuthenticated());
    }

    void movieRecommendationsRoute()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &JellyfinClient::movieRecommendationsReady);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        const QString library = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
        QVERIFY(client.fetchMovieRecommendations(library, 6, 20, 3074));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(1).toInt(), 3074);
        const QJsonArray categories = ready.constFirst().constFirst().value<QJsonArray>();
        QCOMPARE(categories.size(), 2);
        QCOMPARE(categories.at(0).toObject().value(QStringLiteral("Items")).toArray().size(), 1);
        const QByteArray route =
            server.lastListingRoute.value(QStringLiteral("MovieRecommendations"));
        QVERIFY2(route.contains("/Movies/Recommendations?"), route.constData());
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")), library);
        QCOMPARE(wire.queryItemValue(QStringLiteral("categoryLimit")), QStringLiteral("6"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("itemLimit")), QStringLiteral("20"));
        QVERIFY(wire.hasQueryItem(QStringLiteral("userId")));
        // Every library: no parentId
        QVERIFY(client.fetchMovieRecommendations({}, 1, 1, 3074));
        QTRY_COMPARE(ready.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("MovieRecommendations")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("parentId")));
        // The limits and the id are checked before the request
        const int before = server.listingRequests;
        QVERIFY(!client.fetchMovieRecommendations(library, 0, 20, 3074));
        QVERIFY(!client.fetchMovieRecommendations(library, 21, 20, 3074));
        QVERIFY(!client.fetchMovieRecommendations(library, 6, 0, 3074));
        QVERIFY(!client.fetchMovieRecommendations(library, 6, 101, 3074));
        QVERIFY(!client.fetchMovieRecommendations(QStringLiteral("a b"), 6, 20, 3074));
        QCOMPARE(server.listingRequests, before);
        // A malformed body fails under its family and channel
        server.listingRawBody.insert(QStringLiteral("MovieRecommendations"), "{\"Items\": []}");
        QVERIFY(client.fetchMovieRecommendations({}, 6, 20, 3074));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("MovieRecommendations"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 3074);
        QCOMPARE(ready.size(), 2);
    }

    void suggestionsUpcomingAndStudiosRoutes()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy suggestions(&client, &JellyfinClient::suggestionsReady);
        QSignalSpy upcoming(&client, &JellyfinClient::upcomingReady);
        QSignalSpy studios(&client, &JellyfinClient::studiosReady);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        const QString library = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");

        // Suggestions has no parentId: the answer is global
        QVERIFY(client.fetchSuggestions(QStringLiteral("Series"), 0, 24, 3075));
        QTRY_COMPARE(suggestions.size(), 1);
        QCOMPARE(suggestions.constFirst().at(1).toInt(), 42);
        QCOMPARE(suggestions.constFirst().at(2).toInt(), 3075);
        QByteArray route = server.lastListingRoute.value(QStringLiteral("Suggestions"));
        QVERIFY2(route.contains("/Items/Suggestions?"), route.constData());
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("type")), QStringLiteral("Series"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("24"));
        QVERIFY(wire.hasQueryItem(QStringLiteral("userId")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("enableTotalRecordCount")),
                 QStringLiteral("true"));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("parentId")));
        const int before = server.listingRequests;
        QVERIFY(!client.fetchSuggestions({}, 0, 24, 3075));
        QVERIFY(!client.fetchSuggestions(QStringLiteral("Series,EvilType"), 0, 24, 3075));
        QVERIFY(!client.fetchSuggestions(QStringLiteral("Series,Movie"), 0, 24, 3075));
        QVERIFY(!client.fetchSuggestions(QStringLiteral("Series"), -2, 24, 3075));
        QVERIFY(!client.fetchSuggestions(QStringLiteral("Series"), 0, 0, 3075));
        QVERIFY(!client.fetchSuggestions(QStringLiteral("Series"), 0, 101, 3075));

        // Upcoming episodes, scoped by the library when given
        QVERIFY(client.fetchUpcomingEpisodes(library, 0, 30, 3076));
        QTRY_COMPARE(upcoming.size(), 1);
        QCOMPARE(upcoming.constFirst().at(1).toInt(), 1);
        QCOMPARE(upcoming.constFirst().at(2).toInt(), 3076);
        route = server.lastListingRoute.value(QStringLiteral("Upcoming"));
        QVERIFY2(route.contains("/Shows/Upcoming?"), route.constData());
        wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")), library);
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("30"));
        QVERIFY(wire.queryItemValue(QStringLiteral("enableImageTypes"))
                    .contains(QStringLiteral("Primary")));
        QVERIFY(client.fetchUpcomingEpisodes({}, -1, 5, 3076));
        QTRY_COMPARE(upcoming.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Upcoming")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("parentId")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("startIndex")));
        QVERIFY(!client.fetchUpcomingEpisodes(QStringLiteral("a/b"), 0, 30, 3076));
        QVERIFY(!client.fetchUpcomingEpisodes(library, 0, 0, 3076));
        QVERIFY(!client.fetchUpcomingEpisodes(library, 0, 101, 3076));
        QVERIFY(!client.fetchUpcomingEpisodes(library, -2, 10, 3076));

        // Studios (the networks of the series library)
        QVERIFY(client.fetchStudios(library, QStringLiteral("Series"), 0, 50, 3077));
        QTRY_COMPARE(studios.size(), 1);
        QCOMPARE(studios.constFirst().at(1).toInt(), 2);
        QCOMPARE(studios.constFirst().at(2).toInt(), 3077);
        QCOMPARE(studios.constFirst().constFirst().value<QJsonArray>().size(), 2);
        route = server.lastListingRoute.value(QStringLiteral("Studios"));
        QVERIFY2(route.contains("/Studios?"), route.constData());
        wire = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("parentId")), library);
        QCOMPARE(wire.queryItemValue(QStringLiteral("includeItemTypes")), QStringLiteral("Series"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("50"));
        QVERIFY(wire.hasQueryItem(QStringLiteral("userId")));
        QVERIFY(client.fetchStudios({}, {}, -1, -1, 3077));
        QTRY_COMPARE(studios.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Studios")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("parentId")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("includeItemTypes")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("limit")));
        QVERIFY(!client.fetchStudios(QStringLiteral("a b"), {}, 0, 10, 3077));
        QVERIFY(!client.fetchStudios(library, QStringLiteral("Series,Evil"), 0, 10, 3077));
        QVERIFY(!client.fetchStudios(library, {}, -2, 10, 3077));
        QVERIFY(!client.fetchStudios(library, {}, 0, -2, 3077));
        QCOMPARE(server.listingRequests, before + 4);

        // Failures name their family and channel
        server.listingStatus.insert(QStringLiteral("Suggestions"), 500);
        server.listingStatus.insert(QStringLiteral("Upcoming"), 500);
        server.listingStatus.insert(QStringLiteral("Studios"), 500);
        QVERIFY(client.fetchSuggestions(QStringLiteral("Series"), 0, 24, 3075));
        QVERIFY(client.fetchUpcomingEpisodes({}, 0, 24, 3076));
        QVERIFY(client.fetchStudios({}, QStringLiteral("Series"), 0, 24, 3077));
        QTRY_COMPARE(failures.size(), 3);
        QSet<QString> families;
        QSet<int> channels;
        for (const QList<QVariant> &arguments : failures) {
            families.insert(arguments.at(0).toString());
            channels.insert(arguments.at(3).toInt());
        }
        QCOMPARE(families, (QSet<QString>{QStringLiteral("Suggestions"), QStringLiteral("Upcoming"),
                                          QStringLiteral("Studios")}));
        QCOMPARE(channels, (QSet<int>{3075, 3076, 3077}));
    }

    void releaseDropsTheSubTabFamilies()
    {
        using namespace Kinefin;
        FakeJellyfin server;
        QVERIFY(server.listen());
        JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy recommendations(&client, &JellyfinClient::movieRecommendationsReady);
        QSignalSpy suggestions(&client, &JellyfinClient::suggestionsReady);
        QSignalSpy upcoming(&client, &JellyfinClient::upcomingReady);
        QSignalSpy studios(&client, &JellyfinClient::studiosReady);
        QSignalSpy legacy(&client, &JellyfinClient::legacyFiltersReady);
        QSignalSpy legacyFailed(&client, &JellyfinClient::legacyFiltersFailed);
        QSignalSpy failures(&client, &JellyfinClient::listingFailed);
        server.holdListings = true;
        QVERIFY(client.fetchMovieRecommendations({}, 6, 20, 90001));
        QVERIFY(client.fetchSuggestions(QStringLiteral("Series"), 0, 24, 90001));
        QVERIFY(client.fetchUpcomingEpisodes({}, 0, 24, 90001));
        QVERIFY(client.fetchStudios({}, QStringLiteral("Series"), 0, 24, 90001));
        QVERIFY(client.fetchLegacyFilters({}, QStringLiteral("Movie"), 90001));
        // Another channel of the same families is not touched
        QVERIFY(client.fetchSuggestions(QStringLiteral("Series"), 0, 24, 90002));
        for (const QString &family : {QStringLiteral("MovieRecommendations"),
                                      QStringLiteral("Suggestions"), QStringLiteral("Upcoming"),
                                      QStringLiteral("Studios"), QStringLiteral("FiltersLegacy")})
            QTRY_VERIFY2(server.listingRoutes.value(family).size() >= 1, qPrintable(family));
        QTRY_COMPARE(server.listingRoutes.value(QStringLiteral("Suggestions")).size(), 2);
        client.releaseListingChannel(90001);
        server.holdListings = false;
        server.releaseHeld();
        // The other channel's held request was not superseded: the fake's empty answer to it is reported as a failure of that channel only
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Suggestions"));
        QCOMPARE(failures.constFirst().at(3).toInt(), 90002);
        QTest::qWait(200);
        QCOMPARE(failures.size(), 1);
        QCOMPARE(suggestions.size(), 0);
        QCOMPARE(recommendations.size(), 0);
        QCOMPARE(upcoming.size(), 0);
        QCOMPARE(studios.size(), 0);
        QCOMPARE(legacy.size(), 0);
        QCOMPARE(legacyFailed.size(), 0);
        failures.clear();
        // The released channel is usable again
        QVERIFY(client.fetchStudios({}, QStringLiteral("Series"), 0, 24, 90001));
        QTRY_COMPARE(studios.size(), 1);
        QVERIFY(client.fetchLegacyFilters({}, QStringLiteral("Movie"), 90001));
        QTRY_COMPARE(legacy.size(), 1);
    }

    void aReleasedChannelCanBeUsedAgainWithoutAStaleAnswer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::listingFailed);
        server.holdFirstListings = 1;
        QVERIFY(client.fetchItems(Kinefin::ItemQuery(), 7));
        QTRY_COMPARE(server.itemsRoutes.size(), 1);
        client.releaseListingChannel(7);
        // The same channel again answers once; the first request's late answer finds nothing waiting
        QVERIFY(client.fetchItems(Kinefin::ItemQuery(), 7));
        QTRY_COMPARE(ready.size(), 1);
        server.releaseHeld();
        QTest::qWait(250);
        QCOMPARE(ready.size(), 1);
        QCOMPARE(failed.size(), 0);
    }

    void listingFailureCarriesItsChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        server.listingStatus.insert(QStringLiteral("Resume"), 500);
        QVERIFY(client.fetchResumeItems(5, 7));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Resume"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 500);
        QCOMPARE(failures.constFirst().at(3).toInt(), 7);
    }

    void cardQueriesPinFields()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const auto fieldsOf = [&](const QString &family) {
            return FakeJellyfin::capturedListingQuery(server.lastListingRoute.value(family))
                .queryItemValue(QStringLiteral("fields"));
        };
        const QString cardFields = QStringLiteral("PrimaryImageAspectRatio,DateCreated");
        QSignalSpy items(&client, &Kinefin::JellyfinClient::itemsReady);
        const auto movies = Kinefin::LibraryItemsModel::browseQuery(QStringLiteral("movies"));
        QVERIFY(movies);
        QVERIFY(client.fetchItems(*movies));
        QTRY_COMPARE(items.size(), 1);
        QCOMPARE(fieldsOf(QStringLiteral("Items")), cardFields);
        const auto series = Kinefin::LibraryItemsModel::browseQuery(QStringLiteral("tvshows"));
        QVERIFY(series);
        QVERIFY(client.fetchItems(*series));
        QTRY_COMPARE(items.size(), 2);
        QCOMPARE(fieldsOf(QStringLiteral("Items")),
                 QStringLiteral("ChildCount,RecursiveItemCount,") + cardFields);
        // A field the caller already named is not repeated
        Kinefin::ItemQuery named;
        named.cardImages = true;
        named.fields = {QStringLiteral("DateCreated")};
        QVERIFY(client.fetchItems(named));
        QTRY_COMPARE(items.size(), 3);
        QCOMPARE(fieldsOf(QStringLiteral("Items")),
                 QStringLiteral("DateCreated,PrimaryImageAspectRatio"));
        QSignalSpy resume(&client, &Kinefin::JellyfinClient::resumeItemsReady);
        QVERIFY(client.fetchResumeItems(10));
        QTRY_COMPARE(resume.size(), 1);
        QCOMPARE(fieldsOf(QStringLiteral("Resume")), cardFields);
        QSignalSpy latest(&client, &Kinefin::JellyfinClient::latestItemsReady);
        QVERIFY(client.fetchLatestItems({}, 10));
        QTRY_COMPARE(latest.size(), 1);
        QCOMPARE(fieldsOf(QStringLiteral("Latest")), cardFields);
        // Next Up has no New badge: it keeps the aspect ratio only
        QSignalSpy nextUp(&client, &Kinefin::JellyfinClient::nextUpReady);
        QVERIFY(client.fetchNextUp({}, {}, {}, false, 10));
        QTRY_COMPARE(nextUp.size(), 1);
        QCOMPARE(fieldsOf(QStringLiteral("NextUp")), QStringLiteral("PrimaryImageAspectRatio"));
    }

    void resumeSendsStartIndex()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy resume(&client, &Kinefin::JellyfinClient::resumeItemsReady);
        QVERIFY(client.fetchResumeItems(100, 8, 200));
        QTRY_COMPARE(resume.size(), 1);
        // The total of the envelope and the channel come back with the items
        QCOMPARE(resume.constFirst().at(1).toInt(), 2);
        QCOMPARE(resume.constFirst().at(2).toInt(), 8);
        QUrlQuery wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Resume")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("200"));
        QCOMPARE(wire.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
        // The default sends none, 0 is sent, and a start before -1 is refused
        QVERIFY(client.fetchResumeItems(100));
        QTRY_COMPARE(resume.size(), 2);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Resume")));
        QVERIFY(!wire.hasQueryItem(QStringLiteral("startIndex")));
        QVERIFY(client.fetchResumeItems(100, 0, 0));
        QTRY_COMPARE(resume.size(), 3);
        wire = FakeJellyfin::capturedListingQuery(
            server.lastListingRoute.value(QStringLiteral("Resume")));
        QCOMPARE(wire.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QVERIFY(!client.fetchResumeItems(100, 0, -2));
    }

    void overCapReplyFails()
    {
        // An envelope padded to exactly the cap is read, one byte more is refused
        const QByteArray head =
            QByteArrayLiteral("{\"Items\":[],\"TotalRecordCount\":0,\"Pad\":\"");
        const QByteArray tail = QByteArrayLiteral("\"}");
        constexpr int cap = 1'048'576;
        for (const bool over : {false, true}) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.listingRawBody.insert(
                QStringLiteral("Items"),
                head + QByteArray(cap + (over ? 1 : 0) - head.size() - tail.size(), 'x') + tail);
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
            QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
            QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
            QTRY_COMPARE(ready.size() + failures.size(), 1);
            QCOMPARE(ready.size(), over ? 0 : 1);
            if (over)
                QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Items"));
        }
    }

    // A body that expands past the response cap once decompressed is refused as a body that long is: a few kilobytes of `deflate` that expand to 4 MiB
    void aCompressedBodyIsCountedByWhatItExpandsTo()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        // qCompress is a zlib stream after its 4-byte length prefix, which the `deflate` content encoding is
        server.usersListRawBody = qCompress(QByteArray(4 * 1024 * 1024, ' ')).mid(4);
        server.usersListContentEncoding = QByteArrayLiteral("deflate");
        QVERIFY(server.usersListRawBody.size() < 64 * 1024);
        QSignalSpy shown(&client, &Kinefin::JellyfinClient::usersReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE_WITH_TIMEOUT(failures.size(), 1, 5000);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Users"));
        QCOMPARE(shown.size(), 0);
        QVERIFY(client.isAuthenticated());
    }

    // The cap is held while the body arrives: a server that streams a huge body without end is cut off a little past the cap, not after the whole of it, which the transfer timeout (it counts only silence) would never end
    void aBodyPastTheResponseCapIsCutOffWhileItArrives()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        server.remoteSearchStreams = true;
        QSignalSpy finished(&client, &Kinefin::JellyfinClient::remoteSearchFinished);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::remoteSearchFailed);
        QVERIFY(client.remoteSearch(kPlayItem, QStringLiteral("Movie"), QStringLiteral("Arcturus"),
                                    2012));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 8000);
        QCOMPARE(finished.size(), 0);
        QVERIFY(client.isAuthenticated());
        // The cap is 1 MiB, the fake sends 256 kB each time: it was stopped long before the 8 MB it would have sent by then
        QVERIFY(server.remoteSearchStreamed < 4'000'000);
    }

    // The requests whose bodies may be longer than the response cap still get them whole: a subtitle font (20 MiB), a trickplay tile (2 MiB) and the download of the bit rate test
    void bodiesAboveTheResponseCapArriveWhereTheirOwnCapAllows()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QUrl font = server.url(
            QStringLiteral("/jellyfin/Videos/%1/%2/Attachments/3").arg(kPlayItem, kPlayVersion));
        server.attachmentBodies.insert(3, QByteArray::fromHex("00010000")
                                              + QByteArray(1'500'000, 'f'));
        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::attachmentDownloaded);
        QVERIFY(client.downloadAttachment(font));
        QTRY_COMPARE(downloaded.size(), 1);
        QCOMPARE(downloaded.constFirst().at(1).toByteArray(), server.attachmentBodies.value(3));

        server.trickplayTileBody = QByteArray::fromHex("ffd8ffe0") + QByteArray(1'500'000, 't')
                                   + QByteArray::fromHex("ffd9");
        QSignalSpy tile(&client, &Kinefin::JellyfinClient::trickplayTileReady);
        QVERIFY(client.fetchTrickplayTile(kPlayItem, kPlayItem, 320, 2));
        QTRY_COMPARE(tile.size(), 1);
        QCOMPARE(tile.constFirst().at(3).toByteArray(), server.trickplayTileBody);

        QSignalSpy measured(&client, &Kinefin::JellyfinClient::downloadMeasured);
        QVERIFY(client.measureDownload(3'000'000));
        QTRY_COMPARE(measured.size(), 1);
        QCOMPARE(measured.constFirst().at(0).toLongLong(), qint64(3'000'000));
    }

    void cardPageFitsReplyCap()
    {
        // 100 items with every field a card reads at its largest, as a server could send them
        const QString tag(64, QLatin1Char('t'));
        const QString id(32, QLatin1Char('a'));
        QJsonArray page;
        for (int row = 0; row < 100; ++row) {
            page.append(QJsonObject{
                {QStringLiteral("Id"), id},
                {QStringLiteral("Name"), QString(512, QLatin1Char('n'))},
                {QStringLiteral("Type"), QStringLiteral("Episode")},
                {QStringLiteral("SeriesName"), QString(512, QLatin1Char('s'))},
                {QStringLiteral("SeriesId"), id},
                {QStringLiteral("SeriesThumbImageTag"), tag},
                {QStringLiteral("SeriesPrimaryImageTag"), tag},
                {QStringLiteral("ParentBackdropItemId"), id},
                {QStringLiteral("ParentBackdropImageTags"), QJsonArray{tag}},
                {QStringLiteral("ParentThumbItemId"), id},
                {QStringLiteral("ParentThumbImageTag"), tag},
                {QStringLiteral("ImageTags"),
                 QJsonObject{{QStringLiteral("Primary"), tag}, {QStringLiteral("Thumb"), tag}}},
                {QStringLiteral("BackdropImageTags"), QJsonArray{tag}},
                {QStringLiteral("ProductionYear"), 2026},
                {QStringLiteral("ParentIndexNumber"), 99},
                {QStringLiteral("IndexNumber"), 99999},
                {QStringLiteral("IndexNumberEnd"), 99999},
                {QStringLiteral("RunTimeTicks"), 99'999'999'999'999.0},
                {QStringLiteral("CommunityRating"), 9.9},
                {QStringLiteral("DateCreated"), QStringLiteral("2026-11-10T12:34:56.1234567Z")},
                {QStringLiteral("ChildCount"), 999'999},
                {QStringLiteral("RecursiveItemCount"), 9'999'999},
                {QStringLiteral("PrimaryImageAspectRatio"), 0.6666666666666666},
                {QStringLiteral("LocationType"), QStringLiteral("Virtual")},
                {QStringLiteral("UserData"),
                 QJsonObject{{QStringLiteral("Played"), false},
                             {QStringLiteral("IsFavorite"), false},
                             {QStringLiteral("UnplayedItemCount"), 999'999},
                             {QStringLiteral("PlayedPercentage"), 99.99999999999},
                             {QStringLiteral("PlaybackPositionTicks"), 99'999'999'999'999.0}}}});
        }
        const QByteArray body =
            QJsonDocument(QJsonObject{{QStringLiteral("Items"), page},
                                      {QStringLiteral("StartIndex"), 0},
                                      {QStringLiteral("TotalRecordCount"), 100}})
                .toJson(QJsonDocument::Compact);
        constexpr int cap = 1'048'576;
        QVERIFY2(body.size() < cap / 4, qPrintable(QString::number(body.size())));
        // The cap is no obstacle in practice: the page arrives whole
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.listingRawBody.insert(QStringLiteral("Items"), body);
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::itemsReady);
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().constFirst().value<QJsonArray>().size(), 100);
    }

    void listingFailuresStayOffRequestFailed()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy requestFailures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy listingFailures(&client, &Kinefin::JellyfinClient::listingFailed);
        server.listingRawBody.insert(QStringLiteral("Items"), QByteArrayLiteral("[1,2]"));
        QVERIFY(client.fetchItems(Kinefin::ItemQuery()));
        QTRY_COMPARE(listingFailures.size(), 1);
        QCOMPARE(listingFailures.constFirst().at(0).toString(), QStringLiteral("Items"));
        QCOMPARE(requestFailures.size(), 0);
    }

    void isServerImageUrlRecognisesOnlyBuiltUrls()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(prepare(client, server));
        const QUrl base = client.serverUrl();
        const QUrl built =
            client.imageUrl(kPlayItem, QStringLiteral("Primary"), 400, QStringLiteral("abc123"));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(base, built));
        QUrl otherPort = built;
        otherPort.setPort(base.port() + 1);
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, otherPort));
        QUrl otherHost = built;
        otherHost.setHost(QStringLiteral("example.invalid"));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, otherHost));
        QUrl otherScheme = built;
        otherScheme.setScheme(QStringLiteral("https"));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, otherScheme));
        QUrl credentials = built;
        credentials.setUserName(QStringLiteral("user"));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, credentials));
        QUrl outside = built;
        outside.setPath(base.path() + QStringLiteral("/Users/Me"));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, outside));
        QUrl traversal = built;
        traversal.setPath(base.path() + QStringLiteral("/Items/../Users/Me/Images/Primary"),
                          QUrl::StrictMode);
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, traversal));
        QUrl badId = built;
        badId.setPath(base.path() + QStringLiteral("/Items/bad id;x/Images/Primary"));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, badId));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(QUrl(), built));
        QUrl encodedSlash = built;
        encodedSlash.setPath(base.path() + QStringLiteral("/Items%2F") + kPlayItem
                                 + QStringLiteral("/Images/Primary"),
                             QUrl::StrictMode);
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(base, encodedSlash));
        // A base with an encoded character in its path still matches its own URLs
        const QUrl prefixed(base.toString() + QStringLiteral("/a%20b"));
        QUrl underPrefix = built;
        underPrefix.setPath(prefixed.path() + QStringLiteral("/Items/") + kPlayItem
                            + QStringLiteral("/Images/Primary"));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(prefixed, underPrefix));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(prefixed, built));
    }

    void imageUrlsAreTokenFreeAndValidated()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(prepare(client, server)); // unauthenticated is fine: the URL stays token-free
        const QUrl url =
            client.imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                            QStringLiteral("Primary"), 360, QStringLiteral("arcturus-primary"));
        QCOMPARE(url, QUrl(server.url(QStringLiteral(
                          "/jellyfin/Items/f0e1d2c3b4a5968778695a4b3c2d1e0f/"
                          "Images/Primary?maxWidth=360&quality=90&tag=arcturus-primary"))));
        QVERIFY(!url.toString().contains(QLatin1String("Token"), Qt::CaseInsensitive));
        // Explicit quality and format:
        const QUrl webp = client.imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                                          QStringLiteral("Backdrop"), 1920, QStringLiteral("ab"),
                                          85, QStringLiteral("webp"));
        QCOMPARE(webp.query().contains(QLatin1String("maxWidth=1920")), true);
        QCOMPARE(webp.query().contains(QLatin1String("format=webp")), true);
        // Refusals: unknown type, bad size, bad tag charset, unknown format, bad id
        QVERIFY(client
                    .imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                              QStringLiteral("Wallpaper"), 360, {})
                    .isEmpty());
        QVERIFY(client
                    .imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                              QStringLiteral("Primary"), 0, {})
                    .isEmpty());
        QVERIFY(client
                    .imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                              QStringLiteral("Primary"), 360, QStringLiteral("tag?x"))
                    .isEmpty());
        QVERIFY(client
                    .imageUrl(QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f"),
                              QStringLiteral("Primary"), 360, {}, 90, QStringLiteral("bpg"))
                    .isEmpty());
        QVERIFY(client.imageUrl(QStringLiteral("no token"), QStringLiteral("Primary"), 360, {})
                    .isEmpty());
    }

    void loginKeepsUserNameAndImageTag()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), QStringLiteral("tag-a1")},
                        {kBobId, "tokenbob", QStringLiteral("Bob"), {}},
                        {QStringLiteral("ccccccccccccccccccccccccccccccc3"), "tokenc",
                         QStringLiteral("Line\nBreak"), QStringLiteral("bad tag")},
                        {QStringLiteral("ddddddddddddddddddddddddddddddd4"),
                         "tokend",
                         QString(Kinefin::MaxUserNameChars + 1, QLatin1Char('n')),
                         {}}};
        Kinefin::JellyfinClient client;
        // The fields are already set when loginSucceeded fires
        QString nameAtSignal;
        QString tagAtSignal;
        connect(&client, &Kinefin::JellyfinClient::loginSucceeded, this, [&] {
            nameAtSignal = client.userName();
            tagAtSignal = client.userImageTag();
        });
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QCOMPARE(client.userId(), kAliceId);
        QCOMPARE(client.userName(), QStringLiteral("Alice"));
        QCOMPARE(client.userImageTag(), QStringLiteral("tag-a1"));
        QCOMPARE(nameAtSignal, QStringLiteral("Alice"));
        QCOMPARE(tagAtSignal, QStringLiteral("tag-a1"));

        // Signing out of memory forgets both
        client.forgetSession();
        QVERIFY(client.userName().isEmpty());
        QVERIFY(client.userImageTag().isEmpty());

        // No avatar: the tag is empty; the name stays
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(client.authenticate(QStringLiteral("Bob"), QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QCOMPARE(client.userName(), QStringLiteral("Bob"));
        QVERIFY(client.userImageTag().isEmpty());

        // A multi-line name, an unsafe tag and an over-long name are each dropped, the login still works
        client.forgetSession();
        QVERIFY(client.authenticate(QStringLiteral("Line\nBreak"), QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 2);
        QVERIFY(client.isAuthenticated());
        QVERIFY(client.userName().isEmpty());
        QVERIFY(client.userImageTag().isEmpty());
        client.forgetSession();
        QVERIFY(client.authenticate(server.users.at(3).name, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 3);
        QVERIFY(client.userName().isEmpty());
    }

    // A name as shown: control characters and line separators are spaces, every character that reorders or hides text (the other format characters, tag characters past the Basic Multilingual Plane, the four Hangul fillers) is one U+FFFD that stays at either end, the five that scripts need stay except at the end of the name, where they and the white space are dropped, white space is simplified, and a name with no visible character is empty
    void displayNameShowsEachRefusedCharacterAsTheReplacement()
    {
        const QString bad = codePoint(0xfffd);
        const auto between = [](char32_t cp) {
            return QStringLiteral("a") + codePoint(cp) + QStringLiteral("b");
        };
        for (const char32_t cp : {0x2060u, 0x200bu, 0xfeffu, 0x061cu, 0x202eu, 0x2066u, 0x180eu,
                                  0xe0001u, 0x1d173u, 0x115fu, 0x1160u, 0x3164u, 0xffa0u}) {
            QVERIFY2(Kinefin::isRefusedNameCharacter(cp), qPrintable(QString::number(cp, 16)));
            QCOMPARE(Kinefin::displayName(between(cp)),
                     QStringLiteral("a") + bad + QStringLiteral("b"));
        }
        QCOMPARE(Kinefin::displayName(QStringLiteral("admin") + codePoint(0x2060)),
                 QStringLiteral("admin") + bad);
        QCOMPARE(Kinefin::displayName(codePoint(0x2060) + QStringLiteral("admin")),
                 bad + QStringLiteral("admin"));
        QCOMPARE(Kinefin::displayName(codePoint(0x2060)), bad);
        for (const char32_t cp : {0x00adu, 0x200cu, 0x200du, 0x200eu, 0x200fu}) {
            QVERIFY2(!Kinefin::isRefusedNameCharacter(cp), qPrintable(QString::number(cp, 16)));
            QCOMPARE(Kinefin::displayName(between(cp)), between(cp));
        }
        const QString family = codePoint(0x1f468) + codePoint(0x200d) + codePoint(0x1f469);
        QCOMPARE(Kinefin::displayName(family), family);
        QCOMPARE(Kinefin::displayName(QStringLiteral(" a") + QChar(0) + QStringLiteral("\n b\t ")
                                      + codePoint(0x2028) + QStringLiteral("  c ")),
                 QStringLiteral("a b c"));
        // Nothing visible is left
        QVERIFY(Kinefin::displayName({}).isEmpty());
        QVERIFY(Kinefin::displayName(QStringLiteral("  \t ")).isEmpty());
        QVERIFY(Kinefin::displayName(codePoint(0x200c) + codePoint(0x200d) + codePoint(0x00ad)
                                     + QStringLiteral(" ") + codePoint(0x200e) + codePoint(0x200f))
                    .isEmpty());
        // The invisible characters that scripts need are dropped at the end of a name, with the white space around them, and stay inside it and at its start
        const QString anna = QStringLiteral("Anna");
        for (const char32_t cp : {0x00adu, 0x200cu, 0x200du, 0x200eu, 0x200fu}) {
            QCOMPARE(Kinefin::displayName(anna + codePoint(cp)), anna);
            QCOMPARE(Kinefin::displayName(anna + codePoint(cp) + codePoint(cp)), anna);
            QCOMPARE(Kinefin::displayName(codePoint(cp) + anna), codePoint(cp) + anna);
        }
        QCOMPARE(Kinefin::displayName(anna + QStringLiteral(" ") + codePoint(0x200d)
                                      + QStringLiteral("\n") + codePoint(0x00ad) + codePoint(0x200f)
                                      + QStringLiteral(" ")),
                 anna);
        QCOMPARE(Kinefin::displayName(anna + codePoint(0x200d) + QStringLiteral(" Lee")),
                 anna + codePoint(0x200d) + QStringLiteral(" Lee"));
        // A name that ends with a joiner of Persian keeps its inner one and loses the last
        const QString persian = QStringLiteral("می") + codePoint(0x200c) + QStringLiteral("خواهم");
        QCOMPARE(Kinefin::displayName(persian + codePoint(0x200c)), persian);
        // The replacement of a refused character is visible, so what follows it is the end of the name again
        QCOMPARE(Kinefin::displayName(anna + codePoint(0x2060) + codePoint(0x200d)),
                 anna + codePoint(0xfffd));
        QCOMPARE(Kinefin::displayName(anna + codePoint(0x200d) + codePoint(0x2060)),
                 anna + codePoint(0x200d) + codePoint(0xfffd));
    }

    // Names that look different, and a list with one name or none, get no tail
    void nameDistinguishersLeaveNamesThatLookDifferentAlone()
    {
        const QString cleoId = QStringLiteral("ccccccccccccccccccccccccccccccc3");
        const auto none = [](qsizetype count) { return QStringList(count, QString()); };
        QVERIFY(Kinefin::nameDistinguishers({}).isEmpty());
        QVERIFY(Kinefin::distinctDisplayNames({}).isEmpty());
        QCOMPARE(Kinefin::nameDistinguishers(QStringList{QStringLiteral("Anna")}, {kAliceId}),
                 none(1));
        QCOMPARE(Kinefin::distinctDisplayNames(QStringList{QStringLiteral("Anna")}, {kAliceId}),
                 QStringList{QStringLiteral("Anna")});
        const QStringList three{QStringLiteral("Anna"), QStringLiteral("Bob"),
                                QStringLiteral("Cleo")};
        QCOMPARE(Kinefin::nameDistinguishers(three, {kAliceId, kBobId, cleoId}), none(3));
        QCOMPARE(Kinefin::distinctDisplayNames(three, {kAliceId, kBobId, cleoId}), three);
        // A character that shows something is not an invisible one, and a look-alike letter of another script is not compared
        const QList<std::pair<QString, QString>> different{
            {QStringLiteral("Anna"), QStringLiteral("Anne")},
            {QStringLiteral("Anna Lee"), QStringLiteral("AnnaLee")},
            {QStringLiteral("Anna"), QString(QStringLiteral("Anna") + codePoint(0x2060))},
            {QStringLiteral("Anna"),
             QString(QStringLiteral("An") + codePoint(0x2060) + QStringLiteral("na"))},
            {QStringLiteral("Anna"), QString(codePoint(0x0410) + QStringLiteral("nna"))}};
        for (const auto &[first, second] : different) {
            QVERIFY2(Kinefin::nameDistinguishers(QStringList{first, second}, {kAliceId, kBobId})
                         == none(2),
                     qPrintable(first + QStringLiteral(" / ") + second));
        }
    }

    void nameDistinguishersTellApartNamesThatLookAlike_data()
    {
        QTest::addColumn<QString>("first");
        QTest::addColumn<QString>("second");
        const auto inner = [](char32_t cp) {
            return QString(QStringLiteral("An") + codePoint(cp) + QStringLiteral("na"));
        };
        QTest::newRow("case") << QStringLiteral("Anna") << QStringLiteral("ANNA");
        QTest::newRow("soft hyphen inside") << QStringLiteral("Anna") << inner(0x00ad);
        QTest::newRow("joiner inside") << QStringLiteral("Anna") << inner(0x200d);
        QTest::newRow("non-joiner inside") << QStringLiteral("Anna") << inner(0x200c);
        QTest::newRow("left-to-right mark inside") << QStringLiteral("Anna") << inner(0x200e);
        QTest::newRow("combining grapheme joiner inside")
            << QStringLiteral("Anna") << inner(0x034f);
        QTest::newRow("variation selector inside") << QStringLiteral("Anna") << inner(0xfe0f);
        QTest::newRow("several invisible characters")
            << QStringLiteral("Anna")
            << QString(QStringLiteral("A") + codePoint(0x200d) + QStringLiteral("n")
                       + codePoint(0x00ad) + QStringLiteral("n") + codePoint(0xfe0f)
                       + QStringLiteral("a"));
        QTest::newRow("joiner at the end")
            << QStringLiteral("Anna") << QString(QStringLiteral("Anna") + codePoint(0x200d));
        QTest::newRow("fullwidth letters") << QStringLiteral("Anna")
                                           << QString(codePoint(0xff21) + codePoint(0xff4e)
                                                      + codePoint(0xff4e) + codePoint(0xff41));
        QTest::newRow("fullwidth lower case against upper case")
            << QStringLiteral("ANNA")
            << QString(codePoint(0xff41) + codePoint(0xff4e) + codePoint(0xff4e)
                       + codePoint(0xff41));
        QTest::newRow("ligature") << QStringLiteral("file")
                                  << QString(codePoint(0xfb01) + QStringLiteral("le"));
        QTest::newRow("composed and decomposed")
            << QString(QStringLiteral("Zo") + codePoint(0x00eb))
            << QString(QStringLiteral("Zoe") + codePoint(0x0308));
        QTest::newRow("white space") << QStringLiteral("Anna  Lee") << QStringLiteral("Anna\tLee");
    }
    // The tail is the end of the key (the user id, in lower case), and only the entries that look alike get one
    void nameDistinguishersTellApartNamesThatLookAlike()
    {
        QFETCH(QString, first);
        QFETCH(QString, second);
        const QString cleoId = QStringLiteral("ccccccccccccccccccccccccccccccc3");
        const QStringList names{first, QStringLiteral("Bob"), second};
        const QStringList keys{kAliceId, cleoId, kBobId};
        QCOMPARE(Kinefin::nameDistinguishers(names, keys),
                 (QStringList{QStringLiteral("aaa1"), QString(), QStringLiteral("bbb2")}));
        // The label is the name as it is shown, then the tail
        QCOMPARE(Kinefin::distinctDisplayNames(names, keys),
                 (QStringList{Kinefin::displayName(first) + QStringLiteral(" (aaa1)"),
                              QStringLiteral("Bob"),
                              Kinefin::displayName(second) + QStringLiteral(" (bbb2)")}));
        // Another order of the list gives the same tails to the same users
        QCOMPARE(Kinefin::nameDistinguishers(QStringList{second, first}, {kBobId, kAliceId}),
                 (QStringList{QStringLiteral("bbb2"), QStringLiteral("aaa1")}));
    }

    // Entries with one key are one user, whatever their spelling: they need no tail, and an entry keeps the tail of its user
    void nameDistinguishersTellTheSameUserByItsKey()
    {
        const auto none = [](qsizetype count) { return QStringList(count, QString()); };
        const QStringList anna{QStringLiteral("Anna"), QStringLiteral("Anna")};
        QCOMPARE(Kinefin::nameDistinguishers(anna, {kAliceId, kAliceId}), none(2));
        // The keys are compared in lower case, and the tail is in lower case too
        const QStringList spelled{QStringLiteral("Anna"), QStringLiteral("ANNA")};
        QCOMPARE(Kinefin::nameDistinguishers(spelled, {kAliceId, kAliceId.toUpper()}), none(2));
        QCOMPARE(Kinefin::nameDistinguishers(spelled, {kAliceId.toUpper(), kBobId.toUpper()}),
                 (QStringList{QStringLiteral("aaa1"), QStringLiteral("bbb2")}));
        const QStringList three{QStringLiteral("Anna"), QStringLiteral("Anna"),
                                QStringLiteral("ANNA")};
        QCOMPARE(
            Kinefin::nameDistinguishers(three, {kAliceId, kAliceId, kBobId}),
            (QStringList{QStringLiteral("aaa1"), QStringLiteral("aaa1"), QStringLiteral("bbb2")}));
        QCOMPARE(Kinefin::distinctDisplayNames(three, {kAliceId, kAliceId, kBobId}),
                 (QStringList{QStringLiteral("Anna (aaa1)"), QStringLiteral("Anna (aaa1)"),
                              QStringLiteral("ANNA (bbb2)")}));
    }

    // A name that shows nothing has no look to share: it gets no tail and costs the others none
    void nameDistinguishersSkipNamesThatShowNothing()
    {
        const QStringList empties = manyIds(5);
        const QString joinerAndMark = codePoint(0x200c) + QStringLiteral(" ") + codePoint(0x200f);
        const QStringList names{
            QString(),     QStringLiteral("  "),   codePoint(0x00ad),     codePoint(0x200d),
            joinerAndMark, QStringLiteral("Anna"), QStringLiteral("ANNA")};
        const QStringList keys = empties + QStringList{kAliceId, kBobId};
        QCOMPARE(Kinefin::nameDistinguishers(names, keys),
                 (QStringList{QString(), QString(), QString(), QString(), QString(),
                              QStringLiteral("aaa1"), QStringLiteral("bbb2")}));
        QCOMPARE(Kinefin::distinctDisplayNames(names, keys),
                 (QStringList{QString(), QString(), QString(), QString(), QString(),
                              QStringLiteral("Anna (aaa1)"), QStringLiteral("ANNA (bbb2)")}));
        // Without keys too: the hash of a raw name that shows nothing is no reason for a tail
        QCOMPARE(Kinefin::nameDistinguishers(QStringList{QString(), codePoint(0x00ad)}),
                 (QStringList{QString(), QString()}));
    }

    // The last four characters of the key, more while they still leave two users with one tail: the whole group of look-alikes gets the same length
    void nameDistinguishersLengthenTheTailWhileItCollides()
    {
        const QStringList two{QStringLiteral("Anna"), QStringLiteral("ANNA")};
        QCOMPARE(Kinefin::nameDistinguishers(
                     two, {QStringLiteral("1111abcd"), QStringLiteral("2222abcd")}),
                 (QStringList{QStringLiteral("1abcd"), QStringLiteral("2abcd")}));
        const QStringList three{QStringLiteral("Anna"), QStringLiteral("ANNA"),
                                QStringLiteral("anna")};
        QCOMPARE(Kinefin::nameDistinguishers(three, {QStringLiteral("aaaa1111"),
                                                     QStringLiteral("bbbb1111"),
                                                     QStringLiteral("cccc2222")}),
                 (QStringList{QStringLiteral("a1111"), QStringLiteral("b1111"),
                              QStringLiteral("c2222")}));
        // Keys that differ only at their first character give their whole length
        QCOMPARE(Kinefin::nameDistinguishers(
                     two, {QStringLiteral("a0123456789"), QStringLiteral("b0123456789")}),
                 (QStringList{QStringLiteral("a0123456789"), QStringLiteral("b0123456789")}));
        QCOMPARE(Kinefin::distinctDisplayNames(
                     two, {QStringLiteral("1111abcd"), QStringLiteral("2222abcd")}),
                 (QStringList{QStringLiteral("Anna (1abcd)"), QStringLiteral("ANNA (2abcd)")}));
    }

    // Without keys each name is its own user, told by the end of the SHA-256 of its raw spelling
    void nameDistinguishersWithoutKeysUseTheHashOfTheName()
    {
        const auto none = [](qsizetype count) { return QStringList(count, QString()); };
        const QStringList names{QStringLiteral("Anna"), QStringLiteral("ANNA"),
                                QStringLiteral("Bob")};
        QCOMPARE(Kinefin::nameDistinguishers(names),
                 (QStringList{QStringLiteral("5554"), QStringLiteral("ce10"), QString()}));
        QCOMPARE(hashTail(QStringLiteral("Anna")), QStringLiteral("5554"));
        QCOMPARE(Kinefin::distinctDisplayNames(names),
                 (QStringList{QStringLiteral("Anna (5554)"), QStringLiteral("ANNA (ce10)"),
                              QStringLiteral("Bob")}));
        // One raw name twice is one user
        QCOMPARE(Kinefin::nameDistinguishers(
                     QStringList{QStringLiteral("Anna"), QStringLiteral("Anna")}),
                 none(2));
        // Two raw spellings that show the same are two users, and the hash is of the raw one
        const QString joined = QStringLiteral("Anna") + codePoint(0x200d);
        QCOMPARE(Kinefin::nameDistinguishers(QStringList{QStringLiteral("Anna"), joined}),
                 (QStringList{QStringLiteral("5554"), hashTail(joined)}));
        QCOMPARE(hashTail(joined), QStringLiteral("36ea"));
        QCOMPARE(Kinefin::distinctDisplayNames(QStringList{QStringLiteral("Anna"), joined}),
                 (QStringList{QStringLiteral("Anna (5554)"), QStringLiteral("Anna (36ea)")}));
    }

    // A tail can make a label equal to another user's name (a user really named "Anna (3f2a)"): the labels are told apart again, in any order of the list
    void aNameThatLooksLikeALabelGetsATailToo()
    {
        const QString first = QStringLiteral("11111111111111111111111111113f2a");
        const QString second = QStringLiteral("22222222222222222222222222229b9b");
        const QString real = QStringLiteral("33333333333333333333333333330001");
        const QStringList names{QStringLiteral("Anna"), QStringLiteral("Anna"),
                                QStringLiteral("Anna (3f2a)")};
        QCOMPARE(
            Kinefin::nameDistinguishers(names, {first, second, real}),
            (QStringList{QStringLiteral("13f2a"), QStringLiteral("9b9b"), QStringLiteral("0001")}));
        const QStringList labels = Kinefin::distinctDisplayNames(names, {first, second, real});
        QCOMPARE(labels, (QStringList{QStringLiteral("Anna (13f2a)"), QStringLiteral("Anna (9b9b)"),
                                      QStringLiteral("Anna (3f2a) (0001)")}));
        QCOMPARE(QSet<QString>(labels.cbegin(), labels.cend()).size(), labels.size());
        // The real name first in the list
        const QStringList reordered{QStringLiteral("Anna (3f2a)"), QStringLiteral("Anna"),
                                    QStringLiteral("Anna")};
        const QStringList reorderedLabels =
            Kinefin::distinctDisplayNames(reordered, {real, first, second});
        QCOMPARE(reorderedLabels,
                 (QStringList{QStringLiteral("Anna (3f2a) (0001)"), QStringLiteral("Anna (13f2a)"),
                              QStringLiteral("Anna (9b9b)")}));
        QCOMPARE(QSet<QString>(reorderedLabels.cbegin(), reorderedLabels.cend()).size(),
                 reorderedLabels.size());
        // The real name alone, with one "Anna": no look-alike, so no tail and no collision
        QCOMPARE(
            Kinefin::distinctDisplayNames(
                QStringList{QStringLiteral("Anna"), QStringLiteral("Anna (3f2a)")}, {first, real}),
            (QStringList{QStringLiteral("Anna"), QStringLiteral("Anna (3f2a)")}));
    }

    // Each name goes through displayName(), the one rule of every user name
    void distinctDisplayNamesShowEachNameAsDisplayNameDoes()
    {
        const QStringList names{QStringLiteral("Bo\nb"),
                                QString(QStringLiteral("Cleo") + codePoint(0x2060)),
                                QStringLiteral("  Dan  "), codePoint(0x200d)};
        QCOMPARE(Kinefin::distinctDisplayNames(names),
                 (QStringList{QStringLiteral("Bo b"),
                              QString(QStringLiteral("Cleo") + codePoint(0xfffd)),
                              QStringLiteral("Dan"), QString()}));
    }

    // A user name is kept as the server spells it wherever it is sent back (the public list, the signed-in name) and shown with U+FFFD for each character that reorders or hides text, so that one at either end stays visible, while a joiner or a direction mark that scripts need stays; a name with no visible character is dropped
    void userNamesKeepTheirSpellingAndShowWithoutReorderingCharacters()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString bad = codePoint(0xfffd);
        // An isolate left open at the end, an override inside, a joiner of Persian, a tag character past the Basic Multilingual Plane, a Hangul filler, only refused characters, and only what scripts need (no visible character)
        const QString isolate = QStringLiteral("Anna") + codePoint(0x2066);
        const QString override =
            QStringLiteral("bob") + codePoint(0x202e) + QStringLiteral("nimda");
        const QString persian = QStringLiteral("می") + codePoint(0x200c) + QStringLiteral("خواهم");
        const QString tagged = QStringLiteral("Cleo") + codePoint(0xe0001);
        const QString filler = QStringLiteral("Dan") + codePoint(0x3164);
        const QString refusedOnly = codePoint(0x2066) + codePoint(0xe0041);
        const QString hidden =
            codePoint(0x200c) + codePoint(0x00ad) + QStringLiteral(" ") + codePoint(0x200d);
        const QList<std::pair<QString, QString>> names{
            {isolate, QStringLiteral("Anna") + bad},
            {override, QStringLiteral("bob") + bad + QStringLiteral("nimda")},
            {persian, persian},
            {tagged, QStringLiteral("Cleo") + bad},
            {filler, QStringLiteral("Dan") + bad},
            {refusedOnly, bad + bad},
            {hidden, QString()}};
        const QStringList ids = manyIds(int(names.size()));
        QJsonArray listing;
        server.users.clear();
        for (qsizetype i = 0; i < names.size(); ++i) {
            server.users.append({ids.at(i), "t" + QByteArray::number(i), names.at(i).first, {}});
            listing.append(QJsonObject{{QStringLiteral("Id"), ids.at(i)},
                                       {QStringLiteral("Name"), names.at(i).first}});
        }
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QSignalSpy users(&client, &Kinefin::JellyfinClient::publicUsersReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        // The public list keeps the names as they are, the sign-in form sends one back; the name with nothing visible is not listed
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(users.size(), 1);
        const auto list = users.constFirst().constFirst().value<QList<Kinefin::PublicUser>>();
        QCOMPARE(list.size(), names.size() - 1);
        for (qsizetype i = 0; i < list.size(); ++i)
            QCOMPARE(list.at(i).name, names.at(i).first);

        // The signed-in name is the account's, and its display form shows each refused character
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(client.authenticate(isolate, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QCOMPARE(client.userName(), isolate);
        QCOMPARE(client.userDisplayName(), QStringLiteral("Anna") + bad);
        client.forgetSession();
        QVERIFY(client.authenticate(persian, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 2);
        QCOMPARE(client.userName(), persian);
        QCOMPARE(client.userDisplayName(), persian);
        client.forgetSession();
        QVERIFY(client.authenticate(refusedOnly, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 3);
        QCOMPARE(client.userName(), refusedOnly);
        QCOMPARE(client.userDisplayName(), bad + bad);
        client.forgetSession();
        QVERIFY(client.authenticate(hidden, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 4);
        QVERIFY(client.userName().isEmpty());
        QVERIFY(client.userDisplayName().isEmpty());

        // The Users listing shows the display form and leaves out the name with nothing visible
        client.forgetSession();
        QVERIFY(client.authenticate(override, QStringLiteral("x")));
        QTRY_COMPARE(loggedIn.size(), 5);
        QSignalSpy shown(&client, &Kinefin::JellyfinClient::usersReady);
        server.usersListRawBody = QJsonDocument(listing).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(shown.size(), 1);
        const QVariantList listed = shown.constFirst().at(0).toList();
        QCOMPARE(listed.size(), names.size() - 1);
        for (qsizetype i = 0; i < listed.size(); ++i)
            QCOMPARE(listed.at(i).toMap().value(QStringLiteral("name")).toString(),
                     names.at(i).second);
    }

    // Sign Out revokes the token on the server: one POST /Sessions/Logout carrying it, the session gone at once; without a session nothing is sent
    void logoutRevokesTheTokenOnTheServer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        // Probed, not signed in: no token to revoke
        client.logout();
        QTest::qWait(200);
        QVERIFY(server.logoutAuthorizations.isEmpty());
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QSignalSpy cleared(&client, &Kinefin::JellyfinClient::credentialsCleared);
        client.logout();
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(cleared.size(), 1);
        QTRY_COMPARE(server.logoutAuthorizations.size(), 1);
        QVERIFY(server.logoutAuthorizations.constFirst().contains(kTokenField));
        // Signed out, there is no token left to send
        client.logout();
        QTest::qWait(200);
        QCOMPARE(server.logoutAuthorizations.size(), 1);
    }

    // A server that does not answer the Logout holds nothing back: the session ends at once, and the server can be signed in to again while the request hangs
    void logoutDoesNotWaitForTheServer()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.holdLogout = true;
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        client.logout();
        QVERIFY(!client.isAuthenticated());
        QTRY_COMPARE(server.logoutAuthorizations.size(), 1);
        QSignalSpy loggedIn(&client, &Kinefin::JellyfinClient::loginSucceeded);
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_COMPARE(loggedIn.size(), 1);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(server.logoutAuthorizations.size(), 1);
    }

    void verifySessionRefreshesUserName()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);

        server.users[0].name = QStringLiteral("Alice B");
        server.users[0].tag = QStringLiteral("newtag");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(refreshed.constFirst().at(0).toString(), kAliceId);
        QCOMPARE(refreshed.constFirst().at(1).toString(), QStringLiteral("Alice B"));
        QCOMPARE(refreshed.constFirst().at(2).toString(), QStringLiteral("newtag"));
        QCOMPARE(client.userName(), QStringLiteral("Alice B"));
        QCOMPARE(client.userImageTag(), QStringLiteral("newtag"));

        // An invalid name keeps the last good one, a removed avatar clears the tag
        server.users[0].name = QStringLiteral("Bad\nName");
        server.users[0].tag.clear();
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 2);
        QCOMPARE(client.userName(), QStringLiteral("Alice B"));
        QVERIFY(client.userImageTag().isEmpty());
        QCOMPARE(expired.size(), 0);

        // A reply for another user than the session's is a stale or foreign token: it expires like a 401, refreshing nothing
        server.users[0].id = kBobId;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(expired.constFirst().constFirst().toString(), kAliceId);
        QCOMPARE(refreshed.size(), 2);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(client.userId().isEmpty());
    }

    void restoredSessionLearnsItsNameFromVerify()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), QStringLiteral("t1")}};
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.restoreSession(kAliceId, QStringLiteral("tokenalice")));
        QVERIFY(client.userName().isEmpty());
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(client.userName(), QStringLiteral("Alice"));
        QCOMPARE(client.userImageTag(), QStringLiteral("t1"));
    }

    void loginReadsTheAdministratorFlag()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.isAdministrator());
        // The flag is already set when loginSucceeded fires
        bool flagAtSignal = false;
        connect(&client, &Kinefin::JellyfinClient::loginSucceeded, this,
                [&] { flagAtSignal = client.isAdministrator(); });
        server.administrator = true;
        QVERIFY(login(client, server));
        QVERIFY(client.isAdministrator());
        QVERIFY(flagAtSignal);

        // false, a missing field and a value that is not a bool all read as not an administrator
        const QList<QJsonValue> notAdministrator{false, QJsonValue(QJsonValue::Undefined),
                                                 QStringLiteral("true"), 1, QJsonValue::Null};
        for (const QJsonValue &value : notAdministrator) {
            client.forgetSession();
            QVERIFY(!client.isAdministrator());
            server.administratorRaw = value;
            QVERIFY(login(client, server));
            QVERIFY2(!client.isAdministrator(), qPrintable(QString::number(value.type())));
        }
        client.forgetSession();
        server.administratorRaw = true;
        QVERIFY(login(client, server));
        QVERIFY(client.isAdministrator());
        client.disconnectFromServer();
        QVERIFY(!client.isAdministrator());
    }

    void downloadPolicyComesFromTheLogin()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.canDownload());
        bool flagAtSignal = false;
        connect(&client, &Kinefin::JellyfinClient::loginSucceeded, this,
                [&] { flagAtSignal = client.canDownload(); });
        server.canDownload = true;
        QVERIFY(login(client, server));
        QVERIFY(client.canDownload());
        QVERIFY(flagAtSignal);

        const QList<QJsonValue> cannotDownload{false, QJsonValue(QJsonValue::Undefined),
                                               QStringLiteral("true"), 1, QJsonValue::Null};
        for (const QJsonValue &value : cannotDownload) {
            client.forgetSession();
            QVERIFY(!client.canDownload());
            server.canDownloadRaw = value;
            QVERIFY(login(client, server));
            QVERIFY2(!client.canDownload(), qPrintable(QString::number(value.type())));
        }
        client.forgetSession();
        server.canDownloadRaw.reset();
        server.canDownload = true;
        QVERIFY(login(client, server));
        QVERIFY(client.canDownload());
        client.disconnectFromServer();
        QVERIFY(!client.canDownload());
    }

    void verifySessionRefreshesTheDownloadPolicy()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.canDownload());
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        server.canDownload = false;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(!client.canDownload());
        server.canDownload = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 2);
        QVERIFY(client.canDownload());
        server.canDownloadRaw = QStringLiteral("yes");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 3);
        QVERIFY(!client.canDownload());
    }

    void remoteSubtitlesNeedThePolicy()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.remoteSubtitleSearchBody =
            QByteArrayLiteral("[{\"Id\":\"abc123\",\"Name\":\"English\","
                              "\"ProviderName\":\"OpenSubtitles\",\"Format\":\"srt\"}]");
        Kinefin::JellyfinClient client;
        QVERIFY(!client.canManageSubtitles());
        QVERIFY(login(client, server));
        QVERIFY(client.canManageSubtitles());
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteSubtitlesReady);
        QVERIFY(client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        QTRY_COMPARE(ready.count(), 1);
        QCOMPARE(ready.first().at(0).toString(), kPlayItem);
        QCOMPARE(ready.first().at(1).toString(), QStringLiteral("eng"));
        QCOMPARE(ready.first().at(2).toJsonArray().size(), 1);
        QCOMPARE(server.remoteSubtitleSearches.constLast(), QByteArray("eng"));
        QVERIFY(!client.searchRemoteSubtitles(kPlayItem, QStringLiteral("../x")));

        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::remoteSubtitleDownloaded);
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("abc123")));
        QTRY_COMPARE(downloaded.count(), 1);
        QCOMPARE(server.remoteSubtitleDownloads.constLast(), QByteArray("abc123"));
        QVERIFY(!client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("../escape")));
        QVERIFY(!client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("..")));
        QVERIFY(!client.downloadRemoteSubtitle(kPlayItem, QStringLiteral(".")));

        client.forgetSession();
        QVERIFY(!client.canManageSubtitles());
        server.canManageSubtitles = false;
        QVERIFY(login(client, server));
        QVERIFY(!client.canManageSubtitles());
        QVERIFY(!client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        client.forgetSession();
        server.canManageSubtitlesRaw = QStringLiteral("yes");
        QVERIFY(login(client, server));
        QVERIFY(!client.canManageSubtitles());
        client.disconnectFromServer();
    }

    // A remove sends the ids comma-joined as a DELETE and takes the collection's one write slot, which an add shares
    void removingFromACollectionSharesTheCollectionsWriteSlot()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString collection = QStringLiteral("aaaabbbbccccddddeeeeffff00001111");
        const QString first = QStringLiteral("11112222333344445555666677778888");
        const QString second = QStringLiteral("99990000aaaabbbbccccddddeeeeffff");
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy removed(&client, &Kinefin::JellyfinClient::collectionItemsRemoved);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::collectionItemsRemoveFailed);
        QSignalSpy added(&client, &Kinefin::JellyfinClient::collectionItemsAdded);

        QVERIFY(client.removeFromCollection(collection, {first, second}));
        QVERIFY(!client.removeFromCollection(collection, {first}));
        QVERIFY(!client.addToCollection(collection, {first}));
        QTRY_COMPARE(removed.size(), 1);
        QCOMPARE(removed.constFirst().at(0).toString(), collection);
        QCOMPARE(removed.constFirst().at(1).toStringList(), (QStringList{first, second}));
        QCOMPARE(server.collectionRemoves.size(), 1);
        const QUrl route(QString::fromLatin1(server.collectionRemoves.constFirst()));
        QVERIFY2(route.path().endsWith(QString(QStringLiteral("/Collections/") + collection
                                               + QStringLiteral("/Items"))),
                 qPrintable(route.path()));
        QCOMPARE(QUrlQuery(route).queryItemValue(QStringLiteral("ids")),
                 QString(first + QLatin1Char(',') + second));
        QVERIFY(server.collectionAdds.isEmpty());

        // The slot is free again; another collection never waits on this one
        QVERIFY(client.addToCollection(collection, {first}));
        QVERIFY(client.removeFromCollection(QStringLiteral("cccc1111dddd2222eeee3333ffff4444"),
                                            {second}));
        QTRY_COMPARE(added.size(), 1);
        QTRY_COMPARE(removed.size(), 2);

        // Refused without a request: no ids, more than one write's worth, a malformed id
        QVERIFY(!client.removeFromCollection(collection, {}));
        QStringList many;
        for (int i = 0; i < Kinefin::MaxPlaylistWriteIds + 1; ++i)
            many.append(QStringLiteral("%1").arg(i, 32, 16, QLatin1Char('0')));
        QVERIFY(!client.removeFromCollection(collection, many));
        QVERIFY(!client.removeFromCollection(collection, {QStringLiteral("../x")}));
        QVERIFY(!client.removeFromCollection(QStringLiteral("bad id"), {first}));
        QCOMPARE(server.collectionRemoves.size(), 2);

        // A refusal carries its status and keeps the session; a 401 ends it with no failure signal
        server.collectionRemoveStatus = 403;
        QVERIFY(client.removeFromCollection(collection, {first}));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(2).toInt(), 403);
        QCOMPARE(failed.constFirst().at(1).toStringList(), QStringList{first});
        QVERIFY(client.isAuthenticated());
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.collectionRemoveStatus = 401;
        QVERIFY(client.removeFromCollection(collection, {first}));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(failed.size(), 1);
        QCOMPARE(removed.size(), 2);
    }

    // An add carries up to one write's worth of ids, comma-joined, and its outcome names them all
    void addingToACollectionSendsSeveralIdsInOneWrite()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString collection = QStringLiteral("aaaabbbbccccddddeeeeffff00001111");
        const QStringList ids = manyIds(Kinefin::MaxPlaylistWriteIds);
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy added(&client, &Kinefin::JellyfinClient::collectionItemsAdded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::collectionItemsAddFailed);
        QVERIFY(!client.addToCollection(collection, {}));
        QVERIFY(!client.addToCollection(collection, manyIds(Kinefin::MaxPlaylistWriteIds + 1)));
        QVERIFY(!client.addToCollection(collection, {kItemA, QStringLiteral("a b")}));
        QVERIFY(client.addToCollection(collection, ids));
        QTRY_COMPARE(added.size(), 1);
        QCOMPARE(added.constFirst().at(1).toStringList(), ids);
        QCOMPARE(server.collectionAdds.size(), 1);
        const QUrl route(QString::fromLatin1(server.collectionAdds.constFirst()));
        QCOMPARE(QUrlQuery(route).queryItemValue(QStringLiteral("ids")),
                 ids.join(QLatin1Char(',')));
        server.collectionAddStatus = 403;
        QVERIFY(client.addToCollection(collection, {kItemA, kItemB}));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toStringList(), (QStringList{kItemA, kItemB}));
        QCOMPARE(failed.constFirst().at(2).toInt(), 403);
    }

    // Collection writes need `Policy.EnableCollectionManagement`, read at sign-in and at every re-check; an administrator without it gets nothing more
    void collectionWritesNeedThePolicy()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString collection = QStringLiteral("aaaabbbbccccddddeeeeffff00001111");
        const QString item = QStringLiteral("11112222333344445555666677778888");
        Kinefin::JellyfinClient client;
        QVERIFY(!client.canManageCollections());
        server.canManageCollections = false;
        server.administrator = true;
        QVERIFY(login(client, server));
        QVERIFY(client.isAdministrator());
        QVERIFY(!client.canManageCollections());
        QVERIFY(!client.removeFromCollection(collection, {item}));
        QVERIFY(!client.addToCollection(collection, {item}));
        QVERIFY(!client.createCollection(QStringLiteral("Saga"), {item}));

        // Granted on the server: the next re-check of the session lets the writes through
        server.canManageCollections = true;
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(client.canManageCollections());
        QSignalSpy removed(&client, &Kinefin::JellyfinClient::collectionItemsRemoved);
        QVERIFY(client.removeFromCollection(collection, {item}));
        QTRY_COMPARE(removed.size(), 1);

        // A value that is not a bool counts as no, and a session that ends takes it along
        server.canManageCollectionsRaw = QStringLiteral("yes");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 2);
        QVERIFY(!client.canManageCollections());
        server.canManageCollectionsRaw.reset();
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 3);
        QVERIFY(client.canManageCollections());
        client.forgetSession();
        QVERIFY(!client.canManageCollections());
        QVERIFY(server.collectionRemoves.size() == 1 && server.collectionAdds.isEmpty()
                && server.collectionCreates.isEmpty());
    }

    // 12.4 lists a downloaded file only after its queued refresh: the client waits for the item to show it before saying it is there
    void aDownloadedSubtitleIsAnnouncedOnceTheServerListsIt()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.externalSubtitleStreams = 0;
        server.remoteSubtitleVisibleAfterReads = 2;
        Kinefin::JellyfinClient client;
        client.setRemoteSubtitleSaveTiming(20, 10);
        QVERIFY(login(client, server));
        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::remoteSubtitleDownloaded);
        QSignalSpy notSaved(&client, &Kinefin::JellyfinClient::remoteSubtitleNotSaved);
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("abc123")));
        QTRY_COMPARE(downloaded.size(), 1);
        QCOMPARE(downloaded.first().at(0).toString(), kPlayItem);
        QCOMPARE(notSaved.size(), 0);
        // One read before the download, then the polls until the third read after it shows the file
        QCOMPARE(server.mediaStreamsReads, 4);
        QCOMPARE(server.externalSubtitleStreams, 1);
        // Through the documented item route, the user in the query
        const QByteArray itemRoute = "/jellyfin/Items/" + kPlayItem.toUtf8() + "?userId=";
        QVERIFY(server.mediaStreamsRoute.startsWith(itemRoute));
    }

    // A 204 for a file the server could not save (a read-only media folder) ends in remoteSubtitleNotSaved, once the wait is over
    void aSubtitleTheServerDidNotSaveIsReported()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.externalSubtitleStreams = 0;
        server.remoteSubtitleSaves = false;
        Kinefin::JellyfinClient client;
        client.setRemoteSubtitleSaveTiming(20, 3);
        QVERIFY(login(client, server));
        QSignalSpy downloaded(&client, &Kinefin::JellyfinClient::remoteSubtitleDownloaded);
        QSignalSpy notSaved(&client, &Kinefin::JellyfinClient::remoteSubtitleNotSaved);
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("abc123")));
        QTRY_COMPARE(notSaved.size(), 1);
        QCOMPARE(notSaved.first().at(1).toString(), QStringLiteral("abc123"));
        QCOMPARE(downloaded.size(), 0);
        QCOMPARE(server.mediaStreamsReads, 4);
        // A newer download ends the wait of the one before: only the newer one answers
        server.remoteSubtitleSaves = true;
        server.remoteSubtitleVisibleAfterReads = 1;
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("old111")));
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("new222")));
        QTRY_COMPARE(downloaded.size(), 1);
        QCOMPARE(downloaded.first().at(1).toString(), QStringLiteral("new222"));
        QTest::qWait(200);
        QCOMPARE(downloaded.size(), 1);
        QCOMPARE(notSaved.size(), 1);
    }

    void remoteSubtitleFailuresAreReported()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::remoteSubtitlesReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::remoteSubtitlesFailed);

        server.remoteSubtitleSearchStatus = 500;
        QVERIFY(client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(0).toString(), kPlayItem);
        QCOMPARE(failed.first().at(1).toString(), QStringLiteral("eng"));
        QCOMPARE(failed.takeFirst().at(2).toInt(), 500);
        QCOMPARE(ready.size(), 0);

        // A body that is not an array of objects breaks the contract, not just the JSON syntax
        server.remoteSubtitleSearchStatus = 0;
        server.remoteSubtitleSearchBody = QByteArrayLiteral("{}");
        QVERIFY(client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(ready.size(), 0);
        failed.clear();
        server.remoteSubtitleSearchBody = QByteArrayLiteral("[\"not an object\"]");
        QVERIFY(client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(ready.size(), 0);

        QSignalSpy downloadFailed(&client, &Kinefin::JellyfinClient::remoteSubtitleDownloadFailed);
        server.remoteSubtitleDownloadStatus = 500;
        QVERIFY(client.downloadRemoteSubtitle(kPlayItem, QStringLiteral("abc123")));
        QTRY_COMPARE(downloadFailed.size(), 1);
        QCOMPARE(downloadFailed.first().at(0).toString(), kPlayItem);
        QCOMPARE(downloadFailed.first().at(1).toString(), QStringLiteral("abc123"));
        QCOMPARE(downloadFailed.first().at(2).toInt(), 500);

        // A 401 is the session ending, not a search failure the dialog could explain
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        const int failuresBefore401 = failed.size();
        server.remoteSubtitleSearchStatus = 401;
        QVERIFY(client.searchRemoteSubtitles(kPlayItem, QStringLiteral("eng")));
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QCOMPARE(failed.size(), failuresBefore401);
    }

    void downloadUrlNeedsAnAuthenticatedSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(client.downloadUrl(kPlayItem).isEmpty());
        QVERIFY(login(client, server));
        const QUrl url = client.downloadUrl(kPlayItem);
        QVERIFY(url.isValid());
        QVERIFY(url.path().endsWith(QStringLiteral("/Items/%1/Download").arg(kPlayItem)));
        QVERIFY(!url.hasQuery());
        QVERIFY(!url.toString().contains(QStringLiteral("Token")));
        QVERIFY(client.downloadUrl(QStringLiteral("../escape")).isEmpty());
        QVERIFY(client.downloadUrl(QString()).isEmpty());
        client.forgetSession();
        QVERIFY(client.downloadUrl(kPlayItem).isEmpty());
    }

    // The theme songs' stream: static, with no token and no other parameter
    void audioStreamUrlNeedsAnAuthenticatedSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(client.audioStreamUrl(kPlayItem).isEmpty());
        QVERIFY(login(client, server));
        const QUrl url = client.audioStreamUrl(kPlayItem);
        QVERIFY(url.isValid());
        QVERIFY(url.path().endsWith(QStringLiteral("/Audio/%1/stream").arg(kPlayItem)));
        QCOMPARE(url.query(), QStringLiteral("static=true"));
        QCOMPARE(url.host(), client.serverUrl().host());
        QVERIFY(client.audioStreamUrl(QStringLiteral("../escape")).isEmpty());
        client.forgetSession();
        QVERIFY(client.audioStreamUrl(kPlayItem).isEmpty());
    }

    void subtitleFileUrlIsBuiltOnlyForValidInput()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        const QString source = QStringLiteral("0123abcd-ef01-2345-6789-abcdef012345");
        QVERIFY(client.subtitleFileUrl(kPlayItem, source, 2, QStringLiteral("srt")).isEmpty());
        QVERIFY(login(client, server));
        const QUrl url = client.subtitleFileUrl(kPlayItem, source, 2, QStringLiteral("srt"));
        QVERIFY(url.isValid());
        QVERIFY(url.path().endsWith(
            QStringLiteral("/Videos/%1/%2/Subtitles/2/0/Stream.srt").arg(kPlayItem, source)));
        QVERIFY(!url.hasQuery());
        QVERIFY(!url.toString().contains(QStringLiteral("Token")));
        for (const QString &extension :
             {QStringLiteral("ass"), QStringLiteral("ssa"), QStringLiteral("vtt")})
            QVERIFY(!client.subtitleFileUrl(kPlayItem, source, 0, extension).isEmpty());
        QVERIFY(!client.subtitleFileUrl(kPlayItem, source, 9999, QStringLiteral("srt")).isEmpty());

        QVERIFY(
            client.subtitleFileUrl(QStringLiteral("../escape"), source, 2, QStringLiteral("srt"))
                .isEmpty());
        QVERIFY(client.subtitleFileUrl(QString(), source, 2, QStringLiteral("srt")).isEmpty());
        QVERIFY(client.subtitleFileUrl(kPlayItem, QStringLiteral("a/b"), 2, QStringLiteral("srt"))
                    .isEmpty());
        QVERIFY(client.subtitleFileUrl(kPlayItem, QString(), 2, QStringLiteral("srt")).isEmpty());
        QVERIFY(client.subtitleFileUrl(kPlayItem, source, -1, QStringLiteral("srt")).isEmpty());
        QVERIFY(client.subtitleFileUrl(kPlayItem, source, 10000, QStringLiteral("srt")).isEmpty());
        for (const QString &extension :
             {QString(), QStringLiteral("sub"), QStringLiteral("SRT"), QStringLiteral("srt/../x"),
              QStringLiteral("srt?x=1"), QStringLiteral("webvtt")})
            QVERIFY(client.subtitleFileUrl(kPlayItem, source, 2, extension).isEmpty());
        client.forgetSession();
        QVERIFY(client.subtitleFileUrl(kPlayItem, source, 2, QStringLiteral("srt")).isEmpty());
    }

    void verifySessionRefreshesTheAdministratorFlag()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.isAdministrator());
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);

        // The flag is set when the signal fires; a demotion on the server shows on the next re-check
        bool flagAtSignal = true;
        connect(&client, &Kinefin::JellyfinClient::userProfileRefreshed, this,
                [&] { flagAtSignal = client.isAdministrator(); });
        server.users[0].administrator = false;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(!client.isAdministrator());
        QVERIFY(!flagAtSignal);
        server.users[0].administrator = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 2);
        QVERIFY(client.isAdministrator());

        // A non-bool or missing flag in the reply reads as false
        server.administratorRaw = QStringLiteral("yes");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 3);
        QVERIFY(!client.isAdministrator());
        server.administratorRaw = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 4);
        QVERIFY(client.isAdministrator());
        server.administratorRaw = QJsonValue(QJsonValue::Undefined);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 5);
        QVERIFY(!client.isAdministrator());

        // A failed re-check changes nothing
        server.administratorRaw = true;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 6);
        QVERIFY(client.isAdministrator());
        server.usersMeStatus = 500;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(server.usersMeRequests, 7);
        // A new re-check is refused while one is in flight: once it is sent, the failed reply was handled (QTRY evaluates its expression once more after success, hence the latch)
        bool sent = false;
        QTRY_VERIFY(sent || (sent = client.verifySession()));
        QVERIFY(client.isAdministrator());
    }

    void restoredSessionLearnsTheAdministratorFlagFromVerify()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(client.restoreSession(kAliceId, QStringLiteral("tokenalice")));
        QVERIFY(!client.isAdministrator());
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QVERIFY(client.verifySession());
        QTRY_COMPARE(refreshed.size(), 1);
        QVERIFY(client.isAdministrator());
    }

    void administratorFlagIsClearedWithTheSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}},
                        {kBobId, "tokenbob", QStringLiteral("Bob"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.isAdministrator());
        // A 401 on the re-check
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.deniedUsersMeTokens.insert("tokenalice");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(expired.size(), 1);
        QVERIFY(!client.isAdministrator());
        // A reply for another user than the session's
        server.deniedUsersMeTokens.clear();
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.isAdministrator());
        server.users[0].id = kBobId;
        QVERIFY(client.verifySession());
        QTRY_COMPARE(expired.size(), 2);
        QVERIFY(!client.isAdministrator());
        // Another user signing in after an administrator does not inherit the flag
        server.users[0].id = kAliceId;
        QVERIFY(loginAs(client, server, QStringLiteral("Alice")));
        QVERIFY(client.isAdministrator());
        client.forgetSession();
        server.users[1].administrator = false;
        QVERIFY(loginAs(client, server, QStringLiteral("Bob")));
        QVERIFY(!client.isAdministrator());
    }

    void sessionExpiredNamesTheUser()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "tokenalice", QStringLiteral("Alice"), {}},
                        {kBobId, "tokenbob", QStringLiteral("Bob"), {}}};
        Kinefin::JellyfinClient client;
        QVERIFY(loginAs(client, server, QStringLiteral("Bob")));
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.deniedUsersMeTokens.insert("tokenbob");
        QVERIFY(client.verifySession());
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(expired.constFirst().constFirst().toString(), kBobId);
        QVERIFY(client.userId().isEmpty());
        QVERIFY(client.userName().isEmpty());
    }

    void publicUsersAreBoundedAndValidated()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.fetchPublicUsers()); // not probed yet
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QSignalSpy users(&client, &Kinefin::JellyfinClient::publicUsersReady);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::publicUsersFailed);
        QVERIFY(!client.fetchPublicUsers()); // still probing
        QTRY_COMPARE(ready.size(), 1);

        QJsonArray entries;
        entries.append(publicEntry(QStringLiteral("bad id;x"), QStringLiteral("BadId")));
        entries.append(publicEntry(kAliceId, QStringLiteral("Two\nLines")));
        entries.append(
            publicEntry(kAliceId, QString(Kinefin::MaxUserNameChars + 1, QLatin1Char('n'))));
        entries.append(publicEntry(kAliceId, QStringLiteral("   ")));
        entries.append(publicEntry(kBobId, QStringLiteral("Bob"), QStringLiteral("bad tag")));
        for (int i = 0; i < 150; ++i)
            entries.append(publicEntry(QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('0')),
                                       QStringLiteral("User %1").arg(i),
                                       QStringLiteral("tag%1").arg(i)));
        server.publicUsersRawBody = QJsonDocument(entries).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(users.size(), 1);
        QCOMPARE(failed.size(), 0);
        const auto list = users.constFirst().constFirst().value<QList<Kinefin::PublicUser>>();
        QCOMPARE(list.size(), Kinefin::MaxPublicUsers);
        // The entries with an invalid id or name are dropped, an invalid tag only empties the tag
        QCOMPARE(list.at(0).id, kBobId);
        QCOMPARE(list.at(0).name, QStringLiteral("Bob"));
        QVERIFY(list.at(0).imageTag.isEmpty());
        QCOMPARE(list.at(1).name, QStringLiteral("User 0"));
        QCOMPARE(list.at(1).imageTag, QStringLiteral("tag0"));
        // No credentials go out
        QCOMPARE(server.publicUsersRequests, 1);
        QVERIFY(server.lastPublicUsersAuth.isEmpty());

        // Failures: a status, a body that is not an array, a body with a non-object entry
        server.publicUsersStatus = 500;
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).toInt(), 500);
        server.publicUsersStatus = 200;
        server.publicUsersRawBody = "{\"Items\":[]}";
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(failed.size(), 2);
        server.publicUsersRawBody = "[1,2]";
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(users.size(), 1);

        // The hidden users are the server's business: the generated list leaves them out
        server.publicUsersRawBody.clear();
        server.users = {{kAliceId, "ta", QStringLiteral("Alice"), QStringLiteral("t1")},
                        {kBobId, "tb", QStringLiteral("Bob"), {}, true}};
        QVERIFY(client.fetchPublicUsers());
        QTRY_COMPARE(users.size(), 2);
        const auto visible = users.constLast().constFirst().value<QList<Kinefin::PublicUser>>();
        QCOMPARE(visible.size(), 1);
        QCOMPARE(visible.constFirst().id, kAliceId);
    }

    void publicUsersWorkWithoutASession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        server.users = {{kAliceId, "ta", QStringLiteral("Alice"), {}}};
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(!client.isAuthenticated());
        QSignalSpy users(&client, &Kinefin::JellyfinClient::publicUsersReady);
        QVERIFY(client.fetchPublicUsers());
        // A disconnect ends the request without a signal
        client.disconnectFromServer();
        QTest::qWait(100);
        QCOMPARE(users.size(), 0);
        QVERIFY(!client.fetchPublicUsers());
    }

    void userImageUrlPassesAllowlist()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(client.userImageUrl(kAliceId, QStringLiteral("t1")).isEmpty()); // no server yet
        QVERIFY(prepare(client, server));
        const QUrl base = client.serverUrl();
        const QUrl built = client.userImageUrl(kAliceId, QStringLiteral("tag-a1"));
        QCOMPARE(built,
                 QUrl(server.url(
                     QStringLiteral("/jellyfin/UserImage?userId=%1&tag=tag-a1").arg(kAliceId))));
        QVERIFY(!built.toString().contains(QLatin1String("Token"), Qt::CaseInsensitive));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(base, built));
        // The item image shape keeps working
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(
            base,
            client.imageUrl(kPlayItem, QStringLiteral("Primary"), 400, QStringLiteral("abc"))));
        // No tag: the parameter is left out and the URL still passes
        const QUrl untagged = client.userImageUrl(kAliceId, {});
        QVERIFY(!untagged.isEmpty());
        QVERIFY(!untagged.query().contains(QLatin1String("tag")));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(base, untagged));
        // Refusals: bad id, bad tag
        QVERIFY(client.userImageUrl(QStringLiteral("bad id"), {}).isEmpty());
        QVERIFY(client.userImageUrl({}, {}).isEmpty());
        QVERIFY(client.userImageUrl(kAliceId, QStringLiteral("tag?x=1")).isEmpty());
        QVERIFY(client.userImageUrl(kAliceId, QStringLiteral("tag&x")).isEmpty());
        // A base with a path prefix
        const QUrl prefixed(base.toString() + QStringLiteral("/a%20b"));
        QUrl underPrefix = built;
        underPrefix.setPath(prefixed.path() + QStringLiteral("/UserImage"));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(prefixed, underPrefix));
        QVERIFY(!Kinefin::JellyfinClient::isServerImageUrl(prefixed, built));
    }

    void allowlistRejectsUserImageWithForeignHostOrExtraPath()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(prepare(client, server));
        const QUrl base = client.serverUrl();
        const QUrl built = client.userImageUrl(kAliceId, QStringLiteral("tag-a1"));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(base, built));
        const auto refused = [&](const QUrl &url) {
            return !Kinefin::JellyfinClient::isServerImageUrl(base, url);
        };
        QUrl otherPort = built;
        otherPort.setPort(base.port() + 1);
        QVERIFY(refused(otherPort));
        QUrl otherHost = built;
        otherHost.setHost(QStringLiteral("example.invalid"));
        QVERIFY(refused(otherHost));
        QUrl otherScheme = built;
        otherScheme.setScheme(QStringLiteral("https"));
        QVERIFY(refused(otherScheme));
        QUrl credentials = built;
        credentials.setUserName(QStringLiteral("user"));
        QVERIFY(refused(credentials));
        QUrl fragment = built;
        fragment.setFragment(QStringLiteral("x"));
        QVERIFY(refused(fragment));
        // Extra path, a different route, a missing prefix, a traversal and an encoded slash
        for (const QString &path :
             {QStringLiteral("/jellyfin/UserImage/extra"), QStringLiteral("/jellyfin/UserImage/"),
              QStringLiteral("/jellyfin/UserImages"), QStringLiteral("/UserImage"),
              QStringLiteral("/jellyfin/Users/Me"), QStringLiteral("/jellyfin/x/../Users/Me"),
              QStringLiteral("/jellyfin/UserImage%2Fextra")}) {
            QUrl url = built;
            url.setPath(path, QUrl::StrictMode);
            QVERIFY2(refused(url), qPrintable(path));
        }
        // The query is exactly the builder's: valid userId, optional valid tag, nothing else, nothing twice
        const QString root = base.toString() + QStringLiteral("/UserImage?");
        const QStringList queries = {
            QString(),
            QStringLiteral("tag=tag-a1"),
            QStringLiteral("userId=bad%20id"),
            QStringLiteral("userId=") + kAliceId + QStringLiteral("&tag=bad%20tag"),
            QStringLiteral("userId=") + kAliceId + QStringLiteral("&maxWidth=96"),
            QStringLiteral("userId=") + kAliceId + QStringLiteral("&format=png"),
            QStringLiteral("userId=") + kAliceId + QStringLiteral("&userId=") + kBobId,
            QStringLiteral("userId=") + kAliceId + QStringLiteral("&api_key=secret"),
        };
        for (const QString &query : queries)
            QVERIFY2(refused(QUrl(root + query)), qPrintable(query));
        QVERIFY(Kinefin::JellyfinClient::isServerImageUrl(
            base, QUrl(root + QStringLiteral("userId=") + kAliceId)));
    }

    void accountCallsRefuseWithoutSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.fetchCurrentUserConfiguration());
        QVERIFY(!client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("A"), 1}}));
        QVERIFY(!client.fetchCultures());
        QVERIFY(!client.fetchDisplayHomeSections());
        // Probed but signed out
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        const int requestsBefore = server.requestCount;
        QVERIFY(!client.fetchCurrentUserConfiguration());
        QVERIFY(!client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("A"), 1}}));
        QVERIFY(!client.fetchCultures());
        QVERIFY(!client.fetchDisplayHomeSections());
        QTest::qWait(50);
        QCOMPARE(server.requestCount, requestsBefore);
        QVERIFY(server.accountCalls.isEmpty());
        // Signed in, an empty configuration is never sent
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_VERIFY(client.isAuthenticated());
        QVERIFY(!client.updateCurrentUserConfiguration(QJsonObject()));
        QTest::qWait(50);
        QVERIFY(server.accountCalls.isEmpty());
    }

    void accountCallsCarryAuthAndShape()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy user(&client, &Kinefin::JellyfinClient::currentUserConfigurationReady);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy cultures(&client, &Kinefin::JellyfinClient::culturesReady);
        QSignalSpy sections(&client, &Kinefin::JellyfinClient::displayHomeSectionsReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy listingFailures(&client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QSignalSpy views(&client, &Kinefin::JellyfinClient::userViewsReady);

        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(user.size(), 1);
        QCOMPARE(server.usersMeRequests, 1);
        QVERIFY(server.lastUsersMeAuth.contains(kTokenField));
        QCOMPARE(user.constFirst().constFirst().value<QJsonObject>().value(QStringLiteral("Name")),
                 QJsonValue(QStringLiteral("demo")));

        const QJsonObject configuration{
            {QStringLiteral("AudioLanguagePreference"), QStringLiteral("ita")},
            {QStringLiteral("GroupedFolders"), QJsonArray{QStringLiteral("a1")}},
            {QStringLiteral("SubtitleMode"), QStringLiteral("Smart")},
            {QStringLiteral("Unknown"), QJsonValue::Null}};
        QVERIFY(client.updateCurrentUserConfiguration(configuration));
        QTRY_COMPARE(updated.size(), 1);
        QCOMPARE(server.accountCalls.size(), 1);
        const FakeJellyfin::AccountCall post = server.accountCalls.constFirst();
        QCOMPARE(post.method, QByteArrayLiteral("POST"));
        QCOMPARE(post.route, QByteArrayLiteral("/jellyfin/Users/Configuration"));
        QVERIFY(post.auth.contains(kTokenField));
        QCOMPARE(post.contentType, QByteArrayLiteral("application/json"));
        QCOMPARE(QJsonDocument::fromJson(post.body).object(), configuration);

        QVERIFY(client.fetchCultures());
        QTRY_COMPARE(cultures.size(), 1);
        QCOMPARE(cultures.constFirst().constFirst().value<QJsonArray>().size(), 2);
        const FakeJellyfin::AccountCall get = server.accountCalls.constLast();
        QCOMPARE(get.method, QByteArrayLiteral("GET"));
        QCOMPARE(get.route, QByteArrayLiteral("/jellyfin/Localization/Cultures"));
        QVERIFY(get.auth.contains(kTokenField));

        QVERIFY(client.fetchDisplayHomeSections());
        QTRY_COMPARE(sections.size(), 1);
        const FakeJellyfin::AccountCall display = server.accountCalls.constLast();
        QCOMPARE(display.method, QByteArrayLiteral("GET"));
        QVERIFY(display.route.startsWith("/jellyfin/DisplayPreferences/usersettings?"));
        QVERIFY(display.auth.contains(kTokenField));
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(display.route);
        QCOMPARE(wire.queryItemValue(QStringLiteral("userId")), client.userId());
        QCOMPARE(wire.queryItemValue(QStringLiteral("client")), QStringLiteral("emby"));
        // Only the CustomPrefs object comes back, values as sent
        const QJsonObject prefs = sections.constFirst().constFirst().value<QJsonObject>();
        QCOMPARE(prefs.size(), 2);
        QCOMPARE(prefs.value(QStringLiteral("homesection1")), QJsonValue(QStringLiteral("resume")));

        // None of it touched the other channels
        QCOMPARE(failures.size(), 0);
        QCOMPARE(listingFailures.size(), 0);
        QCOMPARE(refreshed.size(), 0);
        QCOMPARE(views.size(), 0);
    }

    void currentUserKeepsUnknownFieldsAndNulls()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QByteArray raw =
            R"({"Id":"d5ed5d4e2e5447b58e9f2b6f7bd5c96a","Name":"demo","Future":{"Deep":[1,null,{"X":true}]},
                "PrimaryImageTag":null,
                "Configuration":{"AudioLanguagePreference":null,"SubtitleMode":"FutureMode",
                "OrderedViews":[],"GroupedFolders":null,"NewField":{"a":[1,2]}}})";
        server.usersMeRawBody = raw;
        QSignalSpy user(&client, &Kinefin::JellyfinClient::currentUserConfigurationReady);
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(user.size(), 1);
        QCOMPARE(user.constFirst().constFirst().value<QJsonObject>(),
                 QJsonDocument::fromJson(raw).object());
        const QJsonObject configuration = user.constFirst()
                                              .constFirst()
                                              .value<QJsonObject>()
                                              .value(QStringLiteral("Configuration"))
                                              .toObject();
        QVERIFY(configuration.contains(QStringLiteral("GroupedFolders")));
        QVERIFY(configuration.value(QStringLiteral("GroupedFolders")).isNull());
        QVERIFY(configuration.value(QStringLiteral("NewField")).isObject());
    }

    void updateAcceptsNoContentAndOk()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::userConfigurationUpdateFailed);
        const QJsonObject configuration{{QStringLiteral("PlayDefaultAudioTrack"), true}};
        for (const int status : {204, 200}) {
            server.userConfigurationStatus = status;
            QVERIFY(client.updateCurrentUserConfiguration(configuration));
            QTRY_COMPARE(updated.size(), status == 204 ? 1 : 2);
        }
        QCOMPARE(failed.size(), 0);
    }

    void accountCallsReportFailures()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy userFailed(&client, &Kinefin::JellyfinClient::currentUserConfigurationFailed);
        QSignalSpy userReady(&client, &Kinefin::JellyfinClient::currentUserConfigurationReady);
        QSignalSpy updateFailed(&client, &Kinefin::JellyfinClient::userConfigurationUpdateFailed);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy culturesFailed(&client, &Kinefin::JellyfinClient::culturesFailed);
        QSignalSpy culturesReady(&client, &Kinefin::JellyfinClient::culturesReady);
        QSignalSpy sectionsFailed(&client, &Kinefin::JellyfinClient::displayHomeSectionsFailed);
        QSignalSpy sectionsReady(&client, &Kinefin::JellyfinClient::displayHomeSectionsReady);
        QSignalSpy requestFailures(&client, &Kinefin::JellyfinClient::requestFailed);
        QSignalSpy listingFailures(&client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);

        // A 5xx, a 4xx and a body that is not what the route promises
        server.usersMeStatus = 500;
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(userFailed.size(), 1);
        QCOMPARE(userFailed.constLast().at(0).toInt(), 500);
        server.usersMeStatus = 404;
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(userFailed.size(), 2);
        QCOMPARE(userFailed.constLast().at(0).toInt(), 404);
        server.usersMeStatus = 204;
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(userFailed.size(), 3);
        server.usersMeStatus = 0;
        for (const QByteArray &body : {QByteArrayLiteral("not json"), QByteArrayLiteral("[]")}) {
            server.usersMeRawBody = body;
            const qsizetype before = userFailed.size();
            QVERIFY(client.fetchCurrentUserConfiguration());
            QTRY_COMPARE(userFailed.size(), before + 1);
            QCOMPARE(userFailed.constLast().at(1).toString(),
                     QStringLiteral("Invalid user response"));
        }
        server.usersMeRawBody.clear();

        for (const int status : {500, 403, 404}) {
            server.userConfigurationStatus = status;
            const qsizetype before = updateFailed.size();
            QVERIFY(client.updateCurrentUserConfiguration(
                QJsonObject{{QStringLiteral("A"), QStringLiteral("b")}}));
            QTRY_COMPARE(updateFailed.size(), before + 1);
            QCOMPARE(updateFailed.constLast().at(0).toInt(), status);
        }

        server.culturesStatus = 503;
        QVERIFY(client.fetchCultures());
        QTRY_COMPARE(culturesFailed.size(), 1);
        QCOMPARE(culturesFailed.constLast().at(0).toInt(), 503);
        server.culturesStatus = 0;
        // Not an array, not JSON, an entry that is not an object
        for (const QByteArray &body :
             {QByteArrayLiteral("{}"), QByteArrayLiteral("garbage"), QByteArrayLiteral("[1]")}) {
            server.culturesRawBody = body;
            const qsizetype before = culturesFailed.size();
            QVERIFY(client.fetchCultures());
            QTRY_COMPARE(culturesFailed.size(), before + 1);
            QCOMPARE(culturesFailed.constLast().at(1).toString(),
                     QStringLiteral("Invalid cultures response"));
        }

        server.displayPreferencesStatus = 404;
        QVERIFY(client.fetchDisplayHomeSections());
        QTRY_COMPARE(sectionsFailed.size(), 1);
        QCOMPARE(sectionsFailed.constLast().at(0).toInt(), 404);
        server.displayPreferencesStatus = 0;
        // Not JSON, not an object, no CustomPrefs, CustomPrefs not an object
        for (const QByteArray &body :
             {QByteArrayLiteral("garbage"), QByteArrayLiteral("[]"), QByteArrayLiteral("{}"),
              QByteArrayLiteral(R"({"CustomPrefs":null})"),
              QByteArrayLiteral(R"({"CustomPrefs":[1]})")}) {
            server.displayPreferencesRawBody = body;
            const qsizetype before = sectionsFailed.size();
            QVERIFY(client.fetchDisplayHomeSections());
            QTRY_COMPARE(sectionsFailed.size(), before + 1);
            QCOMPARE(sectionsFailed.constLast().at(1).toString(),
                     QStringLiteral("Invalid display preferences response"));
        }

        QCOMPARE(userReady.size(), 0);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(culturesReady.size(), 0);
        QCOMPARE(sectionsReady.size(), 0);
        QCOMPARE(requestFailures.size(), 0);
        QCOMPARE(listingFailures.size(), 0);
        QCOMPARE(expired.size(), 0);
        QVERIFY(client.isAuthenticated());
    }

    void accountCallsExpireTheSessionOn401()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy userFailed(&client, &Kinefin::JellyfinClient::currentUserConfigurationFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.denyUsersMe = true;
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(userFailed.size(), 1);
        QCOMPARE(userFailed.constFirst().at(0).toInt(), 401);
        QCOMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());

        QVERIFY(client.authenticate(QStringLiteral("fixture-user"),
                                    QStringLiteral("fixture-password")));
        QTRY_VERIFY(client.isAuthenticated());
        QSignalSpy updateFailed(&client, &Kinefin::JellyfinClient::userConfigurationUpdateFailed);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        server.userConfigurationStatus = 401;
        QVERIFY(client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("A"), 1}}));
        QTRY_COMPARE(updateFailed.size(), 1);
        QCOMPARE(updateFailed.constFirst().at(0).toInt(), 401);
        QCOMPARE(updateFailed.constFirst().at(1).toString(),
                 QStringLiteral("Authentication expired"));
        QCOMPARE(updated.size(), 0);
        QVERIFY(!client.isAuthenticated());
    }

    void accountResponsesAreBounded()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy userFailed(&client, &Kinefin::JellyfinClient::currentUserConfigurationFailed);
        QSignalSpy culturesFailed(&client, &Kinefin::JellyfinClient::culturesFailed);
        QSignalSpy culturesReady(&client, &Kinefin::JellyfinClient::culturesReady);
        QSignalSpy sectionsFailed(&client, &Kinefin::JellyfinClient::displayHomeSectionsFailed);
        QSignalSpy sectionsReady(&client, &Kinefin::JellyfinClient::displayHomeSectionsReady);

        // Over the response size cap
        QJsonObject huge{{QStringLiteral("Id"), QStringLiteral("x")},
                         {QStringLiteral("Padding"), QString(1'100'000, QLatin1Char('a'))}};
        server.usersMeRawBody = QJsonDocument(huge).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(userFailed.size(), 1);

        auto culturesBody = [](int count) {
            QJsonArray list;
            for (int i = 0; i < count; ++i)
                list.append(QJsonObject{{QStringLiteral("Name"), QString::number(i)}});
            return QJsonDocument(list).toJson(QJsonDocument::Compact);
        };
        server.culturesRawBody = culturesBody(Kinefin::JellyfinClient::MaxCultures);
        QVERIFY(client.fetchCultures());
        QTRY_COMPARE(culturesReady.size(), 1);
        QCOMPARE(culturesReady.constFirst().constFirst().value<QJsonArray>().size(),
                 Kinefin::JellyfinClient::MaxCultures);
        server.culturesRawBody = culturesBody(Kinefin::JellyfinClient::MaxCultures + 1);
        QVERIFY(client.fetchCultures());
        QTRY_COMPARE(culturesFailed.size(), 1);

        auto prefsBody = [](int count) {
            QJsonObject prefs;
            for (int i = 0; i < count; ++i)
                prefs.insert(QStringLiteral("k%1").arg(i), i);
            return QJsonDocument(QJsonObject{{QStringLiteral("CustomPrefs"), prefs}})
                .toJson(QJsonDocument::Compact);
        };
        server.displayPreferencesRawBody =
            prefsBody(Kinefin::JellyfinClient::MaxDisplayPreferenceEntries);
        QVERIFY(client.fetchDisplayHomeSections());
        QTRY_COMPARE(sectionsReady.size(), 1);
        // Values stay as the server sent them (numbers are not turned into strings)
        QCOMPARE(sectionsReady.constFirst().constFirst().value<QJsonObject>().value(
                     QStringLiteral("k7")),
                 QJsonValue(7));
        server.displayPreferencesRawBody =
            prefsBody(Kinefin::JellyfinClient::MaxDisplayPreferenceEntries + 1);
        QVERIFY(client.fetchDisplayHomeSections());
        QTRY_COMPARE(sectionsFailed.size(), 1);
    }

    void sessionLossEndsAccountCallsSilently()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy any1(&client, &Kinefin::JellyfinClient::currentUserConfigurationReady);
        QSignalSpy any2(&client, &Kinefin::JellyfinClient::currentUserConfigurationFailed);
        QSignalSpy any3(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy any4(&client, &Kinefin::JellyfinClient::userConfigurationUpdateFailed);
        QSignalSpy any5(&client, &Kinefin::JellyfinClient::culturesReady);
        QSignalSpy any6(&client, &Kinefin::JellyfinClient::culturesFailed);
        QSignalSpy any7(&client, &Kinefin::JellyfinClient::displayHomeSectionsReady);
        QSignalSpy any8(&client, &Kinefin::JellyfinClient::displayHomeSectionsFailed);
        const auto startAll = [&] {
            QVERIFY(client.fetchCurrentUserConfiguration());
            QVERIFY(client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("A"), 1}}));
            QVERIFY(client.fetchCultures());
            QVERIFY(client.fetchDisplayHomeSections());
        };
        const auto nothingEmitted = [&] {
            for (const QSignalSpy *spy : {&any1, &any2, &any3, &any4, &any5, &any6, &any7, &any8})
                QCOMPARE(spy->size(), 0);
        };
        // Each way of losing the session, before the replies are read
        startAll();
        client.forgetSession();
        QTest::qWait(100);
        nothingEmitted();
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"), QStringLiteral("x")));
        QTRY_VERIFY(client.isAuthenticated());
        startAll();
        client.disconnectFromServer();
        QTest::qWait(100);
        nothingEmitted();
    }

    void lateUpdateReplyNeverReachesALaterSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::userConfigurationUpdateFailed);
        server.holdAccount = true;
        QVERIFY(client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("A"), 1}}));
        QTRY_COMPARE(server.accountCalls.size(), 1);
        // The request reached the server; the session goes away and a new one starts
        client.forgetSession();
        server.holdAccount = false;
        QVERIFY(client.authenticate(QStringLiteral("fixture-user"), QStringLiteral("x")));
        QTRY_VERIFY(client.isAuthenticated());
        server.releaseHeld();
        QTest::qWait(150);
        QCOMPARE(updated.size(), 0);
        QCOMPARE(failed.size(), 0);
        // The new session works normally
        QVERIFY(client.updateCurrentUserConfiguration(QJsonObject{{QStringLiteral("B"), 2}}));
        QTRY_COMPARE(updated.size(), 1);
    }

    void displayPreferencesAreNeverWritten()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy sections(&client, &Kinefin::JellyfinClient::displayHomeSectionsReady);
        QSignalSpy updated(&client, &Kinefin::JellyfinClient::userConfigurationUpdated);
        QSignalSpy user(&client, &Kinefin::JellyfinClient::currentUserConfigurationReady);
        QSignalSpy cultures(&client, &Kinefin::JellyfinClient::culturesReady);
        // The whole account flow, in the order the editor runs it
        QVERIFY(client.fetchCurrentUserConfiguration());
        QVERIFY(client.fetchCultures());
        QVERIFY(client.fetchDisplayHomeSections());
        QTRY_COMPARE(sections.size(), 1);
        QTRY_COMPARE(user.size(), 1);
        QTRY_COMPARE(cultures.size(), 1);
        QVERIFY(client.updateCurrentUserConfiguration(
            QJsonObject{{QStringLiteral("HidePlayedInLatest"), true}}));
        QTRY_COMPARE(updated.size(), 1);
        QVERIFY(client.fetchCurrentUserConfiguration());
        QTRY_COMPARE(user.size(), 2);
        int displayRequests = 0;
        for (const auto &[method, route] : std::as_const(server.requestLog)) {
            if (!route.contains("/DisplayPreferences")) {
                continue;
            }
            ++displayRequests;
            QCOMPARE(method, QByteArrayLiteral("GET"));
        }
        QCOMPARE(displayRequests, 1);
    }

    void playlistCreateSendsTheVideoBody()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QVERIFY(client.createPlaylist(QStringLiteral("  Weekend  "), {kItemA, kDashedItem}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(failed.size(), 0);
        const QList<QVariant> result = done.takeFirst();
        QCOMPARE(result.at(0).value<PlaylistOp>(), PlaylistOp::Create);
        QVERIFY(result.at(1).toString().isEmpty());
        QCOMPARE(server.playlists.size(), 1);
        QCOMPARE(result.at(2).toString(), server.playlists.constFirst().id);
        QCOMPARE(server.playlists.constFirst().name, QStringLiteral("Weekend"));
        QCOMPARE(server.playlistItemIds(result.at(2).toString()),
                 (QStringList{kItemA, kDashedItem}));
        QCOMPARE(server.playlistRequests.size(), 1);
        const auto &request = server.playlistRequests.constFirst();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.endsWith("/jellyfin/Playlists"));
        QVERIFY(request.contentType.startsWith("application/json"));
        QVERIFY(tokenOnlyInTheHeader(server));
        const QJsonObject body = QJsonDocument::fromJson(request.body).object();
        const QJsonObject expected{{QStringLiteral("Name"), QStringLiteral("Weekend")},
                                   {QStringLiteral("Ids"), QJsonArray{kItemA, kDashedItem}},
                                   {QStringLiteral("UserId"), client.userId()},
                                   {QStringLiteral("MediaType"), QStringLiteral("Video")},
                                   {QStringLiteral("IsPublic"), false}};
        QVERIFY(body == expected);
    }

    void playlistCreateAcceptsNoItemsAndTheLimits()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.createPlaylist(QStringLiteral("Empty"), {}));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(server.playlists.constFirst().entries.isEmpty());
        QVERIFY(client.createPlaylist(QString(Kinefin::MaxPlaylistNameChars, QLatin1Char('n')),
                                      manyIds(Kinefin::MaxPlaylistWriteIds)));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(server.playlists.size(), 2);
        QCOMPARE(server.playlists.constLast().entries.size(), Kinefin::MaxPlaylistWriteIds);
    }

    void playlistCreateReplyWithoutAValidIdFails()
    {
        const QList<QByteArray> replies{QByteArrayLiteral("{}"),
                                        QByteArrayLiteral("{\"Id\":\"../Users\"}"),
                                        QByteArrayLiteral("{\"Id\":7}"), QByteArrayLiteral("[]"),
                                        QByteArrayLiteral("not json")};
        for (const QByteArray &reply : replies) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            server.playlistCreateRawBody = reply;
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
            QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
            QVERIFY(client.createPlaylist(QStringLiteral("Name"), {kItemA}));
            QTRY_COMPARE(failed.size(), 1);
            QCOMPARE(failed.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Create);
            QCOMPARE(failed.constFirst().at(2).toInt(), 200);
            QCOMPARE(done.size(), 0);
            // The slot is free again
            QVERIFY(client.createPlaylist(QStringLiteral("Name"), {kItemA}));
        }
    }

    void playlistAddEncodesTheIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.addToPlaylist(playlist, {kItemB, kDashedItem}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Add);
        QCOMPARE(done.constFirst().at(1).toString(), playlist);
        QVERIFY(done.constFirst().at(2).toString().isEmpty());
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB, kDashedItem}));
        QVERIFY(tokenOnlyInTheHeader(server));
        const auto &request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.contains(
            QByteArray("/jellyfin/Playlists/" + playlist.toUtf8() + "/Items?")));
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(request.route);
        QCOMPARE(query.queryItemValue(QStringLiteral("ids")),
                 kItemB + QLatin1Char(',') + kDashedItem);
        QCOMPARE(query.queryItemValue(QStringLiteral("userId")), client.userId());
    }

    void playlistRemoveUsesEntryIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist =
            server.seedPlaylist(QStringLiteral("Mine"), {kItemA, kItemB, kItemC});
        const QString entryA = server.entryIdOf(playlist, kItemA);
        const QString entryC = server.entryIdOf(playlist, kItemC);
        QVERIFY(!entryA.isEmpty() && entryA != kItemA);
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        // An item id is no entry id: the server ignores it and still answers 204
        QVERIFY(client.removePlaylistEntries(playlist, {kItemB}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB, kItemC}));
        QVERIFY(client.removePlaylistEntries(playlist, {entryA, entryC}));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Remove);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemB}));
        const auto &request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("DELETE"));
        QCOMPARE(FakeJellyfin::capturedListingQuery(request.route)
                     .queryItemValue(QStringLiteral("entryIds")),
                 entryA + QLatin1Char(',') + entryC);
    }

    void playlistMoveUsesTheEntryPath()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist =
            server.seedPlaylist(QStringLiteral("Mine"), {kItemA, kItemB, kItemC});
        const QString entryC = server.entryIdOf(playlist, kItemC);
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QVERIFY(client.movePlaylistEntry(playlist, entryC, 0));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Move);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemC, kItemA, kItemB}));
        const auto &request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.endsWith(QByteArray("/jellyfin/Playlists/" + playlist.toUtf8()
                                                  + "/Items/" + entryC.toUtf8() + "/Move/0")));
        // The client sends the index as given: past the end is the server's 500, nothing moves
        QVERIFY(client.movePlaylistEntry(playlist, entryC, 3));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Move);
        QCOMPARE(failed.constFirst().at(2).toInt(), 500);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemC, kItemA, kItemB}));
        // The last valid index moves it to the end; an item id is a silent no-op
        QVERIFY(client.movePlaylistEntry(playlist, entryC, 2));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB, kItemC}));
        QVERIFY(client.movePlaylistEntry(playlist, kItemA, 2));
        QTRY_COMPARE(done.size(), 3);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB, kItemC}));
    }

    void playlistRenameAndDelete()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Old"), {kItemA});
        const QString other = server.seedPlaylist(QStringLiteral("Other"), {kItemB});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.renamePlaylist(playlist, QStringLiteral(" New name ")));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Rename);
        QCOMPARE(server.playlistById(playlist)->name, QStringLiteral("New name"));
        auto request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.endsWith(QByteArray("/jellyfin/Playlists/" + playlist.toUtf8())));
        QVERIFY(request.contentType.startsWith("application/json"));
        const QJsonObject renamed{{QStringLiteral("Name"), QStringLiteral("New name")}};
        QVERIFY(QJsonDocument::fromJson(request.body).object() == renamed);
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
        QCOMPARE(done.constLast().at(1).toString(), playlist);
        QVERIFY(!server.playlistById(playlist));
        QVERIFY(server.playlistById(other));
        request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("DELETE"));
        QVERIFY(request.route.endsWith(QByteArray("/jellyfin/Items/" + playlist.toUtf8())));
        // The delete is preceded by a read of the same item, with the user
        const auto &read = server.playlistRequests.at(server.playlistRequests.size() - 2);
        QCOMPARE(read.method, QByteArrayLiteral("GET"));
        QVERIFY(read.route.startsWith(QByteArray("/jellyfin/Items/" + playlist.toUtf8() + "?")));
        QCOMPARE(
            FakeJellyfin::capturedListingQuery(read.route).queryItemValue(QStringLiteral("userId")),
            client.userId());
        QVERIFY(tokenOnlyInTheHeader(server));
    }

    void playlistRefusedInputSendsNothing()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QString entry = server.entryIdOf(playlist, kItemA);
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QSignalSpy listingFailures(&client, &Kinefin::JellyfinClient::listingFailed);

        const QStringList badIds{QString(),
                                 QStringLiteral("a/b"),
                                 QStringLiteral("a b"),
                                 QStringLiteral("a?x=1"),
                                 QStringLiteral("..%2F"),
                                 QString(65, QLatin1Char('a'))};
        const auto withChar = [](char16_t c) {
            return QStringLiteral("a") + QChar(c) + QStringLiteral("b");
        };
        const QStringList badNames{QString(),
                                   QStringLiteral("   "),
                                   QString(Kinefin::MaxPlaylistNameChars + 1, QLatin1Char('n')),
                                   withChar(u'\n'),
                                   withChar(u'\r'),
                                   withChar(u'\t'),
                                   withChar(u'\0'),
                                   withChar(0x7f),
                                   withChar(0x85),
                                   withChar(0x2028),
                                   withChar(0x2029),
                                   withChar(0x202e),
                                   withChar(0x200b),
                                   withChar(0xd800),
                                   withChar(0xdc00)};
        for (const QString &id : badIds) {
            QVERIFY2(!client.createPlaylist(QStringLiteral("Name"), {id}), qPrintable(id));
            QVERIFY2(!client.createPlaylist(QStringLiteral("Name"), {kItemA, id}), qPrintable(id));
            QVERIFY2(!client.addToPlaylist(playlist, {id}), qPrintable(id));
            QVERIFY2(!client.addToPlaylist(id, {kItemA}), qPrintable(id));
            QVERIFY2(!client.removePlaylistEntries(playlist, {id}), qPrintable(id));
            QVERIFY2(!client.removePlaylistEntries(id, {entry}), qPrintable(id));
            QVERIFY2(!client.movePlaylistEntry(playlist, id, 0), qPrintable(id));
            QVERIFY2(!client.movePlaylistEntry(id, entry, 0), qPrintable(id));
            QVERIFY2(!client.renamePlaylist(id, QStringLiteral("Name")), qPrintable(id));
            QVERIFY2(!client.deletePlaylist(id), qPrintable(id));
            QVERIFY2(!client.fetchPlaylistEntries(id, 0, 10), qPrintable(id));
            QVERIFY2(!client.fetchPlaylist(id), qPrintable(id));
        }
        for (const QString &name : badNames) {
            QVERIFY2(!client.createPlaylist(name, {kItemA}), qPrintable(name));
            QVERIFY2(!client.renamePlaylist(playlist, name), qPrintable(name));
        }
        const QStringList tooMany = manyIds(Kinefin::MaxPlaylistWriteIds + 1);
        QVERIFY(!client.createPlaylist(QStringLiteral("Name"), tooMany));
        QVERIFY(!client.addToPlaylist(playlist, tooMany));
        QVERIFY(!client.removePlaylistEntries(playlist, tooMany));
        QVERIFY(!client.addToPlaylist(playlist, {}));
        QVERIFY(!client.removePlaylistEntries(playlist, {}));
        QVERIFY(!client.movePlaylistEntry(playlist, entry, -1));
        QVERIFY(!client.fetchPlaylistEntries(playlist, -1, 10));
        QVERIFY(!client.fetchPlaylistEntries(playlist, 0, 0));
        QVERIFY(!client.fetchPlaylistEntries(playlist, 0, -5));

        // A client without a session refuses everything too
        Kinefin::JellyfinClient offline;
        QVERIFY(!offline.createPlaylist(QStringLiteral("Name"), {kItemA}));
        QVERIFY(!offline.addToPlaylist(playlist, {kItemA}));
        QVERIFY(!offline.removePlaylistEntries(playlist, {entry}));
        QVERIFY(!offline.movePlaylistEntry(playlist, entry, 0));
        QVERIFY(!offline.renamePlaylist(playlist, QStringLiteral("Name")));
        QVERIFY(!offline.deletePlaylist(playlist));
        QVERIFY(!offline.fetchPlaylistEntries(playlist, 0, 10));
        QVERIFY(!offline.fetchPlaylist(playlist));

        // The session is still good, and a request sent before the check above would have arrived by now
        QSignalSpy views(&client, &Kinefin::JellyfinClient::userViewsReady);
        QVERIFY(client.fetchUserViews());
        QTRY_COMPARE(views.size(), 1);
        QCOMPARE(server.playlistRequests.size(), 0);
        QCOMPARE(done.size() + failed.size() + entries.size() + listingFailures.size(), 0);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA}));
    }

    void playlistWrite401ExpiresTheSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        server.playlistWriteStatus = 401;
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(expired.size(), 1);
        QCOMPARE(done.size(), 0);
        QCOMPARE(failed.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Add);
        QCOMPARE(failed.constFirst().at(1).toString(), playlist);
        QCOMPARE(failed.constFirst().at(2).toInt(), 401);
        QVERIFY(!client.isAuthenticated());
        QVERIFY(!client.addToPlaylist(playlist, {kItemB}));
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA}));
    }

    void playlistWriteFailuresCarryTheStatus()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        server.playlistWriteStatus = 403;
        QVERIFY(client.renamePlaylist(playlist, QStringLiteral("New")));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Rename);
        QCOMPARE(failed.constLast().at(2).toInt(), 403);
        server.playlistWriteStatus = 404;
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.constLast().at(2).toInt(), 404);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(server.playlistById(playlist)->name, QStringLiteral("Mine"));
        // A playlist the server does not know
        server.playlistWriteStatus = 0;
        QVERIFY(client.deletePlaylist(kItemB));
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(failed.constLast().at(2).toInt(), 404);
    }

    void playlistWritesAreOnePerPlaylist()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString first = server.seedPlaylist(QStringLiteral("First"), {kItemA});
        const QString second = server.seedPlaylist(QStringLiteral("Second"), {kItemA});
        server.holdPlaylistWrites = true;
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.addToPlaylist(first, {kItemB}));
        QVERIFY(!client.addToPlaylist(first, {kItemC}));
        QVERIFY(!client.deletePlaylist(first));
        QVERIFY(client.addToPlaylist(second, {kItemB}));
        QVERIFY(client.createPlaylist(QStringLiteral("Third"), {kItemA}));
        QVERIFY(!client.createPlaylist(QStringLiteral("Fourth"), {kItemA}));
        QTRY_VERIFY(server.heldPlaylistCount() == 3);
        QCOMPARE(server.playlistRequests.size(), 3);
        server.holdPlaylistWrites = false;
        server.releasePlaylistWrites();
        QTRY_COMPARE(done.size(), 3);
        QVERIFY(client.addToPlaylist(first, {kItemC}));
        QTRY_COMPARE(done.size(), 4);
        QCOMPARE(server.playlistItemIds(first), (QStringList{kItemA, kItemB, kItemC}));
    }

    void playlistWriteDroppedWithTheSession()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        server.holdPlaylistWrites = true;
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QTRY_VERIFY(server.heldPlaylistCount() == 1);
        client.disconnectFromServer();
        server.holdPlaylistWrites = false;
        server.releasePlaylistWrites();
        // The aborted write reports nothing, and a new session starts with no write pending
        QVERIFY(login(client, server));
        QVERIFY(client.addToPlaylist(playlist, {kItemC}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(failed.size(), 0);
    }

    void playlistEntriesPageAndCountTheTotal()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QStringList ids = manyIds(5);
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), ids);
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 2, 7));
        QTRY_COMPARE(entries.size(), 1);
        QList<QVariant> page = entries.takeFirst();
        QCOMPARE(page.at(0).value<QJsonArray>().size(), 2);
        QCOMPARE(page.at(1).toInt(), 5);
        QCOMPARE(page.at(2).toInt(), 7);
        QCOMPARE(idAt(page.at(0).value<QJsonArray>(), 0), ids.at(0));
        QVERIFY(client.fetchPlaylistEntries(playlist, 2, 2, 7));
        QTRY_COMPARE(entries.size(), 1);
        page = entries.takeFirst();
        QCOMPARE(idAt(page.at(0).value<QJsonArray>(), 0), ids.at(2));
        QVERIFY(client.fetchPlaylistEntries(playlist, 4, 100, 7));
        QTRY_COMPARE(entries.size(), 1);
        page = entries.takeFirst();
        QCOMPARE(page.at(0).value<QJsonArray>().size(), 1);
        QCOMPARE(page.at(1).toInt(), 5);
        for (const QString &entryId : entryIdsOf(page.at(0).value<QJsonArray>()))
            QVERIFY(Kinefin::isValidJellyfinId(entryId));

        // The route: paged, the row fields, the user, and no Items family request
        const QByteArray route = server.playlistRequests.constLast().route;
        QVERIFY(route.contains(QByteArray("/jellyfin/Playlists/" + playlist.toUtf8() + "/Items?")));
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
        QCOMPARE(query.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("4"));
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
        QCOMPARE(query.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(query.queryItemValue(QStringLiteral("fields"))
                    .contains(QStringLiteral("PrimaryImageAspectRatio")));
        QVERIFY(server.listingRoutes.value(QStringLiteral("Items")).isEmpty());
        QVERIFY(tokenOnlyInTheHeader(server));

        // A page larger than the cap is asked for at the cap
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 1000, 7));
        QTRY_COMPARE(entries.size(), 1);
        entries.clear();
        QCOMPARE(FakeJellyfin::capturedListingQuery(server.playlistRequests.constLast().route)
                     .queryItemValue(QStringLiteral("limit")),
                 QString::number(Kinefin::MaxPlaylistPageSize));

        // An unknown playlist is a listing failure of its own family, on its channel
        QVERIFY(client.fetchPlaylistEntries(kItemC, 0, 10, 9));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("PlaylistEntries"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 404);
        QCOMPARE(failures.constFirst().at(3).toInt(), 9);
        QCOMPARE(entries.size(), 0);
    }

    // An add that pages through the entries only for their ids asks for no image, no user data and no field, and for pages of its own cap
    void playlistEntriesOfIdsOnlyAskForNothingElse()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QStringList ids = manyIds(5);
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), ids);
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchPlaylistEntries(playlist, 1, 2, 7, true));
        QTRY_COMPARE(entries.size(), 1);
        const QList<QVariant> page = entries.takeFirst();
        QCOMPARE(page.at(0).value<QJsonArray>().size(), 2);
        QCOMPARE(page.at(1).toInt(), 5);
        QCOMPARE(page.at(2).toInt(), 7);
        QCOMPARE(idAt(page.at(0).value<QJsonArray>(), 0), ids.at(1));
        QUrlQuery query =
            FakeJellyfin::capturedListingQuery(server.playlistRequests.constLast().route);
        QCOMPARE(query.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("1"));
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")), QStringLiteral("2"));
        QCOMPARE(query.queryItemValue(QStringLiteral("enableImages")), QStringLiteral("false"));
        QCOMPARE(query.queryItemValue(QStringLiteral("enableUserData")), QStringLiteral("false"));
        QCOMPARE(query.queryItemValue(QStringLiteral("userId")), client.userId());
        QVERIFY(!query.hasQueryItem(QStringLiteral("fields")));
        QVERIFY(!query.hasQueryItem(QStringLiteral("enableImageTypes")));
        QVERIFY(!query.hasQueryItem(QStringLiteral("imageTypeLimit")));
        QVERIFY(tokenOnlyInTheHeader(server));

        // A page larger than its cap is asked for at the cap, which is not the one of the pages that carry the rows
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 5000, 7, true));
        QTRY_COMPARE(entries.size(), 1);
        entries.clear();
        query = FakeJellyfin::capturedListingQuery(server.playlistRequests.constLast().route);
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")),
                 QString::number(Kinefin::MaxPlaylistIdPageSize));
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 5000, 7));
        QTRY_COMPARE(entries.size(), 1);
        entries.clear();
        query = FakeJellyfin::capturedListingQuery(server.playlistRequests.constLast().route);
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")),
                 QString::number(Kinefin::MaxPlaylistPageSize));
        QVERIFY(!query.hasQueryItem(QStringLiteral("enableImages")));
        QVERIFY(!query.hasQueryItem(QStringLiteral("enableUserData")));
        QVERIFY(query.hasQueryItem(QStringLiteral("fields")));

        // The arguments are refused as they are without the flag, and an unknown playlist fails on its channel
        QVERIFY(!client.fetchPlaylistEntries(playlist, -1, 10, 7, true));
        QVERIFY(!client.fetchPlaylistEntries(playlist, 0, 0, 7, true));
        QVERIFY(!client.fetchPlaylistEntries(QStringLiteral("a/b"), 0, 10, 7, true));
        QVERIFY(client.fetchPlaylistEntries(kItemC, 0, 10, 9, true));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("PlaylistEntries"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 404);
        QCOMPARE(failures.constFirst().at(3).toInt(), 9);
    }

    void playlistEntriesSupersedeAndReleaseByChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), manyIds(3));
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 1, 5));
        QVERIFY(client.fetchPlaylistEntries(playlist, 1, 1, 5));
        QVERIFY(client.fetchPlaylistEntries(playlist, 2, 1, 6));
        client.releaseListingChannel(6);
        QTRY_COMPARE(entries.size(), 1);
        // Two sentinel requests sent after the others, one after the other: once both are answered no reply of the superseded or the released channel can still be on its way
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 3, 8));
        QTRY_VERIFY(entries.constLast().at(2).toInt() == 8);
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 3, 9));
        QTRY_VERIFY(entries.constLast().at(2).toInt() == 9);
        QList<int> channels;
        for (const QList<QVariant> &page : entries)
            channels.append(page.at(2).toInt());
        QCOMPARE(channels.size(), 3);
        QVERIFY(channels.contains(5) && channels.contains(8) && channels.contains(9));
        QVERIFY(!channels.contains(6));
        for (const QList<QVariant> &page : entries) {
            if (page.at(2).toInt() == 5) {
                QCOMPARE(page.at(0).value<QJsonArray>().size(), 1);
                QCOMPARE(idAt(page.at(0).value<QJsonArray>(), 0), manyIds(3).at(1));
            }
        }
    }

    void playlistReadCarriesTheAccessTheSharesAndTheItemIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist =
            server.seedPlaylist(QStringLiteral("Mine"), {kItemA, kDashedItem, kItemA});
        server.playlistById(playlist)->openAccess = true;
        server.playlistById(playlist)->shares = {{kItemC, true}, {kItemB, false}};
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchPlaylist(playlist, 7));
        QTRY_COMPARE(ready.size(), 1);
        const QList<QVariant> answer = ready.takeFirst();
        QCOMPARE(answer.at(0).toString(), playlist);
        QVERIFY(answer.at(1).toBool());
        const QVariantList shares = answer.at(2).toList();
        QCOMPARE(shares.size(), 2);
        QCOMPARE(shares.at(0).toMap().value(QStringLiteral("userId")).toString(), kItemC);
        QVERIFY(shares.at(0).toMap().value(QStringLiteral("canEdit")).toBool());
        QCOMPARE(shares.at(1).toMap().value(QStringLiteral("userId")).toString(), kItemB);
        QVERIFY(!shares.at(1).toMap().value(QStringLiteral("canEdit")).toBool());
        QCOMPARE(answer.at(3).toStringList(), (QStringList{kItemA, kDashedItem, kItemA}));
        QCOMPARE(answer.at(4).toInt(), 7);
        // One request with no query: the server takes the user from the token, which stays in the header
        const auto &request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("GET"));
        QVERIFY2(request.route.endsWith(QByteArray("/jellyfin/Playlists/" + playlist.toUtf8())),
                 request.route.constData());
        QVERIFY(tokenOnlyInTheHeader(server));
        QVERIFY(server.listingRoutes.value(QStringLiteral("Items")).isEmpty());

        // A playlist the user may not view, and an unknown one, are a 404 of the Playlist family on the channel
        server.playlistById(playlist)->openAccess = false;
        server.playlistById(playlist)->shares.clear();
        server.playlistById(playlist)->ownerId = kItemB;
        for (const QString &id : {playlist, kItemC}) {
            QVERIFY(client.fetchPlaylist(id, 9));
            QTRY_COMPARE(failures.size(), 1);
            const QList<QVariant> failure = failures.takeFirst();
            QCOMPARE(failure.at(0).toString(), QStringLiteral("Playlist"));
            QCOMPARE(failure.at(1).toInt(), 404);
            QCOMPARE(failure.at(3).toInt(), 9);
        }
        QCOMPARE(ready.size(), 0);
        QVERIFY(client.isAuthenticated());
    }

    void playlistReadKeepsTheValidSharesUpToTheCapAndTheValidIds()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QStringList users = manyIds(Kinefin::MaxPlaylistShares + 10);
        QJsonArray shares{QJsonObject{{QStringLiteral("UserId"), QStringLiteral("a/b")},
                                      {QStringLiteral("CanEdit"), true}},
                          QJsonObject{{QStringLiteral("UserId"), kItemB},
                                      {QStringLiteral("CanEdit"), QStringLiteral("true")}},
                          QJsonObject{{QStringLiteral("CanEdit"), false}},
                          QStringLiteral("not a share"), 5};
        for (const QString &user : users)
            shares.append(
                QJsonObject{{QStringLiteral("UserId"), user}, {QStringLiteral("CanEdit"), false}});
        const QJsonArray itemIds{
            kItemA,       QStringLiteral("a b"),      5,
            QJsonValue(), QStringLiteral("../Users"), QString(65, QLatin1Char('a')),
            kDashedItem};
        server.playlistRawBody = QJsonDocument(QJsonObject{{QStringLiteral("OpenAccess"), false},
                                                           {QStringLiteral("Shares"), shares},
                                                           {QStringLiteral("ItemIds"), itemIds}})
                                     .toJson(QJsonDocument::Compact);
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
        QVERIFY(client.fetchPlaylist(playlist));
        QTRY_COMPARE(ready.size(), 1);
        const QVariantList kept = ready.constFirst().at(2).toList();
        QCOMPARE(kept.size(), Kinefin::MaxPlaylistShares);
        QCOMPARE(kept.constFirst().toMap().value(QStringLiteral("userId")).toString(),
                 users.constFirst());
        QCOMPARE(kept.constLast().toMap().value(QStringLiteral("userId")).toString(),
                 users.at(Kinefin::MaxPlaylistShares - 1));
        QCOMPARE(ready.constFirst().at(3).toStringList(), (QStringList{kItemA, kDashedItem}));
    }

    void playlistReadRefusesAReplyWithoutItsFields()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        const QList<QByteArray> bodies{
            R"({"Shares":[],"ItemIds":[]})",
            R"({"OpenAccess":"false","Shares":[],"ItemIds":[]})",
            R"({"OpenAccess":null,"Shares":[],"ItemIds":[]})",
            R"({"OpenAccess":false,"ItemIds":[]})",
            R"({"OpenAccess":false,"Shares":{},"ItemIds":[]})",
            R"({"OpenAccess":false,"Shares":[]})",
            R"({"OpenAccess":false,"Shares":[],"ItemIds":"aaaa0000aaaa0000aaaa0000aaaa0001"})",
            R"([])",
            "not json"};
        for (const QByteArray &body : bodies) {
            server.playlistRawBody = body;
            QVERIFY(client.fetchPlaylist(playlist, 4));
            QTRY_COMPARE(failures.size(), 1);
            const QList<QVariant> failure = failures.takeFirst();
            QCOMPARE(failure.at(0).toString(), QStringLiteral("Playlist"));
            QCOMPARE(failure.at(1).toInt(), 200);
            QCOMPARE(failure.at(3).toInt(), 4);
        }
        QCOMPARE(ready.size(), 0);
    }

    // The one read of a playlist keeps the general 1 MiB cap: a reply of exactly the cap is read, one byte more, and a body that runs far past it, fail as a playlist too large (the status 200 and PlaylistTooLargeReason), which tells an add to read the entries page by page
    void aPlaylistReadPastTheResponseCapSaysItIsTooLarge()
    {
        // Not a raw string: moc misreads one that ends in a quote, and the class then has no meta-object
        const QByteArray head =
            QByteArrayLiteral("{\"OpenAccess\":false,\"Shares\":[],\"ItemIds\":[],\"Pad\":\"");
        const QByteArray tail = QByteArrayLiteral("\"}");
        constexpr int cap = 1'048'576;
        for (const int size : {cap, cap + 1, 3 * cap}) {
            FakeJellyfin server;
            QVERIFY(server.listen());
            Kinefin::JellyfinClient client;
            QVERIFY(login(client, server));
            const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
            server.playlistRawBody =
                head + QByteArray(size - head.size() - tail.size(), 'x') + tail;
            QCOMPARE(server.playlistRawBody.size(), size);
            QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
            QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
            QVERIFY(client.fetchPlaylist(playlist, 5122));
            QTRY_COMPARE_WITH_TIMEOUT(ready.size() + failures.size(), 1, 8000);
            QVERIFY(client.isAuthenticated());
            if (size == cap) {
                QCOMPARE(ready.size(), 1);
                continue;
            }
            QCOMPARE(ready.size(), 0);
            const QList<QVariant> failure = failures.constFirst();
            QCOMPARE(failure.at(0).toString(), QStringLiteral("Playlist"));
            QCOMPARE(failure.at(1).toInt(), 200);
            QCOMPARE(failure.at(2).toString(), QString(Kinefin::PlaylistTooLargeReason));
            QCOMPARE(failure.at(3).toInt(), 5122);
        }
    }

    // A read that stalls with its body unfinished ends with the transfer timeout (15 s of silence), which is an ordinary failure, not a playlist too large: the status is the one of the headers, the reason is another
    void aStalledPlaylistReadIsAnOrdinaryFailure()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), manyIds(40));
        server.playlistReadStallAfter = 100;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchPlaylist(playlist, 5122));
        QTRY_COMPARE_WITH_TIMEOUT(failures.size(), 1, 30000);
        const QList<QVariant> failure = failures.constFirst();
        QCOMPARE(failure.at(0).toString(), QStringLiteral("Playlist"));
        QVERIFY(failure.at(2).toString() != QString(Kinefin::PlaylistTooLargeReason));
        QVERIFY(!failure.at(2).toString().isEmpty());
        QCOMPARE(failure.at(3).toInt(), 5122);
        QCOMPARE(ready.size(), 0);
        QVERIFY(client.isAuthenticated());
    }

    void playlistReadIsDroppedWithItsReleasedChannel()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::playlistReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        server.holdPlaylistEntries = true;
        QVERIFY(client.fetchPlaylist(playlist, 5122));
        QTRY_COMPARE(server.heldPlaylistEntriesCount(), 1);
        client.releaseListingChannel(5122);
        server.holdPlaylistEntries = false;
        server.releasePlaylistEntries();
        QTest::qWait(200);
        QCOMPARE(ready.size() + failures.size(), 0);
        // The released channel is usable again
        QVERIFY(client.fetchPlaylist(playlist, 5122));
        QTRY_COMPARE(ready.size(), 1);
    }

    // The owner reads every share; anyone else gets 403, keeps the session and reads only a share of their own
    void playlistSharesAnswerTheOwnerAndAUserTheirOwnShare()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        server.playlistById(playlist)->shares = {{kItemB, true}, {kItemC, false}};
        QSignalSpy users(&client, &Kinefin::JellyfinClient::playlistUsersReady);
        QSignalSpy user(&client, &Kinefin::JellyfinClient::playlistUserReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchPlaylistUsers(playlist, 5124));
        QTRY_COMPARE(users.size(), 1);
        QCOMPARE(users.constFirst().at(0).toString(), playlist);
        const QVariantList shares = users.constFirst().at(1).toList();
        QCOMPARE(shares.size(), 2);
        QCOMPARE(shares.at(0).toMap().value(QStringLiteral("userId")).toString(), kItemB);
        QVERIFY(shares.at(0).toMap().value(QStringLiteral("canEdit")).toBool());
        QVERIFY(!shares.at(1).toMap().value(QStringLiteral("canEdit")).toBool());
        QCOMPARE(users.constFirst().at(2).toInt(), 5124);
        QVERIFY(server.playlistRequests.constLast().route.endsWith(
            QByteArray("/jellyfin/Playlists/" + playlist.toUtf8() + "/Users")));
        QVERIFY(tokenOnlyInTheHeader(server));

        // Owned by someone else: the list is refused, the user's own share answers
        server.playlistById(playlist)->ownerId = kItemB;
        server.playlistById(playlist)->shares = {{client.userId(), true}};
        QVERIFY(client.fetchPlaylistUsers(playlist, 5124));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("PlaylistUsers"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 403);
        QVERIFY(client.isAuthenticated());
        QVERIFY(client.fetchPlaylistUser(playlist, client.userId(), 5124));
        QTRY_COMPARE(user.size(), 1);
        QCOMPARE(user.constFirst().at(1).toString(), client.userId());
        QVERIFY(user.constFirst().at(2).toBool());
        QVERIFY(server.playlistRequests.constLast().route.endsWith(
            QByteArray("/Playlists/" + playlist.toUtf8() + "/Users/" + client.userId().toUtf8())));
        // No share of one's own on a playlist open to all is a failure of its own family, and so is a reply without a bool CanEdit
        server.playlistById(playlist)->shares.clear();
        server.playlistById(playlist)->openAccess = true;
        QVERIFY(client.fetchPlaylistUser(playlist, client.userId(), 5124));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("PlaylistUser"));
        QCOMPARE(failures.constLast().at(1).toInt(), 404);
        QCOMPARE(user.size(), 1);
        server.playlistById(playlist)->shares = {{client.userId(), true}};
        server.playlistUserRawBody = QByteArrayLiteral("{\"CanEdit\":\"true\"}");
        QVERIFY(client.fetchPlaylistUser(playlist, client.userId(), 5124));
        QTRY_COMPARE(failures.size(), 3);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("PlaylistUser"));
        QCOMPARE(failures.constLast().at(2).toString(), QStringLiteral("Invalid listing response"));
        QCOMPARE(user.size(), 1);
        QVERIFY(!client.fetchPlaylistUser(playlist, QStringLiteral("../Users"), 5124));
        QVERIFY(!client.fetchPlaylistUsers(QStringLiteral("a b"), 5124));
        QVERIFY(client.isAuthenticated());
    }

    // A 401 to a sharing read re-checks the session instead of ending it: the session ends only when /Users/Me refuses the token too
    void playlistSharingReadsRecheckTheSessionOnA401()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Theirs"), {kItemA});
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        // A check that finds the token good ends with userProfileRefreshed: the next read waits for it, as one sent while a check is on its way starts none
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        server.playlistUsersStatus = 401;
        const int checks = server.usersMeRequests;
        QVERIFY(client.fetchPlaylistUsers(playlist, 5124));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("PlaylistUsers"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 401);
        QCOMPARE(failures.constFirst().at(3).toInt(), 5124);
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(server.usersMeRequests, checks + 1);
        QVERIFY(client.fetchPlaylistUser(playlist, client.userId(), 5124));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("PlaylistUser"));
        QCOMPARE(failures.constLast().at(1).toInt(), 401);
        QTRY_COMPARE(refreshed.size(), 2);
        QCOMPARE(server.usersMeRequests, checks + 2);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(expired.size(), 0);
        // The token is gone on the server: the check ends the session
        server.denyUsersMe = true;
        QVERIFY(client.fetchPlaylistUsers(playlist, 5124));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failures.size(), 3);
        QVERIFY(!client.isAuthenticated());
    }

    // The user list of the Share dialog, which a user who is not an administrator may be refused as a 401, takes the same way: the session ends only when /Users/Me refuses the token too
    void aRefusedUsersListingChecksTheSessionInsteadOfEndingIt()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        QSignalSpy refreshed(&client, &Kinefin::JellyfinClient::userProfileRefreshed);
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::usersReady);
        server.usersListStatus = 401;
        const int checks = server.usersMeRequests;
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(failures.size(), 1);
        QCOMPARE(failures.constFirst().at(0).toString(), QStringLiteral("Users"));
        QCOMPARE(failures.constFirst().at(1).toInt(), 401);
        QCOMPARE(failures.constFirst().at(3).toInt(), 5124);
        QTRY_COMPARE(refreshed.size(), 1);
        QCOMPARE(server.usersMeRequests, checks + 1);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(expired.size(), 0);
        QCOMPARE(ready.size(), 0);
        // The listing works again once the server allows it
        server.usersListStatus = 200;
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(ready.size(), 1);
        // The token is gone on the server: the check ends the session
        server.usersListStatus = 401;
        server.denyUsersMe = true;
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(expired.size(), 1);
        QCOMPARE(failures.size(), 2);
        QVERIFY(!client.isAuthenticated());
    }

    void playlistSharesKeepTheValidEntriesUpToTheCap()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QList<FakeJellyfin::FakePlaylistShare> shares{{QStringLiteral("a/b"), true}};
        const QStringList many = manyIds(Kinefin::MaxPlaylistShares + 5);
        for (const QString &id : many)
            shares.append({id, false});
        server.playlistById(playlist)->shares = shares;
        QSignalSpy users(&client, &Kinefin::JellyfinClient::playlistUsersReady);
        QVERIFY(client.fetchPlaylistUsers(playlist, 5124));
        QTRY_COMPARE(users.size(), 1);
        const QVariantList kept = users.constFirst().at(1).toList();
        QCOMPARE(kept.size(), Kinefin::MaxPlaylistShares);
        QCOMPARE(kept.constFirst().toMap().value(QStringLiteral("userId")).toString(),
                 many.constFirst());
    }

    // The sharing writes: their routes and bodies, the one-write-per-playlist rule they share with the others, and their refused input
    void playlistSharingWritesSendTheirBodies()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);

        QVERIFY(client.sharePlaylist(playlist, kItemB, true));
        QVERIFY(!client.renamePlaylist(playlist, QStringLiteral("Other")));
        QVERIFY(!client.setPlaylistPublic(playlist, true));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Share);
        auto request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.endsWith(
            QByteArray("/jellyfin/Playlists/" + playlist.toUtf8() + "/Users/" + kItemB.toUtf8())));
        QVERIFY(QJsonDocument::fromJson(request.body).object()
                == (QJsonObject{{QStringLiteral("CanEdit"), true}}));
        QCOMPARE(server.playlistById(playlist)->shares.size(), 1);
        QVERIFY(server.playlistById(playlist)->shares.constFirst().canEdit);

        QVERIFY(client.setPlaylistPublic(playlist, true));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done.constLast().at(0).value<PlaylistOp>(), PlaylistOp::SetPublic);
        request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("POST"));
        QVERIFY(request.route.endsWith(QByteArray("/jellyfin/Playlists/" + playlist.toUtf8())));
        QVERIFY(QJsonDocument::fromJson(request.body).object()
                == (QJsonObject{{QStringLiteral("IsPublic"), true}}));
        QVERIFY(server.playlistById(playlist)->openAccess);
        QCOMPARE(server.playlistById(playlist)->name, QStringLiteral("Mine"));

        QVERIFY(client.unsharePlaylist(playlist, kItemB));
        QTRY_COMPARE(done.size(), 3);
        QCOMPARE(done.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Unshare);
        request = server.playlistRequests.constLast();
        QCOMPARE(request.method, QByteArrayLiteral("DELETE"));
        QVERIFY(request.route.endsWith(
            QByteArray("/Playlists/" + playlist.toUtf8() + "/Users/" + kItemB.toUtf8())));
        QVERIFY(server.playlistById(playlist)->shares.isEmpty());
        QVERIFY(tokenOnlyInTheHeader(server));

        // A refusal carries its status and keeps the session
        server.playlistById(playlist)->ownerId = kItemC;
        QVERIFY(client.sharePlaylist(playlist, kItemB, false));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Share);
        QCOMPARE(failed.constFirst().at(2).toInt(), 403);
        QVERIFY(client.isAuthenticated());

        const int sent = int(server.playlistRequests.size());
        QVERIFY(!client.sharePlaylist(playlist, QStringLiteral("../x"), true));
        QVERIFY(!client.unsharePlaylist(QStringLiteral("a b"), kItemB));
        QVERIFY(!client.setPlaylistPublic(QStringLiteral(""), true));
        QCOMPARE(int(server.playlistRequests.size()), sent);
    }

    // `GET /Users` keeps the id and a valid name of each user and nothing else, up to the cap
    void serverUsersKeepOnlyTheirIdAndAValidName()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(!client.fetchUsers(5124));
        QVERIFY(login(client, server));
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::usersReady);
        QSignalSpy failures(&client, &Kinefin::JellyfinClient::listingFailed);
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(ready.constFirst().at(1).toInt(), 5124);
        const QVariantList users = ready.constFirst().at(0).toList();
        QCOMPARE(users.size(), 3);
        QCOMPARE(
            users.at(0).toMap(),
            (QVariantMap{{QStringLiteral("id"), QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a")},
                         {QStringLiteral("name"), QStringLiteral("demo")}}));
        // A hidden user is listed; markup in a name is kept as text, the view shows it plain
        QCOMPARE(users.at(1).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Viewer One"));
        QCOMPARE(users.at(2).toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("<b>Editor</b> Two"));
        QCOMPARE(users.at(2).toMap().keys(),
                 (QStringList{QStringLiteral("id"), QStringLiteral("name")}));
        QCOMPARE(server.usersListRoutes.size(), 1);
        QCOMPARE(QUrlQuery(QUrl(QString::fromLatin1(server.usersListRoutes.constFirst())))
                     .queryItemValue(QStringLiteral("isDisabled")),
                 QStringLiteral("false"));
        QVERIFY(server.usersListRoutes.constFirst().startsWith("/jellyfin/Users?"));
        QVERIFY(!server.usersListRoutes.constFirst().contains(kFixtureToken));

        // A bidirectional override, which would show the name as another one, becomes U+FFFD; a name with nothing visible (a ZWNJ and a space) drops the user
        server.usersListRawBody =
            QJsonDocument(QJsonArray{QJsonObject{{QStringLiteral("Id"), kItemA},
                                                 {QStringLiteral("Name"),
                                                  QString(QStringLiteral("bob") + QChar(0x202E)
                                                          + QStringLiteral("nimda"))}},
                                     QJsonObject{{QStringLiteral("Id"), kItemB},
                                                 {QStringLiteral("Name"),
                                                  QString(QChar(0x200C) + QStringLiteral(" "))}}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(ready.size(), 2);
        const QVariantList cleaned = ready.constLast().at(0).toList();
        QCOMPARE(cleaned.size(), 1);
        const QString shownOverride =
            QStringLiteral("bob") + codePoint(0xfffd) + QStringLiteral("nimda");
        QCOMPARE(
            cleaned.constFirst().toMap(),
            (QVariantMap{{QStringLiteral("id"), kItemA}, {QStringLiteral("name"), shownOverride}}));

        // Past the cap the rest is dropped
        QJsonArray many;
        for (const QString &id : manyIds(Kinefin::MaxServerUsers + 3))
            many.append(QJsonObject{{QStringLiteral("Id"), id}, {QStringLiteral("Name"), id}});
        server.usersListRawBody = QJsonDocument(many).toJson(QJsonDocument::Compact);
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(ready.size(), 3);
        QCOMPARE(ready.constLast().at(0).toList().size(), Kinefin::MaxServerUsers);

        // Not an array, then a refusal: failures of the Users family on the channel, the session stays
        server.usersListRawBody = QByteArrayLiteral("{}");
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(failures.size(), 1);
        server.usersListRawBody.clear();
        server.usersListStatus = 500;
        QVERIFY(client.fetchUsers(5124));
        QTRY_COMPARE(failures.size(), 2);
        QCOMPARE(failures.constLast().at(0).toString(), QStringLiteral("Users"));
        QCOMPARE(failures.constLast().at(1).toInt(), 500);
        QCOMPARE(failures.constLast().at(3).toInt(), 5124);
        QVERIFY(client.isAuthenticated());
        QCOMPARE(ready.size(), 3);
    }

    void playlistCopiesOfAnItemShareOneEntryId()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QVERIFY(client.createPlaylist(QStringLiteral("Twice"), {kItemA, kItemB, kItemA}));
        QTRY_COMPARE(done.size(), 1);
        const QString playlist = done.constFirst().at(2).toString();
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QTRY_COMPARE(done.size(), 2);
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 100));
        QTRY_COMPARE(entries.size(), 1);
        const QJsonArray items = entries.constFirst().at(0).value<QJsonArray>();
        QCOMPARE(items.size(), 4);
        QCOMPARE(entries.constFirst().at(1).toInt(), 4);
        const QStringList entryIds = entryIdsOf(items);
        QCOMPARE(entryIds.at(0), entryIds.at(2));
        QCOMPARE(entryIds.at(1), entryIds.at(3));
        QVERIFY(entryIds.at(0) != entryIds.at(1));
        // Removing the one entry id takes every copy of the item
        QVERIFY(client.removePlaylistEntries(playlist, {entryIds.at(0)}));
        QTRY_COMPARE(done.size(), 3);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemB, kItemB}));
    }

    void playlistNameNormalization()
    {
        using Kinefin::normalizedPlaylistName;
        QCOMPARE(normalizedPlaylistName(QStringLiteral("  Weekend \t")), QStringLiteral("Weekend"));
        const QString plain = QStringLiteral("Film – Serie 日本語 é");
        QCOMPARE(normalizedPlaylistName(plain), plain);
        QCOMPARE(normalizedPlaylistName(QStringLiteral("   　 x 　")), QStringLiteral("x"));
        QVERIFY(normalizedPlaylistName({}).isEmpty());
        QVERIFY(normalizedPlaylistName(QStringLiteral("    　")).isEmpty());

        // Only invisible characters: nothing to show, even though the string is not empty
        QVERIFY(normalizedPlaylistName(repeated(0x200b, 3)).isEmpty());
        QVERIFY(
            normalizedPlaylistName(QStringLiteral(" ") + codePoint(0x200b) + QStringLiteral(" "))
                .isEmpty());

        // The limit counts code points: 70 emoji are 140 UTF-16 units and still fit, 129 do not
        const QString seventy = repeated(0x1f600, 70);
        QCOMPARE(seventy.size(), 140);
        QCOMPARE(normalizedPlaylistName(seventy), seventy);
        const QString full = repeated(0x1f600, Kinefin::MaxPlaylistNameChars);
        QCOMPARE(normalizedPlaylistName(full), full);
        QVERIFY(normalizedPlaylistName(full + codePoint(0x1f600)).isEmpty());
        QVERIFY(!normalizedPlaylistName(QString(Kinefin::MaxPlaylistNameChars, QLatin1Char('n')))
                     .isEmpty());
        QVERIFY(normalizedPlaylistName(QString(Kinefin::MaxPlaylistNameChars + 1, QLatin1Char('n')))
                    .isEmpty());

        // Refused anywhere in the name: controls, line and paragraph separators, format characters (bidi, zero-width, BOM, soft hyphen, tags), unassigned code points and noncharacters
        const QList<char32_t> refused{0x00,   0x09,   0x0a,   0x0d,   0x1f,   0x7f,    0x85,
                                      0x9f,   0xad,   0x061c, 0x200b, 0x200c, 0x200d,  0x200e,
                                      0x200f, 0x2028, 0x2029, 0x202a, 0x202b, 0x202c,  0x202d,
                                      0x202e, 0x2066, 0x2067, 0x2068, 0x2069, 0xfeff,  0xe0001,
                                      0x0378, 0xfdd0, 0xfdef, 0xfffe, 0xffff, 0x1fffe, 0x10ffff};
        for (const char32_t cp : refused) {
            const QString c = codePoint(cp);
            const QByteArray label = QByteArray::number(uint(cp), 16);
            QVERIFY2(
                normalizedPlaylistName(QStringLiteral("a") + c + QStringLiteral("b")).isEmpty(),
                label.constData());
            // At the ends the white space (tab, line breaks, NEL, line and paragraph separators) is trimmed away, not refused
            if (QChar::isSpace(cp))
                continue;
            QVERIFY2(normalizedPlaylistName(QStringLiteral("a") + c).isEmpty(), label.constData());
            QVERIFY2(normalizedPlaylistName(c + QStringLiteral("a")).isEmpty(), label.constData());
        }

        // Lone surrogates, a reversed pair included
        const QString high(QChar(char16_t(0xd83d)));
        const QString low(QChar(char16_t(0xde00)));
        QVERIFY(normalizedPlaylistName(QStringLiteral("a") + high).isEmpty());
        QVERIFY(normalizedPlaylistName(low + QStringLiteral("a")).isEmpty());
        QVERIFY(normalizedPlaylistName(QStringLiteral("a") + low + high + QStringLiteral("b"))
                    .isEmpty());
        QVERIFY(!normalizedPlaylistName(QStringLiteral("a") + high + low + QStringLiteral("b"))
                     .isEmpty());

        // The calls apply the same rule
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QStringList names{QString(QLatin1Char('a')) + QChar(0x202E) + QLatin1Char('b'),
                                repeated(0x200b, 3), QString(QStringLiteral("a") + high)};
        for (const QString &name : names) {
            QVERIFY(!client.createPlaylist(name, {kItemA}));
            QVERIFY(!client.renamePlaylist(playlist, name));
        }
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.createPlaylist(seventy, {kItemA}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(server.playlists.constLast().name, seventy);
        QCOMPARE(server.playlistRequests.size(), 1);
    }

    void playlistWritesSucceedOnlyOnTheirDocumentedStatus()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA, kItemB});
        const QString entry = server.entryIdOf(playlist, kItemB);
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        const QList<std::pair<PlaylistOp, std::function<bool()>>> others{
            {PlaylistOp::Add, [&] { return client.addToPlaylist(playlist, {kItemC}); }},
            {PlaylistOp::Remove, [&] { return client.removePlaylistEntries(playlist, {entry}); }},
            {PlaylistOp::Move, [&] { return client.movePlaylistEntry(playlist, entry, 0); }},
            {PlaylistOp::Rename,
             [&] { return client.renamePlaylist(playlist, QStringLiteral("New")); }},
            {PlaylistOp::Delete, [&] { return client.deletePlaylist(playlist); }}};
        int expected = 0;
        // A 200 (empty body here) is not the 204 of these writes, whatever a proxy or a server change makes of it
        for (const int status : {200, 201, 202}) {
            server.playlistWriteStatus = status;
            for (const auto &[op, send] : others) {
                QVERIFY(send());
                ++expected;
                QTRY_COMPARE(failed.size(), expected);
                QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), op);
                QCOMPARE(failed.constLast().at(2).toInt(), status);
            }
        }
        // A create wants its 200
        for (const int status : {201, 204}) {
            server.playlistWriteStatus = status;
            QVERIFY(client.createPlaylist(QStringLiteral("New"), {kItemA}));
            ++expected;
            QTRY_COMPARE(failed.size(), expected);
            QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Create);
            QCOMPARE(failed.constLast().at(2).toInt(), status);
        }
        QCOMPARE(done.size(), 0);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB}));
        QCOMPARE(server.playlistById(playlist)->name, QStringLiteral("Mine"));
        QCOMPARE(server.playlists.size(), 1);
        // The slots are free again, and the documented statuses succeed
        server.playlistWriteStatus = 0;
        QVERIFY(client.addToPlaylist(playlist, {kItemC}));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(client.createPlaylist(QStringLiteral("New"), {kItemA}));
        QTRY_COMPARE(done.size(), 2);
    }

    void playlistDeleteNeverDeletesANonPlaylist()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QStringList ids = manyIds(5);
        const QStringList types{QStringLiteral("Movie"), QStringLiteral("BoxSet"),
                                QStringLiteral("playlist"), QStringLiteral("Playlist "),
                                QStringLiteral("Folder")};
        for (qsizetype i = 0; i < ids.size(); ++i)
            server.typedItems.insert(ids.at(i), types.at(i));
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        for (int i = 0; i < ids.size(); ++i) {
            QVERIFY(client.deletePlaylist(ids.at(i)));
            QTRY_COMPARE(failed.size(), i + 1);
            QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
            QCOMPARE(failed.constLast().at(1).toString(), ids.at(i));
            QCOMPARE(failed.constLast().at(2).toInt(), 200);
        }
        QCOMPARE(done.size(), 0);
        QCOMPARE(deleteRequests(server), 0);
        QVERIFY(client.isAuthenticated());
        // An id the server does not know ends the same way
        QVERIFY(client.deletePlaylist(kItemA));
        QTRY_COMPARE(failed.size(), 6);
        QCOMPARE(failed.constLast().at(2).toInt(), 404);
        QCOMPARE(deleteRequests(server), 0);
    }

    void playlistDeleteNeedsAValidTypeReply()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QByteArray id = playlist.toUtf8();
        const QList<QByteArray> bodies{
            QByteArrayLiteral("{}"),
            QByteArrayLiteral("[]"),
            QByteArrayLiteral("not json"),
            QByteArrayLiteral("{\"Id\":\"") + id + QByteArrayLiteral("\"}"),
            QByteArrayLiteral("{\"Id\":\"") + id + QByteArrayLiteral("\",\"Type\":7}"),
            QByteArrayLiteral("{\"Id\":\"") + id + QByteArrayLiteral("\",\"Type\":\"playlist\"}"),
            QByteArrayLiteral("{\"Type\":\"Playlist\"}"),
            QByteArrayLiteral("{\"Id\":\"") + kItemB.toUtf8()
                + QByteArrayLiteral("\",\"Type\":\"Playlist\"}")};
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        int expected = 0;
        for (const QByteArray &body : bodies) {
            server.playlistItemRawBody = body;
            QVERIFY(client.deletePlaylist(playlist));
            ++expected;
            QTRY_COMPARE(failed.size(), expected);
            QCOMPARE(failed.constLast().at(2).toInt(), 200);
        }
        server.playlistItemRawBody.clear();
        for (const int status : {204, 403, 404, 500}) {
            server.playlistItemStatus = status;
            QVERIFY(client.deletePlaylist(playlist));
            ++expected;
            QTRY_COMPARE(failed.size(), expected);
            QCOMPARE(failed.constLast().at(2).toInt(), status);
        }
        QVERIFY(client.isAuthenticated());
        QCOMPARE(done.size(), 0);
        QCOMPARE(deleteRequests(server), 0);
        QVERIFY(server.playlistById(playlist));
        // A 401 on the read expires the session like any other
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.playlistItemStatus = 401;
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(failed.size(), expected + 1);
        QCOMPARE(failed.constLast().at(2).toInt(), 401);
        QCOMPARE(expired.size(), 1);
        QCOMPARE(deleteRequests(server), 0);
    }

    void playlistDeleteNeedsCanDeleteTrue()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QByteArray head = QByteArrayLiteral("{\"Id\":\"") + playlist.toUtf8()
                                + QByteArrayLiteral("\",\"Type\":\"Playlist\"");
        // An empty body is the fake's own answer with `CanDelete` false
        const QList<QByteArray> bodies{{},
                                       head + QByteArrayLiteral("}"),
                                       head + QByteArrayLiteral(",\"CanDelete\":false}"),
                                       head + QByteArrayLiteral(",\"CanDelete\":\"true\"}"),
                                       head + QByteArrayLiteral(",\"CanDelete\":1}"),
                                       head + QByteArrayLiteral(",\"CanDelete\":null}")};
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        int expected = 0;
        for (const QByteArray &body : bodies) {
            server.playlistsDeletable = !body.isEmpty();
            server.playlistItemRawBody = body;
            QVERIFY(client.deletePlaylist(playlist));
            ++expected;
            QTRY_COMPARE(failed.size(), expected);
            QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
            QCOMPARE(failed.constLast().at(1).toString(), playlist);
            QCOMPARE(failed.constLast().at(2).toInt(), 403);
        }
        QCOMPARE(done.size(), 0);
        QCOMPARE(deleteRequests(server), 0);
        QVERIFY(client.isAuthenticated());
        QVERIFY(server.playlistById(playlist));
        // The slot is free after every refusal, and a playlist the user may delete goes
        server.playlistsDeletable = true;
        server.playlistItemRawBody.clear();
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
        QCOMPARE(done.constFirst().at(1).toString(), playlist);
        QCOMPARE(deleteRequests(server), 1);
        QVERIFY(!server.playlistById(playlist));
        QCOMPARE(failed.size(), expected);
    }

    void playlistDeleteHoldsTheSlotAcrossBothSteps()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString first = server.seedPlaylist(QStringLiteral("First"), {kItemA});
        const QString second = server.seedPlaylist(QStringLiteral("Second"), {kItemA});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        // The read is in flight: the playlist is already taken
        QVERIFY(client.deletePlaylist(second));
        QVERIFY(!client.deletePlaylist(second));
        QVERIFY(!client.renamePlaylist(second, QStringLiteral("New")));
        QVERIFY(!client.addToPlaylist(second, {kItemB}));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(!server.playlistById(second));
        // The delete is in flight: the same
        server.holdPlaylistWrites = true;
        QVERIFY(client.deletePlaylist(first));
        QTRY_VERIFY(server.heldPlaylistCount() == 1);
        QVERIFY(!client.deletePlaylist(first));
        QVERIFY(!client.renamePlaylist(first, QStringLiteral("New")));
        QVERIFY(client.addToPlaylist(second, {kItemB}));
        server.holdPlaylistWrites = false;
        server.releasePlaylistWrites();
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(done.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
        QCOMPARE(done.constLast().at(1).toString(), first);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toString(), second);
        QCOMPARE(failed.constFirst().at(2).toInt(), 404);
        QVERIFY(!server.playlistById(first));
        QCOMPARE(deleteRequests(server), 2);
    }

    void playlistTransportErrorEndsWithStatusZeroAndFreesTheSlot()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        // The server applies the write and closes the connection without an answer
        server.dropPlaylistWrites = true;
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QVERIFY(!client.addToPlaylist(playlist, {kItemC}));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Add);
        QCOMPARE(failed.constLast().at(2).toInt(), 0);
        QVERIFY(client.isAuthenticated());
        QVERIFY(server.playlistItemIds(playlist).contains(kItemB));
        QVERIFY(client.createPlaylist(QStringLiteral("New"), {kItemA}));
        QTRY_COMPARE(failed.size(), 2);
        QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Create);
        QCOMPARE(failed.constLast().at(2).toInt(), 0);
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(failed.size(), 3);
        QCOMPARE(failed.constLast().at(0).value<PlaylistOp>(), PlaylistOp::Delete);
        QCOMPARE(failed.constLast().at(2).toInt(), 0);
        QCOMPARE(done.size(), 0);
        // The guards are clear
        server.dropPlaylistWrites = false;
        const QString other = server.seedPlaylist(QStringLiteral("Other"), {kItemA});
        QVERIFY(client.addToPlaylist(other, {kItemB}));
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(client.createPlaylist(QStringLiteral("Again"), {}));
        QTRY_COMPARE(done.size(), 2);
        // The delete was applied before the connection closed: the playlist is gone
        QVERIFY(client.renamePlaylist(playlist, QStringLiteral("Renamed")));
        QTRY_COMPARE(failed.size(), 4);
        QCOMPARE(failed.constLast().at(2).toInt(), 404);
    }

    void playlistGuardCoversEverySpellingOfTheId()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        const QString dashed = playlist.left(8) + QLatin1Char('-') + playlist.mid(8, 4)
                               + QLatin1Char('-') + playlist.mid(12, 4) + QLatin1Char('-')
                               + playlist.mid(16, 4) + QLatin1Char('-') + playlist.mid(20);
        QVERIFY(Kinefin::isValidJellyfinId(dashed));
        server.holdPlaylistWrites = true;
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QTRY_VERIFY(server.heldPlaylistCount() == 1);
        for (const QString &spelling : {playlist.toUpper(), dashed, dashed.toUpper()}) {
            QVERIFY2(!client.addToPlaylist(spelling, {kItemC}), qPrintable(spelling));
            QVERIFY2(!client.removePlaylistEntries(spelling, {kItemC}), qPrintable(spelling));
            QVERIFY2(!client.movePlaylistEntry(spelling, kItemC, 0), qPrintable(spelling));
            QVERIFY2(!client.renamePlaylist(spelling, QStringLiteral("New")), qPrintable(spelling));
            QVERIFY2(!client.deletePlaylist(spelling), qPrintable(spelling));
        }
        QCOMPARE(server.playlistRequests.size(), 1);
        server.holdPlaylistWrites = false;
        server.releasePlaylistWrites();
        QTRY_COMPARE(done.size(), 1);
        QVERIFY(client.addToPlaylist(playlist.toUpper(), {kItemC}));
        QTRY_COMPARE(done.size(), 2);
        QCOMPARE(server.playlistItemIds(playlist), (QStringList{kItemA, kItemB, kItemC}));
    }

    void playlistWrite401DropsTheOtherWritesSilently()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        const QString first = server.seedPlaylist(QStringLiteral("First"), {kItemA});
        const QString second = server.seedPlaylist(QStringLiteral("Second"), {kItemA});
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy failed(&client, &Kinefin::JellyfinClient::playlistWriteFailed);
        QSignalSpy expired(&client, &Kinefin::JellyfinClient::sessionExpired);
        server.holdPlaylistWrites = true;
        QVERIFY(client.addToPlaylist(first, {kItemB}));
        QTRY_VERIFY(server.heldPlaylistCount() == 1);
        server.holdPlaylistWrites = false;
        server.playlistWriteStatus = 401;
        QVERIFY(client.addToPlaylist(second, {kItemB}));
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.constFirst().at(1).toString(), second);
        QCOMPARE(failed.constFirst().at(2).toInt(), 401);
        QCOMPARE(expired.size(), 1);
        QVERIFY(!client.isAuthenticated());
        // The write of the first playlist is answered late, to a client that has dropped it
        server.playlistWriteStatus = 0;
        server.releasePlaylistWrites();
        // A new session starts with no write pending, and a write after it ends the wait
        client.disconnectFromServer();
        QVERIFY(login(client, server));
        QVERIFY(client.addToPlaylist(first, {kItemC}));
        QTRY_COMPARE(done.size(), 1);
        QCOMPARE(done.constFirst().at(1).toString(), first);
        QCOMPARE(failed.size(), 1);
    }

    void playlistRoutesRequireTheSessionToken()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        const QString playlist = server.seedPlaylist(QStringLiteral("Mine"), {kItemA});
        QNetworkAccessManager network;
        const auto statusWith = [&](const QByteArray &authorization, const QByteArray &method) {
            QNetworkRequest request(server.url(QStringLiteral("/jellyfin/Playlists/") + playlist
                                               + QStringLiteral("/Items?limit=1")));
            if (!authorization.isEmpty())
                request.setRawHeader("Authorization", authorization);
            QNetworkReply *reply = network.sendCustomRequest(request, method);
            QSignalSpy finished(reply, &QNetworkReply::finished);
            const int status =
                finished.wait(5000)
                    ? reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt()
                    : -1;
            delete reply;
            return status;
        };
        const auto header = [](const QByteArray &token) {
            return QByteArrayLiteral("MediaBrowser Client=\"t\", Token=\"") + token
                   + QByteArrayLiteral("\"");
        };
        QCOMPARE(statusWith({}, "GET"), 401);
        QCOMPARE(statusWith(QByteArrayLiteral("MediaBrowser Client=\"t\""), "GET"), 401);
        QCOMPARE(statusWith(header({}), "GET"), 401);
        QCOMPARE(statusWith(header("wrong"), "GET"), 401);
        QCOMPARE(statusWith(header(kFixtureToken + "0"), "GET"), 401);
        QCOMPARE(statusWith(header("wrong"), "DELETE"), 401);
        QCOMPARE(server.playlistRequests.size(), 0);
        QCOMPARE(statusWith(header(kFixtureToken), "GET"), 200);
        QCOMPARE(server.playlistRequests.size(), 1);
    }

    void playlistCallsRefuseAnInvalidSessionUserId()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QSignalSpy ready(&client, &Kinefin::JellyfinClient::serverReady);
        QVERIFY(prepare(client, server));
        QTRY_COMPARE(ready.size(), 1);
        QVERIFY(
            client.restoreSession(QStringLiteral("bad/user"), QString::fromUtf8(kFixtureToken)));
        QVERIFY(client.isAuthenticated());
        QVERIFY(!client.createPlaylist(QStringLiteral("New"), {kItemA}));
        QVERIFY(!client.addToPlaylist(kItemA, {kItemB}));
        QVERIFY(!client.deletePlaylist(kItemA));
        QVERIFY(!client.fetchPlaylistEntries(kItemA, 0, 10));
        QCOMPARE(server.playlistRequests.size(), 0);
    }

    void playlistRequestsKeepTheTokenInTheHeader()
    {
        FakeJellyfin server;
        QVERIFY(server.listen());
        Kinefin::JellyfinClient client;
        QVERIFY(login(client, server));
        QSignalSpy done(&client, &Kinefin::JellyfinClient::playlistWriteSucceeded);
        QSignalSpy entries(&client, &Kinefin::JellyfinClient::playlistEntriesReady);
        QVERIFY(client.createPlaylist(QStringLiteral("Mine"), {kItemA}));
        QTRY_COMPARE(done.size(), 1);
        const QString playlist = done.constLast().at(2).toString();
        QVERIFY(client.addToPlaylist(playlist, {kItemB}));
        QTRY_COMPARE(done.size(), 2);
        const QString entryB = server.entryIdOf(playlist, kItemB);
        QVERIFY(client.movePlaylistEntry(playlist, entryB, 0));
        QTRY_COMPARE(done.size(), 3);
        QVERIFY(client.removePlaylistEntries(playlist, {server.entryIdOf(playlist, kItemA)}));
        QTRY_COMPARE(done.size(), 4);
        QVERIFY(client.renamePlaylist(playlist, QStringLiteral("Renamed")));
        QTRY_COMPARE(done.size(), 5);
        QVERIFY(client.fetchPlaylistEntries(playlist, 0, 10));
        QTRY_COMPARE(entries.size(), 1);
        QVERIFY(client.deletePlaylist(playlist));
        QTRY_COMPARE(done.size(), 6);
        // Create, add, move, remove, rename, entries, the read of the delete and the delete
        QCOMPARE(server.playlistRequests.size(), 8);
        QVERIFY(tokenOnlyInTheHeader(server));
    }
};

QTEST_GUILESS_MAIN(TestJellyfinClient)
#include "test_jellyfin_client.moc"
