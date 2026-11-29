// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the Home page: its rows, tiles and cards, Continue Watching and the see-all pages
#include "UiHarness.h"

class TestUiHome : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void homeShowsLibraryTilesAndRows()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Three libraries: the music one is shown but cannot be opened
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("libraryCard_")).size(), 3);
        int enabled = 0;
        for (QQuickItem *tile : ui.itemsStartingWith(QStringLiteral("libraryCard_")))
            enabled += tile->isEnabled() ? 1 : 0;
        QCOMPARE(enabled, 2);
        // The rows: Continue Watching, Next Up and Recently Added for the two video libraries
        QTRY_VERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.showsText(QStringLiteral("Next Up")));
        QVERIFY(ui.showsText(QStringLiteral("Recently Added in Movies")));
        QVERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        // The wide row of the fixture shows its episode under the series with its numbers
        QTRY_VERIFY(ui.showsText(QStringLiteral("S2:E6"), false));
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 2);
    }

    void homeOnlyReportsNoLibrariesAfterTheListingSucceeds()
    {
        Ui ui(m_home->path());
        ui.server.holdViews = true;
        ui.serveViews({});
        QVERIFY(ui.load());
        // The libraries never answer: the sign-in page gives way to Home at the deadline of the session's opening
        QVERIFY(ui.signIn(20000));
        QVERIFY(ui.window->property("sessionOpeningExpired").toBool());
        QVERIFY(!ui.controller.librariesLoaded());
        QVERIFY(!ui.showsText(QStringLiteral("No libraries to show")));
        // Home without its libraries and without the flag of the session's own deadline, as after the start-up cover's: the signed-in user chosen on the picker goes straight back, with no new wait
        QVERIFY(ui.window->setProperty("sessionOpeningExpired", false));
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QQuickItem *own = nullptr;
        QTRY_VERIFY((own = ui.userTile(ui.controller.currentUserId())) != nullptr);
        QTRY_VERIFY(own->isEnabled());
        ui.clickCenter(own);
        QTRY_VERIFY_WITH_TIMEOUT(ui.currentDetails()->objectName() == QLatin1String("homePage"),
                                 3000);
        QVERIFY(!ui.controller.librariesLoaded());

        // The empty response is not a request failure: only now is the
        // placeholder correct. The first held request must not settle it.
        ui.server.holdViews = false;
        ui.controller.reloadLibraries();
        QTRY_VERIFY(ui.controller.librariesLoaded());
        QTRY_VERIFY(ui.showsText(QStringLiteral("No libraries to show")));
        QVERIFY(ui.controller.errorText().isEmpty());
    }

    void homeNeverReportsNoLibrariesWhenTheListingFails()
    {
        Ui ui(m_home->path());
        // A response that is no listing: the request fails and the error has its own message
        ui.server.viewsRawBody = QByteArrayLiteral("{}");
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(!ui.controller.errorText().isEmpty());
        QVERIFY(!ui.controller.librariesLoaded());
        QVERIFY(ui.showsText(ui.controller.errorText()));
        QVERIFY(!ui.showsText(QStringLiteral("No libraries to show")));

        // The server answers with an empty listing: the placeholder is correct now
        ui.serveViews({});
        ui.controller.reloadLibraries();
        QTRY_VERIFY(ui.controller.librariesLoaded());
        QTRY_VERIFY(ui.showsText(QStringLiteral("No libraries to show")));

        // A later failure takes the placeholder away again and shows the error
        ui.server.viewsRawBody = QByteArrayLiteral("{}");
        ui.controller.reloadLibraries();
        QTRY_VERIFY(!ui.controller.errorText().isEmpty());
        QTRY_VERIFY(ui.showsText(ui.controller.errorText()));
        QVERIFY(!ui.showsText(QStringLiteral("No libraries to show")));
    }

    // MyMediaExcludes hides a tile and its Recently Added row, LatestItemsExcludes a row only, OrderedViews orders the tiles that stay
    void homeTilesAndRowsFollowTheUserConfiguration()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(
            ui, QJsonObject{{QStringLiteral("OrderedViews"), QJsonArray{kSeries, kMovies}},
                            {QStringLiteral("MyMediaExcludes"), QJsonArray{kMovies}},
                            {QStringLiteral("LatestItemsExcludes"), QJsonArray{kSeries}}});
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Series first, then the library the order does not name; Movies has no tile
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("libraryCard_")).size(), 2);
        QQuickItem *series = ui.item(QStringLiteral("libraryCard_") + kSeries);
        QQuickItem *music = ui.item(QStringLiteral("libraryCard_") + kMusicLibrary);
        QVERIFY(series && music);
        QVERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) == nullptr);
        // The layout may still move right after the cards appear
        QTRY_VERIFY([&] {
            const QPointF seriesAt = series->mapToScene(QPointF(0, 0));
            const QPointF musicAt = music->mapToScene(QPointF(0, 0));
            return seriesAt.y() < musicAt.y() - 1
                   || (qAbs(seriesAt.y() - musicAt.y()) <= 1 && seriesAt.x() < musicAt.x());
        }());
        // The rows: the tile of Series stays, its Recently Added row does not; Movies loses both, and the music library has no row of its own; Continue Watching and Next Up are untouched
        QTRY_VERIFY(ui.itemsWithText(QStringLiteral("Recently Added in Movies")).isEmpty());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.showsText(QStringLiteral("Next Up")));
        QVERIFY(ui.itemsWithText(QStringLiteral("Recently Added in Series")).isEmpty());
        // The libraries and the Movies tab are not filtered by a presentation preference
        QCOMPARE(ui.controller.libraries().size(), 3);
        QVERIFY(ui.controller.hasType(QStringLiteral("movies")));
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openTab",
                                          Q_ARG(QVariant, QStringLiteral("movies")),
                                          Q_ARG(QVariant, kMovies)));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        // The hidden library is the only movies library: its scope is all of them
        QTRY_VERIFY(ui.controller.movies()->isOpen());
        QCOMPARE(ui.controller.movieLibraries().size(), 1);
        QCOMPARE(ui.controller.movieLibraries().constFirst().toMap().value(QStringLiteral("id")),
                 QVariant(kMovies));
        QVERIFY(ui.controller.movies()->libraryId().isEmpty());
    }

    // The save of the preferences page reaches Home at once: no restart and no refresh
    void aVerifiedSaveFromThePreferencesPageUpdatesHome()
    {
        Ui ui(m_home->path());
        RemotePreferences remote(ui, QJsonObject());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("libraryCard_")).size(), 3);
        QTRY_VERIFY(!ui.itemsWithText(QStringLiteral("Recently Added in Series")).isEmpty());
        QVERIFY(openPreferences(ui) != nullptr);
        auto *prefs = ui.controller.userConfiguration();
        prefs->setMyMediaExcluded(kMovies, true);
        prefs->setLatestExcluded(kSeries, true);
        QTRY_VERIFY(ui.item(QStringLiteral("prefsSaveButton"))->isEnabled());
        // Ctrl+S saves as the button does
        QTest::keyClick(ui.window, Qt::Key_S, Qt::ControlModifier);
        QTRY_COMPARE(remote.posts.size(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) == nullptr);
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("libraryCard_")).size(), 2);
        QTRY_VERIFY(ui.itemsWithText(QStringLiteral("Recently Added in Series")).isEmpty());
        QTRY_VERIFY(ui.itemsWithText(QStringLiteral("Recently Added in Movies")).isEmpty());
        QCOMPARE(ui.controller.libraries().size(), 3);
        QVERIFY(ui.controller.hasType(QStringLiteral("movies")));
    }

    void libraryTilesShowTheirImages()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // The fake serves a PNG for every image route: the tile with an image tag ends up with a ready image and no credentials went out with it
        QTRY_VERIFY(ui.server.imageRequests > 0);
        QVERIFY(ui.server.lastImageAuth.isEmpty());
        QVERIFY(ui.server.lastImageCookie.isEmpty());
        bool ready = false;
        QTRY_VERIFY_WITH_TIMEOUT(
            [&] {
                for (QQuickItem *candidate : allItems(ui.window->contentItem())) {
                    if (candidate->inherits("QQuickImage")
                        && candidate->property("status").toInt() == 1) // Image.Ready
                        ready = true;
                }
                return ready;
            }(),
            scaled(10000));
    }

    void aCardRowBuildsItsListWithItsFirstCards()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.settle();
        QQmlComponent parts(&ui.engine);
        parts.setData("import QtQuick\nItem {\n"
                      "    property Component delegate: Rectangle { width: 40; height: 40 }\n"
                      "    property Flickable flickable: Flickable {}\n"
                      "}",
                      QUrl());
        std::unique_ptr<QObject> holder(parts.create());
        QVERIFY2(holder, qPrintable(parts.errorString()));
        QQmlComponent component(&ui.engine);
        component.loadFromModule(QStringLiteral("org.kde.kinefin"), QStringLiteral("CardRow"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        std::unique_ptr<QObject> created(component.createWithInitialProperties(
            {{QStringLiteral("model"), QVariantList{}},
             {QStringLiteral("delegate"), holder->property("delegate")},
             {QStringLiteral("cardHeight"), 60},
             {QStringLiteral("accessibleName"), QStringLiteral("Row")},
             {QStringLiteral("pageFlickable"), holder->property("flickable")}}));
        auto *row = qobject_cast<QQuickItem *>(created.get());
        QVERIFY(row);
        row->setParentItem(ui.window->contentItem());
        row->setWidth(400);
        const qreal height = row->implicitHeight();
        QVERIFY(height >= 60);

        // No cards, no list, and nothing waits for one
        QVERIFY(!row->property("list").value<QQuickItem *>());
        QVERIFY(
            QMetaObject::invokeMethod(row, "focusList", Q_ARG(QVariant, int(Qt::TabFocusReason))));
        QVERIFY(!row->property("focusPending").toBool());
        // Cards coming: the list is built asynchronously, and the keys asked for meanwhile wait for it
        row->setProperty("model", QVariantList{1, 2, 3});
        QVERIFY(!row->property("list").value<QQuickItem *>());
        QVERIFY(
            QMetaObject::invokeMethod(row, "focusList", Q_ARG(QVariant, int(Qt::TabFocusReason))));
        QVERIFY(row->property("focusPending").toBool());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = row->property("list").value<QQuickItem *>()) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QTRY_VERIFY(list->hasActiveFocus());
        // The row kept its height while the list came
        QCOMPARE(row->implicitHeight(), height);

        // A model that empties keeps the list
        row->setProperty("model", QVariantList{});
        QCOMPARE(row->property("list").value<QQuickItem *>(), list);
    }

    void aCardRowScrollsWithItsArrows()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.settle();
        QQmlComponent parts(&ui.engine);
        parts.setData("import QtQuick\nItem {\n"
                      "    property Component delegate: Rectangle { width: 60; height: 40 }\n"
                      "    property Flickable flickable: Flickable {}\n"
                      "}",
                      QUrl());
        std::unique_ptr<QObject> holder(parts.create());
        QVERIFY2(holder, qPrintable(parts.errorString()));
        QQmlComponent component(&ui.engine);
        component.loadFromModule(QStringLiteral("org.kde.kinefin"), QStringLiteral("CardRow"));
        QVERIFY2(component.isReady(), qPrintable(component.errorString()));
        QVariantList cards;
        for (int i = 0; i < 30; ++i)
            cards << i;
        std::unique_ptr<QObject> created(component.createWithInitialProperties(
            {{QStringLiteral("model"), cards},
             {QStringLiteral("delegate"), holder->property("delegate")},
             {QStringLiteral("cardHeight"), 60},
             {QStringLiteral("accessibleName"), QStringLiteral("Row")},
             {QStringLiteral("pageFlickable"), holder->property("flickable")}}));
        auto *row = qobject_cast<QQuickItem *>(created.get());
        QVERIFY(row);
        row->setParentItem(ui.window->contentItem());
        // Below the window's header, which would take the clicks
        row->setY(ui.window->height() / 2);
        row->setZ(100);
        row->setWidth(400);
        row->setHeight(row->implicitHeight());
        // No scroll bar: the row is as high as its cards
        QCOMPARE(row->implicitHeight(), 60.0);
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = row->property("list").value<QQuickItem *>()) != nullptr);
        QQuickItem *previous = Ui::itemIn(row, QStringLiteral("cardRowPrevious"));
        QQuickItem *next = Ui::itemIn(row, QStringLiteral("cardRowNext"));
        QVERIFY(previous && next);
        // A card's focus frame reaches a little past it: the list clips that much farther out than the row, and the first card still starts at the row's edge
        QQuickItem *first = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(list, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, first), Q_ARG(int, 0))
                    && first != nullptr);
        QVERIFY(list->property("clip").toBool());
        QVERIFY(list->mapToScene(QPointF(0, 0)).x() <= row->mapToScene(QPointF(0, 0)).x() - 3);
        QVERIFY(qAbs(first->mapToScene(QPointF(0, 0)).x() - row->mapToScene(QPointF(0, 0)).x())
                < 0.5);
        // The arrows show only while the pointer is over the row
        QVERIFY(!next->isVisible());
        const QPoint over = row->mapToScene(QPointF(row->width() / 2, row->height() / 2)).toPoint();
        // Qt drops a move to where the cursor already is, which a test before may have left there
        QTest::mouseMove(ui.window, over + QPoint(1, 1));
        QTest::mouseMove(ui.window, over);
        // At the start only the way forward shows; each arrow is a strip as high as the row
        QTRY_VERIFY(next->isVisible());
        QCOMPARE(next->height(), row->height());
        QVERIFY(qAbs(next->width() - 2.5 * gridUnitOf(ui)) < 1);
        QVERIFY(!previous->isVisible());
        const qreal start = list->property("contentX").toReal();
        ui.clickCenter(next);
        QTRY_VERIFY(list->property("contentX").toReal() > start + 100);
        QTRY_VERIFY(previous->isVisible());
        // At the end only the way back shows
        for (int step = 0; step < 20 && list->property("atXEnd").toBool() == false; ++step) {
            QVERIFY(QMetaObject::invokeMethod(row, "scrollBy", Q_ARG(QVariant, 1)));
            QTest::qWait(50);
        }
        QTRY_VERIFY(list->property("atXEnd").toBool());
        QTRY_VERIFY(!next->isVisible());
        QVERIFY(previous->isVisible());
        // The pointer leaving the row takes them away
        QTest::mouseMove(ui.window, QPoint(2, 2));
        QTRY_VERIFY(!previous->isVisible());
    }

    void theWheelOverAHomeRowStillScrollsThePage()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        // Measured on a settled page: while the rows still load the content height keeps changing
        QTRY_VERIFY([&ui] {
            auto *rows = ui.controller.homeRows();
            for (int row = 0; row < rows->rowCount(); ++row) {
                if (rows->data(rows->index(row), Kinefin::HomeRowsModel::StatusRole).toInt()
                    == int(Kinefin::HomeRowsModel::Loading))
                    return false;
            }
            return rows->rowCount() > 0;
        }());
        QQuickItem *page = ui.item(QStringLiteral("homePage"));
        QVERIFY(page);
        // A row builds its list asynchronously: the list is in the scene before its cards
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr
                    && list->property("currentItem").value<QObject *>() != nullptr);
        QTRY_VERIFY(list->isVisible());
        QTest::qWait(200);
        auto *flickable = page->property("flickable").value<QQuickItem *>();
        QVERIFY(flickable);
        // The window is 640 px high: the libraries, four rows and their headings do not fit
        const qreal contentY = [&] { return flickable->property("contentY").toReal(); }();
        QVERIFY(flickable->property("contentHeight").toReal() > flickable->height() * 1.5);
        QCOMPARE(contentY, 0.0);
        const auto wheelOver = [&ui](QQuickItem *target) {
            const QPoint over =
                target->mapToScene(QPointF(target->width() / 2, target->height() / 2)).toPoint();
            QWheelEvent wheel(over, ui.window->mapToGlobal(over), QPoint(), QPoint(0, -240),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(ui.window, &wheel);
        };
        // Control: the same wheel over a library tile moves the page, so the event itself is sound
        QQuickItem *tile = ui.item(QStringLiteral("libraryCard_") + kMovies);
        QVERIFY(tile);
        // Sent again until it takes: under load the first one can arrive before the page is ready for it
        QTRY_VERIFY((wheelOver(tile), flickable->property("contentY").toReal() > 0.0));
        // Put the first row 100 px under the top of the viewport, with room left to scroll
        const qreal rowTop = list->mapToScene(QPointF(0, 0)).y();
        const qreal viewTop = flickable->mapToScene(QPointF(0, 0)).y();
        const qreal baseline = flickable->property("contentY").toReal() + rowTop - viewTop - 100;
        flickable->setProperty("contentY", baseline);
        QTRY_COMPARE(flickable->property("contentY").toReal(), baseline);
        QTRY_VERIFY(list->mapToScene(QPointF(0, list->height() / 2)).y() < ui.window->height());
        QTRY_VERIFY((wheelOver(list), flickable->property("contentY").toReal() > baseline));
    }

    void cardChips()
    {
        Ui ui(m_home->path());
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{cardItem(kMovieId, {}, {{QStringLiteral("PlayedPercentage"), 40}}),
                                cardItem(kPlayedMovieId,
                                         {{QStringLiteral("Name"), QStringLiteral("Seen")},
                                          {QStringLiteral("CommunityRating"), QJsonValue::Null}},
                                         {{QStringLiteral("Played"), true},
                                          {QStringLiteral("PlaybackPositionTicks"), 0}}),
                                cardItem(kShowCardId,
                                         {{QStringLiteral("Name"), QStringLiteral("Shows")},
                                          {QStringLiteral("Type"), QStringLiteral("Series")},
                                          {QStringLiteral("ChildCount"), 3},
                                          {QStringLiteral("RecursiveItemCount"), 20}},
                                         {{QStringLiteral("UnplayedItemCount"), 5},
                                          {QStringLiteral("PlaybackPositionTicks"), 0}})}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        const auto card = [page](const QString &id) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + id);
        };
        // The movie in progress: rating, minutes left (rounded up) and the position bar
        QTRY_VERIFY(card(kMovieId) && card(kPlayedMovieId) && card(kShowCardId));
        QQuickItem *movie = card(kMovieId);
        QTRY_VERIFY(Ui::cardShows(movie, QStringLiteral("cardRating")));
        QCOMPARE(Ui::itemIn(movie, QStringLiteral("cardRating"))->property("text").toString(),
                 QLocale().toString(7.1, 'f', 1));
        QVERIFY(Ui::cardShows(movie, QStringLiteral("cardRemaining")));
        QCOMPARE(Ui::itemIn(movie, QStringLiteral("cardRemaining"))->property("text").toString(),
                 QStringLiteral("15 min left"));
        QVERIFY(Ui::cardShows(movie, QStringLiteral("cardProgress")));
        QVERIFY(!Ui::cardShows(movie, QStringLiteral("cardPlayed")));
        QVERIFY(!Ui::cardShows(movie, QStringLiteral("cardUnplayed")));
        QVERIFY(!Ui::cardShows(movie, QStringLiteral("cardNew")));
        // A played movie without a rating: the check only
        QQuickItem *played = card(kPlayedMovieId);
        QVERIFY(Ui::cardShows(played, QStringLiteral("cardPlayed")));
        QVERIFY(!Ui::cardShows(played, QStringLiteral("cardRating")));
        QVERIFY(!Ui::cardShows(played, QStringLiteral("cardRemaining")));
        QVERIFY(!Ui::cardShows(played, QStringLiteral("cardProgress")));
        // A hidden overlay is not built at all: a grid fills with dozens of cards at once
        for (const QString &overlay :
             {QStringLiteral("cardRating"), QStringLiteral("cardRemaining"),
              QStringLiteral("cardProgress"), QStringLiteral("cardNew"),
              QStringLiteral("cardFavorite"), QStringLiteral("cardUnplayed"),
              QStringLiteral("cardQuickPlay")})
            QVERIFY2(!Ui::itemIn(played, overlay), qPrintable(overlay));
        // A series: the unplayed count, the counts line and the share of watched episodes
        QQuickItem *show = card(kShowCardId);
        QVERIFY(Ui::cardShows(show, QStringLiteral("cardUnplayed")));
        QVERIFY(!Ui::cardShows(show, QStringLiteral("cardPlayed")));
        QCOMPARE(show->property("secondLine").toString(),
                 QStringLiteral("3 seasons \u00b7 20 episodes"));
        QCOMPARE(show->property("progress").toReal(), 0.75);
        QVERIFY(Ui::cardShows(show, QStringLiteral("cardProgress")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void newBadgeFollowsSetting()
    {
        Ui ui(m_home->path());
        const QDateTime now = QDateTime::currentDateTimeUtc();
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{
                cardItem(kMovieId,
                         {{QStringLiteral("DateCreated"), now.addDays(-1).toString(Qt::ISODate)}}),
                cardItem(kOldMovieId, {{QStringLiteral("DateCreated"),
                                        now.addDays(-30).toString(Qt::ISODate)}})}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        const auto card = [page](const QString &id) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + id);
        };
        QTRY_VERIFY(card(kMovieId) && card(kOldMovieId));
        // On by default: only the recent item has the chip
        QVERIFY(ui.window->property("newBadgeEnabled").toBool());
        QTRY_VERIFY(Ui::cardShows(card(kMovieId), QStringLiteral("cardNew")));
        QVERIFY(!Ui::cardShows(card(kOldMovieId), QStringLiteral("cardNew")));
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("newBadge"), false));
        QTRY_VERIFY(!Ui::cardShows(card(kMovieId), QStringLiteral("cardNew")));
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("newBadge"), true));
        QTRY_VERIFY(Ui::cardShows(card(kMovieId), QStringLiteral("cardNew")));
        QVERIFY(!Ui::cardShows(card(kOldMovieId), QStringLiteral("cardNew")));
    }

    void cardMenuActions()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        ui.server.listingRawBody.insert(QStringLiteral("NextUp"), envelope({}));
        const QString episodeId = QStringLiteral("c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7");
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{fixtureObject(QStringLiteral("movie_item")),
                                fixtureObject(QStringLiteral("episode_item"))}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        const auto card = [page](const QString &id) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + id);
        };
        QTRY_VERIFY(card(kMovieId) && card(episodeId));
        const auto menuVisible = [&ui] {
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            return menu && menu->property("visible").toBool();
        };
        const auto entryShown = [&ui](const QString &name) {
            (void)qWaitForScaled([&] { return ui.item(name) != nullptr; }, 5000);
            const QQuickItem *found = ui.item(name);
            return found && found->isVisible();
        };
        const auto choose = [&](const QString &name) {
            QQuickItem *found = nullptr;
            QTRY_VERIFY((found = ui.item(name)) != nullptr);
            QTRY_VERIFY(found->isEnabled());
            QVERIFY(QMetaObject::invokeMethod(found, "click"));
            QTRY_VERIFY(!menuVisible());
        };
        const auto rightClick = [&ui](QQuickItem *target) {
            const QPointF center =
                target->mapToScene(QPointF(target->width() / 2, target->height() / 3));
            QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, center.toPoint());
        };

        // The Menu key opens the menu of the current card (the grid has the keys), Escape closes it
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid"))->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuVisible());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menuVisible());

        // A movie: no Go to Series, and Add to Queue joins the end
        rightClick(card(kMovieId));
        QTRY_VERIFY(menuVisible());
        QVERIFY(entryShown(QStringLiteral("cardMenuOpen")));
        QVERIFY(entryShown(QStringLiteral("cardMenuPlayNext")));
        QVERIFY(ui.item(QStringLiteral("cardMenuGoToSeries")));
        QVERIFY(!entryShown(QStringLiteral("cardMenuGoToSeries")));
        choose(QStringLiteral("cardMenuAddToQueue"));
        QTRY_COMPARE(ui.controller.queue()->count(), 1);
        QTRY_VERIFY(!ui.controller.queue()->busy());

        // An episode: Go to Series shows, and Play Next lands before the movie
        rightClick(card(episodeId));
        QTRY_VERIFY(menuVisible());
        QVERIFY(entryShown(QStringLiteral("cardMenuGoToSeries")));
        choose(QStringLiteral("cardMenuPlayNext"));
        QTRY_COMPARE(ui.controller.queue()->count(), 2);
        QCOMPARE(ui.controller.queue()
                     ->data(ui.controller.queue()->index(0), Kinefin::PlayQueue::ItemIdRole)
                     .toString(),
                 episodeId);
        QTRY_VERIFY(!ui.controller.queue()->busy());

        // Go to Series opens the series page
        rightClick(card(episodeId));
        QTRY_VERIFY(menuVisible());
        choose(QStringLiteral("cardMenuGoToSeries"));
        QTRY_COMPARE(ui.currentDetails()->property("itemId").toString(), kSeriesId);
    }

    void cardMenuFavoriteTogglesTheFlagOfTheItem()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString favoredId = QStringLiteral("a1a2a3a4b5b6c7c8d9d0e1e2f3f4a5a6");
        const QString folderId = QStringLiteral("b1b2b3b4c5c6d7d8e9e0f1f2a3a4b5b6");
        const auto withFlag = [](const QString &id, const QString &type, bool favorite) {
            QJsonObject item = fixtureObject(QStringLiteral("movie_item"));
            item.insert(QStringLiteral("Id"), id);
            item.insert(QStringLiteral("Type"), type);
            QJsonObject userData = item.value(QStringLiteral("UserData")).toObject();
            userData.insert(QStringLiteral("IsFavorite"), favorite);
            item.insert(QStringLiteral("UserData"), userData);
            return item;
        };
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{withFlag(kMovieId, QStringLiteral("Movie"), false),
                                withFlag(favoredId, QStringLiteral("Movie"), true),
                                withFlag(folderId, QStringLiteral("Folder"), false)}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        const auto card = [page](const QString &id) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + id);
        };
        QTRY_VERIFY(card(kMovieId) && card(favoredId) && card(folderId));
        const auto menuVisible = [&ui] {
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            return menu && menu->property("visible").toBool();
        };
        const auto openMenuOf = [&](const QString &id) {
            QQuickItem *target = card(id);
            const QPointF center =
                target->mapToScene(QPointF(target->width() / 2, target->height() / 3));
            QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, center.toPoint());
            QTRY_VERIFY(menuVisible());
        };
        // Null when the entry never appears: each caller verifies it
        const auto favoriteEntry = [&ui] {
            QQuickItem *entry = nullptr;
            qWaitForScaled(
                [&] { return (entry = ui.item(QStringLiteral("cardMenuFavorite"))) != nullptr; });
            return entry;
        };
        const auto closeMenu = [&] {
            QTest::keyClick(ui.window, Qt::Key_Escape);
            QTRY_VERIFY(!menuVisible());
        };

        // An unfavored movie offers Add; choosing it sends a POST, and the card and the next menu follow the answer
        openMenuOf(kMovieId);
        QQuickItem *entry = favoriteEntry();
        QVERIFY(entry);
        QTRY_VERIFY(entry->isVisible());
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Add to Favorites"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(!menuVisible());
        QTRY_COMPARE(ui.server.favoriteWrites.size(), 1);
        QCOMPARE(ui.server.favoriteWrites.constLast().method, QByteArrayLiteral("POST"));
        QCOMPARE(ui.server.favoriteWrites.constLast().route,
                 QByteArrayLiteral("/jellyfin/UserFavoriteItems/") + kMovieId.toLatin1());
        QTRY_VERIFY(card(kMovieId)->property("favorite").toBool());
        openMenuOf(kMovieId);
        entry = favoriteEntry();
        QVERIFY(entry);
        QTRY_COMPARE(entry->property("text").toString(), QStringLiteral("Remove from Favorites"));

        // Remove sends a DELETE and flips the card back
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(!menuVisible());
        QTRY_COMPARE(ui.server.favoriteWrites.size(), 2);
        QCOMPARE(ui.server.favoriteWrites.constLast().method, QByteArrayLiteral("DELETE"));
        QTRY_VERIFY(!card(kMovieId)->property("favorite").toBool());

        // A favored movie starts with Remove
        openMenuOf(favoredId);
        entry = favoriteEntry();
        QVERIFY(entry);
        QTRY_COMPARE(entry->property("text").toString(), QStringLiteral("Remove from Favorites"));
        closeMenu();

        // A kind that cannot be a favorite has no entry
        openMenuOf(folderId);
        QQuickItem *open = nullptr;
        QTRY_VERIFY((open = ui.item(QStringLiteral("cardMenuOpen"))) != nullptr
                    && open->isVisible());
        entry = ui.item(QStringLiteral("cardMenuFavorite"));
        QVERIFY(!entry || !entry->isVisible());
        closeMenu();

        // A write the server refuses leaves the card as it was and is reported
        ui.server.favoriteWriteStatus = 500;
        QSignalSpy failed(&ui.controller, &ConnectionController::favoriteUpdateFailed);
        openMenuOf(kMovieId);
        entry = favoriteEntry();
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(!card(kMovieId)->property("favorite").toBool());
    }

    void cardMenuMarksTheItemWatchedOrUnwatched()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString watchedId = QStringLiteral("a1a2a3a4b5b6c7c8d9d0e1e2f3f4a5a6");
        const QString seriesId = QStringLiteral("b1b2b3b4c5c6d7d8e9e0f1f2a3a4b5b6");
        const auto withState = [](const QString &id, const QString &type, bool played) {
            QJsonObject item = fixtureObject(QStringLiteral("movie_item"));
            item.insert(QStringLiteral("Id"), id);
            item.insert(QStringLiteral("Type"), type);
            QJsonObject userData = item.value(QStringLiteral("UserData")).toObject();
            userData.insert(QStringLiteral("Played"), played);
            // Watched to the end: with a resume point it would be a rewatch in progress
            if (played)
                userData.insert(QStringLiteral("PlaybackPositionTicks"), 0);
            item.insert(QStringLiteral("UserData"), userData);
            return item;
        };
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{withState(kMovieId, QStringLiteral("Movie"), false),
                                withState(watchedId, QStringLiteral("Movie"), true),
                                withState(seriesId, QStringLiteral("Series"), false)}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        const auto card = [page](const QString &id) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + id);
        };
        QTRY_VERIFY(card(kMovieId) && card(watchedId) && card(seriesId));
        const auto menuVisible = [&ui] {
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            return menu && menu->property("visible").toBool();
        };
        // The entry of a menu opened on the card, null when it does not show
        const auto openEntryOf = [&](const QString &id) -> QQuickItem * {
            QQuickItem *target = card(id);
            const QPointF center =
                target->mapToScene(QPointF(target->width() / 2, target->height() / 3));
            QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, center.toPoint());
            QQuickItem *entry = nullptr;
            const bool shown = qWaitForScaled([&] {
                entry = menuVisible() ? ui.item(QStringLiteral("cardMenuPlayed")) : nullptr;
                return entry && entry->isVisible();
            });
            return shown ? entry : nullptr;
        };
        const auto closeMenu = [&] {
            QTest::keyClick(ui.window, Qt::Key_Escape);
            QTRY_VERIFY(!menuVisible());
        };

        // An unwatched movie offers Mark as Watched: a POST, and the card and the next menu follow the answer, with the notification that offers it back
        QQuickItem *entry = openEntryOf(kMovieId);
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Mark as Watched"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(!menuVisible());
        QTRY_COMPARE(ui.server.playedWrites.size(), 1);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Marked as watched")));
        QCOMPARE(ui.server.playedWrites.constLast().method, QByteArrayLiteral("POST"));
        QVERIFY(ui.server.playedWrites.constLast().route.contains(kMovieId.toLatin1()));
        QTRY_VERIFY(card(kMovieId)->property("played").toBool());
        entry = openEntryOf(kMovieId);
        QVERIFY(entry);
        QTRY_COMPARE(entry->property("text").toString(), QStringLiteral("Mark as Unwatched"));
        // Unwatched sends a DELETE and flips the card back
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(!menuVisible());
        QTRY_COMPARE(ui.server.playedWrites.size(), 2);
        QCOMPARE(ui.server.playedWrites.constLast().method, QByteArrayLiteral("DELETE"));
        QTRY_VERIFY(!card(kMovieId)->property("played").toBool());

        // A watched movie starts with Unwatched
        entry = openEntryOf(watchedId);
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Mark as Unwatched"));
        closeMenu();

        // A series has the state of its episodes: no entry
        QVERIFY(!openEntryOf(seriesId));
        closeMenu();

        // A write the server refuses leaves the card as it was and is reported
        ui.server.playedWriteStatus = 500;
        QSignalSpy failed(&ui.controller, &ConnectionController::playedUpdateFailed);
        entry = openEntryOf(kMovieId);
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_COMPARE(failed.size(), 1);
        QVERIFY(!card(kMovieId)->property("played").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not change the watched state"), false));
    }

    // A rewatch stopped halfway: the server keeps Played on it, but the card shows its progress and no check, its menu offers Mark as Watched, and the Undo puts back both the position and the played state
    void aRewatchInProgressIsOfferedAsWatched()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        constexpr qint64 position = 3'000'000'000;
        QJsonObject item = fixtureObject(QStringLiteral("movie_item"));
        QJsonObject userData = item.value(QStringLiteral("UserData")).toObject();
        userData.insert(QStringLiteral("Played"), true);
        userData.insert(QStringLiteral("PlaybackPositionTicks"), double(position));
        item.insert(QStringLiteral("UserData"), userData);
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{item}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(page, QStringLiteral("mediaCard_") + kMovieId)) != nullptr);
        QTRY_VERIFY(card->property("loaded").toBool());
        QVERIFY(card->property("played").toBool());
        QCOMPARE(card->property("resumeTicks").toLongLong(), position);
        QVERIFY(!card->property("watched").toBool());
        QQuickItem *check = Ui::itemIn(card, QStringLiteral("cardPlayed"));
        QVERIFY(!check || !check->isVisible());
        const QPointF center = card->mapToScene(QPointF(card->width() / 2, card->height() / 3));
        QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, center.toPoint());
        QQuickItem *entry = nullptr;
        QTRY_VERIFY((entry = ui.item(QStringLiteral("cardMenuPlayed"))) != nullptr
                    && entry->isVisible());
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Mark as Watched"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_COMPARE(ui.server.playedWrites.size(), 1);
        QCOMPARE(ui.server.playedWrites.constLast().method, QByteArrayLiteral("POST"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Marked as watched")));
        QQuickItem *undo = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : ui.itemsWithText(QStringLiteral("Undo"), true)) {
                if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible())
                    undo = candidate;
            }
            return undo != nullptr;
        }());
        QVERIFY(QMetaObject::invokeMethod(undo, "click"));
        QTRY_COMPARE(ui.server.userDataWrites.size(), 1);
        QCOMPARE(ui.server.userDataWrites.constFirst().body,
                 (QJsonObject{{QStringLiteral("Played"), true},
                              {QStringLiteral("PlaybackPositionTicks"), double(position)}}));
        QTest::qWait(200);
        QVERIFY(!ui.showsText(QStringLiteral("Could not change the watched state"), false));
    }

    void continueWatchingCardMarksTheItemWatched()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = homeRowMovieCard(ui, 0)) != nullptr);
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = Ui::itemIn(card, QStringLiteral("cardMarkWatched"))) != nullptr);
        QVERIFY(!button->isVisible());
        // The card's menu button has its three dots in its middle, on whole pixels
        QQuickItem *menuButton = Ui::itemIn(card, QStringLiteral("cardMenuButton"));
        QQuickItem *dots = Ui::itemIn(card, QStringLiteral("cardMenuGlyph"));
        QVERIFY(menuButton && dots);
        const QPointF dotsCenter =
            dots->mapToItem(menuButton, QPointF(dots->width() / 2, dots->height() / 2));
        QVERIFY2(qAbs(dotsCenter.x() - menuButton->width() / 2) <= 0.5
                     && qAbs(dotsCenter.y() - menuButton->height() / 2) <= 0.5,
                 qPrintable(QStringLiteral("%1,%2 in %3x%4")
                                .arg(dotsCenter.x())
                                .arg(dotsCenter.y())
                                .arg(menuButton->width())
                                .arg(menuButton->height())));
        QCOMPARE(dots->x(), std::round(dots->x()));
        // The cards of the other rows have no such button
        if (QQuickItem *nextUp = homeRowMovieCard(ui, 1))
            QVERIFY(!Ui::itemIn(nextUp, QStringLiteral("cardMarkWatched")));
        QVERIFY(revealCard(ui, card));
        // With the Play button, the mouse over the card shows it, in the poster's top corner
        QTest::mouseMove(
            ui.window,
            card->mapToScene(QPointF(card->width() * 0.15, card->height() * 0.1)).toPoint());
        QTRY_VERIFY(button->isVisible());
        QTRY_COMPARE(button->opacity(), 1.0);
        const QRectF area = button->mapRectToItem(card, QRectF(QPointF(0, 0), button->size()));
        QVERIFY(card->boundingRect().contains(area));
        QVERIFY(area.center().x() > card->width() / 2 && area.center().y() < card->height() / 3);
        QCOMPARE(button->property("text").toString(), QStringLiteral("Mark as Watched"));
        // A click marks the item watched: a POST for it, and Home asks for its rows again
        const qint64 resumeTicks = card->property("resumeTicks").toLongLong();
        QVERIFY(resumeTicks > 0);
        const int rowsBefore = ui.server.listingRoutes.value(QStringLiteral("Resume")).size();
        ui.clickCenter(button);
        QTRY_COMPARE(ui.server.playedWrites.size(), 1);
        QCOMPARE(ui.server.playedWrites.constLast().method, QByteArrayLiteral("POST"));
        QVERIFY(ui.server.playedWrites.constLast().route.contains(kMovieId.toLatin1()));
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Resume")).size() > rowsBefore);
        // The notification offers it back: Undo makes it unwatched again at its resume point
        QTRY_VERIFY(ui.showsText(QStringLiteral("Marked as watched")));
        QQuickItem *undo = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : ui.itemsWithText(QStringLiteral("Undo"), true)) {
                if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible())
                    undo = candidate;
            }
            return undo != nullptr;
        }());
        const int rowsAfterMark = ui.server.listingRoutes.value(QStringLiteral("Resume")).size();
        QVERIFY(QMetaObject::invokeMethod(undo, "click"));
        QTRY_COMPARE(ui.server.userDataWrites.size(), 1);
        QCOMPARE(ui.server.userDataWrites.constFirst().body,
                 (QJsonObject{{QStringLiteral("Played"), false},
                              {QStringLiteral("PlaybackPositionTicks"), double(resumeTicks)}}));
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Resume")).size() > rowsAfterMark);
        // The Undo itself brings no notification of its own
        QTest::qWait(200);
        QVERIFY(!ui.showsText(QStringLiteral("Could not change the watched state"), false));
    }

    void failedHomeRowsShareOneRetryBox()
    {
        Ui ui(m_home->path());
        ui.server.listingStatus.insert(QStringLiteral("Resume"), 500);
        ui.server.listingStatus.insert(QStringLiteral("NextUp"), 500);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Two rows fail and one box says so, with one Retry for both
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load 2 rows"), false));
        QVERIFY(!ui.showsText(QStringLiteral("Could not load 1 row"), false));
        ui.server.listingStatus.clear();
        QQuickItem *page = ui.item(QStringLiteral("homePage"));
        QVERIFY(page);
        QVERIFY(QMetaObject::invokeMethod(page, "retryFailedRows"));
        auto *rows = ui.controller.homeRows();
        QTRY_COMPARE(rows->data(rows->index(0), Kinefin::HomeRowsModel::StatusRole).toInt(),
                     int(Kinefin::HomeRowsModel::Ready));
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Could not load 2 rows"), false));
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_VERIFY(list->isVisible());
        QTRY_COMPARE(list->property("count").toInt(), 2);
    }

    void serverMetadataStaysPlainText()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>bold</b><img src=\"http://evil.invalid/x.png\">");
        const auto episode =
            QJsonObject{{QStringLiteral("Id"), QStringLiteral("b1b2c3d4e5f64788990a1b2c3d4e5f60")},
                        {QStringLiteral("Type"), QStringLiteral("Episode")},
                        {QStringLiteral("SeriesName"), hostile},
                        {QStringLiteral("Name"), hostile},
                        {QStringLiteral("ParentIndexNumber"), 1},
                        {QStringLiteral("IndexNumber"), 2}};
        ui.server.listingRawBody.insert(
            QStringLiteral("Resume"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"), QJsonArray{episode}},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Id"),
                                            QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f")},
                                           {QStringLiteral("Name"), hostile}}}},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Every label that carries the markup renders it as text, never as rich text. The card's second line carries the markup too, after "S1:E2 - "
        const auto checkPlainText = [&ui, &hostile] {
            const QList<QQuickItem *> labels = ui.itemsWithText(hostile, false);
            QVERIFY(!labels.isEmpty());
            for (QQuickItem *label : labels) {
                QVERIFY(label->property("textFormat").isValid());
                // Text.PlainText is Qt::PlainText, 0: not RichText (1), AutoText (2) or Markdown (5)
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
            }
        };
        QTRY_VERIFY(!ui.itemsWithText(hostile).isEmpty());
        checkPlainText();
        // The Movies tab replaces Home: the grid card carries the markup now
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QTRY_VERIFY(!ui.itemsWithText(hostile).isEmpty());
        checkPlainText();
        // No image was requested for the markup's <img>: the only image routes are the server's own
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void homeTileDeepLinks()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        ui.serveTwoMovieLibraries();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies2) != nullptr);
        // The tile of the second movies library opens the Movies tab on that library
        QVERIFY(ui.openLibraryTile(kMovies2));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.controller.movies()->libraryId(), kMovies2);
        QCOMPARE(ui.currentDetails()->property("tabType").toString(), QStringLiteral("movies"));
        // The choice is kept: the tab reopens on it
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.controller.movies()->libraryId(), kMovies2);
        // The series tile opens the Shows tab
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kSeries) != nullptr);
        QVERIFY(ui.openLibraryTile(kSeries));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QCOMPARE(ui.stackDepth(), 1);
        // The page is built before the window goes: an item still being created at teardown warns
        QTRY_COMPARE(ui.controller.shows()->status(), Kinefin::LibraryItemsModel::Ready);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        QTest::qWait(300);
    }

    void collectionsTileOpensAboveHome()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 5;
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                       {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")}});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kCollections) != nullptr);
        QVERIFY(ui.openLibraryTile(kCollections));
        QTRY_COMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QCOMPARE(ui.currentDetails()->property("tabType").toString(), QString());
        QCOMPARE(ui.currentDetails()->property("title").toString(), QStringLiteral("Collections"));
        QCOMPARE(ui.stackPages().constFirst()->objectName(), QStringLiteral("homePage"));
        QCOMPARE(ui.controller.library()->libraryId(), kCollections);
        QCOMPARE(ui.rootTab(), QStringLiteral("home"));
        // The library belongs to no tab
        QTRY_COMPARE(ui.window->property("currentSection").toString(),
                     QStringLiteral("library:") + kCollections);
        for (const QQuickItem *tab : ui.tabButtons())
            QVERIFY(!tab->property("checked").toBool());
        // Opening the library that is already open keeps its page
        QPointer<QQuickItem> page = ui.currentDetails();
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openLibrary",
                                          Q_ARG(QVariant, kCollections),
                                          Q_ARG(QVariant, QStringLiteral("Collections"))));
        QTest::qWait(300);
        QCOMPARE(ui.currentDetails(), page.data());
        QCOMPARE(ui.stackDepth(), 2);
        // A tab replaces it
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.stackDepth(), 1);
    }

    void homeHeroTiles()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>Films</b><img src=\"http://evil.invalid/x.png\">");
        ui.serveViews({{kMovies, hostile, QStringLiteral("movies")},
                       {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")},
                       {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")},
                       {kMusic, QStringLiteral("Music"), QStringLiteral("music")}});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const auto tile = [&ui](const QString &id) {
            return ui.item(QStringLiteral("libraryCard_") + id);
        };
        const auto description = [&tile](const QString &id) {
            const QQuickItem *label =
                tile(id) ? Ui::itemIn(tile(id), QStringLiteral("libraryTileDescription")) : nullptr;
            return label && label->isVisible() ? label->property("text").toString() : QString();
        };
        QTRY_VERIFY(tile(kMusic) != nullptr);
        // The tiles of the types the app browses carry no text but the name, so they are the same size
        for (const QString &id : {kMovies, kSeries, kCollections})
            QVERIFY2(description(id).isEmpty(), qPrintable(id));
        QTRY_COMPARE(tile(kMovies)->width(), tile(kSeries)->width());
        QTRY_COMPARE(tile(kMovies)->height(), tile(kSeries)->height());
        // A type the app cannot browse says so, stays disabled and has no Recently Added row
        QCOMPARE(description(kMusic), QStringLiteral("Not supported yet"));
        QVERIFY(!tile(kMusic)->isEnabled());
        for (const QString &id : {kMovies, kSeries, kCollections})
            QVERIFY(tile(id)->isEnabled());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        QVERIFY(!ui.showsText(QStringLiteral("Recently Added in Music")));
        QVERIFY(!ui.showsText(QStringLiteral("Recently Added in Collections")));
        // The library name is server text: plain text everywhere it shows
        const QList<QQuickItem *> labels = ui.itemsWithText(hostile, false);
        QVERIFY(!labels.isEmpty());
        for (QQuickItem *label : labels) {
            QVERIFY(label->property("textFormat").isValid());
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void continueWatchingSeeAll()
    {
        Ui ui(m_home->path());
        ui.server.generatedResumeTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // The Next Up row has no Show All, Continue Watching has
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = ui.item(QStringLiteral("homeRowSeeAll_0"))) != nullptr
                    && button->isVisible());
        QCOMPARE(button->property("text").toString(), QStringLiteral("Show All"));
        QTRY_VERIFY(ui.item(QStringLiteral("homeRowSeeAll_1")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("homeRowSeeAll_1"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("resumeItemsPage"));
        QCOMPARE(ui.stackDepth(), 2);
        QPointer<QQuickItem> page = ui.currentDetails();
        QCOMPARE(page->property("title").toString(), QStringLiteral("Continue Watching"));
        QTRY_COMPARE(ui.controller.resumeItems()->status(), Kinefin::ResumeItemsModel::Ready);
        QCOMPARE(ui.controller.resumeItems()->totalCount(), 30);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("resumeItemsGrid"))) != nullptr);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QVERIFY(grid->property("leftMargin").toReal() >= gridUnitOf(ui) / 4);
        QTRY_VERIFY(firstTileClearOfTheLeftEdge(grid, gridUnitOf(ui)));
        // Asking again brings the open page back as it is
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openResumeItems"));
        QTest::qWait(300);
        QCOMPARE(ui.currentDetails(), page.data());
        QCOMPARE(ui.stackDepth(), 2);
        // Back destroys the page, and the model gave its listing channel back
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(!page);
        QTRY_COMPARE(ui.controller.resumeItems()->status(), Kinefin::ResumeItemsModel::Idle);
        QCOMPARE(ui.controller.resumeItems()->rowCount(), 0);
        // The list opens again from the start
        // The list opens again from the start: the click waits for the button to be
        // clickable, which the row only is once the page it sits on has slid back in
        QTRY_VERIFY((button = ui.item(QStringLiteral("homeRowSeeAll_0"))) != nullptr
                    && button->isVisible() && button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("resumeItemsPage"));
        QTRY_COMPARE(ui.controller.resumeItems()->status(), Kinefin::ResumeItemsModel::Ready);
        QTRY_VERIFY(ui.item(QStringLiteral("resumeItemsGrid"))->property("count").toInt() > 0);
    }

    void theResumeItemsPageIsReachedByTabAndEscapeGoesBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("resume")));
        QPointer<QQuickItem> page = ui.item(QStringLiteral("resumeItemsPage"));
        QQuickItem *grid = ui.item(QStringLiteral("resumeItemsGrid"));
        QVERIFY(page && grid);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_VERIFY(grid->hasActiveFocus());
        const QList<QQuickItem *> visited = ui.tabCycle();
        QVERIFY(visited.size() >= 2);
        bool gridStop = false;
        for (QQuickItem *item : visited) {
            QVERIFY2(item->isVisible(), qPrintable(Ui::describe(item)));
            QVERIFY2(!ui.inAnotherPage(item), qPrintable(Ui::describe(item)));
            QVERIFY2(ui.insideWindow(item), qPrintable(Ui::describe(item)));
            for (const QQuickItem *parent = item; parent; parent = parent->parentItem())
                gridStop = gridStop || parent == grid;
        }
        QVERIFY(gridStop);
        // A field of the shell may hold the focus after the cycle and would take the key itself
        grid->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(!page);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_COMPARE(ui.controller.resumeItems()->rowCount(), 0);
    }

    void recentlyAddedSeeAll()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // A sort saved for the Movies tab
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        ui.controller.movies()->setSortKey(Kinefin::LibraryItemsModel::Runtime);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        // The third row of Home is Recently Added of the Movies library
        QCOMPARE(
            ui.controller.homeRows()
                ->data(ui.controller.homeRows()->index(2), Kinefin::HomeRowsModel::LibraryIdRole)
                .toString(),
            kMovies);
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = ui.item(QStringLiteral("homeRowSeeAll_2"))) != nullptr
                    && button->isVisible());
        const qsizetype routesBefore = ui.server.itemsRoutes.size();
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        // The tab opens on the library, newest first, from the top
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.stackDepth(), 1);
        // One library of the type: its scope is all of them
        QVERIFY(ui.controller.movies()->libraryId().isEmpty());
        QTRY_COMPARE(ui.controller.movies()->sortKey(), Kinefin::LibraryItemsModel::DateAdded);
        QVERIFY(ui.controller.movies()->descending());
        QCOMPARE(ui.controller.movies()->filter(), Kinefin::LibraryItemsModel::All);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QTRY_VERIFY(
            std::any_of(ui.server.itemsRoutes.cbegin() + routesBefore, ui.server.itemsRoutes.cend(),
                        [](const QByteArray &route) { return route.contains("DateCreated"); }));
        // The sort saved for the tab is untouched: the tab opened from the Home tab is on it again
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QTRY_COMPARE(ui.controller.movies()->sortKey(), Kinefin::LibraryItemsModel::Runtime);
        QVERIFY(!ui.controller.movies()->descending());
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
    }

    void continueWatchingCardShowsPlayOnMouseHoverOnly()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = homeRowMovieCard(ui, 0)) != nullptr);
        // The card is in the scene while its row is still being built: the button comes with it
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = Ui::itemIn(card, QStringLiteral("cardQuickPlay"))) != nullptr);
        QVERIFY(!button->isVisible());
        // Keyboard focus on the row does not show it
        QQuickItem *list = ui.item(QStringLiteral("homeRowList_0"));
        list->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(list->hasActiveFocus());
        QVERIFY(!button->isVisible());
        QVERIFY(revealCard(ui, card));
        const auto fades = [](const PropertyRecorder &recorder) {
            return std::any_of(recorder.values.cbegin(), recorder.values.cend(),
                               [](qreal value) { return value > 0 && value < 1; });
        };
        // The pointer on the card, away from the button in its middle, fades it in
        PropertyRecorder fadeIn(button, "opacity");
        QTest::mouseMove(
            ui.window,
            card->mapToScene(QPointF(card->width() * 0.15, card->height() * 0.1)).toPoint());
        QTRY_VERIFY(button->isVisible());
        QTRY_COMPARE(button->opacity(), 1.0);
        QVERIFY(fades(fadeIn));
        auto *disc = button->property("background").value<QQuickItem *>();
        QVERIFY(disc);
        QVERIFY(!button->property("hovered").toBool());
        const QColor resting = disc->property("color").value<QColor>();
        // The pointer moving onto the button keeps it shown and lights it up
        QTest::mouseMove(
            ui.window,
            button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
        QTRY_VERIFY(button->property("hovered").toBool());
        QTRY_VERIFY(disc->property("color").value<QColor>() != resting);
        QTRY_VERIFY(button->scale() > 1.0);
        QVERIFY(button->isVisible());
        // The pointer stays an arrow: the HIG keeps the hand for web-style links
        QVERIFY(ui.window->cursor().shape() != Qt::PointingHandCursor);
        // The glyph is centred vertically and a little right of the middle, where the triangle looks centred
        auto *content = button->property("contentItem").value<QQuickItem *>();
        QVERIFY(content && !content->childItems().isEmpty());
        QQuickItem *glyph = content->childItems().constFirst();
        const QPointF glyphCenter =
            glyph->mapToItem(button, QPointF(glyph->width() / 2, glyph->height() / 2));
        QVERIFY(qAbs(glyphCenter.y() - button->height() / 2) < 1);
        QVERIFY(glyphCenter.x() > button->width() / 2);
        QVERIFY(glyphCenter.x() < button->width() / 2 + glyph->width() * 0.1);
        // The button stays inside the card
        const QRectF area = button->mapRectToItem(card, QRectF(QPointF(0, 0), button->size()));
        QVERIFY(card->boundingRect().contains(area));
        // The pointer leaving the card fades it out
        PropertyRecorder fadeOut(button, "opacity");
        QTest::mouseMove(ui.window, QPoint(ui.window->width() - 2, ui.window->height() - 2));
        QTRY_VERIFY(!button->isVisible());
        QVERIFY(fades(fadeOut));
    }

    void continueWatchingCardPlayButtonResumesTheItem()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QuickPlayStub stub;
        QVERIFY(ui.engine.rootObjects().constFirst()->setProperty(
            "player", QVariant::fromValue<QObject *>(&stub)));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = homeRowMovieCard(ui, 0)) != nullptr);
        // The card is in the scene while its row is still being built: the button comes with it
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = Ui::itemIn(card, QStringLiteral("cardQuickPlay"))) != nullptr);
        QVERIFY(revealCard(ui, card));
        QTest::mouseMove(ui.window, cardPoint(card));
        QTRY_VERIFY(button->isVisible());
        const QPoint center =
            button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, center);
        QTRY_COMPARE(stub.calls.size(), 1);
        QCOMPARE(stub.calls.constFirst().id, kMovieId);
        QCOMPARE(stub.calls.constFirst().resumeTicks, qint64(2340000000));
        // The click does not open the details page as well
        QVERIFY(!ui.item(QStringLiteral("itemDetailsPage")));
        QCOMPARE(ui.stackDepth(), 1);
    }

    void continueWatchingCardIsTheOnlyOneWithTheQuickPlay()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.listingRawBody.insert(
            QStringLiteral("NextUp"),
            envelope(QJsonArray{fixtureObject(QStringLiteral("movie_item"))}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *resumeCard = nullptr;
        QQuickItem *nextUpCard = nullptr;
        QTRY_VERIFY((resumeCard = homeRowMovieCard(ui, 0)) != nullptr);
        QTRY_VERIFY((nextUpCard = homeRowMovieCard(ui, 1)) != nullptr);
        QVERIFY(resumeCard->property("quickPlay").toBool());
        QVERIFY(!nextUpCard->property("quickPlay").toBool());
        QVERIFY(revealCard(ui, nextUpCard));
        QTest::mouseMove(ui.window, cardPoint(nextUpCard));
        QTRY_VERIFY(nextUpCard->property("hovered").toBool());
        QVERIFY(!Ui::cardShows(nextUpCard, QStringLiteral("cardQuickPlay")));
    }

    void continueWatchingCardMenuHasResumeOnlyThere()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.listingRawBody.insert(
            QStringLiteral("NextUp"),
            envelope(QJsonArray{fixtureObject(QStringLiteral("movie_item"))}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QuickPlayStub stub;
        QVERIFY(ui.engine.rootObjects().constFirst()->setProperty(
            "player", QVariant::fromValue<QObject *>(&stub)));
        const auto menuVisible = [&ui] {
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            return menu && menu->property("visible").toBool();
        };
        // The Menu key opens the menu of the current card of the focused row: no pointer involved
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        // The list is in the scene while it is still being built: its cards come last
        QTRY_VERIFY(list->property("currentItem").value<QObject *>() != nullptr);
        list->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuVisible());
        QQuickItem *entry = nullptr;
        QTRY_VERIFY((entry = ui.item(QStringLiteral("cardMenuResume"))) != nullptr);
        QTRY_VERIFY(entry->isVisible() && entry->isEnabled());
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Resume"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_COMPARE(stub.calls.size(), 1);
        QCOMPARE(stub.calls.constFirst().id, kMovieId);
        QCOMPARE(stub.calls.constFirst().resumeTicks, qint64(2340000000));
        QTRY_VERIFY(!menuVisible());
        // The Next Up row has no such entry
        QQuickItem *nextUp = nullptr;
        QTRY_VERIFY((nextUp = ui.item(QStringLiteral("homeRowList_1"))) != nullptr);
        QTRY_VERIFY(nextUp->property("currentItem").value<QObject *>() != nullptr);
        nextUp->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(nextUp->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuVisible());
        QQuickItem *playNow = nullptr;
        QTRY_VERIFY((playNow = ui.item(QStringLiteral("cardMenuPlayNow"))) != nullptr);
        QTRY_VERIFY(playNow->isVisible());
        QQuickItem *resume = ui.item(QStringLiteral("cardMenuResume"));
        QVERIFY(!resume || !resume->isVisible());
        QCOMPARE(stub.calls.size(), 1);
    }

    void homeLibrariesFollowTheSetting()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *heading = nullptr;
        QTRY_VERIFY((heading = ui.item(QStringLiteral("homeLibrariesHeading"))) != nullptr
                    && heading->isVisible());
        QQuickItem *tiles = ui.item(QStringLiteral("homeLibraries"));
        QVERIFY(tiles && tiles->isVisible());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        // Off hides the heading and the tiles at once, the rows stay; on brings them back
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("home.libraries"),
                                     false));
        QTRY_VERIFY(!tiles->isVisible());
        QVERIFY(!heading->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("home.libraries"),
                                     true));
        QTRY_VERIFY(tiles->isVisible() && heading->isVisible());
    }

    void libraryTilesShowTheNameOnlyWithoutAnImage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        const auto name = [&ui](const QString &id) {
            QQuickItem *tile = ui.item(QStringLiteral("libraryCard_") + id);
            return tile ? Ui::itemIn(tile, QStringLiteral("libraryTileName")) : nullptr;
        };
        // Movies has an image, which carries its name: once it is there the tile shows no text of its own
        QTRY_VERIFY(name(kMovies) && name(kSeries));
        QTRY_VERIFY(!name(kMovies)->isVisible());
        QVERIFY(name(kSeries)->isVisible());
        QCOMPARE(name(kSeries)->property("text").toString(), QStringLiteral("Series"));
        QVERIFY(showsPlainText(name(kSeries)));
        // The image is asked wide enough for a tile on a HiDPI screen
        QString moviesImage;
        for (const QVariant &library : ui.controller.property("libraries").toList()) {
            if (library.toMap().value(QStringLiteral("id")).toString() == kMovies)
                moviesImage = library.toMap().value(QStringLiteral("imageUrl")).toString();
        }
        QVERIFY2(moviesImage.contains(QStringLiteral("maxWidth=960")), qPrintable(moviesImage));
        // A fixed width, the same for every tile, from the left edge of the heading
        QQuickItem *movies = ui.item(QStringLiteral("libraryCard_") + kMovies);
        QQuickItem *series = ui.item(QStringLiteral("libraryCard_") + kSeries);
        QQuickItem *heading = ui.item(QStringLiteral("homeLibrariesHeading"));
        QCOMPARE(movies->width(), gridUnitOf(ui) * 16);
        QCOMPARE(series->width(), movies->width());
        QCOMPARE(movies->mapToScene(QPointF(0, 0)).x(), heading->mapToScene(QPointF(0, 0)).x());
        // A narrow window wraps the tiles inside the page, and the first row starts below them
        QVERIFY(ui.opensWindowOfWidth(440));
        QQuickItem *flow = ui.item(QStringLiteral("homeLibraries"));
        QQuickItem *firstRow = nullptr;
        QTRY_VERIFY((firstRow = ui.item(QStringLiteral("homeRow_0"))) != nullptr);
        QTRY_VERIFY(series->mapToScene(QPointF(0, 0)).y() > movies->mapToScene(QPointF(0, 0)).y());
        const QRectF tiles = flow->mapRectToScene(QRectF(0, 0, flow->width(), flow->height()));
        for (const QQuickItem *tile : {movies, series}) {
            const QRectF rect = tile->mapRectToScene(QRectF(0, 0, tile->width(), tile->height()));
            QVERIFY(rect.right() <= ui.window->width());
            QVERIFY(tiles.contains(rect));
        }
        QTRY_VERIFY(firstRow->mapToScene(QPointF(0, 0)).y() >= tiles.bottom());
    }

    void theHomeFavoritesRowOpensTheFavoritesPage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("home.favorites"),
                                     true));
        // Right after Next Up, before Recently Added
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("homeRow_2"))) != nullptr && row->isVisible());
        QCOMPARE(row->property("title").toString(), QStringLiteral("Favorites"));
        auto *rows = ui.controller.homeRows();
        QCOMPARE(rows->data(rows->index(1), Kinefin::HomeRowsModel::KindRole).toInt(),
                 int(Kinefin::HomeRowsModel::NextUp));
        QCOMPARE(rows->data(rows->index(2), Kinefin::HomeRowsModel::KindRole).toInt(),
                 int(Kinefin::HomeRowsModel::Favorites));
        QCOMPARE(rows->data(rows->index(3), Kinefin::HomeRowsModel::KindRole).toInt(),
                 int(Kinefin::HomeRowsModel::RecentlyAdded));
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = ui.item(QStringLiteral("homeRowSeeAll_2"))) != nullptr
                    && button->isVisible());
        QCOMPARE(button->property("text").toString(), QStringLiteral("Show All"));
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        // The Favorites tab, not a page above Home
        QCOMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("favorites"));
    }

    void theHomeFavoritesSettingAddsAndRemovesTheRowAtOnce()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        const auto rowRequests = [&ui] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [](const QByteArray &route) { return route.contains("sortBy=Random"); });
        };
        // Off: no Favorites row and no request for it
        QCOMPARE(ui.controller.homeRows()->rowCount(), 4);
        QCOMPARE(rowRequests(), 0);
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("home.favorites"),
                                     true));
        QTRY_VERIFY(ui.item(QStringLiteral("homeRow_2")) != nullptr
                    && ui.item(QStringLiteral("homeRow_2"))->property("title").toString()
                           == QStringLiteral("Favorites"));
        QTRY_COMPARE(rowRequests(), 1);
        QCOMPARE(ui.controller.homeRows()->rowCount(), 5);
        // The other rows stay
        QVERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.showsText(QStringLiteral("Next Up"), false));
        QVERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        QVERIFY(ui.settings.setValue(QStringLiteral("library"), QStringLiteral("home.favorites"),
                                     false));
        QTRY_COMPARE(ui.controller.homeRows()->rowCount(), 4);
        // The slot of the row now holds the first Recently Added row (the Favorites tab of the header has the same name)
        QTRY_VERIFY(ui.item(QStringLiteral("homeRow_2")) != nullptr
                    && ui.item(QStringLiteral("homeRow_2"))->property("title").toString()
                           == QStringLiteral("Recently Added in Movies"));
        QVERIFY(ui.showsText(QStringLiteral("Continue Watching")));
        QVERIFY(ui.showsText(QStringLiteral("Recently Added in Series")));
        // Off again: nothing more was asked
        QCOMPARE(rowRequests(), 1);
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiHome>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_home.moc"
