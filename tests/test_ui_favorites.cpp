// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the Favorites page, its rows, filters and section pages
#include "UiHarness.h"

class TestUiFavorites : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void theFavoritesTabOpensTheFavoritesPageAsTheRootAndMarksItself()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QVariant homeToolBarStyle =
            ui.item(QStringLiteral("homePage"))->property("globalToolBarStyle");
        QCOMPARE(ui.tabNames().value(3), QStringLiteral("Favorites"));
        QQuickItem *tab = ui.tabButtons().value(3);
        QVERIFY(tab && tab->isVisible() && tab->isEnabled());
        QVERIFY(!tab->property("checked").toBool());
        QTRY_VERIFY(!ui.controller.libraries().isEmpty());
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.rootTab(), QStringLiteral("favorites"));
        // No title bar, as on Home, and no title or Reload of its own: the toolbar row has the Filters action only
        QCOMPARE(ui.currentDetails()->property("globalToolBarStyle"), homeToolBarStyle);
        QVERIFY(!ui.item(QStringLiteral("favoritesToolbar")));
        QVERIFY(!ui.item(QStringLiteral("favoritesHeading")));
        QVERIFY(!ui.currentDetails()->findChild<QObject *>(QStringLiteral("favoritesReload")));
        // The tab marks itself and no other does
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        // The type tabs come with the libraries: all six must be there before one is read by its place
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        for (int index = 0; index < 6; ++index)
            QTRY_COMPARE(ui.tabButtons().value(index)->property("checked").toBool(), index == 3);
        // One row for each type of the fixture's six favorites: no grid, no grouping control, no Show All for rows that fit
        QCOMPARE(ui.controller.favorites()->count(), 6);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 2);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Episode")), 1);
        QVERIFY(!ui.item(QStringLiteral("favoritesGrid")));
        QVERIFY(
            !ui.currentDetails()->findChild<QObject *>(QStringLiteral("favoritesGroupBy_Type")));
        QVERIFY(!favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        // Nothing is marked as loading, empty or partial
        QVERIFY(!ui.item(QStringLiteral("favoritesLoading"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesCappedBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesPartialBanner"))->isVisible());
        // The first card of the first row takes the keys
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The tab again keeps the page as it is: no second page, no second scan
        const int requests = ui.server.itemsRoutes.size();
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QCOMPARE(ui.server.itemsRoutes.size(), requests);
    }

    void theFavoritesPageHasNoTitleInCompactModeAndTheQueueKeepsIt()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Below the Compact limit, which the shell derives from grid units: a fixed width may lie above it
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        // The section is a row of the drawer, and the menu has no entry for it
        QVERIFY(!ui.shellAction(QStringLiteral("compactFavoritesAction")));
        QTRY_VERIFY(!ui.controller.libraries().isEmpty());
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        // The tab names the page already: no title row
        QVERIFY(!ui.item(QStringLiteral("favoritesHeading")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The queue is a dialog with a title of its own: the drawer's row opens it once the drawer has gone
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerQueue")));
        QObject *queueDialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(queueDialog);
        QTRY_VERIFY(queueDialog->property("opened").toBool());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void aCappedScanShowsItsBannerAndShowAllListsWhatWasLoaded()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        QJsonArray many;
        for (int n = 1; n <= 1001; ++n)
            many.append(favoriteJson(n, QStringLiteral("Movie"),
                                     QStringLiteral("Movie %1").arg(n, 5, 10, QLatin1Char('0')),
                                     2000));
        data->byLibrary[kMovies] = many;
        data->byLibrary[kSeries] = QJsonArray();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Capped);
        QCOMPARE(ui.controller.favorites()->count(), 1000);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesCappedBanner"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("favorites: the list may be incomplete"), false));
        QVERIFY(!ui.item(QStringLiteral("favoritesPartialBanner"))->isVisible());
        // The row holds its 24 cards, and Show All lists the snapshot the banner speaks of, under the same banner
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QVERIFY(openFavoritesSection(ui, QStringLiteral("Movie")));
        QTRY_COMPARE(ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt(),
                     1000);
        QVERIFY(ui.item(QStringLiteral("favoritesSectionGrid"))->property("leftMargin").toReal()
                >= gridUnitOf(ui) / 4);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionCappedBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionPartialBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());
    }

    void aFailedLibraryKeepsTheOthersAndOffersRetry()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        data->failing[kSeries] = 500;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::PartialError);
        // The movies show, the failure is no empty state
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPartialBanner"))->isVisible());
        QVERIFY(ui.showsText(
            QStringLiteral("Some libraries could not be read: the list may be incomplete")));
        QVERIFY(!ui.item(QStringLiteral("favoritesCappedBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        QVERIFY(!favoritesRowShows(ui, QStringLiteral("Series")));
        QVERIFY(!favoritesRowShows(ui, QStringLiteral("Episode")));
        // Retry scans again
        data->failing.clear();
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QTRY_VERIFY(!ui.item(QStringLiteral("favoritesPartialBanner"))->isVisible());
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 2);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Episode")), 1);
    }

    void noFavoritesAndNoLibrariesHaveTheirOwnStates()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        data->byLibrary[kMovies] = QJsonArray();
        data->byLibrary[kSeries] = QJsonArray();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("No favorites yet")));
        QVERIFY(!ui.item(QStringLiteral("favoritesNoLibraries"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesLoading"))->isVisible());
        for (const char *type : {"Movie", "Series", "Season", "Episode", "BoxSet"})
            QVERIFY(!favoritesRowShows(ui, QString::fromLatin1(type)));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void withoutLibrariesThePageLeadsHome()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        ui.serveViews({{kMusic, QStringLiteral("Music"), QStringLiteral("music")}});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesNoLibraries"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        QCOMPARE(ui.controller.favorites()->libraryCount(), 0);
        QPointer<QQuickItem> page = ui.item(QStringLiteral("favoritesPage"));
        // The button belongs to the placeholder's action: it is triggered through the placeholder
        QObject *action = ui.item(QStringLiteral("favoritesNoLibraries"))
                              ->property("helpfulAction")
                              .value<QObject *>();
        QVERIFY(action && action->property("text").toString() == QStringLiteral("Go to Home"));
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(!page);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
    }

    void aCardOpensItsItemAndBackReturnsTheFocusToTheRow()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        // The first movie behind the details route
        ui.server.itemsById.insert(
            favoriteId(1), QJsonDocument(cardItem(favoriteId(1))).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));
        // A card opens its item above the page and Escape comes back to the row
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));
    }

    void theMenuKeyOpensTheCardMenuAndEscapeClosesItFirst()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("favorites")));
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));
        // The page's own focus pass after the scan is a queued call: it runs now, not while the menu opens
        QCoreApplication::processEvents();
        QObject *menu = ui.popup(QStringLiteral("cardMenu"));
        QVERIFY(menu);
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        // The card menu is the one of every page, with no entry that changes a favorite
        QCOMPARE(menu->property("itemId").toString(), favoriteId(1));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        // The desktop style fades a menu out: opening it again before that ends leaves it closed
        QTRY_VERIFY(!menu->property("visible").toBool());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTest::keyClick(ui.window, Qt::Key_F10, Qt::ShiftModifier);
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("opened").toBool());
    }

    void leavingTheTabClosesThePageAndOpeningAgainScansAgain()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("favorites")));
        QCOMPARE(ui.window->property("favoritesPages").toInt(), 1);
        QPointer<QQuickItem> page = ui.item(QStringLiteral("favoritesPage"));
        // Back at the root of a tab does nothing, as on Home
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(page);
        // Another tab takes the page away
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(!page);
        QTRY_COMPARE(ui.window->property("favoritesPages").toInt(), 0);
        QTRY_COMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        // The next visit starts from a new scan: the tab shows nothing of the old snapshot while it runs
        const int requests = ui.server.itemsRoutes.size();
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_VERIFY(ui.server.itemsRoutes.size() > requests);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QCOMPARE(ui.window->property("favoritesPages").toInt(), 1);
        QCOMPARE(ui.controller.favorites()->count(), 6);
    }

    void theSearchPopupIsGlobalOnTheFavoritesPage()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        ui.controller.movies()->setSearchDebounceInterval(30);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.tabButtons().value(1)->property("checked").toBool());
        QVERIFY(openFavorites(ui));
        // Favorites is the root of the stack and the only entry marked
        QCOMPARE(ui.rootTab(), QStringLiteral("favorites"));
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        // The type tabs come with the libraries: all six must be there before one is read by its place
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        for (int index = 0; index < 6; ++index)
            QTRY_COMPARE(ui.tabButtons().value(index)->property("checked").toBool(), index == 3);
        // The popup searches the server and leaves the page below as it is
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("ab"));
        QTRY_COMPARE(ui.controller.search()->term(), QStringLiteral("ab"));
        QCOMPARE(ui.controller.movies()->searchTerm(), QString());
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.item(QStringLiteral("favoritesPage")) != nullptr);
        QVERIFY(ui.closeSearchPopup());
        QTRY_COMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
    }

    void switchingUserOrServerClearsTheSnapshot()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        data->byLibrary[kMovies] = QJsonArray{
            favoriteJson(1, QStringLiteral("Movie"), QStringLiteral("Alice Movie"), 2001)};
        data->byLibrary[kSeries] = QJsonArray();
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        ui.controller.chooseUser(kAliceId);
        QVERIFY(ui.reach(ConnectionController::Authenticated, QStringLiteral("homePage")));
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->count(), 1);
        const auto firstName = [&] {
            return ui.controller.favorites()
                ->data(ui.controller.favorites()->index(0, 0), Kinefin::FavoritesModel::NameRole)
                .toString();
        };
        QCOMPARE(firstName(), QStringLiteral("Alice Movie"));
        // Another user of the server: nothing of Alice's is left, not even before the page scans
        ui.controller.switchUser();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ChoosingUser);
        QCOMPARE(ui.controller.favorites()->count(), 0);
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Idle);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPage")) == nullptr);
        data->byLibrary[kMovies] =
            QJsonArray{favoriteJson(2, QStringLiteral("Movie"), QStringLiteral("Bob Movie"), 2002)};
        ui.controller.chooseUser(kBobId);
        QVERIFY(ui.reach(ConnectionController::Authenticated, QStringLiteral("homePage")));
        QCOMPARE(ui.controller.favorites()->count(), 0);
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->count(), 1);
        QCOMPARE(firstName(), QStringLiteral("Bob Movie"));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 1);
        // Leaving the server drops the snapshot and its libraries
        ui.controller.cancel();
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPage")) == nullptr);
        QCOMPARE(ui.controller.favorites()->count(), 0);
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Idle);
        QCOMPARE(ui.controller.favorites()->libraryCount(), 0);
    }

    void aLostSessionEmptiesTheFavorites()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("favorites")));
        ui.server.denyViews = true;
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPage")) == nullptr);
        QCOMPARE(ui.controller.favorites()->count(), 0);
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Idle);
    }

    // More tiles than the grid builds ahead: after a scroll to the end the first tile is gone, and the keys land in the grid of a Show All page without jumping back to the top
    void theSectionPageKeysLandInViewAfterALongScroll()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        QJsonArray movies;
        for (int n = 1; n <= 200; ++n)
            movies.append(favoriteJson(n, QStringLiteral("Movie"),
                                       QStringLiteral("Movie %1").arg(n), 1960 + n));
        data->byLibrary[kMovies] = movies;
        data->byLibrary[kSeries] = QJsonArray();
        serveFavorites(ui, data);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QQuickItem *page = openFavoritesSection(ui, QStringLiteral("Movie"));
        QVERIFY(page);
        QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid"));
        QVERIFY(grid);
        QTRY_COMPARE(grid->property("count").toInt(), 200);
        QVERIFY(QMetaObject::invokeMethod(grid, "positionViewAtEnd"));
        const auto tileAt = [grid](int index) {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(grid, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(int, index));
            return item;
        };
        QTRY_VERIFY(tileAt(0) == nullptr);
        // The tiles of the end are built a frame later: the keys can only land on one that exists
        QTRY_VERIFY(tileAt(199) != nullptr);
        const qreal scrolled = grid->property("contentY").toReal();
        QVERIFY(QMetaObject::invokeMethod(page, "focusPrimary"));
        QTRY_VERIFY(grid->hasActiveFocus());
        // The current tile moved into view, so the next key starts there and the view stays where it was
        QVERIFY(grid->property("currentIndex").toInt() > 100);
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTest::qWait(300);
        QVERIFY(grid->property("currentIndex").toInt() > 100);
        QVERIFY(grid->property("contentY").toReal() > scrolled / 2);
    }

    void favoriteNamesAreShownAsPlainText()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        data->byLibrary[kMovies] = QJsonArray{
            favoriteJson(1, QStringLiteral("Movie"), kHostileName, 2020, {kHostileName})};
        data->byLibrary[kSeries] = QJsonArray();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 1);
        // The list counts its model at once and builds its cards a few per frame: the labels come a moment later
        int found = 0;
        QStringList problems;
        QTRY_VERIFY((problems = ui.notPlainText(kHostileName, &found), found > 0));
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
    }

    // One filter serves the Favorites page and its Show All pages: a row with nothing left goes, a row that still has more than its cards keeps Show All, and the page of a type lists the favorites that pass. The Show All pages edit it with a dialog of their own
    void theFavoritesFiltersHideEmptyRowsAndShowAllFollows()
    {
        Ui ui(m_home->path());
        serveFilterableFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        auto *favorites = ui.controller.favorites();
        QCOMPARE(favorites->count(), 33);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 2);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Episode")), 1);
        // The Favorites page has no Filters action of its own, and no chip shows yet
        QVERIFY(!ui.popup(QStringLiteral("favoritesFiltersAction")));
        QVERIFY(!shownItem(ui, QStringLiteral("filterChips")));
        // Drama, as a Show All page would set it
        QVariantMap drama = favorites->filters();
        drama.insert(QStringLiteral("genreIds"), QStringList{QStringLiteral("Drama")});
        favorites->setFilters(drama);
        QTRY_VERIFY(favorites->filtered());
        QCOMPARE(favorites->filters().value(QStringLiteral("genreIds")).toStringList(),
                 QStringList{QStringLiteral("Drama")});
        QCOMPARE(favorites->matchCount(), 27);
        // The Episodes row has nothing left and goes, the Shows row keeps the Drama series, the Movies row keeps its Show All for the 26 that pass
        QTRY_VERIFY(!favoritesRowShows(ui, QStringLiteral("Episode")));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 1);
        QVERIFY(favoritesRowShows(ui, QStringLiteral("Series")));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        // One chip, named by the genre
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterChip_0")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("filterChip_1")));
        QVERIFY(ui.showsText(QStringLiteral("Drama")));
        // Show All lists what passes, and has the chip and the action of its own
        QQuickItem *section = openFavoritesSection(ui, QStringLiteral("Movie"));
        QVERIFY(section);
        QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid"));
        QVERIFY(grid);
        QTRY_COMPARE(grid->property("count").toInt(), 26);
        const QQuickItem *sectionChip = nullptr;
        QTRY_VERIFY((sectionChip = Ui::itemIn(section, QStringLiteral("filterChip_0"))) != nullptr
                    && sectionChip->isVisible());
        QObject *sectionFilters = ui.popup(QStringLiteral("favoritesSectionFiltersAction"));
        QVERIFY(sectionFilters);
        QTRY_VERIFY(buttonOfAction(section, sectionFilters) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(sectionFilters, "trigger"));
        QObject *sectionDialog = ui.popup(QStringLiteral("favoritesSectionFilterDialog"));
        QVERIFY(sectionDialog);
        QTRY_VERIFY(sectionDialog->property("opened").toBool());
        // Drama off and Action on from this page: it lists the four that pass, and the filter is the same one
        QVERIFY(applyFilterValues(
            sectionDialog, {FilterValue{QStringLiteral("genreIds"), QStringLiteral("Drama")},
                            FilterValue{QStringLiteral("genreIds"), QStringLiteral("Action")}}));
        QTRY_COMPARE(favorites->filters().value(QStringLiteral("genreIds")).toStringList(),
                     QStringList{QStringLiteral("Action")});
        QTRY_COMPARE(grid->property("count").toInt(), 4);
        QCOMPARE(favorites->matchCount(), 4);
        QTRY_VERIFY(!sectionDialog->property("visible").toBool());
        // Back on the Favorites page the Movies row has the four, no Show All, and the rows of the shows are gone
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 4);
        QVERIFY(!favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QTRY_VERIFY(!favoritesRowShows(ui, QStringLiteral("Series")));
        QVERIFY(!favoritesRowShows(ui, QStringLiteral("Episode")));
        // Clear Filters on the chips brings every row back
        QVERIFY(ui.clickButton(QStringLiteral("Clear Filters")));
        QTRY_VERIFY(!favorites->filtered());
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 2);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Episode")), 1);
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("filterChips")));
    }

    // The rows are all hidden by the filters, which is no empty list: the page says so and Clear Filters undoes it, on the Favorites page and on a Show All page
    void aFavoritesFilterThatLeavesNothingOffersClearFilters()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        auto *favorites = ui.controller.favorites();
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        QVERIFY(!ui.item(QStringLiteral("favoritesNoMatch"))->isVisible());
        // None of the six favorites has a saved position
        QVariantMap resumable = favorites->filters();
        resumable.insert(QStringLiteral("resumable"), true);
        favorites->setFilters(resumable);
        QTRY_VERIFY(favorites->filtered());
        QCOMPARE(favorites->count(), 6);
        QCOMPARE(favorites->matchCount(), 0);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesNoMatch"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("No favorites match the filters")));
        QVERIFY(!ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        for (const char *type : {"Movie", "Series", "Season", "Episode", "BoxSet"})
            QTRY_VERIFY(!favoritesRowShows(ui, QString::fromLatin1(type)));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterChip_0")) != nullptr);
        // The placeholder has Clear Filters: the chip bar does not offer a second one meanwhile
        QVERIFY(!ui.item(QStringLiteral("clearFiltersButton"))->isVisible());
        QObject *action = ui.item(QStringLiteral("favoritesNoMatch"))
                              ->property("helpfulAction")
                              .value<QObject *>();
        QVERIFY(action && action->property("text").toString() == QStringLiteral("Clear Filters"));
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QTRY_VERIFY(!favorites->filtered());
        QTRY_VERIFY(!ui.item(QStringLiteral("favoritesNoMatch"))->isVisible());
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("filterChips")));
        // The Show All page of the movies says the same, and the placeholder of a list that is empty without any filter stays away
        QVERIFY(QMetaObject::invokeMethod(
            ui.engine.rootObjects().constFirst(), "openFavoritesSection",
            Q_ARG(QVariant, QStringLiteral("Movie")), Q_ARG(QVariant, QStringLiteral("Movies")),
            Q_ARG(QVariant, QVariant::fromValue(ui.item(QStringLiteral("favoritesPage"))))));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionGrid")) != nullptr
                    && ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt()
                           == 3);
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionNoMatch"))->isVisible());
        favorites->setFilters(QVariantMap{{QStringLiteral("resumable"), true}});
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionNoMatch"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt(), 0);
        QVERIFY(ui.showsText(QStringLiteral("No favorites match the filters")));
        QObject *sectionAction = ui.item(QStringLiteral("favoritesSectionNoMatch"))
                                     ->property("helpfulAction")
                                     .value<QObject *>();
        QVERIFY(sectionAction
                && sectionAction->property("text").toString() == QStringLiteral("Clear Filters"));
        QVERIFY(QMetaObject::invokeMethod(sectionAction, "trigger"));
        QTRY_VERIFY(!favorites->filtered());
        QTRY_COMPARE(ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt(), 3);
        QTRY_VERIFY(!ui.item(QStringLiteral("favoritesSectionNoMatch"))->isVisible());
    }

    // The dialog of the favorites offers what the snapshot can filter on, and only that: the status, the genres, the tags, the ratings and the years of what the scan read
    void theFavoritesFilterDialogOffersStatusGenresTagsRatingsAndYears()
    {
        Ui ui(m_home->path());
        const auto data = serveFavorites(ui);
        data->byLibrary[kMovies] = QJsonArray{
            withFilterData(favoriteJson(1, QStringLiteral("Movie"), QStringLiteral("Alpha"), 2020,
                                        {QStringLiteral("Action"), QStringLiteral("Drama")}),
                           {QStringLiteral("classic")}, QStringLiteral("PG-13"), true),
            withFilterData(favoriteJson(2, QStringLiteral("Movie"), QStringLiteral("Bravo"), 2019,
                                        {QStringLiteral("Drama")}),
                           {QStringLiteral("indie"), QStringLiteral("classic")},
                           QStringLiteral("R"), false, 3000000000),
            favoriteJson(3, QStringLiteral("Movie"), QStringLiteral("Charlie"), 2019)};
        data->byLibrary[kSeries] = QJsonArray{
            withFilterData(favoriteJson(4, QStringLiteral("Series"), QStringLiteral("Delta"), 2015,
                                        {QStringLiteral("Drama")}),
                           {}, QStringLiteral("TV-MA")),
            withFilterData(favoriteJson(5, QStringLiteral("Series"), QStringLiteral("Echo"), 2012,
                                        {QStringLiteral("Comedy")}),
                           {QStringLiteral("indie")}, QStringLiteral("TV-14")),
            favoriteJson(6, QStringLiteral("Episode"), QStringLiteral("Foxtrot"), 2015,
                         {QStringLiteral("Drama")})};
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        auto *favorites = ui.controller.favorites();
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
        // The values come from the snapshot with no request of their own
        QCOMPARE(favorites->filterOptions()->status(), Kinefin::FilterOptionsModel::Ready);
        QCOMPARE(favorites->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        // The dialog of the Favorites page is the component of the Show All pages on the same model (a user opens it from a Show All page; the page's own serves its chips)
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // None of the facets the snapshot has no data for, and no Favorites choice among the status ones
        QTRY_COMPARE(
            facetTitles(ui),
            (QStringList{QStringLiteral("Status"), QStringLiteral("Genres"), QStringLiteral("Tags"),
                         QStringLiteral("Ratings"), QStringLiteral("Years")}));
        QCOMPARE(facetKeys(ui), (QStringList{QStringLiteral("status"), QStringLiteral("genres"),
                                             QStringLiteral("tags"), QStringLiteral("ratings"),
                                             QStringLiteral("years")}));
        QCOMPARE(currentFacetOf(ui), QStringLiteral("status"));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_played_Played")) != nullptr);
        QVERIFY(shownItem(ui, QStringLiteral("filterOption_played_Unplayed")) != nullptr);
        QVERIFY(shownItem(ui, QStringLiteral("filterOption_resumable_true")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("filterOption_favorites_true")));
        // The values of each facet, each once
        const auto valuesOf = [&](const QString &facet) {
            QStringList values;
            if (showFacet(ui, facet)) {
                for (const QVariant &row : optionRowsOf(ui))
                    values << row.toMap().value(QStringLiteral("value")).toString();
            }
            return values;
        };
        QTRY_COMPARE(valuesOf(QStringLiteral("genres")),
                     (QStringList{QStringLiteral("Action"), QStringLiteral("Comedy"),
                                  QStringLiteral("Drama")}));
        QTRY_COMPARE(valuesOf(QStringLiteral("tags")),
                     (QStringList{QStringLiteral("classic"), QStringLiteral("indie")}));
        QStringList ratings;
        QTRY_VERIFY((ratings = valuesOf(QStringLiteral("ratings"))).size() == 4);
        ratings.sort();
        QCOMPARE(ratings, (QStringList{QStringLiteral("PG-13"), QStringLiteral("R"),
                                       QStringLiteral("TV-14"), QStringLiteral("TV-MA")}));
        // The newest year first
        QTRY_COMPARE(valuesOf(QStringLiteral("years")),
                     (QStringList{QStringLiteral("2020"), QStringLiteral("2019"),
                                  QStringLiteral("2015"), QStringLiteral("2012")}));
        // A genre the facet does not list is named by its id, which is its name here
        QVariant label;
        QVERIFY(QMetaObject::invokeMethod(dialog, "labelOf", Q_RETURN_ARG(QVariant, label),
                                          Q_ARG(QVariant, QStringLiteral("genreIds")),
                                          Q_ARG(QVariant, QStringLiteral("Unlisted"))));
        QCOMPARE(label.toString(), QStringLiteral("Unlisted"));
        // The choices of the facets combine: resumable and 2019 leave Bravo alone
        QVERIFY(applyFilterValues(dialog, {FilterValue{QStringLiteral("resumable"), true},
                                           FilterValue{QStringLiteral("years"), 2019}}));
        QTRY_COMPARE(favorites->matchCount(), 1);
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 1);
        QTRY_VERIFY(!favoritesRowShows(ui, QStringLiteral("Series")));
        QTRY_VERIFY(!favoritesRowShows(ui, QStringLiteral("Episode")));
    }

    // The genres, tags and ratings of the favorites are server text: the chips and the values of the dialog show them as plain text, and no object name carries them
    void favoritesFilterChipsAndValuesArePlainText()
    {
        Ui ui(m_home->path());
        const QString tag = QStringLiteral("<b>Noir</b> & <img src=\"http://evil.invalid/t.png\">");
        const QString rating = QStringLiteral("<i>R</i><img src=\"http://evil.invalid/r.png\">");
        const auto data = serveFavorites(ui);
        data->byLibrary[kMovies] = QJsonArray{withFilterData(
            favoriteJson(1, QStringLiteral("Movie"), QStringLiteral("Alpha"), 2020, {kHostileName}),
            {tag}, rating)};
        data->byLibrary[kSeries] = QJsonArray();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        auto *favorites = ui.controller.favorites();
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 1);
        const auto plainText = [&](const QString &text, int atLeast) {
            QTRY_VERIFY(ui.itemsWithText(text).size() >= atLeast);
            for (QQuickItem *label : ui.itemsWithText(text)) {
                QVERIFY2(label->inherits("QQuickText"), qPrintable(Ui::describe(label)));
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
            }
            for (const QQuickItem *row : ui.itemsStartingWith(QStringLiteral("filterOption_")))
                QVERIFY2(!row->objectName().contains(QLatin1Char('<')),
                         qPrintable(row->objectName()));
        };
        // The chips of the chosen values
        favorites->setFilters(
            QVariantMap{{QStringLiteral("genreIds"), QStringList{kHostileName}},
                        {QStringLiteral("tags"), QStringList{tag}},
                        {QStringLiteral("officialRatings"), QStringList{rating}}});
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterChip_2")) != nullptr);
        plainText(kHostileName, 1);
        plainText(tag, 1);
        plainText(rating, 1);
        // And the values of the dialog: a chip and a row each
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("genres")));
        plainText(kHostileName, 2);
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        plainText(tag, 2);
        QVERIFY(showFacet(ui, QStringLiteral("ratings")));
        plainText(rating, 2);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void theFavoritesPlaceholderForAScanThatDidNotRunShowsOnlyThen()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // A scan that is under way is kept Loading, then dropped: the page is left with no snapshot and no scan
        ui.server.holdListings = true;
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openFavorites"));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPage")) != nullptr);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Loading);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesLoading"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesNotLoaded"))->isVisible());
        ui.controller.favorites()->close();
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Idle);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesNotLoaded"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("Favorites could not be loaded")));
        QVERIFY(!ui.item(QStringLiteral("favoritesLoading"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesEmpty"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesNoLibraries"))->isVisible());
        // Retry scans again and the placeholder goes with the answer
        ui.server.holdListings = false;
        QObject *action = ui.item(QStringLiteral("favoritesNotLoaded"))
                              ->property("helpfulAction")
                              .value<QObject *>();
        QVERIFY(action && action->property("text").toString() == QStringLiteral("Retry"));
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QTRY_VERIFY(!ui.item(QStringLiteral("favoritesNotLoaded"))->isVisible());
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 3);
    }

    void theArrowKeysMoveInsideAndBetweenTheRows()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        // Tall enough for the three rows with the toolbar row above: a row scrolled out of the window is passed over by Up for the toolbar
        ui.window->resize(1000, 900);
        QTRY_COMPARE(ui.window->width(), 1000);
        QTRY_COMPARE(ui.window->height(), 900);
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QQuickItem *movies = nullptr;
        QQuickItem *series = nullptr;
        QQuickItem *episodes = nullptr;
        QTRY_VERIFY((movies = favoritesRowList(ui, QStringLiteral("Movie"))) != nullptr
                    && listBuilt(movies) && movies->hasActiveFocus());
        QTRY_VERIFY(listBuilt(series = favoritesRowList(ui, QStringLiteral("Series"))));
        QTRY_VERIFY(listBuilt(episodes = favoritesRowList(ui, QStringLiteral("Episode"))));
        QTRY_COMPARE(movies->property("currentIndex").toInt(), 0);
        // Left and Right walk the cards of a row
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_COMPARE(movies->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Left);
        QTRY_COMPARE(movies->property("currentIndex").toInt(), 0);
        // Down and Up go from a row to the next row that shows: the Seasons and Collections rows have no cards and are passed over
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(series->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(episodes->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(series->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(movies->hasActiveFocus());
    }

    void theFavoritesCardsKeepTheirKeys()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("favorites")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The list of the first row is the one tab stop of the row and the arrows walk its cards
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = favoritesRowList(ui, QStringLiteral("Movie"))) && listBuilt(list)
                    && list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Left);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        // Tab stops stay visible and inside the page in front or the shell
        const QList<QQuickItem *> visited = ui.tabCycle();
        QVERIFY(visited.size() >= 2);
        QStringList seen;
        for (QQuickItem *item : visited) {
            seen << Ui::describe(item);
            QVERIFY2(item->isVisible(), qPrintable(seen.join(QLatin1Char('\n'))));
            QVERIFY2(!ui.inAnotherPage(item), qPrintable(seen.join(QLatin1Char('\n'))));
        }
    }

    void theFavoritesRowsFollowTheTableAndShowOnlyWithItems()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            QJsonArray{favoriteJson(1, QStringLiteral("Movie"), QStringLiteral("Yankee"), 2001),
                       favoriteJson(2, QStringLiteral("Movie"), QStringLiteral("Zulu"), 2002)};
        data->byLibrary[kSeries] =
            QJsonArray{favoriteJson(3, QStringLiteral("Series"), QStringLiteral("Xray"), 2003),
                       favoriteJson(4, QStringLiteral("Season"), QStringLiteral("Whiskey"), 2004),
                       favoriteJson(5, QStringLiteral("Episode"), QStringLiteral("Victor"), 2005)};
        data->byLibrary[kCollections] =
            QJsonArray{favoriteJson(6, QStringLiteral("BoxSet"), QStringLiteral("Aardvark"), 2006)};
        serveFavorites(ui, data);
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                       {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")},
                       {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")}});
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openFavorites(ui));
        auto *favorites = ui.controller.favorites();
        QCOMPARE(favorites->count(), 6);
        // The snapshot is by name, so the collection comes first in it and last as a row
        QCOMPARE(
            favorites->data(favorites->index(0, 0), Kinefin::FavoritesModel::TypeRole).toString(),
            QStringLiteral("BoxSet"));
        const QStringList types{QStringLiteral("Movie"), QStringLiteral("Series"),
                                QStringLiteral("Season"), QStringLiteral("Episode"),
                                QStringLiteral("BoxSet")};
        const QStringList titles{QStringLiteral("Movies"), QStringLiteral("Shows"),
                                 QStringLiteral("Seasons"), QStringLiteral("Episodes"),
                                 QStringLiteral("Collections")};
        const QList<int> cards{2, 1, 1, 1, 1};
        qreal above = -1;
        for (int i = 0; i < types.size(); ++i) {
            QTRY_VERIFY2(favoritesRowShows(ui, types.at(i)), qPrintable(types.at(i)));
            QTRY_COMPARE(favoritesRowCards(ui, types.at(i)), cards.at(i));
            const QQuickItem *row = ui.item(QStringLiteral("favoritesRow_") + types.at(i));
            QCOMPARE(row->property("title").toString(), titles.at(i));
            QTRY_VERIFY2(sceneRect(row).top() > above, qPrintable(types.at(i)));
            above = sceneRect(row).top();
            QVERIFY(!favoritesSeeAllShows(ui, types.at(i)));
        }
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));

        // A type that has none leaves no row, and the first row left takes the keys
        data->byLibrary[kMovies] = QJsonArray();
        favorites->reload();
        QTRY_COMPARE(favorites->status(), Kinefin::FavoritesModel::Complete);
        QTRY_VERIFY(!favoritesRowShows(ui, QStringLiteral("Movie")));
        QVERIFY(favoritesRowShows(ui, QStringLiteral("Series")));
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Series")));
    }

    // The toolbar above the rows stays put while the rows scroll: Up from the second row goes to the first one, which comes back into view
    void upFromTheSecondFavoritesRowReachesTheFirstOneScrolledOutOfView()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 101, 6);
        data->byLibrary[kSeries] =
            QJsonArray{favoriteJson(3, QStringLiteral("Series"), QStringLiteral("Xray"), 2003),
                       favoriteJson(4, QStringLiteral("Season"), QStringLiteral("Whiskey"), 2004),
                       favoriteJson(5, QStringLiteral("Episode"), QStringLiteral("Victor"), 2005)};
        data->byLibrary[kCollections] =
            QJsonArray{favoriteJson(6, QStringLiteral("BoxSet"), QStringLiteral("Aardvark"), 2006)};
        serveFavorites(ui, data);
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                       {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")},
                       {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")}});
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openFavorites(ui));
        for (const QString &type : {QStringLiteral("Movie"), QStringLiteral("Series"),
                                    QStringLiteral("Season"), QStringLiteral("Episode")})
            QTRY_VERIFY2(favoritesRowShows(ui, type) && favoritesRowCards(ui, type) > 0,
                         qPrintable(type));
        QQuickItem *first = favoritesRowList(ui, QStringLiteral("Movie"));
        QQuickItem *second = favoritesRowList(ui, QStringLiteral("Series"));
        QVERIFY(first && second);
        // Scrolled until the first row is fully above the page's viewport
        QQuickItem *flickable = nullptr;
        for (QQuickItem *parent = second->parentItem(); parent && !flickable;
             parent = parent->parentItem()) {
            if (parent->inherits("QQuickFlickable") && !parent->inherits("QQuickItemView"))
                flickable = parent;
        }
        QVERIFY(flickable);
        const QRectF viewport = sceneRect(flickable);
        QVERIFY(flickable->property("contentHeight").toReal() > flickable->height());
        const qreal shift = sceneRect(first).bottom() - viewport.top() + 4;
        flickable->setProperty("contentY", flickable->property("contentY").toReal() + shift);
        QTRY_VERIFY(sceneRect(first).bottom() < viewport.top());
        QVERIFY(second->isVisible());
        QVERIFY(sceneRect(second).bottom() > viewport.top());
        QVERIFY(QMetaObject::invokeMethod(second, "forceActiveFocus"));
        QTRY_VERIFY(second->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY2(first->hasActiveFocus(),
                     qPrintable(Ui::describe(ui.window->activeFocusItem())));
        QTRY_VERIFY(sceneRect(first).bottom() > viewport.top());
    }

    void aFavoritesRowShowsAtMost24CardsAndShowAllOnlyAboveThat()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 1, 24);
        data->byLibrary[kSeries] =
            favoritesOfType(QStringLiteral("Series"), QStringLiteral("Show"), 101, 25);
        serveFavorites(ui, data);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->count(), 49);
        // Exactly 24 fit the row: no button
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QVERIFY(!favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        // 25 are cut to 24 and have the button, named as the Home rows name theirs
        QTRY_COMPARE(favoritesRowCards(ui, QStringLiteral("Series")), 24);
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Series")));
        QQuickItem *button = ui.item(QStringLiteral("favoritesSeeAll_Series"));
        QCOMPARE(button->property("text").toString(), QStringLiteral("Show All"));
        QCOMPARE(accessibleNameOf(button), QStringLiteral("Show All in Shows"));
        QVERIFY(!favoritesRowShows(ui, QStringLiteral("Episode")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void showAllOpensThePageOfItsTypeAndBackReturnsToTheFavoritesPage()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 1, 30);
        data->byLibrary[kSeries] =
            QJsonArray{favoriteJson(101, QStringLiteral("Series"), QStringLiteral("Delta"), 2015)};
        serveFavorites(ui, data);
        ui.server.itemsById.insert(
            favoriteId(1), QJsonDocument(cardItem(favoriteId(1))).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QVERIFY(!favoritesSeeAllShows(ui, QStringLiteral("Series")));
        QQuickItem *row = nullptr;
        QTRY_VERIFY(listBuilt(row = favoritesRowList(ui, QStringLiteral("Movie"))));
        QTRY_VERIFY(row->hasActiveFocus());
        const int scans = ui.server.itemsRoutes.size();

        // The page of the type lists all 30 above the Favorites page, which stays under it
        QQuickItem *section = openFavoritesSection(ui, QStringLiteral("Movie"));
        QVERIFY(section);
        QCOMPARE(ui.currentDetails(), section);
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(section->property("title").toString(), QStringLiteral("Movies"));
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        QCOMPARE(ui.rootTab(), QStringLiteral("favorites"));
        QVERIFY(ui.item(QStringLiteral("favoritesPage")) != nullptr);
        QTRY_COMPARE(ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt(),
                     30);
        // It reads the snapshot: no request, and the scan is held by two pages now
        QCOMPARE(ui.server.itemsRoutes.size(), scans);
        QCOMPARE(ui.window->property("favoritesPages").toInt(), 2);
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionLoading"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesSectionGrid")));
        QStringList problems;
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));

        // A card opens its item, and Back comes back to the grid
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QCOMPARE(ui.stackDepth(), 3);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesSectionPage"));
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesSectionGrid")));

        // Back leaves the Favorites page as it was: its row, its focus, the one scan
        const int scansBeforeBack = ui.server.itemsRoutes.size();
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionPage")) == nullptr);
        QTRY_COMPARE(ui.window->property("favoritesPages").toInt(), 1);
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QCOMPARE(ui.server.itemsRoutes.size(), scansBeforeBack);
        QCOMPARE(favoritesRowCards(ui, QStringLiteral("Movie")), 24);
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesRowList_Movie")));

        // The Favorites tab on the page of a type goes back to the Favorites page the same way
        QVERIFY(openFavoritesSection(ui, QStringLiteral("Movie")));
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.window->property("favoritesPages").toInt(), 1);
        QCOMPARE(ui.server.itemsRoutes.size(), scansBeforeBack);
    }

    void theSectionPageKeepsTheScanRefreshesWithCtrlRAndGoesWithItsTab()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 1, 30);
        data->byLibrary[kSeries] = QJsonArray();
        serveFavorites(ui, data);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(favoritesSeeAllShows(ui, QStringLiteral("Movie")));
        QVERIFY(openFavoritesSection(ui, QStringLiteral("Movie")));
        QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid"));
        QTRY_COMPARE(grid->property("count").toInt(), 30);

        // Ctrl+R scans again: the grid empties while it runs and fills with the new snapshot, and the keys come back to it
        ui.server.holdListings = true;
        const int scans = ui.server.itemsRoutes.size();
        QTest::keyClick(ui.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_VERIFY(ui.server.itemsRoutes.size() > scans);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Loading);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionLoading"))->isVisible());
        QCOMPARE(grid->property("count").toInt(), 0);
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesSectionPage"));
        QCOMPARE(ui.window->property("favoritesPages").toInt(), 2);
        // A new scan replaces the held one, whose reply never comes, and fills the grid
        ui.server.holdListings = false;
        ui.controller.favorites()->reload();
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QTRY_COMPARE(grid->property("count").toInt(), 30);
        QTRY_VERIFY(!ui.item(QStringLiteral("favoritesSectionLoading"))->isVisible());
        QTRY_VERIFY(itemHasFocus(ui, QStringLiteral("favoritesSectionGrid")));

        // Another tab takes both pages, and the scan goes with the last of them
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionPage")) == nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesPage")) == nullptr);
        QTRY_COMPARE(ui.window->property("favoritesPages").toInt(), 0);
    }

    void theSectionPageShowsThePartialBannerAndSaysSoWhenItsTypeIsGone()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 1, 30);
        data->byLibrary[kSeries] = QJsonArray();
        data->failing[kSeries] = 500;
        serveFavorites(ui, data);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QCOMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::PartialError);
        QVERIFY(openFavoritesSection(ui, QStringLiteral("Movie")));
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionPartialBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionCappedBanner"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());

        // Ctrl+R finds no movie any more: the page stays and says so, with no banner left
        data->failing.clear();
        data->byLibrary[kMovies] = QJsonArray();
        QTest::keyClick(ui.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QTRY_VERIFY(ui.item(QStringLiteral("favoritesSectionEmpty"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("favoritesSectionPartialBanner"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("favoritesSectionGrid"))->property("count").toInt(), 0);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesSectionPage"));
        QCOMPARE(ui.stackDepth(), 2);
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiFavorites>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_favorites.moc"
