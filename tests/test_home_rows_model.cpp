// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// The home rows against the fake server: one row per kind and movie or series library on its own listing channel, hidden when empty, failures and retries per row, reloads that keep the rows until their replies, episodes listed under their series, wide images for landscape rows and untrusted entries
#include "FakeJellyfin.h"

#include "api/JellyfinClient.h"
#include "models/CardRoles.h"
#include "models/HomeRowsModel.h"
#include "models/ItemRowModel.h"
#include "models/LibraryItemsModel.h"

#include <QAbstractItemModelTester>
#include <QJsonArray>
#include <QSignalSpy>
#include <QtTest/QtTest>

#include <algorithm>

using Kinefin::HomeRowsModel;
using Kinefin::ItemRowModel;

namespace {
const QString kMovies = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
const QString kSeries = QStringLiteral("7f1b8f4b3e2148c5a8f2b7c9d0e1f2a3");
const QString kMusic = QStringLiteral("2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7f");

QVariantMap library(const QString &id, const QString &name, const QString &type)
{
    return {{QStringLiteral("id"), id},
            {QStringLiteral("name"), name},
            {QStringLiteral("collectionType"), type}};
}

QVariantList libraries()
{
    return {library(kMovies, QStringLiteral("Movies"), QStringLiteral("movies")),
            library(kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")),
            library(kMusic, QStringLiteral("Music"), QStringLiteral("music"))};
}

struct Fixture {
    Fixture() { ok = server.listen() && login(client, server); }

    int status(int row) const
    {
        return rows.data(rows.index(row), HomeRowsModel::StatusRole).toInt();
    }
    bool shown(int row) const
    {
        return rows.data(rows.index(row), HomeRowsModel::ShownRole).toBool();
    }
    ItemRowModel *items(int row) const
    {
        return qobject_cast<ItemRowModel *>(
            rows.data(rows.index(row), HomeRowsModel::ItemsRole).value<QObject *>());
    }
    bool allSettled() const
    {
        for (int row = 0; row < rows.rowCount(); ++row) {
            if (status(row) == HomeRowsModel::Loading)
                return false;
        }
        return rows.rowCount() > 0;
    }
    static QByteArray itemsBody(const QJsonArray &items)
    {
        return QJsonDocument(items).toJson(QJsonDocument::Compact);
    }
    static QByteArray envelope(const QJsonArray &items)
    {
        return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                         {QStringLiteral("TotalRecordCount"), items.size()}})
            .toJson(QJsonDocument::Compact);
    }

    FakeJellyfin server;
    Kinefin::JellyfinClient client;
    HomeRowsModel rows{&client};
    bool ok = false;
};
} // namespace

