// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of keyboard, gamepad and focus navigation, and of the invariants that hold on every page and window width
#include "UiHarness.h"

#include <QQmlComponent>

#include <memory>

class TestUiNavigation : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void theTabOrderFollowsTheLayoutOfThePage()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 20;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("collections")) != nullptr);
        settleToolbar(ui);
        // The header comes first: the tabs, the search box, the queue and the menu button, which sits at the right end
        QQuickItem *firstTab = ui.tabButtons().value(0);
        QVERIFY(firstTab);
        firstTab->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(firstTab->hasActiveFocus());
        const QList<QQuickItem *> visited = ui.tabCycle();
        const auto indexOfItem = [&](const QString &name) {
            const QQuickItem *target = ui.item(name);
            for (qsizetype i = 0; i < visited.size(); ++i) {
                if (visited.at(i) == target || (target && target->isAncestorOf(visited.at(i))))
                    return i;
            }
            return qsizetype(-1);
        };
        // After the tabs of the shell: the toolbar, the grid. Kirigami stacks the buttons of an ActionToolBar last to first, and the Tab chain follows the stacking, so the order inside the toolbar is not asserted: its buttons (the sub-tab entries and the list actions) are one block of stops
        const auto indexOfButton = [&](const QString &actionName) {
            const QQuickItem *button = toolbarButton(ui, actionName);
            return button ? visited.indexOf(button) : qsizetype(-1);
        };
        const QQuickItem *toolbar = ui.item(QStringLiteral("libraryToolbar"));
        QVERIFY(toolbar);
        qsizetype first = visited.size();
        qsizetype last = -1;
        qsizetype inToolbar = 0;
        for (qsizetype i = 0; i < visited.size(); ++i) {
            if (!toolbar->isAncestorOf(visited.at(i)))
                continue;
            first = qMin(first, i);
            last = qMax(last, i);
            ++inToolbar;
        }
        QVERIFY(inToolbar >= 3);
        QCOMPARE(last - first + 1, inToolbar);
        QVERIFY(first > 3);
        for (const QString &name :
             {QStringLiteral("subtab_favorites"), QStringLiteral("subtab_collections"),
              QStringLiteral("filtersAction")}) {
            const qsizetype at = indexOfButton(name);
            QVERIFY2(at >= first && at <= last, qPrintable(name));
        }
        const qsizetype gridAt = indexOfItem(QStringLiteral("libraryGrid"));
        QVERIFY(gridAt > last);
        for (QQuickItem *item : visited) {
            QVERIFY2(item->isVisible(), qPrintable(Ui::describe(item)));
            QVERIFY2(ui.insideWindow(item), qPrintable(Ui::describe(item)));
        }
    }

    void theUiIsQuietWhenNothingChanges_data()
    {
        QTest::addColumn<QString>("state");
        for (const QString &state :
             {QStringLiteral("home"), QStringLiteral("library"), QStringLiteral("tvTab"),
              QStringLiteral("favorites"), QStringLiteral("favoritesSection"),
              QStringLiteral("queue"), QStringLiteral("details"), QStringLiteral("settings"),
              QStringLiteral("preferences"), QStringLiteral("servers"), QStringLiteral("login")})
            QTest::newRow(qPrintable(state)) << state;
    }

    // The offscreen platform has no vsync: a scene that animates or asks for an update all the time swaps frames back to back (an endless animation of a root item measured 36 frames in 600 ms), one that is idle swaps none; a few are allowed for a fade that ends late
    void theUiIsQuietWhenNothingChanges()
    {
        QFETCH(QString, state);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY2(buildState(ui, state), qPrintable(state));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_VERIFY(!ui.tabSwitching());
        if (ui.item(QStringLiteral("libraryToolbar")))
            settleToolbar(ui);
        ui.settle();
        const auto framesIn = [&ui](int ms) {
            int count = 0;
            const QMetaObject::Connection counter = QObject::connect(
                ui.window, &QQuickWindow::frameSwapped, ui.window, [&count] { ++count; });
            QTest::qWait(ms);
            QObject::disconnect(counter);
            return count;
        };
        // A page still settling (its images decode a frame at a time) is not what is measured: wait for a quiet moment, which an endless animation never gets
        QElapsedTimer waited;
        waited.start();
        while (framesIn(300) > 0 && waited.elapsed() < scaled(8000)) {
        }
        const int frames = framesIn(600);
        QVERIFY2(frames <= 3,
                 qPrintable(QStringLiteral("%1: %2 frames in 600 ms").arg(state).arg(frames)));
    }

    void everyControlIsInsideTheWindow_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<int>("width");
        const QStringList states{QStringLiteral("servers"),    QStringLiteral("login"),
                                 QStringLiteral("home"),       QStringLiteral("homeFailedRow"),
                                 QStringLiteral("library"),    QStringLiteral("libraryFailed"),
                                 QStringLiteral("details"),    QStringLiteral("detailsMissing"),
                                 QStringLiteral("search"),     QStringLiteral("rails"),
                                 QStringLiteral("settings"),   QStringLiteral("settingsSection"),
                                 QStringLiteral("about"),      QStringLiteral("queue"),
                                 QStringLiteral("queueEmpty"), QStringLiteral("resume"),
                                 QStringLiteral("picker")};
        for (const QString &state : states)
            QTest::addRow("%s@1000", qPrintable(state)) << state << 1000;
        for (const QString &state : {QStringLiteral("moviesTwoLibraries"), QStringLiteral("tvTab")})
            QTest::addRow("%s@1000", qPrintable(state)) << state << 1000;
        for (const QString &state :
             {QStringLiteral("home"), QStringLiteral("library"), QStringLiteral("details"),
              QStringLiteral("settings"), QStringLiteral("queue"), QStringLiteral("resume"),
              QStringLiteral("moviesTwoLibraries"), QStringLiteral("tvTab"),
              QStringLiteral("picker")}) {
            QTest::addRow("%s@560", qPrintable(state)) << state << 560;
            QTest::addRow("%s@440", qPrintable(state)) << state << 440;
            QTest::addRow("%s@1600", qPrintable(state)) << state << 1600;
        }
        for (const int width : {440, 560, 1000, 1600})
            QTest::addRow("preferences@%d", width) << QStringLiteral("preferences") << width;
        for (const int width : {560, 1000, 1600})
            QTest::addRow("browse@%d", width) << QStringLiteral("browse") << width;
        for (const int width : {560, 1000, 1600})
            QTest::addRow("favorites@%d", width) << QStringLiteral("favorites") << width;
        for (const int width : {560, 1000, 1600})
            QTest::addRow("favoritesSection@%d", width)
                << QStringLiteral("favoritesSection") << width;
    }

    void everyControlIsInsideTheWindow()
    {
        QFETCH(QString, state);
        QFETCH(int, width);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(width));
        QVERIFY2(buildState(ui, state), qPrintable(state));
        // The page slides in: the layout is judged once it holds still
        QStringList problems;
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
    }

    void tabReachesOnlyTheCurrentPageAndTheShell()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        const QList<QQuickItem *> visited = ui.tabCycle();
        QVERIFY(visited.size() >= 2);
        for (QQuickItem *item : visited) {
            QVERIFY2(item->isVisible(), qPrintable(Ui::describe(item)));
            QVERIFY2(!ui.inAnotherPage(item), qPrintable(Ui::describe(item)));
            QVERIFY2(ui.insideWindow(item), qPrintable(Ui::describe(item)));
        }
        // The toolbar actions and a tile of the grid are stops
        bool grid = false;
        for (QQuickItem *item : visited)
            grid = grid || item->objectName().startsWith(QStringLiteral("mediaCard_"));
        QStringList seen;
        for (const QQuickItem *item : visited)
            seen << Ui::describe(item);
        QVERIFY2(grid, qPrintable(seen.join(QLatin1Char('\n'))));
    }

    void tabWalksTheRailBeforeThePage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QQuickItem *search = ui.item(QStringLiteral("sidebarSearch"));
        QVERIFY(search);
        // The order inside the rail: Search, the eight sections, then the foot from the queue to the user (Home has no Back button); SyncPlay is there once the server offers it
        QTRY_VERIFY(ui.syncPlay.available());
        QList<QQuickItem *> foot;
        for (const char *name : {"queueButton", "remoteSessionsButton", "syncPlayButton",
                                 "sidebarMenuButton", "sidebarUserButton"}) {
            QQuickItem *entry = ui.item(QLatin1String(name));
            QVERIFY2(entry, name);
            if (entry->isVisible())
                foot.append(entry);
        }
        QVERIFY(foot.size() >= 4);
        const QList<QQuickItem *> tabs = ui.tabButtons();
        QCOMPARE(tabs.size(), 6);
        search->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(search->hasActiveFocus());
        for (const QQuickItem *tab : tabs + foot) {
            QTest::keyClick(ui.window, Qt::Key_Tab);
            QTRY_VERIFY2(tab->hasActiveFocus(), qPrintable(Ui::describe(tab)));
        }
        // Behind the user the page content begins
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QQuickItem *next = ui.window->activeFocusItem();
        QVERIFY(next && !tabs.contains(next) && !foot.contains(next) && next != search);
        QVERIFY(ui.currentDetails()->isAncestorOf(next));
    }

    void everyPageKeepsItsWidthRules_data()
    {
        QTest::addColumn<QString>("state");
        for (const QString &state :
             {QStringLiteral("home"), QStringLiteral("library"), QStringLiteral("details"),
              QStringLiteral("favorites"), QStringLiteral("favoritesSection"),
              QStringLiteral("preferences"), QStringLiteral("servers"), QStringLiteral("login"),
              QStringLiteral("settings")})
            QTest::addRow("%s", qPrintable(state)) << state;
    }

    void everyPageKeepsItsWidthRules()
    {
        QFETCH(QString, state);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY2(buildState(ui, state), qPrintable(state));
        // One page built once and walked through the widths; Home, Servers and Sign In are judged for their layout only
        for (const int width : {440, 560, 800, 1000, 1600, 2560}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QStringList problems;
            QTRY_VERIFY2(
                (problems = pageWidthProblems(ui, state, width)).isEmpty(),
                qPrintable(
                    QStringLiteral("%1 px: %2").arg(width).arg(problems.join(QLatin1Char('\n')))));
        }
    }

    void theGridTakesTheKeysWhenTheLibraryOpens()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid"))->hasActiveFocus());
    }

    void backReturnsTheFocusToTheOpenedTile()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QQuickItem *tile = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : allItems(grid)) {
                if (candidate->objectName().startsWith(QStringLiteral("mediaCard_"))
                    && candidate->property("index").toInt() == 3 && candidate->isVisible()) {
                    tile = candidate;
                    return true;
                }
            }
            return false;
        }());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        ui.clickCenter(tile);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QTRY_VERIFY(grid->hasActiveFocus());
        QCOMPARE(grid->property("currentIndex").toInt(), 3);
    }

    void backReturnsTheFocusToTheHomeRow()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_VERIFY(row->isVisible() && row->property("count").toInt() > 0);
        QTRY_VERIFY(listBuilt(row));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(row, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(row->hasActiveFocus());
        // The key is pressed again until the row has a current card to open
        QTRY_VERIFY([&] {
            if (ui.currentDetails()->objectName() == QStringLiteral("homePage"))
                QTest::keyClick(ui.window, Qt::Key_Return);
            return ui.currentDetails()->objectName() == QStringLiteral("itemDetailsPage");
        }());
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(row->hasActiveFocus());
    }

    void aPadArrowLeavesTheScrollViewForTheFirstBlock()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Rows load asynchronously: the first arrow comes once the blocks are there
        QTRY_VERIFY(ui.item(QStringLiteral("homeRowList_0")));
        QQuickItem *focus = ui.window->activeFocusItem();
        QVERIFY(focus);
        QVERIFY2(focus->inherits("QQuickScrollView"), focus->metaObject()->className());
        // The socket and the pad share the dispatcher: a Down on the page's scroll view moves into the content
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const auto focusedRow = [&ui]() -> QString {
            for (QQuickItem *item = ui.window->activeFocusItem(); item; item = item->parentItem()) {
                if (item->objectName().startsWith(QLatin1String("homeRowList_")))
                    return item->objectName();
            }
            return {};
        };
        // Where the focus went instead, for a failure on a slow runner
        const auto focusPath = [&ui] {
            QStringList path;
            for (QQuickItem *item = ui.window->activeFocusItem(); item && path.size() < 4;
                 item = item->parentItem()) {
                const QRectF rect =
                    item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
                path << QStringLiteral("%1 at %2,%3")
                            .arg(Ui::describe(item))
                            .arg(rect.x())
                            .arg(rect.y());
            }
            return path.join(QLatin1String(" < "));
        };
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        // The first block is the library tiles, which come above the rows
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && ui.window->activeFocusItem()->objectName().startsWith(
                        QLatin1String("libraryCard_")));
        QQuickItem *builtList = ui.item(QStringLiteral("homeRowList_0"));
        QVERIFY(builtList);
        QTRY_VERIFY([&] {
            for (int at = 0; at < qMin(2, builtList->property("count").toInt()); ++at) {
                QQuickItem *card = nullptr;
                if (!QMetaObject::invokeMethod(builtList, "itemAtIndex",
                                               Q_RETURN_ARG(QQuickItem *, card), Q_ARG(int, at))
                    || !card)
                    return false;
            }
            return builtList->property("count").toInt() > 0;
        }());
        // Down from a tile enters the rows below: a card of the row takes the focus
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY2(!focusedRow().isEmpty(), qPrintable(focusPath()));
        const QString firstRow = focusedRow();
        // Inside a row the list keeps the arrows: Right moves its current card, the focus stays in the row
        QQuickItem *list = ui.item(firstRow);
        QVERIFY(list);
        if (list->property("count").toInt() > 1) {
            QCOMPARE(list->property("currentIndex").toInt(), 0);
            QVERIFY(input.dispatchKeycode(QStringLiteral("right")));
            QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
            QCOMPARE(focusedRow(), firstRow);
            QVERIFY(input.dispatchKeycode(QStringLiteral("left")));
            QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
            QCOMPARE(focusedRow(), firstRow);
        }
        // Up from the first row goes back to the tiles above it
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QTRY_VERIFY2(ui.window->activeFocusItem()
                         && ui.window->activeFocusItem()->objectName().startsWith(
                             QLatin1String("libraryCard_")),
                     qPrintable(firstRow + QLatin1String(": ") + focusPath()));
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_COMPARE(focusedRow(), firstRow);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(!focusedRow().isEmpty() && focusedRow() != firstRow);
    }

    void downKeepsTheFocusedRowInView()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        // A low window: the rows do not all fit, so the page has to scroll
        const int low = ui.window->minimumHeight();
        QVERIFY(low > 0 && low < 640);
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The rows with cards, top to bottom
        const auto rows = [&ui] {
            QList<QQuickItem *> found;
            for (QQuickItem *row : ui.itemsStartingWith(QStringLiteral("homeRowList_"))) {
                if (row->isVisible() && row->property("count").toInt() > 0)
                    found.append(row);
            }
            std::sort(found.begin(), found.end(), [](const QQuickItem *a, const QQuickItem *b) {
                return a->mapToScene(QPointF(0, 0)).y() < b->mapToScene(QPointF(0, 0)).y();
            });
            return found;
        };
        QTRY_VERIFY(rows().size() >= 2);
        // Rows still loading would change the list under the walk: it counts once it holds still
        qsizetype seen = -1;
        QTRY_VERIFY([&] {
            const qsizetype now = rows().size();
            const bool still = now == seen;
            seen = now;
            QTest::qWait(300);
            return still;
        }());
        const QList<QQuickItem *> lists = rows();
        QVERIFY(QMetaObject::invokeMethod(lists.constFirst(), "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(lists.constFirst()->hasActiveFocus());
        for (qsizetype row = 1; row < lists.size(); ++row) {
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_VERIFY2(lists.at(row)->hasActiveFocus(), qPrintable(QString::number(row)));
            // The row is whole inside the window once the page has scrolled to it
            QTRY_VERIFY2(
                [&] {
                    const QRectF rect = lists.at(row)->mapRectToScene(
                        QRectF(0, 0, lists.at(row)->width(), lists.at(row)->height()));
                    return rect.top() >= 0 && rect.bottom() <= ui.window->height() + 1;
                }(),
                qPrintable(QString::number(row)));
        }
        // The page scrolled to reach the last row
        QVERIFY(ui.item(QStringLiteral("homePage"))
                    ->property("flickable")
                    .value<QQuickItem *>()
                    ->property("contentY")
                    .toReal()
                > 0);
        // Up goes back, and Down from the last row stays where it is: the library tiles are above the rows
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(lists.at(lists.size() - 2)->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY2(lists.constLast()->hasActiveFocus(),
                     qPrintable(ui.window->activeFocusItem()
                                    ? Ui::describe(ui.window->activeFocusItem())
                                    : QStringLiteral("no focus")));
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::qWait(200);
        QVERIFY(lists.constLast()->hasActiveFocus());
    }

    // A season page has the episodes list as its flickable and the whole page as the list's header: a pad's Down on a header control used to move the list's current row and leave the focus where it was
    void aPadArrowInTheSeasonHeaderMovesTheFocusNotTheEpisodeRow()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 12;
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("episodesList"))) != nullptr);
        QTRY_VERIFY(list->property("count").toInt() > 1);
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QQuickItem *control = nullptr;
        for (const char *name :
             {"detailsPlay", "detailsPlayNarrow", "seriesLink", "seasonLink", "overviewToggle"}) {
            QQuickItem *candidate = Ui::itemIn(page, QString::fromLatin1(name));
            if (candidate && candidate->isVisible() && candidate->isEnabled()
                && candidate->activeFocusOnTab()) {
                control = candidate;
                break;
            }
        }
        QVERIFY(control);
        control->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(control->hasActiveFocus());
        // The list has no current row until the pad enters it: it takes the first one, no further
        const int row = qMax(list->property("currentIndex").toInt(), 0);
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QCOMPARE(list->property("currentIndex").toInt(), row);
        QVERIFY(ui.window->activeFocusItem() != control);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        if (list->hasActiveFocus()) {
            // The presses reached the rows, on the row the list had: there the arrows are the list's own
            QCOMPARE(list->property("currentIndex").toInt(),
                     qMin(row + 1, list->property("count").toInt() - 1));
        } else {
            // Still in the header: the second press does not move the rows either
            QCOMPARE(list->property("currentIndex").toInt(), row);
        }
    }

    // The Settings combo boxes apply a value at once: a pad's Down on a closed one used to step it
    void aPadDownPassesAClosedSettingsComboBox()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settingsSection")));
        QQuickItem *view = ui.item(QStringLiteral("settingsContentView"));
        QVERIFY(view);
        // The page slides in disabled and unsized: its controls take the focus once it settled
        QTRY_VERIFY(view->isEnabled() && view->width() > 0);
        QQuickItem *combo = nullptr;
        for (QQuickItem *candidate : allItems(view)) {
            if (candidate->inherits("QQuickComboBox") && candidate->isVisible()
                && (!combo
                    || candidate->mapToScene(QPointF(0, 0)).y()
                           < combo->mapToScene(QPointF(0, 0)).y()))
                combo = candidate;
        }
        QVERIFY(combo);
        const QVariant device =
            ui.settings.value(QStringLiteral("audio"), QStringLiteral("devicetype"));
        const QVariant channels =
            ui.settings.value(QStringLiteral("audio"), QStringLiteral("channels"));
        const int index = combo->property("currentIndex").toInt();
        combo->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(combo->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QVERIFY(ui.window->activeFocusItem() != combo);
        QCOMPARE(combo->property("currentIndex").toInt(), index);
        QCOMPARE(ui.settings.value(QStringLiteral("audio"), QStringLiteral("devicetype")), device);
        QCOMPARE(ui.settings.value(QStringLiteral("audio"), QStringLiteral("channels")), channels);
    }

    void padReachesEveryHomeControl()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        // Enough Continue Watching cards for the last one to sit under the row's Show All
        ui.server.generatedResumeTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_VERIFY(ui.item(QStringLiteral("homeRowList_0")) != nullptr);
        QTRY_VERIFY(listBuilt(ui.item(QStringLiteral("homeRowList_0"))));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        const QStringList names = namesOf(reached);
        const auto reaches = [&](const QString &name) { return names.contains(name); };
        QVERIFY2(std::any_of(names.cbegin(), names.cend(),
                             [](const QString &name) {
                                 return name.startsWith(QLatin1String("libraryCard_"));
                             }),
                 qPrintable(names.join(QLatin1Char(' '))));
        QVERIFY2(reaches(QStringLiteral("homeRowList_0")),
                 qPrintable(names.join(QLatin1Char(' '))));
        QVERIFY2(reaches(QStringLiteral("homeRowSeeAll_0")),
                 qPrintable(names.join(QLatin1Char(' '))));
        // The rail's entries, beside the page
        QVERIFY2(
            std::any_of(reached.cbegin(), reached.cend(),
                        [&ui](const QQuickItem *item) { return ui.sidebar()->isAncestorOf(item); }),
            qPrintable(names.join(QLatin1Char(' '))));
    }

    void upUnderSeeAllReachesSeeAll()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.generatedResumeTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_VERIFY(listBuilt(list));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QQuickItem *seeAll = ui.item(QStringLiteral("homeRowSeeAll_0"));
        QVERIFY(seeAll && seeAll->isVisible());
        // The card under the middle of the button becomes the row's current card; the middle may fall in the gap between two cards, and under load the cards at the edge come a little later
        const auto cardUnderSeeAll = [list, seeAll] {
            const QPointF middle =
                list->mapFromScene(seeAll->mapToScene(QPointF(seeAll->width() / 2, 0)));
            for (const double aside : {0.0, -8.0, 8.0, -16.0, 16.0, -32.0, 32.0}) {
                int index = -1;
                QMetaObject::invokeMethod(
                    list, "indexAt", Q_RETURN_ARG(int, index),
                    Q_ARG(double, list->property("contentX").toDouble() + middle.x() + aside),
                    Q_ARG(double, 10.0));
                if (index >= 0)
                    return index;
            }
            return -1;
        };
        int under = -1;
        QTRY_VERIFY((under = cardUnderSeeAll()) >= 0);
        QVERIFY(list->setProperty("currentIndex", under));
        QVERIFY(QMetaObject::invokeMethod(list, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(list->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QCOMPARE(ui.window->activeFocusItem(), seeAll);
        // And Down returns to the row: the focus sits on its current card, inside the list
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QVERIFY(list->hasActiveFocus());
        QCOMPARE(list->property("currentIndex").toInt(), under);
    }

    void rightFromARailEntryEntersThePageAndDownStaysInTheRail()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *home = ui.item(QStringLiteral("homePage"));
        QVERIFY(home);
        const QList<QQuickItem *> tabs = ui.tabButtons();
        QVERIFY(tabs.size() > 1);
        tabs.constFirst()->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(tabs.constFirst()->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        // Up and Down walk the list of entries
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(tabs.at(1)->hasActiveFocus());
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QTRY_VERIFY(tabs.constFirst()->hasActiveFocus());
        // The page lies to the right of the rail: that is the way into it
        QVERIFY(input.dispatchKeycode(QStringLiteral("right")));
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && home->isAncestorOf(ui.window->activeFocusItem()));
    }

    void enteringALibrarySelectsNothing()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        // The first card is current for Return but not highlighted until the user moves
        const auto firstCard = [&]() -> QQuickItem * {
            for (QQuickItem *card : allItems(grid)) {
                if (card->objectName().startsWith(QStringLiteral("mediaCard_"))
                    && card->isVisible())
                    return card;
            }
            return nullptr;
        };
        QQuickItem *first = nullptr;
        QTRY_VERIFY((first = firstCard()) != nullptr);
        QVERIFY(!first->property("highlighted").toBool());
        QVERIFY(!first->property("focusVisible").toBool());
        const auto anyHighlighted = [&] {
            for (QQuickItem *card : allItems(grid)) {
                if (card->objectName().startsWith(QStringLiteral("mediaCard_")) && card->isVisible()
                    && card->property("highlighted").toBool())
                    return true;
            }
            return false;
        };
        QVERIFY(!anyHighlighted());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(anyHighlighted());
        QTRY_VERIFY(first->property("focusVisible").toBool());
    }

    void theCurrentHomeCardShowsTheFocusRingAfterKeyboardEntry()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.listingRawBody.insert(
            QStringLiteral("NextUp"),
            envelope(QJsonArray{fixtureObject(QStringLiteral("movie_item"))}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = list->property("currentItem").value<QQuickItem *>()) != nullptr);
        // The cards take no focus of their own: the row drives the current one
        list->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(list->hasActiveFocus());
        QTRY_VERIFY(card->property("highlighted").toBool());
        // The ring waits for the user's first key
        QVERIFY(!cardRingShown(card));
        QTest::keyClick(ui.window, Qt::Key_F24);
        QTRY_VERIFY(cardRingShown(card));
        // The card with the ring grows with it, inside its row (the first card grows away from the row's start)
        QTRY_VERIFY(cardRaised(card));
        QVERIFY(cardInsideItsClip(card));
        // Focus elsewhere: the ring goes, and the card is back to its size
        QVERIFY(focusOutsideThePage(ui));
        QTRY_VERIFY(!list->hasActiveFocus());
        QTRY_VERIFY(!cardRingShown(card));
        QTRY_VERIFY(cardAtRest(card));
    }

    // In a library grid the current card grows with the focus ring and stays inside the grid, at its edges as well; the arrows move the growth to the next card, and the cards keep their places
    void theFocusedLibraryCardGrowsInsideTheGrid()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        const auto currentCard = [&]() -> QQuickItem * {
            return grid->property("currentItem").value<QQuickItem *>();
        };
        QQuickItem *first = nullptr;
        QTRY_VERIFY((first = currentCard()) != nullptr);
        // The pointer away from the cards (in the page bar): no ring yet, no growth
        QTest::mouseMove(ui.window, QPoint(ui.window->width() - 2, 2));
        QTRY_VERIFY(!first->property("hovered").toBool());
        QTRY_VERIFY(cardAtRest(first));
        QTest::keyClick(ui.window, Qt::Key_Right);
        QQuickItem *second = nullptr;
        QTRY_VERIFY((second = currentCard()) != nullptr && second != first);
        QTRY_VERIFY(cardRingShown(second));
        QTRY_VERIFY(cardRaised(second));
        QVERIFY(cardInsideItsClip(second));
        QVERIFY(cardAtRest(first));
        const QPointF firstPlace = first->position();
        // Back to the first card, at the grid's top-left corner: it grows and stays inside
        QTest::keyClick(ui.window, Qt::Key_Left);
        QTRY_COMPARE(currentCard(), first);
        QTRY_VERIFY(cardRaised(first));
        QVERIFY(cardInsideItsClip(first));
        QTRY_VERIFY(cardAtRest(second));
        QCOMPARE(first->position(), firstPlace);
        // The last card of the first row, at the grid's right edge
        const int columns = grid->property("columns").toInt();
        QVERIFY(columns > 1);
        for (int i = 1; i < columns; ++i)
            QTest::keyClick(ui.window, Qt::Key_Right);
        QQuickItem *edge = nullptr;
        QTRY_VERIFY((edge = currentCard()) != nullptr
                    && edge->property("index").toInt() == columns - 1);
        QTRY_VERIFY(cardRaised(edge));
        QVERIFY(cardInsideItsClip(edge));
    }

    void libraryTilesShowTheFocusRing()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("libraryCard_") + kMovies)) != nullptr);
        QVERIFY(!cardRingShown(tile));
        tile->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(tile->hasActiveFocus());
        QVERIFY(!cardRingShown(tile));
        QTest::keyClick(ui.window, Qt::Key_F24);
        QTRY_VERIFY(cardRingShown(tile));
        // A pad's Right moves to the next tile, and the ring goes with the focus
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("right")));
        QQuickItem *next = nullptr;
        QTRY_VERIFY((next = ui.window->activeFocusItem()) != nullptr && next != tile);
        QVERIFY(next->objectName().startsWith(QStringLiteral("libraryCard_")));
        QTRY_VERIFY(cardRingShown(next));
        QTRY_VERIFY(!cardRingShown(tile));
    }

    void tabbingBackIntoTheLibraryGridShowsTheCurrentCard()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        const auto currentCard = [&]() -> QQuickItem * {
            return grid->property("currentItem").value<QQuickItem *>();
        };
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = currentCard()) != nullptr);
        // The page's own focus selects nothing
        QVERIFY(!card->property("highlighted").toBool());
        QVERIFY(!cardRingShown(card));
        // The user's Backtab into the grid shows where the current card is
        QVERIFY(focusOutsideThePage(ui));
        QTRY_VERIFY(!grid->hasActiveFocus());
        grid->forceActiveFocus(Qt::BacktabFocusReason);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTRY_VERIFY(card->property("highlighted").toBool());
        QTest::keyClick(ui.window, Qt::Key_F24);
        QTRY_VERIFY(cardRingShown(card));
    }

    // A window too short for the labels has the compact rail: square entries with the icons alone, the names in their accessible names and tooltips, all of them inside the window at its least height; a taller window brings the labels back, and the Compact limit never moves
    void aShortWindowHasTheCompactRailWithSquareEntries()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_VERIFY(ui.syncPlay.available());
        QQuickItem *sidebar = ui.sidebar();
        QVERIFY(sidebar);
        const int limit = ui.window->property("compactLimit").toInt();
        const auto entries = [&] {
            QList<QQuickItem *> all{ui.item(QStringLiteral("sidebarSearch"))};
            all += ui.tabButtons();
            for (const char *name : {"queueButton", "remoteSessionsButton", "syncPlayButton",
                                     "sidebarMenuButton", "sidebarUserButton"})
                all << ui.item(QLatin1String(name));
            return all;
        };
        const auto labelShows = [&](QQuickItem *entry, const QString &text) {
            for (QQuickItem *label : ui.itemsWithText(text)) {
                if (entry->isAncestorOf(label) && label->isVisible())
                    return true;
            }
            return false;
        };
        const auto stacked = [&](int height) -> QString {
            const QList<QQuickItem *> all = entries();
            for (qsizetype i = 0; i < all.size(); ++i) {
                if (!all[i] || !all[i]->isVisible())
                    return QStringLiteral("entry %1 missing").arg(i);
                const QRectF rect = sceneRect(all[i]);
                if (rect.top() < 0 || rect.bottom() > height + 0.5)
                    return Ui::describe(all[i]) + QStringLiteral(" outside the window");
                if (i > 0 && rect.top() < sceneRect(all[i - 1]).bottom() - 0.5)
                    return Ui::describe(all[i]) + QStringLiteral(" over the entry above");
            }
            return QString();
        };
        // Tall enough for the labels: the rail's worked-out height is the one its entries take
        ui.window->resize(1000, 900);
        QTRY_COMPARE(ui.window->height(), 900);
        QTRY_VERIFY(!sidebar->property("compact").toBool());
        QQuickItem *home = ui.sectionEntry(QStringLiteral("home"));
        QVERIFY(home);
        QTRY_VERIFY(labelShows(home, QStringLiteral("Home")));
        QString problem;
        QTRY_VERIFY2((problem = stacked(900)).isEmpty(), qPrintable(problem));
        const qreal labelledWidth = sidebar->width();
        // The worked-out height of the labelled rail is the real one: at the window height that holds it exactly the labels stay and every entry fits, and two pixels less bring the compact rail
        const qreal margins =
            900
            - (sceneRect(entries().constLast()).bottom() - sceneRect(entries().constFirst()).top());
        const int threshold =
            int(std::ceil(sidebar->property("labelledHeight").toReal() + margins));
        QVERIFY(threshold > ui.window->minimumHeight() && threshold < 900);
        ui.window->resize(1000, threshold);
        QTRY_COMPARE(ui.window->height(), threshold);
        QTRY_VERIFY(!sidebar->property("compact").toBool());
        QTRY_VERIFY2((problem = stacked(threshold)).isEmpty(), qPrintable(problem));
        ui.window->resize(1000, threshold - 2);
        QTRY_VERIFY(sidebar->property("compact").toBool());
        // The height of the window alone decides the form: a library that goes changes nothing, though the rail is shorter without its section
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabButtons().size(), 5);
        QTest::qWait(100);
        QVERIFY(sidebar->property("compact").toBool());
        // At the least height: the compact rail, narrower, with square entries and no labels, all of them inside the window
        const int low = ui.window->minimumHeight();
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        QTRY_VERIFY(sidebar->property("compact").toBool());
        QTRY_VERIFY(sidebar->width() < labelledWidth);
        QTRY_VERIFY2((problem = stacked(low)).isEmpty(), qPrintable(problem));
        const qreal side = sidebar->property("compactSide").toReal();
        QVERIFY(side > 0);
        for (const QQuickItem *entry : entries()) {
            QVERIFY2(qAbs(entry->width() - side) < 0.5 && qAbs(entry->height() - side) < 0.5,
                     qPrintable(Ui::describe(entry)));
        }
        QVERIFY(!labelShows(home, QStringLiteral("Home")));
        QCOMPARE(accessibleNameOf(home), QStringLiteral("Home"));
        // Touch has no hover: a press held on an entry names it until the finger lifts, and the release chooses nothing
        QQuickItem *favorites = ui.sectionEntry(QStringLiteral("favorites"));
        QVERIFY(favorites);
        const QPoint heldAt = sceneRect(favorites).center().toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, Qt::NoModifier, heldAt);
        QTRY_VERIFY_WITH_TIMEOUT(favorites->property("held").toBool(), scaled(5000));
        QTest::mouseRelease(ui.window, Qt::LeftButton, Qt::NoModifier, heldAt);
        QTRY_VERIFY(!favorites->property("held").toBool());
        QTest::qWait(200);
        QCOMPARE(ui.rootTab(), QStringLiteral("home"));
        // The avatar is as large as the icons, in the middle of its square
        const QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        const QQuickItem *avatar = ui.item(QStringLiteral("sidebarUserButtonAvatar"));
        QVERIFY(user && avatar && avatar->isVisible());
        QCOMPARE(avatar->width(),
                 ui.item(QStringLiteral("queueButton"))->property("iconSize").toReal());
        const QPointF avatarCentre = sceneRect(avatar).center();
        const QPointF entryCentre = sceneRect(user).center();
        QVERIFY(qAbs(avatarCentre.x() - entryCentre.x()) <= 0.5
                && qAbs(avatarCentre.y() - entryCentre.y()) <= 0.5);
        // The window's Compact limit is the same in both forms
        QCOMPARE(ui.window->property("compactLimit").toInt(), limit);
        // Taller again: the labels come back
        ui.window->resize(1000, 900);
        QTRY_VERIFY(!sidebar->property("compact").toBool());
        QTRY_COMPARE(sidebar->width(), labelledWidth);
        QTRY_VERIFY(labelShows(home, QStringLiteral("Home")));
    }

    void theFocusRingFollowsTheLastInput()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Nothing has been typed: no ring, and a modifier alone changes nothing
        QVERIFY(!ui.window->property("keyboardDriven").toBool());
        QTest::keyClick(ui.window, Qt::Key_Shift);
        QTest::qWait(50);
        QVERIFY(!ui.window->property("keyboardDriven").toBool());
        // A key sets it, and a press of the mouse clears it
        QTest::keyClick(ui.window, Qt::Key_F24);
        QTRY_VERIFY(ui.window->property("keyboardDriven").toBool());
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier,
                          QPoint(1, ui.window->height() / 2));
        QTRY_VERIFY(!ui.window->property("keyboardDriven").toBool());
        // A gamepad or a remote sets it without a key event reaching the window first
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(ui.window->property("keyboardDriven").toBool());
    }

    void upFromTheGridFirstRowReachesTheControlAbove()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        QCOMPARE(grid->property("currentIndex").toInt(), 0);
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QTRY_VERIFY(controlAbove(ui, grid));
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QQuickItem *now = ui.window->activeFocusItem();
        QVERIFY(now && now != grid);
        const QRectF rect = now->mapRectToScene(QRectF(0, 0, now->width(), now->height()));
        QVERIFY2(rect.center().y() < grid->mapToScene(QPointF(0, 0)).y(),
                 qPrintable(namesOf({now}).join(QLatin1Char(' '))));
        // Down returns to the grid, with its row
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(grid->hasActiveFocus());
        QCOMPARE(grid->property("currentIndex").toInt(), 0);
    }

    void padDownEntersTheGridAtItsFirstRow()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_VERIFY(grid->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        // Up leaves the grid for the toolbar above it, Down comes back
        QTRY_VERIFY(controlAbove(ui, grid));
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QTRY_VERIFY(!grid->hasActiveFocus());
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(grid->hasActiveFocus());
        const int columns = grid->property("columns").toInt();
        QVERIFY(columns > 0);
        QTRY_VERIFY(grid->property("count").toInt() > columns);
        const int entered = grid->property("currentIndex").toInt();
        QVERIFY2(entered < columns,
                 qPrintable(QStringLiteral("currentIndex ") + QString::number(entered)
                            + QStringLiteral(", columns ") + QString::number(columns)));
        // The repeat of the press that entered the grid does not move away from the row it reached
        QVERIFY(input.dispatchKeycode(QStringLiteral("down"), true));
        QTRY_COMPARE(grid->property("currentIndex").toInt(), entered);
        // A fresh press moves inside the grid
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(grid->property("currentIndex").toInt() >= columns);
    }

    void padDownFromTheLibrarySelectorEntersTheFirstGridRow()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_VERIFY(grid->property("count").toInt() > 0);
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(selector);
        QTRY_VERIFY(selector->isVisible());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        selector->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(selector->hasActiveFocus());
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        QTRY_VERIFY(grid->hasActiveFocus());
        const int columns = grid->property("columns").toInt();
        QVERIFY(columns > 0);
        QVERIFY2(grid->property("currentIndex").toInt() < columns,
                 qPrintable(QStringLiteral("currentIndex ")
                            + QString::number(grid->property("currentIndex").toInt())
                            + QStringLiteral(", columns ") + QString::number(columns)));
    }

    void padReachesTheDetailsPlayButton()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QQuickItem *play = Ui::itemIn(page, QStringLiteral("detailsPlay"));
        QVERIFY(play);
        QTRY_VERIFY(play->isVisible() && play->isEnabled());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        const QStringList names = namesOf(reached);
        QVERIFY2(reached.contains(play), qPrintable(names.join(QLatin1Char(' '))));
    }

    void returnPressesAFocusedButtonOnly_data()
    {
        QTest::addColumn<QString>("type");
        QTest::addColumn<bool>("pressed");
        QTest::newRow("button") << QStringLiteral("Button") << true;
        QTest::newRow("tool button") << QStringLiteral("ToolButton") << true;
        QTest::newRow("round button") << QStringLiteral("RoundButton") << true;
        QTest::newRow("item delegate") << QStringLiteral("ItemDelegate") << true;
        QTest::newRow("check box") << QStringLiteral("CheckBox") << false;
        QTest::newRow("switch") << QStringLiteral("Switch") << false;
        QTest::newRow("radio button") << QStringLiteral("RadioButton") << false;
        QTest::newRow("check delegate") << QStringLiteral("CheckDelegate") << false;
    }

    // Return and the keypad's Enter press a focused button once, as Space does, and a held Return presses it no more; a check box, a switch or a radio button stays on Space
    void returnPressesAFocusedButtonOnly()
    {
        QFETCH(QString, type);
        QFETCH(bool, pressed);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQmlComponent component(&ui.engine);
        component.setData(QStringLiteral("import QtQuick.Controls\n%1 { property int clicks: 0; "
                                         "text: \"Probe\"; onClicked: clicks++ }")
                              .arg(type)
                              .toUtf8(),
                          QUrl());
        std::unique_ptr<QObject> object(component.create());
        QVERIFY2(object, qPrintable(component.errorString()));
        auto *control = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(control);
        control->setParentItem(ui.window->contentItem());
        control->setZ(1000);
        control->forceActiveFocus();
        QTRY_VERIFY(control->hasActiveFocus());
        const auto clicks = [control] { return control->property("clicks").toInt(); };

        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(clicks(), pressed ? 1 : 0);
        QTest::keyClick(ui.window, Qt::Key_Enter, Qt::KeypadModifier);
        QTRY_COMPARE(clicks(), pressed ? 2 : 0);
        // A held key: its repeats press nothing more
        QKeyEvent repeat(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"),
                         true);
        QCoreApplication::sendEvent(ui.window, &repeat);
        QTest::qWait(200);
        QCOMPARE(clicks(), pressed ? 2 : 0);
        if (!pressed) {
            // The key of a toggle is Space, and it still works
            QVERIFY(!control->property("checked").toBool());
            QTest::keyClick(ui.window, Qt::Key_Space);
            QTRY_VERIFY(control->property("checked").toBool());
        }
    }

    // Return on the button a details page opens on plays the movie once: Resume, for a movie left part-way, and not Play from Beginning beside it
    void returnOnTheDetailsPagePlayButtonPlaysOnce()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QQuickItem *play =
            Ui::itemIn(ui.item(QStringLiteral("itemDetailsPage")), QStringLiteral("detailsPlay"));
        QVERIFY(play);
        QTRY_VERIFY(play->isVisible() && play->isEnabled());
        QTRY_VERIFY2(play->hasActiveFocus(),
                     qPrintable(Ui::describe(ui.window->activeFocusItem())));
        // The movie was left part-way: of the two buttons, the focused one is Resume, beside Play from Beginning
        QTRY_COMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        QQuickItem *fromStart = Ui::itemIn(ui.item(QStringLiteral("itemDetailsPage")),
                                           QStringLiteral("detailsPlayFromBeginning"));
        QVERIFY(fromStart && fromStart->isVisible());
        const auto plays = [&stub] {
            int count = 0;
            for (const QString &call : std::as_const(stub.calls))
                count += call.startsWith(QLatin1String("playItem"));
            return count;
        };
        QCOMPARE(plays(), 0);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(plays(), 1);
        QTest::qWait(300);
        QVERIFY2(plays() == 1, qPrintable(stub.calls.join(QLatin1Char('|'))));
    }

    void aDetailsPageOpenedWithTheKeysPlaysOnReturn_data()
    {
        QTest::addColumn<QString>("from");
        QTest::addColumn<bool>("slow");
        for (const bool slow : {false, true}) {
            const char *speed = slow ? ", slow server" : "";
            QTest::addRow("home row%s", speed) << QStringLiteral("home") << slow;
            QTest::addRow("library grid%s", speed) << QStringLiteral("library") << slow;
            QTest::addRow("search result%s", speed) << QStringLiteral("search") << slow;
        }
    }

    // However the details page was opened, from Home, a library grid or a search result, and however slowly its details arrive, it ends on Play (here Resume), and Return plays the movie once
    void aDetailsPageOpenedWithTheKeysPlaysOnReturn()
    {
        QFETCH(QString, from);
        QFETCH(bool, slow);
        PlayerStub stub;
        Ui ui(m_home->path());
        if (from == QLatin1String("search"))
            ui.serveSearch();
        else
            ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        if (from == QLatin1String("home")) {
            QQuickItem *list = nullptr;
            QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
            QTRY_VERIFY(list->property("currentItem").value<QObject *>() != nullptr);
            list->forceActiveFocus();
        } else if (from == QLatin1String("library")) {
            QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
            QVERIFY(ui.openLibraryTile(kMovies));
            QQuickItem *grid = nullptr;
            QTRY_VERIFY((grid = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                           QStringLiteral("libraryGrid")))
                        != nullptr);
            QTRY_VERIFY(grid->property("count").toInt() > 0);
            QTRY_VERIFY(grid->property("currentItem").value<QObject *>() != nullptr);
            grid->forceActiveFocus();
            QTRY_VERIFY(grid->hasActiveFocus());
        } else {
            QVERIFY(ui.openSearchPopup() != nullptr);
            ui.type(QStringLiteral("arc"));
            QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
            QQuickItem *row = nullptr;
            QTRY_VERIFY((row = ui.item(QStringLiteral("searchRow_0"))) != nullptr);
            QTRY_VERIFY(row->property("count").toInt() > 0);
            QTRY_VERIFY(listBuilt(row));
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_VERIFY(row->hasActiveFocus());
        }
        // A slow server: the details arrive after the page has shown, and the page still ends on Play
        ui.server.snapshotItemsReads = slow;
        QTest::keyClick(ui.window, Qt::Key_Return);
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.currentDetails()) != nullptr);
        if (slow) {
            QTRY_VERIFY(ui.server.snapshotCount() > 0);
            QTest::qWait(400);
            ui.server.snapshotItemsReads = false;
            ui.server.releaseSnapshots();
        }
        QQuickItem *play = nullptr;
        QTRY_VERIFY((play = Ui::itemIn(page, QStringLiteral("detailsPlay"))) != nullptr
                    && play->isVisible() && play->isEnabled());
        QTRY_VERIFY2(play->hasActiveFocus(),
                     qPrintable(Ui::describe(ui.window->activeFocusItem())));
        QCOMPARE(play->property("text").toString(), QStringLiteral("Resume"));
        const auto plays = [&stub] {
            int count = 0;
            for (const QString &call : std::as_const(stub.calls))
                count += call.startsWith(QLatin1String("playItem"));
            return count;
        };
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(plays(), 1);
        QTest::qWait(300);
        QVERIFY2(plays() == 1, qPrintable(stub.calls.join(QLatin1Char('|'))));
    }

    // The keyboard can be between the pages when the details arrive, and reach the page's list only afterwards: the page still ends on Play
    void aDetailsPageEndsOnPlayWhenItsListGetsTheKeyboardLate()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.server.snapshotItemsReads = true;
        ui.clickCenter(card);
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.currentDetails()) != nullptr);
        QTRY_VERIFY(ui.server.snapshotCount() > 0);
        QTRY_VERIFY(page->property("playFocusPending").toBool());
        // The keyboard is outside the page when the details arrive
        QQmlComponent component(&ui.engine);
        component.setData("import QtQuick\nItem { width: 10; height: 10 }", QUrl());
        std::unique_ptr<QObject> object(component.create());
        auto *outside = qobject_cast<QQuickItem *>(object.get());
        QVERIFY(outside);
        outside->setParentItem(ui.window->contentItem());
        outside->forceActiveFocus();
        QTRY_VERIFY(outside->hasActiveFocus());
        ui.server.snapshotItemsReads = false;
        ui.server.releaseSnapshots();
        QQuickItem *play = nullptr;
        QTRY_VERIFY((play = Ui::itemIn(page, QStringLiteral("detailsPlay"))) != nullptr
                    && play->isVisible() && play->isEnabled());
        QTest::qWait(300);
        // The page left the keyboard where it was and still waits to put it on Play
        QVERIFY(outside->hasActiveFocus());
        QVERIFY(page->property("playFocusPending").toBool());
        // Then it reaches the list that holds it while Play is not ready
        QQuickItem *list = Ui::itemIn(page, QStringLiteral("episodesList"));
        QVERIFY(list);
        list->forceActiveFocus();
        QTRY_VERIFY2(play->hasActiveFocus(),
                     qPrintable(Ui::describe(ui.window->activeFocusItem())));
    }

    // Where Return already does something it does it once: a focused card opens its details page, and no Space press follows
    void returnOnACardOpensItOnce()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("homeRowList_0"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 1);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = list->property("currentItem").value<QQuickItem *>()) != nullptr);
        card->forceActiveFocus();
        QTRY_VERIFY(card->hasActiveFocus());
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth + 1);
    }

    void theDetailsPageOpensOnPlayAndUpDownReturnsToIt()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QQuickItem *play = Ui::itemIn(page, QStringLiteral("detailsPlay"));
        QVERIFY(play);
        QTRY_VERIFY(play->isVisible() && play->isEnabled());
        // The page opens on its primary action, not on a row below it
        QTRY_VERIFY2(play->hasActiveFocus(),
                     qPrintable(Ui::describe(ui.window->activeFocusItem())));
        QQuickItem *list = Ui::itemIn(page, QStringLiteral("episodesList"));
        QVERIFY(list);
        QTRY_COMPARE(list->property("contentY").toDouble(), list->property("originY").toDouble());
        // The row of the page has its actions before the pad goes up to it
        QTRY_VERIFY(ui.item(QStringLiteral("detailsToolbar"))->height() > 0);
        // Up leaves for the page row, Down comes back to the play button
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("up")));
        QTRY_VERIFY(!play->hasActiveFocus());
        const QString above = Ui::describe(ui.window->activeFocusItem());
        QVERIFY(input.dispatchKeycode(QStringLiteral("down")));
        const auto rectOf = [](QQuickItem *item) {
            const QRectF r = item->mapRectToScene(item->boundingRect());
            return QStringLiteral("%1,%2 %3x%4")
                .arg(r.x())
                .arg(r.y())
                .arg(r.width())
                .arg(r.height());
        };
        QTRY_VERIFY2(
            play->hasActiveFocus(),
            qPrintable(above + QStringLiteral(" -> ") + Ui::describe(ui.window->activeFocusItem())
                       + QStringLiteral(" play ") + rectOf(play) + QStringLiteral(" focus ")
                       + rectOf(ui.window->activeFocusItem())));
    }

    void theLeftStickScrollsWithoutMovingTheFocus()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        // The stick only scrolls a grid that has more than a screen to show: the steps must wait for the whole library
        QTRY_VERIFY(grid->property("count").toInt() == 30
                    && grid->property("contentHeight").toReal() > grid->height());
        const int index = grid->property("currentIndex").toInt();
        const qreal before = grid->property("contentY").toReal();
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        for (int step = 0; step < 4; ++step)
            QVERIFY(input.dispatchKeycode(QStringLiteral("scrolldown")));
        QTRY_VERIFY(grid->property("contentY").toReal() > before);
        QCOMPARE(grid->property("currentIndex").toInt(), index);
    }

    void padReachesEveryLibraryControl()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        const QStringList names = namesOf(reached);
        QVERIFY2(reached.contains(grid), qPrintable(names.join(QLatin1Char(' '))));
        // The page's named controls that Tab reaches: the arrows reach them too
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        QVERIFY(page);
        for (QQuickItem *item : allItems(page)) {
            const QString name = item->objectName();
            if (!item->isVisible() || !item->isEnabled() || !item->activeFocusOnTab()
                || !(name == QLatin1String("librarySelector")
                     || name == QLatin1String("clearFiltersButton")
                     || name == QLatin1String("returnToTopButton")
                     || name.startsWith(QLatin1String("filterChipRemove_"))
                     || name.startsWith(QLatin1String("subtab_"))))
                continue;
            QVERIFY2(reached.contains(item),
                     qPrintable(name + QLatin1String(" not reached, reached: ")
                                + names.join(QLatin1Char(' '))));
        }
    }

    void theTypeTabsHaveNoSearchFieldOfTheirOwnAtAnyWidth_data()
    {
        QTest::addColumn<QString>("state");
        QTest::newRow("Movies") << QStringLiteral("library");
        QTest::newRow("Shows") << QStringLiteral("tvTab");
    }

    // The search is the popup of the shell at every width (Ctrl+F, the Search entry of the rail, the Search row of the drawer): a Compact window has no field of the tab under its toolbar any more
    void theTypeTabsHaveNoSearchFieldOfTheirOwnAtAnyWidth()
    {
        QFETCH(QString, state);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, state));
        for (const int width : {440, 1000, 1600}) {
            QVERIFY2(ui.opensWindowOfWidth(width), qPrintable(QString::number(width)));
            QTRY_VERIFY2(ui.layoutProblems().isEmpty(),
                         qPrintable(ui.layoutProblems().join(QLatin1Char('\n'))));
            QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
            QVERIFY2(page, qPrintable(QString::number(width)));
            QVERIFY2(ui.item(QStringLiteral("librarySearchField")) == nullptr,
                     qPrintable(QString::number(width)));
            for (const QQuickItem *item : allItems(page))
                QVERIFY2(!item->property("placeholderText")
                              .toString()
                              .startsWith(QStringLiteral("Search in")),
                         qPrintable(Ui::describe(item)));
        }
    }

    void padReachesEverySeasonPageControl()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.generatedEpisodeTotal = 12;
        QVERIFY(ui.load());
        ui.window->setProperty("requestedItemId", kSeasonId);
        QVERIFY(ui.signIn());
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("episodesList"))) != nullptr);
        QTRY_VERIFY(list->property("count").toInt() > 1);
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        list->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(list->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        const QStringList names = namesOf(reached);
        // The page's own controls: the links, Play and Show More, whichever of them this window shows
        for (const char *name :
             {"seriesLink", "seasonLink", "detailsPlay", "detailsPlayNarrow", "overviewToggle"}) {
            QQuickItem *control = Ui::itemIn(page, QString::fromLatin1(name));
            if (!control || !control->isVisible() || !control->isEnabled()
                || !control->activeFocusOnTab())
                continue;
            QVERIFY2(reached.contains(control),
                     qPrintable(QString::fromLatin1(name) + QLatin1String(" not reached, reached: ")
                                + names.join(QLatin1Char(' '))));
        }
        QVERIFY(reached.contains(list));
        // The walk ends with the list on its first row: a pad's Down from a header control enters the list there
        QCOMPARE(list->property("currentIndex").toInt(), 0);
    }

    void padReachesEverySettingsControl()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("settingsSection")));
        QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        QVERIFY(page);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsGroupCard_1")) != nullptr);
        // The values before: every combo box, spin box and switch of the content
        QQuickItem *view = ui.item(QStringLiteral("settingsContentView"));
        QVERIFY(view);
        // The page slides in disabled and unsized: its controls take the focus once it settled
        QTRY_VERIFY(view->isEnabled() && view->width() > 0);
        const auto snapshot = [&] {
            QStringList values;
            for (QQuickItem *item : allItems(view)) {
                if (item->inherits("QQuickComboBox") || item->inherits("QQuickSpinBox"))
                    values << item->property("currentIndex").toString() + QLatin1Char('/')
                                  + item->property("value").toString();
                else if (QString::fromLatin1(item->metaObject()->className())
                             .contains(QLatin1String("FormSwitchDelegate")))
                    values << item->property("checked").toString();
            }
            return values;
        };
        const QStringList before = snapshot();
        QVERIFY(!before.isEmpty());
        QQuickItem *first = nullptr;
        for (QQuickItem *candidate : allItems(view)) {
            if (candidate->inherits("QQuickComboBox") && candidate->isVisible()
                && (!first
                    || candidate->mapToScene(QPointF(0, 0)).y()
                           < first->mapToScene(QPointF(0, 0)).y()))
                first = candidate;
        }
        QVERIFY(first);
        first->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(first->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        const QStringList names = namesOf(reached);
        // Every combo box of the section is reached, and no value changed on the way
        for (QQuickItem *item : allItems(view)) {
            if (item->inherits("QQuickComboBox") && item->isVisible() && item->isEnabled()
                && item->activeFocusOnTab())
                QVERIFY2(reached.contains(item), qPrintable(names.join(QLatin1Char(' '))));
        }
        QCOMPARE(snapshot(), before);
    }

    void padStaysInsideADialog()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("aboutAction")), "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("aboutDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(ui.window->activeFocusItem() && inPopupItem(ui.window->activeFocusItem()));
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        for (const QQuickItem *item : reached)
            QVERIFY2(inPopupItem(item),
                     qPrintable(namesOf({const_cast<QQuickItem *>(item)}).join(QLatin1Char(' '))));
        // The page behind stayed where it was
        QVERIFY(dialog->property("opened").toBool());
    }

    // The Quick Connect dialog of the main menu takes the keys with its code field, and a pad stays inside it
    void padStaysInsideTheQuickConnectDialog()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *action = ui.shellAction(QStringLiteral("quickConnectAction"));
        QVERIFY(action);
        QTRY_VERIFY(action->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("quickConnectDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *field = ui.item(QStringLiteral("quickConnectCodeField"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        QVERIFY(reached.contains(field));
        for (const QQuickItem *item : reached)
            QVERIFY2(inPopupItem(item),
                     qPrintable(namesOf({const_cast<QQuickItem *>(item)}).join(QLatin1Char(' '))));
        QVERIFY(dialog->property("opened").toBool());
    }

    void noPadFocusOnAHiddenPage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QPointer<QQuickItem> home = ui.item(QStringLiteral("homePage"));
        QVERIFY(home);
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        // The Home page stays in the stack under the details page
        QVERIFY(home);
        QTRY_VERIFY(ui.window->activeFocusItem() != nullptr);
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        const QList<QQuickItem *> reached = padReach(ui, input);
        QVERIFY(reached.size() > 1);
        for (QQuickItem *item : reached)
            QVERIFY2(item != home && !home->isAncestorOf(item),
                     qPrintable(namesOf({item}).join(QLatin1Char(' '))));
    }

    void padInThePlayer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        // The page keeps the arrows for the seeks, and the focus
        for (const auto &[keycode, call] :
             {std::pair{"right", "seekRelative 10"}, std::pair{"left", "seekRelative -10"},
              std::pair{"up", "seekRelative 60"}, std::pair{"down", "seekRelative -60"}}) {
            stub.calls.clear();
            QVERIFY(input.dispatchKeycode(QString::fromLatin1(keycode)));
            QTRY_VERIFY2(stub.calls.contains(QString::fromLatin1(call)), keycode);
            QCOMPARE(ui.window->activeFocusItem(), page);
        }
        // Select plays or pauses: Return is the Up Next card's only
        stub.calls.clear();
        QVERIFY(input.dispatchKeycode(QStringLiteral("select")));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("togglePause")));
        QCOMPARE(ui.window->activeFocusItem(), page);
        // Menu opens the context menu
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QVERIFY(menu);
        QVERIFY(input.dispatchKeycode(QStringLiteral("menu")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(Ui::closeMenu(menu));
    }

    void focusFollowsTheCurrentPage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        const auto focusIsIn = [&](const QString &page) {
            const QQuickItem *root = ui.item(page);
            for (QQuickItem *focused = ui.window->activeFocusItem(); focused;
                 focused = focused->parentItem()) {
                if (focused == root)
                    return true;
            }
            return false;
        };
        QTRY_VERIFY(focusIsIn(QStringLiteral("libraryPage")));
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_VERIFY(focusIsIn(QStringLiteral("settingsPage")));
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(focusIsIn(QStringLiteral("libraryPage")));
    }

    void aCardMenuAndATrackListNeverCoverTheirButton()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        // Nine more audio tracks make the track list of the details page taller than the room under its box
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject source = sources.at(0).toObject();
        QJsonArray streams = source.value(QStringLiteral("MediaStreams")).toArray();
        QJsonObject audioStream;
        for (const QJsonValue &stream : std::as_const(streams)) {
            if (stream.toObject().value(QStringLiteral("Type")).toString()
                == QLatin1String("Audio"))
                audioStream = stream.toObject();
        }
        QVERIFY(!audioStream.isEmpty());
        for (int i = 0; i < 9; ++i) {
            audioStream.insert(QStringLiteral("Index"), 20 + i);
            audioStream.insert(QStringLiteral("DisplayTitle"),
                               QStringLiteral("Audio track %1").arg(i + 1));
            streams.append(audioStream);
        }
        source.insert(QStringLiteral("MediaStreams"), streams);
        sources.replace(0, source);
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // The window's least height, with the page scrolled until the button is at the bottom edge: little room below it
        const int low = ui.window->minimumHeight();
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        const auto lowerToTheBottom = [&ui](const QQuickItem *item) {
            auto *flickable = ui.currentDetails()->property("flickable").value<QQuickItem *>();
            const qreal excess = sceneRect(item).bottom() - (ui.window->height() - 24);
            if (flickable && excess > 0)
                flickable->setProperty("contentY",
                                       flickable->property("contentY").toReal() + excess);
            QTest::qWait(150);
        };

        // The menu of a card's More Actions button
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = homeRowMovieCard(ui, 0)) != nullptr);
        QQuickItem *menuButton = Ui::itemIn(card, QStringLiteral("cardMenuButton"));
        QObject *cardMenu = ui.popup(QStringLiteral("cardMenu"));
        QVERIFY(menuButton && cardMenu);
        lowerToTheBottom(menuButton);
        QVERIFY(QMetaObject::invokeMethod(menuButton, "click"));
        QTRY_VERIFY(cardMenu->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(cardMenu, menuButton, ui.window).isEmpty(),
                     qPrintable(popupProblem(cardMenu, menuButton, ui.window)));
        QVERIFY(Ui::closeMenu(cardMenu));

        // The list of a track box of the details page
        QQuickItem *details = openDetails(ui, kMovieId);
        QVERIFY(details);
        QQuickItem *audio = Ui::itemIn(details, QStringLiteral("audioSelector"));
        QVERIFY(audio);
        QTRY_VERIFY(audio->isVisible());
        QTRY_COMPARE(audio->property("count").toInt(), 11);
        lowerToTheBottom(audio);
        QObject *list = audio->property("popup").value<QObject *>();
        QVERIFY(list);
        QVERIFY(QMetaObject::invokeMethod(list, "open"));
        QTRY_VERIFY(list->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(list, audio, ui.window).isEmpty(),
                     qPrintable(popupProblem(list, audio, ui.window)));
        QVERIFY(Ui::closeMenu(list));
    }

    // The main menu hangs from its button, which sits at the end of the bar: its end edge is the button's in either reading direction, and in a window at its least height it still does not cover the button or leave the window
    void theMainMenuStaysByItsButtonInAShortWindowInBothReadingDirections_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    void theMainMenuStaysByItsButtonInAShortWindowInBothReadingDirections()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const int low = ui.window->minimumHeight();
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        QQuickItem *button = ui.item(QStringLiteral("sidebarMenuButton"));
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(button && menu);
        // The rail takes its compact form at this height: the click waits until its foot stands at the bottom
        QTRY_VERIFY(ui.sidebar()->property("compact").toBool());
        QTRY_VERIFY(sceneRect(ui.item(QStringLiteral("sidebarUserButton"))).bottom()
                    > low - gridUnitOf(ui));
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(menu, button, ui.window, false, true).isEmpty(),
                     qPrintable(popupProblem(menu, button, ui.window, false, true)));
        // The Menu entry is at the foot of the rail, on the start edge: the menu stands on its inner side (right in left to right, left mirrored), and moves up as far as the short window needs
        const QRectF rect = popupRect(menu);
        const QRectF anchor = sceneRect(button);
        QVERIFY2(rightToLeft ? rect.right() <= anchor.left() + 2
                             : rect.left() >= anchor.right() - 2,
                 qPrintable(QStringLiteral("popup %1..%2, button %3..%4")
                                .arg(rect.left())
                                .arg(rect.right())
                                .arg(anchor.left())
                                .arg(anchor.right())));
        QVERIFY2(rect.top() >= -1 && rect.top() <= anchor.bottom() && rect.bottom() >= anchor.top(),
                 qPrintable(QStringLiteral("popup %1..%2, button %3..%4")
                                .arg(rect.top())
                                .arg(rect.bottom())
                                .arg(anchor.top())
                                .arg(anchor.bottom())));
        QVERIFY(Ui::closeMenu(menu));
    }

    // The list of the library selector and of a language box of the preferences opens beside its box and inside the window, in a window at its least height
    void theListsOfTheLibrarySelectorAndThePreferencesBoxesStayByTheirBox()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        const int low = ui.window->minimumHeight();
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        QQuickItem *selector = nullptr;
        QTRY_VERIFY((selector = ui.item(QStringLiteral("librarySelector"))) != nullptr);
        QTRY_VERIFY(selector->isVisible());
        QObject *list = selector->property("popup").value<QObject *>();
        QVERIFY(list);
        QVERIFY(QMetaObject::invokeMethod(list, "open"));
        QTRY_VERIFY(list->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(list, selector, ui.window).isEmpty(),
                     qPrintable(popupProblem(list, selector, ui.window)));
        QVERIFY(Ui::closeMenu(list));

        QVERIFY(openPreferences(ui) != nullptr);
        QQuickItem *row = ui.item(QStringLiteral("prefSubtitleLanguage"));
        QVERIFY(row);
        QQuickItem *box = nullptr;
        for (QQuickItem *candidate : allItems(row)) {
            if (candidate->inherits("QQuickComboBox"))
                box = candidate;
        }
        QVERIFY(box);
        // The page scrolls until the box is at the bottom edge: the least room below it
        QQuickItem *flickable = nullptr;
        for (QQuickItem *parent = box->parentItem(); parent && !flickable;
             parent = parent->parentItem()) {
            if (parent->inherits("QQuickFlickable") && !parent->inherits("QQuickItemView"))
                flickable = parent;
        }
        QVERIFY(flickable);
        const qreal excess = sceneRect(box).bottom() - (ui.window->height() - 24);
        if (excess > 0)
            flickable->setProperty("contentY", flickable->property("contentY").toReal() + excess);
        QTest::qWait(150);
        QTRY_VERIFY(box->isVisible());
        QObject *cultures = box->property("popup").value<QObject *>();
        QVERIFY(cultures);
        QVERIFY(QMetaObject::invokeMethod(cultures, "open"));
        QTRY_VERIFY(cultures->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(cultures, box, ui.window).isEmpty(),
                     qPrintable(popupProblem(cultures, box, ui.window)));
        QVERIFY(Ui::closeMenu(cultures));
    }

    void theMenuOfAUserTileNeverCoversItsButton()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        const int low = ui.window->minimumHeight();
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        QVERIFY(ui.selectTile(kBobId));
        QQuickItem *button = Ui::itemIn(ui.userTile(kBobId), QStringLiteral("userMenuButton"));
        QObject *menu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(button && menu);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(menu, button, ui.window).isEmpty(),
                     qPrintable(popupProblem(menu, button, ui.window)));
        QVERIFY(Ui::closeMenu(menu));
        // The right click opens it again, at the pointer: the button's rules are over with the menu
        QQuickItem *tile = ui.userTile(kBobId);
        const QPointF point = tile->mapToScene(QPointF(tile->width() / 2, tile->height() / 3));
        QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, point.toPoint());
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(qAbs(popupRect(menu).left() - point.x()) <= 2);
        QVERIFY(Ui::closeMenu(menu));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiNavigation>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_navigation.moc"