class TestHomeRowsModel : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void everyRowLoadsOnItsOwnChannel()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.rows);
        f.rows.load(libraries());
        // Continue Watching, Next Up, and Recently Added for the movie and the series library; music has none
        QCOMPARE(f.rows.rowCount(), 4);
        QTRY_VERIFY(f.allSettled());
        for (int row = 0; row < 4; ++row)
            QCOMPARE(f.status(row), int(HomeRowsModel::Ready));
        QCOMPARE(f.rows.data(f.rows.index(0), HomeRowsModel::KindRole).toInt(),
                 int(HomeRowsModel::ContinueWatching));
        QCOMPARE(f.rows.data(f.rows.index(1), HomeRowsModel::KindRole).toInt(),
                 int(HomeRowsModel::NextUp));
        QCOMPARE(f.rows.data(f.rows.index(2), HomeRowsModel::LibraryNameRole).toString(),
                 QStringLiteral("Movies"));
        QCOMPARE(f.rows.data(f.rows.index(3), HomeRowsModel::LibraryIdRole).toString(), kSeries);
        QCOMPARE(f.items(0)->count(), 2);
        QCOMPARE(f.items(1)->count(), 1);
        QVERIFY(f.items(2)->count() > 0);
        // The continue and next-up rows are wide, the recently added ones are posters
        QVERIFY(f.items(0)->landscape());
        QVERIFY(f.items(1)->landscape());
        QVERIFY(!f.items(2)->landscape());
        // One request per row, the two Latest ones for their own library
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 1);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("NextUp")).size(), 1);
        const QList<QByteArray> latest = f.server.listingRoutes.value(QStringLiteral("Latest"));
        QCOMPARE(latest.size(), 2);
        // Parallel requests may arrive in either order: each library has its own
        const bool moviesFirst = latest.at(0).contains(kMovies.toUtf8());
        QVERIFY(latest.at(moviesFirst ? 0 : 1).contains(kMovies.toUtf8()));
        QVERIFY(latest.at(moviesFirst ? 1 : 0).contains(kSeries.toUtf8()));
        QVERIFY(latest.at(0).contains("limit=24"));
        QVERIFY(f.server.listingRoutes.value(QStringLiteral("NextUp"))
                    .constFirst()
                    .contains("nextUpDateCutoff="));
    }

    void anEmptyRowIsHiddenAndItsNeighboursStay()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.listingRawBody.insert(QStringLiteral("Latest"), QByteArrayLiteral("[]"));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QVERIFY(f.shown(0));
        QVERIFY(f.shown(1));
        QVERIFY(!f.shown(2));
        QVERIFY(!f.shown(3));
        QCOMPARE(f.status(2), int(HomeRowsModel::Ready));
    }

    void aFailedRowIsAloneAndRetryable()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.listingStatus.insert(QStringLiteral("Resume"), 500);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.status(0), int(HomeRowsModel::Failed));
        QVERIFY(f.shown(0));
        for (int row = 1; row < 4; ++row)
            QCOMPARE(f.status(row), int(HomeRowsModel::Ready));
        f.server.listingStatus.clear();
        f.rows.retry(1); // a row that did not fail is left alone
        QCOMPARE(f.status(1), int(HomeRowsModel::Ready));
        f.rows.retry(0);
        QCOMPARE(f.status(0), int(HomeRowsModel::Loading));
        QTRY_COMPARE(f.status(0), int(HomeRowsModel::Ready));
        QCOMPARE(f.items(0)->count(), 2);
        // The other rows were not asked again
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("NextUp")).size(), 1);
    }

    void episodesAreListedUnderTheirSeries()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const ItemRowModel *nextUp = f.items(1);
        const QModelIndex first = nextUp->index(0);
        QCOMPARE(nextUp->data(first, ItemRowModel::NameRole).toString(),
                 QStringLiteral("Abyss Station"));
        QVERIFY(nextUp->data(first, ItemRowModel::EpisodeTitleRole)
                    .toString()
                    .contains(QStringLiteral("Weightless")));
        QCOMPARE(nextUp->data(first, ItemRowModel::SeasonNumberRole).toInt(), 2);
        QCOMPARE(nextUp->data(first, ItemRowModel::EpisodeNumberRole).toInt(), 6);
        // A movie keeps its own name and has no episode title
        const ItemRowModel *resume = f.items(0);
        QCOMPARE(resume->data(resume->index(0), ItemRowModel::NameRole).toString(),
                 QStringLiteral("Hollow Interval"));
        QVERIFY(
            resume->data(resume->index(0), ItemRowModel::EpisodeTitleRole).toString().isEmpty());
        QCOMPARE(resume->data(resume->index(0), ItemRowModel::SeasonNumberRole).toInt(), -1);
    }

    void landscapeRowsPickWideImages()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString idA = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
        const QString idB = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa2");
        const QString idC = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa3");
        const QString idD = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa4");
        const auto tags = [](const QString &key, const QString &tag) {
            return QJsonObject{{key, tag}};
        };
        f.server.listingRawBody.insert(
            QStringLiteral("Resume"),
            Fixture::envelope(QJsonArray{
                QJsonObject{{QStringLiteral("Id"), idA},
                            {QStringLiteral("Type"), QStringLiteral("Movie")},
                            {QStringLiteral("ImageTags"),
                             QJsonObject{{QStringLiteral("Thumb"), QStringLiteral("t1")},
                                         {QStringLiteral("Primary"), QStringLiteral("p1")}}}},
                QJsonObject{{QStringLiteral("Id"), idB},
                            {QStringLiteral("Type"), QStringLiteral("Movie")},
                            {QStringLiteral("BackdropImageTags"), QJsonArray{QStringLiteral("b2")}},
                            {QStringLiteral("ImageTags"),
                             tags(QStringLiteral("Primary"), QStringLiteral("p2"))}},
                QJsonObject{{QStringLiteral("Id"), idC},
                            {QStringLiteral("Type"), QStringLiteral("Episode")},
                            {QStringLiteral("ImageTags"),
                             QJsonObject{{QStringLiteral("Thumb"), QStringLiteral("t3")},
                                         {QStringLiteral("Primary"), QStringLiteral("p3")}}}},
                QJsonObject{{QStringLiteral("Id"), idD},
                            {QStringLiteral("Type"), QStringLiteral("Movie")}}}));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const ItemRowModel *resume = f.items(0);
        const auto url = [resume](int row) {
            return resume->data(resume->index(row), ItemRowModel::ImageUrlRole).toUrl().toString();
        };
        // A movie prefers its thumb, then its backdrop; an episode shows its own image (already wide)
        QVERIFY(url(0).contains(QStringLiteral("/Images/Thumb")));
        QVERIFY(url(1).contains(QStringLiteral("/Images/Backdrop")));
        QVERIFY(url(2).contains(QStringLiteral("/Images/Primary")));
        QVERIFY(url(2).contains(QStringLiteral("tag=p3")));
        QVERIFY(url(3).isEmpty());
        for (int row = 0; row < 3; ++row)
            QVERIFY(
                Kinefin::JellyfinClient::isServerImageUrl(f.client.serverUrl(), QUrl(url(row))));
        // A poster row shows the primary image
        const ItemRowModel *latest = f.items(2);
        QVERIFY(latest->data(latest->index(0), ItemRowModel::ImageUrlRole)
                    .toUrl()
                    .toString()
                    .contains(QStringLiteral("/Images/Primary")));
    }

    void episodesFollowTheWebClientImageChain()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString series = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb1");
        const QString parent = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");
        const auto episode = [&](const QString &id, const QJsonObject &extra) {
            QJsonObject object{{QStringLiteral("Id"), id},
                               {QStringLiteral("Type"), QStringLiteral("Episode")},
                               {QStringLiteral("SeriesId"), series},
                               {QStringLiteral("ImageTags"),
                                QJsonObject{{QStringLiteral("Primary"), QStringLiteral("own")}}}};
            for (auto it = extra.begin(); it != extra.end(); ++it)
                object.insert(it.key(), it.value());
            return object;
        };
        f.server.listingRawBody.insert(
            QStringLiteral("Resume"),
            Fixture::envelope(
                QJsonArray{// The series thumb wins over everything
                           episode(QStringLiteral("cccccccccccccccccccccccccccccc01"),
                                   {{QStringLiteral("SeriesThumbImageTag"), QStringLiteral("st")},
                                    {QStringLiteral("ParentBackdropItemId"), parent},
                                    {QStringLiteral("ParentBackdropImageTags"),
                                     QJsonArray{QStringLiteral("pb")}}}),
                           // Then the parent's backdrop
                           episode(QStringLiteral("cccccccccccccccccccccccccccccc02"),
                                   {{QStringLiteral("ParentBackdropItemId"), parent},
                                    {QStringLiteral("ParentBackdropImageTags"),
                                     QJsonArray{QStringLiteral("pb")}}}),
                           // Only then the episode's own image
                           episode(QStringLiteral("cccccccccccccccccccccccccccccc03"), {})}));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const ItemRowModel *resume = f.items(0);
        const auto url = [resume](int row) {
            return resume->data(resume->index(row), ItemRowModel::ImageUrlRole).toUrl().toString();
        };
        QVERIFY(
            url(0).contains(QStringLiteral("/Items/") + series + QStringLiteral("/Images/Thumb")));
        QVERIFY(url(1).contains(QStringLiteral("/Items/") + parent
                                + QStringLiteral("/Images/Backdrop")));
        QVERIFY(url(2).contains(
            QStringLiteral("/Items/cccccccccccccccccccccccccccccc03/Images/Primary")));
    }

    void anEpisodeShowsItsParentThumbAsTheServerFillsIt()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString series = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb1");
        const QJsonObject episode{
            {QStringLiteral("Id"), QStringLiteral("cccccccccccccccccccccccccccccc04")},
            {QStringLiteral("Type"), QStringLiteral("Episode")},
            {QStringLiteral("SeriesId"), series},
            {QStringLiteral("ParentThumbItemId"), series},
            {QStringLiteral("ParentThumbImageTag"), QStringLiteral("pt")},
            {QStringLiteral("ParentBackdropItemId"), series},
            {QStringLiteral("ParentBackdropImageTags"), QJsonArray{QStringLiteral("pb")}},
            {QStringLiteral("ImageTags"),
             QJsonObject{{QStringLiteral("Primary"), QStringLiteral("own")}}}};
        f.server.listingRawBody.insert(QStringLiteral("Resume"),
                                       Fixture::envelope(QJsonArray{episode}));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const ItemRowModel *resume = f.items(0);
        const QString url =
            resume->data(resume->index(0), ItemRowModel::ImageUrlRole).toUrl().toString();
        // The parent's thumb comes before the parent's backdrop and the episode's own image
        QVERIFY(url.contains(QStringLiteral("/Items/") + series + QStringLiteral("/Images/Thumb")));
        QVERIFY(url.contains(QStringLiteral("tag=pt")));
    }

    void rowRequestsAskForTheImageTypesTheCardsShow()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        for (const QString &family :
             {QStringLiteral("Resume"), QStringLiteral("NextUp"), QStringLiteral("Latest")}) {
            const QUrlQuery wire = FakeJellyfin::capturedListingQuery(
                f.server.listingRoutes.value(family).constFirst());
            QCOMPARE(wire.queryItemValue(QStringLiteral("imageTypeLimit")), QStringLiteral("1"));
            QVERIFY(wire.queryItemValue(QStringLiteral("enableImageTypes"))
                        .contains(QStringLiteral("Thumb")));
            // Next Up shows no New badge: it does not ask for the date
            QCOMPARE(wire.queryItemValue(QStringLiteral("fields")),
                     family == QLatin1String("NextUp")
                         ? QStringLiteral("PrimaryImageAspectRatio")
                         : QStringLiteral("PrimaryImageAspectRatio,DateCreated"));
        }
    }

    void rowsExposeCardRoles()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QString added = QDateTime::currentDateTimeUtc().addDays(-1).toString(
            QStringLiteral("yyyy-MM-dd'T'HH:mm:ss.0000000'Z'"));
        const QString series = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
        const auto episode = [&](const QString &id, bool played) {
            return QJsonObject{{QStringLiteral("Id"), id},
                               {QStringLiteral("Name"), QStringLiteral("The Silent Sea")},
                               {QStringLiteral("Type"), QStringLiteral("Episode")},
                               {QStringLiteral("SeriesId"), series},
                               {QStringLiteral("CommunityRating"), 6.5},
                               {QStringLiteral("DateCreated"), added},
                               {QStringLiteral("RunTimeTicks"), 6e9},
                               {QStringLiteral("UserData"),
                                QJsonObject{{QStringLiteral("Played"), played},
                                            {QStringLiteral("PlaybackPositionTicks"), 1.5e9}}}};
        };
        f.server.listingRawBody.insert(
            QStringLiteral("Resume"),
            Fixture::envelope(
                QJsonArray{episode(QStringLiteral("b1b2c3d4e5f64788990a1b2c3d4e5f60"), false),
                           episode(QStringLiteral("c1b2c3d4e5f64788990a1b2c3d4e5f60"), true)}));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const ItemRowModel *resume = f.items(0);
        QCOMPARE(resume->count(), 2);
        const QModelIndex first = resume->index(0);
        QCOMPARE(resume->data(first, Kinefin::SeriesIdRole).toString(), series);
        QCOMPARE(resume->data(first, Kinefin::RatingRole).toDouble(), 6.5);
        // 4.5e9 ticks left of ten minutes: 7.5 minutes, rounded up
        QCOMPARE(resume->data(first, Kinefin::RemainingMinutesRole).toInt(), 8);
        QVERIFY(resume->data(first, Kinefin::IsNewRole).toBool());
        QVERIFY(!resume->data(resume->index(1), Kinefin::IsNewRole).toBool());
        // Only a series has season and episode counts
        QCOMPARE(resume->data(first, Kinefin::SeasonCountRole).toInt(), -1);
        QCOMPARE(resume->data(first, Kinefin::EpisodeCountRole).toInt(), -1);
        QCOMPARE(resume->data(first, Kinefin::SeriesProgressRole).toDouble(), -1.0);
        const QHash<int, QByteArray> names = resume->roleNames();
        for (const char *name : {"seriesId", "rating", "remainingMinutes", "isNew", "seasonCount",
                                 "episodeCount", "seriesProgress"})
            QVERIFY2(names.values().contains(name), name);
    }

    void latestRowHasNoSeasonCount()
    {
        Fixture f;
        QVERIFY(f.ok);
        const QJsonArray series{QJsonObject{
            {QStringLiteral("Id"), QStringLiteral("aa11bb22cc33dd44ee55ff6677889900")},
            {QStringLiteral("Name"), QStringLiteral("Abyss Station")},
            {QStringLiteral("Type"), QStringLiteral("Series")},
            {QStringLiteral("ChildCount"), 5},
            {QStringLiteral("RecursiveItemCount"), 50},
            {QStringLiteral("UserData"), QJsonObject{{QStringLiteral("UnplayedItemCount"), 10}}}}};
        f.server.listingRawBody.insert(QStringLiteral("Latest"), Fixture::itemsBody(series));
        f.server.listingRawBody.insert(QStringLiteral("NextUp"), Fixture::envelope(series));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        // On /Items/Latest a series' ChildCount counts the new items grouped under it, not seasons
        for (const int row : {2, 3}) {
            const ItemRowModel *latest = f.items(row);
            QCOMPARE(latest->count(), 1);
            QCOMPARE(latest->data(latest->index(0), Kinefin::SeasonCountRole).toInt(), -1);
            QCOMPARE(latest->data(latest->index(0), Kinefin::EpisodeCountRole).toInt(), -1);
            QCOMPARE(latest->data(latest->index(0), Kinefin::SeriesProgressRole).toDouble(), -1.0);
        }
        // The other rows keep the counts
        const ItemRowModel *nextUp = f.items(1);
        QCOMPARE(nextUp->data(nextUp->index(0), Kinefin::SeasonCountRole).toInt(), 5);
        QCOMPARE(nextUp->data(nextUp->index(0), Kinefin::EpisodeCountRole).toInt(), 50);
        QCOMPARE(nextUp->data(nextUp->index(0), Kinefin::SeriesProgressRole).toDouble(), 0.8);
    }

    void reloadWhileLoadingDropsTheOldRequests()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.holdListings = true;
        f.rows.load(libraries());
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 1);
        QCOMPARE(f.status(0), int(HomeRowsModel::Loading));
        // The libraries change while everything is still in flight: the new rows are asked for, the old ones are gone
        f.server.holdListings = false;
        f.rows.load({library(kMovies, QStringLiteral("Movies"), QStringLiteral("movies"))});
        QCOMPARE(f.rows.rowCount(), 3);
        QTRY_VERIFY(f.allSettled());
        for (int row = 0; row < 3; ++row)
            QCOMPARE(f.status(row), int(HomeRowsModel::Ready));
        // Two Latest requests of the first load (never answered) and the one of the new library
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Latest")).size(), 3);
        QVERIFY(f.items(2)->count() > 0);
    }

    // The user's HidePlayedInLatest: only the Recently Added requests carry it, a reload keeps the choice and the next load replaces it
    void recentlyAddedRowsAskForUnplayedItemsOnlyOnRequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        const auto latest = [&f] { return f.server.listingRoutes.value(QStringLiteral("Latest")); };
        const auto carry = [](const QList<QByteArray> &routes, qsizetype from) {
            return routes.mid(from, 2).constFirst().contains("isPlayed=false")
                   && routes.mid(from, 2).constLast().contains("isPlayed=false");
        };
        const auto carryNone = [](const QList<QByteArray> &routes, qsizetype from) {
            return !routes.mid(from, 2).constFirst().contains("isPlayed")
                   && !routes.mid(from, 2).constLast().contains("isPlayed");
        };
        f.rows.load(libraries());
        QTRY_COMPARE(latest().size(), 2);
        QVERIFY(carryNone(latest(), 0));
        QTRY_VERIFY(f.allSettled());
        f.rows.load(libraries(), true);
        QTRY_COMPARE(latest().size(), 4);
        QVERIFY(carry(latest(), 2));
        QTRY_VERIFY(f.allSettled());
        // The other rows never carry it
        QVERIFY(!f.server.lastListingRoute.value(QStringLiteral("Resume")).contains("isPlayed"));
        QVERIFY(!f.server.lastListingRoute.value(QStringLiteral("NextUp")).contains("isPlayed"));
        f.rows.reload();
        QTRY_COMPARE(latest().size(), 6);
        QVERIFY(carry(latest(), 4));
        QTRY_VERIFY(f.allSettled());
        f.rows.load(libraries(), false);
        QTRY_COMPARE(latest().size(), 8);
        QVERIFY(carryNone(latest(), 6));
    }

    void aLibraryLeavingTheListLosesItsRecentlyAddedRow()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QCOMPARE(f.rows.rowCount(), 4);
        QTRY_VERIFY(f.allSettled());
        f.rows.load({library(kSeries, QStringLiteral("Series"), QStringLiteral("tvshows"))});
        QCOMPARE(f.rows.rowCount(), 3);
        QCOMPARE(f.rows.data(f.rows.index(2), HomeRowsModel::LibraryIdRole).toString(), kSeries);
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.rows.rowCount(), 3);
        QVERIFY(f.items(2)->count() > 0);
        f.rows.load({});
        QCOMPARE(f.rows.rowCount(), 2);
    }

    void aLostSessionWithRowsInFlightLeavesNothingLoading()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.holdListings = true;
        f.rows.load(libraries());
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Latest")).size(), 2);
        // Every pending request now answers 401: the first one expires the session and the rows go away with it
        f.server.holdListings = false;
        f.server.denyListings = true;
        f.rows.reload();
        QTRY_COMPARE(f.rows.rowCount(), 0);
        QVERIFY(!f.client.isAuthenticated());
    }

    void untrustedEntriesAreDroppedAndTheRowIsCapped()
    {
        Fixture f;
        QVERIFY(f.ok);
        QJsonArray many;
        for (int i = 0; i < 150; ++i)
            many.append(QJsonObject{
                {QStringLiteral("Id"), QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('0'))},
                {QStringLiteral("Name"), QStringLiteral("Item %1").arg(i)}});
        f.server.listingRawBody.insert(QStringLiteral("Latest"), Fixture::itemsBody(many));
        f.server.listingRawBody.insert(
            QStringLiteral("Resume"),
            Fixture::envelope(QJsonArray{
                QJsonObject{{QStringLiteral("Id"), QStringLiteral("../etc")},
                            {QStringLiteral("Name"), QStringLiteral("<img src=x>")}},
                QJsonObject{{QStringLiteral("Id"), 42}},
                QJsonObject{{QStringLiteral("Name"), QStringLiteral("no id")}},
                QJsonObject{
                    {QStringLiteral("Id"), QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f")},
                    {QStringLiteral("Name"), QString(1000, QLatin1Char('x'))}}}));
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.items(2)->count(), ItemRowModel::MaxItems);
        // Only the entry with a valid id survives, its name capped
        QCOMPARE(f.items(0)->count(), 1);
        QCOMPARE(f.items(0)->data(f.items(0)->index(0), ItemRowModel::NameRole).toString().size(),
                 512);
    }

    void reloadAsksAgainAndLossOfSessionClears()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        f.rows.reload();
        QCOMPARE(f.rows.rowCount(), 4);
        QCOMPARE(f.status(0), int(HomeRowsModel::Ready));
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 2);
        f.client.disconnectFromServer();
        QCOMPARE(f.rows.rowCount(), 0);
        // Not signed in: a load has nothing to ask
        f.rows.load(libraries());
        QTRY_VERIFY(f.status(0) == int(HomeRowsModel::Failed));
    }

    // A reload with the same rows keeps every row ready with its items until the reply: no reset, no loading state, the same item models, and items with the same ids are updated in place
    void aReloadKeepsTheRowsUntilTheirRepliesReplaceThem()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.rows);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        ItemRowModel *resume = f.items(0);
        QCOMPARE(resume->count(), 2);
        QSignalSpy rowsReset(&f.rows, &QAbstractItemModel::modelReset);
        QSignalSpy itemsReset(resume, &QAbstractItemModel::modelReset);
        QSignalSpy itemsChanged(resume, &QAbstractItemModel::dataChanged);
        QSignalSpy failed(&f.client, &Kinefin::JellyfinClient::listingFailed);

        // In flight: the row still shows what it had
        f.server.heldFamilies.insert(QStringLiteral("Resume"));
        f.rows.reload();
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 2);
        QCOMPARE(f.status(0), int(HomeRowsModel::Ready));
        QVERIFY(f.shown(0));
        QCOMPARE(f.items(0), resume);
        QCOMPARE(resume->count(), 2);

        // The reply replaces the items in the same model
        f.server.heldFamilies.clear();
        const QJsonObject one{
            {QStringLiteral("Id"), QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f")},
            {QStringLiteral("Name"), QStringLiteral("One")}};
        f.server.listingRawBody.insert(QStringLiteral("Resume"), Fixture::envelope({one}));
        f.rows.reload();
        QTRY_COMPARE(resume->count(), 1);
        QCOMPARE(f.status(0), int(HomeRowsModel::Ready));
        QCOMPARE(f.rows.data(f.rows.index(0), HomeRowsModel::CountRole).toInt(), 1);
        QCOMPARE(itemsReset.size(), 1);

        // The same item again, with another name: updated in place
        QJsonObject renamed = one;
        renamed.insert(QStringLiteral("Name"), QStringLiteral("Renamed"));
        f.server.listingRawBody.insert(QStringLiteral("Resume"), Fixture::envelope({renamed}));
        itemsChanged.clear();
        f.rows.reload();
        QTRY_COMPARE(resume->data(resume->index(0), ItemRowModel::NameRole).toString(),
                     QStringLiteral("Renamed"));
        QVERIFY(!itemsChanged.isEmpty());
        QCOMPARE(itemsReset.size(), 1);

        // A refresh that fails keeps the items
        f.server.listingStatus.insert(QStringLiteral("Resume"), 500);
        f.rows.reload();
        QTRY_VERIFY(!failed.isEmpty());
        QCOMPARE(f.status(0), int(HomeRowsModel::Ready));
        QCOMPARE(resume->count(), 1);
        QCOMPARE(f.items(0), resume);

        // A refresh that empties the row hides it, without a reset of the rows
        f.server.listingStatus.remove(QStringLiteral("Resume"));
        f.server.listingRawBody.insert(QStringLiteral("Resume"), Fixture::envelope({}));
        QSignalSpy rowsChanged(&f.rows, &QAbstractItemModel::dataChanged);
        f.rows.reload();
        QTRY_COMPARE(resume->count(), 0);
        QVERIFY(!f.shown(0));
        QCOMPARE(f.status(0), int(HomeRowsModel::Ready));
        QVERIFY(
            std::any_of(rowsChanged.cbegin(), rowsChanged.cend(), [](const QList<QVariant> &args) {
                return args.at(0).toModelIndex().row() == 0;
            }));
        QCOMPARE(rowsReset.size(), 0);
    }

    // The played and the progress signals of a refresh of user data come in bursts: the rows reload once, and a position moves Continue Watching too
    void aBurstOfPlayedAndProgressSignalsReloadsTheRowsOnce()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        const int before = f.server.listingRoutes.value(QStringLiteral("Resume")).size();
        for (int i = 0; i < 20; ++i) {
            Q_EMIT f.client.itemPlayedUpdated(
                QStringLiteral("aaaa0000aaaa0000aaaa0000aaaa00%1").arg(i, 2, 10, QLatin1Char('0')),
                true);
            Q_EMIT f.client.itemProgressUpdated(
                QStringLiteral("bbbb0000bbbb0000bbbb0000bbbb00%1").arg(i, 2, 10, QLatin1Char('0')),
                1'000'000'000, 12.0);
        }
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), before + 1);
        QTRY_VERIFY(f.allSettled());
        QTest::qWait(200);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), before + 1);
        // A progress signal alone reloads them
        Q_EMIT f.client.itemProgressUpdated(QStringLiteral("cccc0000cccc0000cccc0000cccc0001"),
                                            2'000'000'000, 20.0);
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), before + 2);
    }

    void theFavoritesRowSitsAfterNextUpWithItsRequest()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.rows);
        f.rows.setFavoritesEnabled(true);
        f.rows.load(libraries());
        // Continue Watching, Next Up, Favorites, then Recently Added of the two libraries
        QCOMPARE(f.rows.rowCount(), 5);
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.rows.data(f.rows.index(1), HomeRowsModel::KindRole).toInt(),
                 int(HomeRowsModel::NextUp));
        QCOMPARE(f.rows.data(f.rows.index(2), HomeRowsModel::KindRole).toInt(),
                 int(HomeRowsModel::Favorites));
        QCOMPARE(f.rows.data(f.rows.index(3), HomeRowsModel::KindRole).toInt(),
                 int(HomeRowsModel::RecentlyAdded));
        QCOMPARE(f.status(2), int(HomeRowsModel::Ready));
        QVERIFY(f.shown(2));
        QVERIFY(f.items(2)->count() > 0);
        // A poster row
        QVERIFY(!f.items(2)->landscape());
        // One request on the Items listing, across every library, for the user's favorites only
        const QList<QByteArray> routes = f.server.listingRoutes.value(QStringLiteral("Items"));
        QCOMPARE(routes.size(), 1);
        const QUrlQuery wire = FakeJellyfin::capturedListingQuery(routes.constFirst());
        const auto value = [&wire](const char *key) {
            return wire.queryItemValue(QString::fromLatin1(key), QUrl::FullyDecoded);
        };
        QVERIFY(!wire.hasQueryItem(QStringLiteral("parentId")));
        QCOMPARE(value("includeItemTypes"), QStringLiteral("Movie,Series"));
        QCOMPARE(value("filters"), QStringLiteral("IsFavorite"));
        QCOMPARE(value("recursive"), QStringLiteral("true"));
        QCOMPARE(value("sortBy"), QStringLiteral("Random"));
        QCOMPARE(value("limit"), QStringLiteral("24"));
        QCOMPARE(
            value("fields"),
            QStringLiteral("PrimaryImageAspectRatio,ChildCount,RecursiveItemCount,DateCreated"));
        QCOMPARE(value("imageTypeLimit"), QStringLiteral("1"));
        QVERIFY(value("enableImageTypes").contains(QStringLiteral("Thumb")));
        QVERIFY(!value("userId").isEmpty());
        // The other rows keep their requests
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 1);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("NextUp")).size(), 1);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Latest")).size(), 2);
    }

    void theFavoritesRowIsNotRequestedWhileOff()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.rows.load(libraries());
        QCOMPARE(f.rows.rowCount(), 4);
        QTRY_VERIFY(f.allSettled());
        for (int row = 0; row < f.rows.rowCount(); ++row)
            QVERIFY(f.rows.data(f.rows.index(row), HomeRowsModel::KindRole).toInt()
                    != int(HomeRowsModel::Favorites));
        QVERIFY(f.server.listingRoutes.value(QStringLiteral("Items")).isEmpty());
    }

    void anEmptyFavoritesRowIsHiddenAndItsNeighboursStay()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.listingRawBody.insert(QStringLiteral("Items"), Fixture::envelope({}));
        f.rows.setFavoritesEnabled(true);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.status(2), int(HomeRowsModel::Ready));
        QVERIFY(!f.shown(2));
        QVERIFY(f.shown(1));
        QVERIFY(f.shown(3));
    }

    void aFailedFavoritesRowIsAloneAndRetryable()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.listingStatus.insert(QStringLiteral("Items"), 500);
        f.rows.setFavoritesEnabled(true);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.status(2), int(HomeRowsModel::Failed));
        QVERIFY(f.shown(2));
        for (const int row : {0, 1, 3, 4})
            QCOMPARE(f.status(row), int(HomeRowsModel::Ready));
        f.server.listingStatus.clear();
        f.rows.retry(2);
        QCOMPARE(f.status(2), int(HomeRowsModel::Loading));
        QTRY_COMPARE(f.status(2), int(HomeRowsModel::Ready));
        QVERIFY(f.items(2)->count() > 0);
    }

    void switchingTheFavoritesRowAddsAndRemovesOnlyThatRow()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.rows);
        // No rows yet: the switch only sets what the next load reads
        f.rows.setFavoritesEnabled(true);
        f.rows.setFavoritesEnabled(false);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        QCOMPARE(f.rows.rowCount(), 4);
        const ItemRowModel *resume = f.items(0);
        const ItemRowModel *latest = f.items(2);
        QSignalSpy inserted(&f.rows, &QAbstractItemModel::rowsInserted);
        QSignalSpy removed(&f.rows, &QAbstractItemModel::rowsRemoved);
        QSignalSpy reset(&f.rows, &QAbstractItemModel::modelReset);
        f.rows.setFavoritesEnabled(true);
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(inserted.constFirst().at(1).toInt(), 2);
        QCOMPARE(f.rows.rowCount(), 5);
        QCOMPARE(f.status(2), int(HomeRowsModel::Loading));
        QTRY_COMPARE(f.status(2), int(HomeRowsModel::Ready));
        // The other rows were neither reloaded nor replaced
        QCOMPARE(f.items(0), resume);
        QCOMPARE(f.items(3), latest);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Resume")).size(), 1);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Latest")).size(), 2);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Items")).size(), 1);
        f.rows.setFavoritesEnabled(false);
        QCOMPARE(removed.size(), 1);
        QCOMPARE(removed.constFirst().at(1).toInt(), 2);
        QCOMPARE(f.rows.rowCount(), 4);
        QCOMPARE(f.items(0), resume);
        QCOMPARE(f.items(2), latest);
        QCOMPARE(reset.size(), 0);
    }

    void aFavoritesRequestInFlightGoesWithItsSwitch()
    {
        Fixture f;
        QVERIFY(f.ok);
        QAbstractItemModelTester tester(&f.rows);
        f.rows.load(libraries());
        QTRY_VERIFY(f.allSettled());
        // The Favorites reply is held back while the switch goes off again
        f.server.heldFamilies.insert(QStringLiteral("Items"));
        f.rows.setFavoritesEnabled(true);
        QTRY_COMPARE(f.server.listingRoutes.value(QStringLiteral("Items")).size(), 1);
        f.rows.setFavoritesEnabled(false);
        QCOMPARE(f.rows.rowCount(), 4);
        f.server.heldFamilies.clear();
        f.server.releaseHeld();
        QTest::qWait(200);
        QCOMPARE(f.rows.rowCount(), 4);
        for (int row = 0; row < f.rows.rowCount(); ++row)
            QVERIFY(f.rows.data(f.rows.index(row), HomeRowsModel::KindRole).toInt()
                    != int(HomeRowsModel::Favorites));
        // On again: one new request, and the row ends ready
        f.rows.setFavoritesEnabled(true);
        QTRY_COMPARE(f.status(2), int(HomeRowsModel::Ready));
        QVERIFY(f.items(2)->count() > 0);
        QCOMPARE(f.server.listingRoutes.value(QStringLiteral("Items")).size(), 2);
    }

    void theGridAndTheRowsLoadTogether()
    {
        Fixture f;
        QVERIFY(f.ok);
        f.server.generatedItemTotal = 250;
        Kinefin::LibraryItemsModel grid(&f.client, Kinefin::LibraryItemsModel::TileChannel);
        f.rows.load(libraries());
        QVERIFY(grid.open(kMovies, QStringLiteral("movies"), QStringLiteral("Movies")));
        QTRY_VERIFY(f.allSettled());
        QTRY_COMPARE(grid.status(), Kinefin::LibraryItemsModel::Ready);
        QCOMPARE(grid.rowCount(), 250);
        QCOMPARE(f.items(0)->count(), 2);
    }
};

QTEST_MAIN(TestHomeRowsModel)
#include "test_home_rows_model.moc"
