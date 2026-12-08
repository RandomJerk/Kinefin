// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the library pages: the grid, type tabs, sub-tabs, the selector, genres, filters, sort and view mode
#include "UiHarness.h"

class TestUiLibrary : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void libraryGridOpensAndPagesOnDemand()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 450;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QCOMPARE(ui.controller.movies()->rowCount(), 450);
        QTRY_COMPARE(grid->property("count").toInt(), 450);
        // Scrolling to the end asks for the pages there and nothing else
        QVERIFY(QMetaObject::invokeMethod(grid, "positionViewAtEnd"));
        QTRY_VERIFY(
            ui.controller.movies()
                ->data(ui.controller.movies()->index(449), Kinefin::LibraryItemsModel::LoadedRole)
                .toBool());
        QVERIFY(ui.controller.movies()->residentPages().size()
                <= Kinefin::LibraryItemsModel::MaxResidentPages);
        // A sort change from the page's own action list restarts the model
        ui.controller.movies()->setSortKey(Kinefin::LibraryItemsModel::Runtime);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
    }

    void theLibraryViewComesWithItsFirstPage()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 60;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(!ui.window->property("compactHeader").toBool());
        // While the first page is out the page shows its spinner and builds no view
        ui.server.heldFamilies.insert(QStringLiteral("Items"));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("libraryLoading")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("libraryGrid")));
        // One library of the type: the library selector is not built
        QVERIFY(!ui.item(QStringLiteral("librarySelector")));
        // A position restored before the view comes is what the tab keeps if it is left meanwhile
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        QVERIFY(page);
        const QVariantMap restored{{QStringLiteral("currentIndex"), 7},
                                   {QStringLiteral("contentY"), 0.0}};
        QVERIFY(QMetaObject::invokeMethod(page, "restoreViewPosition", Q_ARG(QVariant, restored)));
        QVariant kept;
        QVERIFY(QMetaObject::invokeMethod(page, "viewPosition", Q_RETURN_ARG(QVariant, kept)));
        QCOMPARE(kept.toMap().value(QStringLiteral("currentIndex")).toInt(), 7);

        // The tab gave the keys to a view that did not exist yet: the view takes them when it comes
        ui.server.heldFamilies.clear();
        ui.controller.movies()->reload();
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_VERIFY(grid->property("count").toInt() > 0);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTRY_COMPARE(grid->property("currentIndex").toInt(), 7);
        QVERIFY(!shownItem(ui, QStringLiteral("libraryLoading")));

        // A reload keeps the view
        ui.controller.movies()->reload();
        QCOMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Loading);
        QCOMPARE(ui.item(QStringLiteral("libraryGrid")), grid);
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QCOMPARE(ui.item(QStringLiteral("libraryGrid")), grid);
    }

    void theLibraryViewLeavesTheKeysWhereTheUserMovedThem()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 60;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        ui.server.heldFamilies.insert(QStringLiteral("Items"));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("libraryLoading")) != nullptr);
        // The user moves the keys to a control of the rail while the first page is out
        QQuickItem *outside = ui.item(QStringLiteral("sidebarSearch"));
        QVERIFY(outside);
        outside->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(outside->hasActiveFocus());

        ui.server.heldFamilies.clear();
        ui.controller.movies()->reload();
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_VERIFY(grid->property("count").toInt() > 0);
        QVERIFY(outside->hasActiveFocus());
        QVERIFY(!grid->hasActiveFocus());
    }

    // The grid and the list are built asynchronously, and the cards they have made so far show while the rest is still coming: the view stays transparent until its Loader has loaded it and then fades in, so that no card shows at once and vanishes. Every frame is looked at, from the click on the library tile and through two changes of the view mode (each one loads a new view)
    void theLibraryViewIsTransparentWhileItLoadsAndFadesInOnceLoaded()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 120;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        // The grid or the list of the page, whichever the page has now (its parent is the Loader)
        const auto currentView = [&ui]() -> QQuickItem * {
            for (QQuickItem *candidate : allItems(ui.window->contentItem())) {
                const QString name = candidate->objectName();
                if (name == QLatin1String("libraryGrid") || name == QLatin1String("libraryList"))
                    return candidate;
            }
            return nullptr;
        };
        const auto shownCards = [](QQuickItem *view) {
            int shown = 0;
            for (const QQuickItem *candidate : allItems(view)) {
                const QString name = candidate->objectName();
                if (candidate->isVisible()
                    && (name.startsWith(QLatin1String("mediaCard_"))
                        || name.startsWith(QLatin1String("listRow_"))))
                    ++shown;
            }
            return shown;
        };
        QStringList seen;
        const QMetaObject::Connection frames =
            QObject::connect(ui.window, &QQuickWindow::frameSwapped, ui.window, [&] {
                QQuickItem *view = currentView();
                const QQuickItem *loader = view ? view->parentItem() : nullptr;
                // Loader.Ready is 1
                if (!loader || loader->property("status").toInt() == 1)
                    return;
                const int cards = shownCards(view);
                if (cards > 0 && loader->opacity() > 0)
                    seen.append(QStringLiteral("%1 cards show at opacity %2 while the loader has "
                                               "status %3")
                                    .arg(cards)
                                    .arg(loader->opacity())
                                    .arg(loader->property("status").toInt()));
            });
        const auto unwatch = qScopeGuard([&] { QObject::disconnect(frames); });
        // Loaded, the view is whole: cards on show, and the fade is over
        const auto wholeView = [&](const QString &name) {
            QQuickItem *view = currentView();
            const QQuickItem *loader = view ? view->parentItem() : nullptr;
            return view && view->objectName() == name && loader
                   && loader->property("status").toInt() == 1
                   && qFuzzyCompare(loader->opacity(), 1.0) && shownCards(view) > 0;
        };
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_VERIFY(wholeView(QStringLiteral("libraryGrid")));
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1String(", "))));
        // A view of the other kind takes the place of this one, and loads the same way
        QVERIFY(triggerAction(ui, QStringLiteral("viewModeListAction")));
        QTRY_VERIFY(wholeView(QStringLiteral("libraryList")));
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1String(", "))));
        QVERIFY(triggerAction(ui, QStringLiteral("viewModeGridAction")));
        QTRY_VERIFY(wholeView(QStringLiteral("libraryGrid")));
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1String(", "))));
        // A reload keeps the view: the Loader is not loading, so nothing fades again
        ui.controller.movies()->reload();
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QTRY_VERIFY(wholeView(QStringLiteral("libraryGrid")));
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1String(", "))));
    }

    void cardGridKeepsTheCardsOutOfTheScrollBar()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 120;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        // Cards still being created sit unplaced (and hidden by the view) until they are done
        QTRY_VERIFY(libraryViewBuilt(ui));
        ui.settle();
        QTRY_VERIFY(cardGridGeometry(ui).firstRow.size() > 1);
        const CardGridGeometry geometry = cardGridGeometry(ui);
        QVERIFY(geometry.scrollBar.width() > 0);
        // The right-most card ends left of the bar
        const QRectF last = geometry.firstRow.constLast();
        QVERIFY2(last.right() <= geometry.scrollBar.x(),
                 qPrintable(QStringLiteral("card right %1, scroll bar x %2")
                                .arg(last.right())
                                .arg(geometry.scrollBar.x())));
    }

    void cardGridSeparatesTheCardsAndKeepsAPageMargin()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 120;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        // Cards still being created sit unplaced (and hidden by the view) until they are done
        QTRY_VERIFY(libraryViewBuilt(ui));
        ui.settle();
        QTRY_VERIFY(cardGridGeometry(ui).firstRow.size() > 1);
        const CardGridGeometry geometry = cardGridGeometry(ui);
        QVERIFY(geometry.gutter > 0);
        // The first card starts at least the page margin (the gutter) from the window's left edge
        QVERIFY(geometry.firstRow.constFirst().x() >= geometry.gutter - 0.5);
        // Two neighbours are at least the gutter apart
        for (qsizetype i = 1; i < geometry.firstRow.size(); ++i) {
            const qreal gap = geometry.firstRow.at(i).x() - geometry.firstRow.at(i - 1).right();
            QVERIFY2(gap >= geometry.gutter - 0.5, qPrintable(QStringLiteral("gap %1").arg(gap)));
        }
    }

    void emptyAndFailedStatesAreShown()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 0;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_VERIFY(ui.showsText(QStringLiteral("No items")));
        QVERIFY(!ui.showsText(QStringLiteral("Could not load this library"), false));

        // A failing server turns the page into an error with a retry that works
        ui.server.generatedItemTotal = 30;
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
        ui.controller.movies()->setFilter(Kinefin::LibraryItemsModel::Unplayed);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load this library"), false));
        QVERIFY(!ui.showsText(QStringLiteral("No items")));
        ui.server.listingStatus.clear();
        ui.controller.movies()->retry();
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Could not load this library"), false));
        QTRY_COMPARE(ui.controller.movies()->rowCount(), 30);
    }

    // The marker sits where the middle click was, the pointer's side of it sets the direction and its distance the speed, the dead zone stops the scroll, and a click ends it and goes no further
    void middleClickAutoscrollFollowsThePointer()
    {
        Ui ui(m_home->path());
        QQuickItem *grid = openScrollingLibrary(ui);
        QVERIFY(grid);
        QQuickItem *marker = ui.item(QStringLiteral("autoScrollMarker"));
        QVERIFY(marker);
        QVERIFY(!autoScrolling(ui));
        QVERIFY(!marker->isVisible());
        const qreal unit = marker->width() / 2;
        const auto contentY = [grid] { return grid->property("contentY").toReal(); };

        QPoint start;
        QVERIFY(startAutoscroll(ui, grid, &start));
        QVERIFY(marker->isVisible());
        QCOMPARE(marker->mapToScene(QPointF(marker->width() / 2, marker->height() / 2)).toPoint(),
                 start);
        // Within the dead zone nothing moves
        const qreal atStart = contentY();
        QTest::qWait(150);
        QCOMPARE(contentY(), atStart);
        // Below the marker the grid goes down, above it up, and back at the marker it stops
        movePointer(ui, start + QPoint(0, qRound(unit * 5)));
        QTRY_VERIFY(contentY() > atStart + unit * 4);
        const qreal lowered = contentY();
        movePointer(ui, start - QPoint(0, qRound(unit * 5)));
        QTRY_VERIFY(contentY() < lowered - unit * 4);
        movePointer(ui, start);
        QTest::qWait(50);
        const qreal stopped = contentY();
        QTest::qWait(150);
        QCOMPARE(contentY(), stopped);
        // Farther away is faster: the same time at three times the distance covers more than twice the way
        movePointer(ui, start + QPoint(0, qRound(unit * 2.5)));
        const qreal nearFrom = contentY();
        QTest::qWait(300);
        const qreal nearWay = contentY() - nearFrom;
        movePointer(ui, start + QPoint(0, qRound(unit * 7.5)));
        const qreal farFrom = contentY();
        QTest::qWait(300);
        const qreal farWay = contentY() - farFrom;
        QVERIFY2(farWay > nearWay * 2,
                 qPrintable(QStringLiteral("near %1 px, far %2 px").arg(nearWay).arg(farWay)));
        // A click of any button ends it: the middle one here, which starts nothing again
        QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier, start);
        QTRY_VERIFY(!autoScrolling(ui));
        QVERIFY(!marker->isVisible());
        const qreal ended = contentY();
        QTest::qWait(150);
        QCOMPARE(contentY(), ended);

        // A left click ends it and does not open the card under the pointer; the same click afterwards does
        QVERIFY(startAutoscroll(ui, grid, &start));
        const int depth = ui.stackDepth();
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, start);
        QTRY_VERIFY(!autoScrolling(ui));
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth);
        QVERIFY(!ui.item(QStringLiteral("itemDetailsPage")));
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, start);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
    }

    // Escape, the wheel, a middle button held and let go, a popup and a change of page each end it; Escape leaves the page where it is
    void middleClickAutoscrollEndsWithEscapeTheWheelAHoldAPopupAndAPageChange()
    {
        Ui ui(m_home->path());
        QQuickItem *grid = openScrollingLibrary(ui);
        QVERIFY(grid);

        QPoint at;
        QVERIFY(startAutoscroll(ui, grid, &at));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!autoScrolling(ui));
        QTest::qWait(300);
        QVERIFY(ui.currentDetails());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));

        QVERIFY(startAutoscroll(ui, grid, &at));
        QWheelEvent wheel(at, ui.window->mapToGlobal(at), QPoint(), QPoint(0, -120), Qt::NoButton,
                          Qt::NoModifier, Qt::NoScrollPhase, false);
        QCoreApplication::sendEvent(ui.window, &wheel);
        QTRY_VERIFY(!autoScrolling(ui));

        // A press that lasts is a hold: it scrolls while it is down and ends when it is let go
        QTRY_VERIFY(!(at = cardNearTheMiddle(grid)).isNull());
        QTest::mousePress(ui.window, Qt::MiddleButton, Qt::NoModifier, at);
        QTRY_VERIFY(autoScrolling(ui));
        QTest::qWait(500);
        QVERIFY(autoScrolling(ui));
        QTest::mouseRelease(ui.window, Qt::MiddleButton, Qt::NoModifier, at);
        QTRY_VERIFY(!autoScrolling(ui));

        // A hold dragged well past the dead zone keeps scrolling while the button is down, and ends when it is let go
        QTRY_VERIFY(!(at = cardNearTheMiddle(grid)).isNull());
        const qreal before = grid->property("contentY").toReal();
        QTest::mousePress(ui.window, Qt::MiddleButton, Qt::NoModifier, at);
        QTRY_VERIFY(autoScrolling(ui));
        QTest::mouseMove(ui.window, at + QPoint(0, 90));
        QTest::qWait(600);
        QVERIFY(autoScrolling(ui));
        QVERIFY(grid->property("contentY").toReal() > before);
        QTest::mouseRelease(ui.window, Qt::MiddleButton, Qt::NoModifier, at + QPoint(0, 90));
        QTRY_VERIFY(!autoScrolling(ui));

        // A double click starts a scroll with its first click and ends it with the second press, and leaves nothing up
        QTRY_VERIFY(!(at = cardNearTheMiddle(grid)).isNull());
        QTest::mouseDClick(ui.window, Qt::MiddleButton, Qt::NoModifier, at);
        QTest::qWait(300);
        QVERIFY(!autoScrolling(ui));
        QVERIFY(!ui.item(QStringLiteral("autoScrollOverlay"))->isVisible());

        // The card menu, opened from the keyboard
        QVERIFY(startAutoscroll(ui, grid, &at));
        grid->forceActiveFocus(Qt::TabFocusReason);
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QObject *menu = ui.popup(QStringLiteral("cardMenu"));
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("visible").toBool());
        QTRY_VERIFY(!autoScrolling(ui));
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());

        // Going back, as the mouse back button does
        QVERIFY(startAutoscroll(ui, grid, &at));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "goBackFromMouse"));
        QTRY_VERIFY(!autoScrolling(ui));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }

    // Nothing starts where nothing scrolls, nor on an editable text, where the middle button pastes
    void middleClickAutoscrollNeedsSomethingToScrollAndLeavesTextAlone()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *page = ui.item(QStringLiteral("serversPage"));
        QVERIFY(page);
        const auto *pageFlickable = page->property("flickable").value<QQuickItem *>();
        QVERIFY(pageFlickable);
        QVERIFY2(pageFlickable->property("contentHeight").toReal() <= pageFlickable->height() + 1,
                 "the Servers page does not scroll in this window");
        QQuickItem *marker = ui.item(QStringLiteral("autoScrollMarker"));
        QVERIFY(marker);
        const qreal unit = marker->width() / 2;
        // A page that does not scroll
        QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier,
                          QPoint(ui.window->width() / 2, ui.window->height() / 2));
        QTest::qWait(200);
        QVERIFY(!autoScrolling(ui));

        // A scrolling area with a text field above its body, over the page
        QQmlComponent component(&ui.engine);
        component.setData(
            "import QtQuick\nimport QtQuick.Controls as Controls\n"
            "Flickable {\n"
            "    x: 60; y: 60; width: 320; height: 240; z: 10\n"
            "    contentWidth: width; contentHeight: 2400; clip: true\n"
            "    Controls.TextField { objectName: \"probeField\"; x: 8; y: 8; width: 200\n"
            "        MouseArea { objectName: \"probeMiddle\"; anchors.fill: parent; "
            "acceptedButtons: Qt.MiddleButton; property int presses: 0; property int releases: 0; "
            "onPressed: presses++; onReleased: releases++ } }\n"
            "    Rectangle { objectName: \"probeBody\"; x: 8; y: 60; width: 200; height: 2000; "
            "color: \"gray\" }\n"
            "}",
            QUrl());
        std::unique_ptr<QObject> created(component.create());
        QVERIFY2(created, qPrintable(component.errorString()));
        auto *probe = qobject_cast<QQuickItem *>(created.get());
        QVERIFY(probe);
        probe->setParentItem(page);
        QQuickItem *body = Ui::itemIn(probe, QStringLiteral("probeBody"));
        QQuickItem *field = Ui::itemIn(probe, QStringLiteral("probeField"));
        QVERIFY(body && field);
        // A point near the top of each, where the area shows it before it is scrolled
        const auto nearTop = [](const QQuickItem *item) {
            return item->mapToScene(QPointF(20, 10)).toPoint();
        };

        // On the body it scrolls the area, and Escape ends it on a first page too
        const QPoint onBody = nearTop(body);
        QTest::mouseMove(ui.window, onBody);
        QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier, onBody);
        QTRY_VERIFY(autoScrolling(ui));
        movePointer(ui, onBody + QPoint(0, qRound(unit * 5)));
        QTRY_VERIFY(probe->property("contentY").toReal() > unit * 4);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!autoScrolling(ui));

        // On the text field of the same area it does nothing
        probe->setProperty("contentY", 0.0);
        QTRY_COMPARE(probe->property("contentY").toReal(), 0.0);
        const QPoint onField = nearTop(field);
        QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier, onField);
        QTest::qWait(200);
        QVERIFY(!autoScrolling(ui));
        // The press and its release reach the field, where a middle click pastes
        QQuickItem *middle = Ui::itemIn(probe, QStringLiteral("probeMiddle"));
        QVERIFY(middle);
        QCOMPARE(middle->property("presses").toInt(), 1);
        QCOMPARE(middle->property("releases").toInt(), 1);

        // And on the body once the area has nothing to scroll
        probe->setProperty("contentHeight", 100.0);
        QTRY_VERIFY(probe->property("contentHeight").toReal() < probe->height());
        QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier, onBody);
        QTest::qWait(200);
        QVERIFY(!autoScrolling(ui));
    }

    void theGenreDialogFiltersTheGrid()
    {
        Ui ui(m_home->path());
        ui.server.itemsByGenre.insert(kSciFi, QStringLiteral("items_genre_scifi"));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        auto *library = ui.controller.movies();
        QTRY_VERIFY(library->genreOptions()->available());
        // The footer buttons answer once the dialog is fully open
        QVERIFY(openFilterDialog(ui));
        QQuickItem *option = nullptr;
        QTRY_VERIFY((revealFilterEntry(ui, QStringLiteral("genreIds"), kSciFi),
                     (option = shownItem(ui, QStringLiteral("filterOption_genreIds_") + kSciFi))
                         != nullptr));
        QVERIFY(ui.showsText(QStringLiteral("Science Fiction")));
        ui.clickCenter(option);
        // The choice is a draft until Apply
        QTRY_COMPARE(option->property("selected").toBool(), true);
        QVERIFY(library->genreIds().isEmpty());
        QVERIFY(triggerAction(ui, QStringLiteral("filterApplyAction")));
        QTRY_COMPARE(library->genreIds(), QStringList({kSciFi}));
        QTRY_COMPARE(library->rowCount(), 2);
        // The dialog opens on what the model has: the row clicked again and Apply take the genre off
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY((revealFilterEntry(ui, QStringLiteral("genreIds"), kSciFi),
                     (option = shownItem(ui, QStringLiteral("filterOption_genreIds_") + kSciFi))
                         != nullptr));
        QTRY_COMPARE(option->property("selected").toBool(), true);
        ui.clickCenter(option);
        QTRY_COMPARE(option->property("selected").toBool(), false);
        QVERIFY(triggerAction(ui, QStringLiteral("filterApplyAction")));
        QTRY_VERIFY(library->genreIds().isEmpty());
        QTRY_VERIFY(!library->filtered());
    }

    void genreActionsAreHiddenWhenTheLibraryHasNoGenres()
    {
        Ui ui(m_home->path());
        ui.server.listingRawBody.insert(QStringLiteral("Filters"),
                                        QByteArrayLiteral("{\"Genres\":[]}"));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        auto *library = ui.controller.movies();
        QTRY_COMPARE(library->genreOptions()->status(), Kinefin::FilterOptionsModel::Ready);
        QTRY_COMPARE(library->status(), Kinefin::LibraryItemsModel::Ready);
        QVERIFY(!library->genreOptions()->available());
        QVERIFY(!ui.showsText(QStringLiteral("Browse by Genre")));
        QVERIFY(!ui.showsText(QStringLiteral("Filter by Genre…")));
    }

    void genreNamesStayPlainText()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>Noir</b> & <img src=\"http://evil.invalid/x.png\">");
        const QJsonArray genres{
            QJsonObject{{QStringLiteral("Id"), kSciFi}, {QStringLiteral("Name"), hostile}}};
        ui.server.listingRawBody.insert(
            QStringLiteral("Filters"),
            QJsonDocument(QJsonObject{{QStringLiteral("Genres"), genres}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_VERIFY(ui.controller.movies()->genreOptions()->available());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("filterDialog")), "open"));
        QTRY_VERIFY((revealFilterEntry(ui, QStringLiteral("genreIds"), kSciFi),
                     !ui.itemsWithText(hostile).isEmpty()));
        for (QQuickItem *label : ui.itemsWithText(hostile))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
        // The genre name never lands in a control's own text, where a mnemonic or markup could apply
        for (QQuickItem *holder : ui.itemsWithText(hostile))
            QVERIFY2(holder->inherits("QQuickText"), holder->metaObject()->className());
    }

    void genreRailsLoadAsTheyScrollAndShowAllFiltersTheGrid()
    {
        Ui ui(m_home->path());
        ui.server.generatedGenreTotal = 40;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        auto *library = ui.controller.movies();
        QTRY_VERIFY(library->genreOptions()->available());
        const int libraryDepth = ui.stackDepth();
        QQuickItem *browse = nullptr;
        QTRY_VERIFY((browse = [&]() -> QQuickItem * {
                        for (QQuickItem *candidate :
                             ui.itemsWithText(QStringLiteral("Browse by Genre"))) {
                            if (candidate->isVisible() && candidate->width() > 0)
                                return candidate;
                        }
                        return nullptr;
                    }())
                    != nullptr);
        ui.clickCenter(browse);
        QTRY_VERIFY(ui.item(QStringLiteral("genreRailsPage")) != nullptr);
        QCOMPARE(ui.stackDepth(), libraryDepth + 1);
        auto *rails = ui.controller.genreRails();
        QTRY_COMPARE(rails->status(), Kinefin::GenreRailsModel::Ready);
        QTRY_VERIFY(ui.item(QStringLiteral("genreRail_0")) != nullptr);
        // Only the rails in view ask for their items: the first page of genres is 20, the view shows a few
        QTRY_VERIFY(ui.server.itemsRoutes.size() >= 1);
        QTest::qWait(300);
        const int firstRoutes = ui.server.itemsRoutes.size();
        QVERIFY2(firstRoutes < 20, qPrintable(QString::number(firstRoutes)));
        QQuickItem *railList = ui.item(QStringLiteral("genreRailsList"));
        QVERIFY(railList);
        QVERIFY(QMetaObject::invokeMethod(railList, "positionViewAtEnd"));
        QTRY_VERIFY(ui.server.itemsRoutes.size() > firstRoutes);
        // The next page of genres follows the end of the list
        QTRY_VERIFY(rails->rowCount() > 20);
        // Show All on the first rail returns to the grid filtered by that genre
        QVERIFY(QMetaObject::invokeMethod(railList, "positionViewAtBeginning"));
        QQuickItem *showAll = nullptr;
        QTRY_VERIFY((showAll = [&]() -> QQuickItem * {
                        for (QQuickItem *candidate : ui.itemsWithText(QStringLiteral("Show All"))) {
                            if (candidate->isVisible() && candidate->width() > 0
                                && candidate->mapToScene(QPointF(0, 0)).y() > 0)
                                return candidate;
                        }
                        return nullptr;
                    }())
                    != nullptr);
        const QString firstGenre =
            rails->data(rails->index(0), Kinefin::GenreRailsModel::GenreIdRole).toString();
        QVERIFY(ui.revealAndClickUntil(ui.item(QStringLiteral("genreRailsPage")), showAll,
                                       [&] { return ui.stackDepth() == libraryDepth; }));
        QTRY_COMPARE(library->genreIds(), QStringList({firstGenre}));
        QVERIFY(ui.item(QStringLiteral("libraryPage")) != nullptr);
        // The library page is current again and its toolbar builds its items: tearing the window down meanwhile makes Kirigami warn
        QTest::qWait(1000);
    }

    void aFailedRailShowsItsOwnRetry()
    {
        Ui ui(m_home->path());
        ui.server.generatedGenreTotal = 2;
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        ui.server.listingStatus.remove(QStringLiteral("Items"));
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_VERIFY(ui.controller.movies()->genreOptions()->available());
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
        QVERIFY(QMetaObject::invokeMethod(
            ui.engine.rootObjects().constFirst(), "openGenres",
            Q_ARG(QVariant, QVariant::fromValue(ui.item(QStringLiteral("libraryPage"))))));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load this genre"), false));
        QVERIFY(!ui.showsText(QStringLiteral("Could not load the genres"), false));
        ui.server.listingStatus.clear();
        // One Retry per failed rail: each click reloads one rail and removes its box
        const auto retryButtons = [&ui] {
            QList<QQuickItem *> found;
            for (QQuickItem *candidate : allItems(ui.item(QStringLiteral("genreRailsPage")))) {
                if (candidate->metaObject()->indexOfMethod("click()") >= 0
                    && candidate->property("text").toString() == QStringLiteral("Retry")
                    && candidate->isVisible() && candidate->width() > 0)
                    found.append(candidate);
            }
            return found;
        };
        // The page slides in first: a click before it holds still lands beside its target
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_COMPARE(retryButtons().size(), 2);
        for (int remaining = 2; remaining > 0; --remaining) {
            QTRY_COMPARE(retryButtons().size(), remaining);
            ui.clickCenter(retryButtons().constFirst());
            QTRY_VERIFY(retryButtons().size() < remaining);
        }
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Could not load this genre"), false));
        QTRY_VERIFY(ui.item(QStringLiteral("genreRailRow_0")) != nullptr);
    }

    void downWalksTheGenreRails()
    {
        Ui ui(m_home->path());
        ui.server.generatedGenreTotal = 6;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QVERIFY(ui.controller.openGenreRails(ui.controller.movies()));
        QVERIFY(QMetaObject::invokeMethod(
            ui.engine.rootObjects().constFirst(), "openGenres",
            Q_ARG(QVariant, QVariant::fromValue(ui.item(QStringLiteral("libraryPage"))))));
        QQuickItem *first = nullptr;
        QTRY_VERIFY((first = ui.item(QStringLiteral("genreRailRow_0"))) != nullptr);
        QTRY_VERIFY(listBuilt(first));
        QTRY_COMPARE(ui.controller.genreRails()
                         ->data(ui.controller.genreRails()->index(1),
                                Kinefin::GenreRailsModel::RailStatusRole)
                         .toInt(),
                     int(Kinefin::GenreRailsModel::RailReady));
        QTRY_VERIFY(ui.item(QStringLiteral("genreRailRow_1")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(first, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(first->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QQuickItem *second = ui.item(QStringLiteral("genreRailRow_1"));
        QVERIFY(second);
        QTRY_VERIFY(second->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(first->hasActiveFocus());
    }

    void theFilterDialogOffersTheFacetsOfTheScope()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        // The tags are a facet like the genres, between them and the ratings
        QTRY_COMPARE(facetTitles(ui),
                     (QStringList{QStringLiteral("Status"), QStringLiteral("Features"),
                                  QStringLiteral("Video Quality"), QStringLiteral("Video Type"),
                                  QStringLiteral("Genres"), QStringLiteral("Tags"),
                                  QStringLiteral("Ratings"), QStringLiteral("Years")}));
        QCOMPARE(facetKeys(ui), (QStringList{QStringLiteral("status"), QStringLiteral("features"),
                                             QStringLiteral("quality"), QStringLiteral("videoType"),
                                             QStringLiteral("genres"), QStringLiteral("tags"),
                                             QStringLiteral("ratings"), QStringLiteral("years")}));
        // The open dialog lists them, one entry each, with Status showing
        QVERIFY(openFilterDialog(ui));
        QObject *facetList = ui.popup(QStringLiteral("filterFacetList"));
        QVERIFY(facetList);
        QTRY_COMPARE(facetList->property("count").toInt(), 8);
        for (const QString &key : facetKeys(ui))
            QTRY_VERIFY2(shownItem(ui, QStringLiteral("filterFacet_") + key) != nullptr,
                         qPrintable(key));
        // Every entry has a symbolic icon of its own kind: all or none, as the HIG asks of a list
        const QStringList icons = facetField(ui, QStringLiteral("icon"));
        QCOMPARE(icons.size(), 8);
        for (const QString &icon : icons)
            QVERIFY2(icon.endsWith(QLatin1String("-symbolic")), qPrintable(icon));
        QCOMPARE(QSet<QString>(icons.cbegin(), icons.cend()).size(), 8);
        QCOMPARE(currentFacetOf(ui), QStringLiteral("status"));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_played_Played")) != nullptr);
        // The tag rows come with their facet
        QVERIFY(!ui.item(QStringLiteral("filterOption_tags_0")));
    }

    void theFilterDialogBuildsItsRowsOnlyWhileItShows()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_COMPARE(ui.controller.movies()->filterOptions()->legacyStatus(),
                     Kinefin::FilterOptionsModel::Ready);
        // The page creates the dialog with it; a closed popup is out of the scene, so the lists are looked up as objects
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QObject *list = ui.popup(QStringLiteral("filterOptionsList"));
        QObject *facetList = ui.popup(QStringLiteral("filterFacetList"));
        QVERIFY(dialog && list && facetList);
        QCOMPARE(list->property("count").toInt(), 0);
        QCOMPARE(facetList->property("count").toInt(), 0);
        // The rows come with the opening, and the dialog has its full height from its first frame
        QList<qreal> heights;
        const QMetaObject::Connection frames =
            QObject::connect(ui.window, &QQuickWindow::frameSwapped, ui.window, [&] {
                if (dialog->property("visible").toBool())
                    heights << dialog->property("height").toReal();
            });
        QVERIFY(openFilterDialog(ui));
        QObject::disconnect(frames);
        QVERIFY(list->property("count").toInt() > 0);
        QVERIFY(facetList->property("count").toInt() > 0);
        QVERIFY(!heights.isEmpty());
        for (const qreal height : std::as_const(heights))
            QCOMPARE(height, dialog->property("height").toReal());
        // Whatever the facet, the dialog keeps its height
        const qreal height = dialog->property("height").toReal();
        for (const QString &key : {QStringLiteral("genres"), QStringLiteral("tags"),
                                   QStringLiteral("years"), QStringLiteral("status")}) {
            QVERIFY2(showFacet(ui, key), qPrintable(key));
            QTRY_VERIFY2(list->property("count").toInt() > 0, qPrintable(key));
            QCOMPARE(dialog->property("height").toReal(), height);
        }
        // Closed, the rows go
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(list->property("count").toInt(), 0);
        QCOMPARE(facetList->property("count").toInt(), 0);
        // Opened again while it is still closing, the rows stay
        QVERIFY(openFilterDialog(ui));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::qWait(500);
        QVERIFY(dialog->property("visible").toBool());
        QVERIFY(list->property("count").toInt() > 0);
        QVERIFY(facetList->property("count").toInt() > 0);
    }

    void aSeriesLibraryOffersItsStatusAndNoVideoQuality()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("tvTab")));
        auto *shows = ui.controller.shows();
        QTRY_VERIFY(shows->filterOptions()->available());
        QTRY_VERIFY(shows->filterOptions()->tagsAvailable());
        QTRY_COMPARE(shows->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QTRY_COMPARE(facetTitles(ui),
                     (QStringList{QStringLiteral("Status"), QStringLiteral("Features"),
                                  QStringLiteral("Series Status"), QStringLiteral("Genres"),
                                  QStringLiteral("Tags"), QStringLiteral("Ratings"),
                                  QStringLiteral("Years")}));
    }

    void ratingsAndYearsAreHiddenWithoutTheLegacyEndpoint()
    {
        Ui ui(m_home->path());
        ui.server.listingStatus.insert(QStringLiteral("FiltersLegacy"), 404);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(),
                     Kinefin::FilterOptionsModel::Unavailable);
        QTRY_VERIFY(movies->filterOptions()->available());
        QTRY_VERIFY(facetTitles(ui).contains(QStringLiteral("Genres")));
        QVERIFY(facetTitles(ui).contains(QStringLiteral("Tags")));
        QVERIFY(!facetTitles(ui).contains(QStringLiteral("Ratings")));
        QVERIFY(!facetTitles(ui).contains(QStringLiteral("Years")));
        QVERIFY(!facetTitles(ui).contains(QStringLiteral("Ratings and Years")));
    }

    void aFilterChosenInTheDialogReachesTheServer()
    {
        Ui ui(m_home->path());
        ui.server.itemsByGenre.insert(kSciFi, QStringLiteral("items_genre_scifi"));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QVERIFY(openFilterDialog(ui));
        QQuickItem *unplayed = nullptr;
        QQuickItem *played = nullptr;
        QTRY_VERIFY((unplayed = shownItem(ui, QStringLiteral("filterOption_played_Unplayed")))
                    != nullptr);
        QTRY_VERIFY((played = shownItem(ui, QStringLiteral("filterOption_played_Played")))
                    != nullptr);
        ui.clickCenter(unplayed);
        QTRY_VERIFY(unplayed->property("selected").toBool());
        // Played and Unplayed exclude each other
        ui.clickCenter(played);
        QTRY_VERIFY(played->property("selected").toBool());
        QVERIFY(!unplayed->property("selected").toBool());
        ui.clickCenter(unplayed);
        QTRY_VERIFY(unplayed->property("selected").toBool());
        QVERIFY(!played->property("selected").toBool());
        QVERIFY(toggleOption(ui, QStringLiteral("is4K"), true));
        QVERIFY(toggleOption(ui, QStringLiteral("features"), QStringLiteral("Subtitles")));
        QVERIFY(toggleOption(ui, QStringLiteral("genreIds"), kSciFi));
        // The choices are a draft: nothing reaches the model, or the server, before Apply
        QVERIFY(!movies->filtered());
        QVERIFY(triggerAction(ui, QStringLiteral("filterApplyAction")));
        QTRY_VERIFY(movies->filtered());
        QCOMPARE(movies->filterState().played, Kinefin::PlayedState::Unplayed);
        QVERIFY(movies->filterState().is4K);
        QVERIFY(movies->filterState().features.testFlag(Kinefin::LibraryFeature::Subtitles));
        QCOMPARE(movies->genreIds(), QStringList({kSciFi}));
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        const QUrlQuery query = lastItemsQuery(ui);
        QVERIFY(query.queryItemValue(QStringLiteral("filters"))
                    .split(QLatin1Char(','))
                    .contains(QStringLiteral("IsUnplayed")));
        QCOMPARE(query.queryItemValue(QStringLiteral("is4K")), QStringLiteral("true"));
        QCOMPARE(query.queryItemValue(QStringLiteral("hasSubtitles")), QStringLiteral("true"));
        QCOMPARE(query.queryItemValue(QStringLiteral("genreIds")), kSciFi);
        // Clear in the dialog empties the draft, and Apply then clears the model
        QVERIFY(openFilterDialog(ui));
        QVERIFY(triggerAction(ui, QStringLiteral("filterClearAction")));
        QVERIFY(triggerAction(ui, QStringLiteral("filterApplyAction")));
        QTRY_VERIFY(!movies->filtered());
    }

    void theFooterButtonsOfTheFilterDialogApplyAndClear()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *movies = ui.controller.movies();
        QVERIFY(openFilterDialog(ui));
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Unplayed")));
        // The buttons as the user meets them; the message says what is wrong with them when there is none to click
        QVERIFY2(clickActionButtonWhenReady(ui, QStringLiteral("filterApplyAction")),
                 qPrintable(describeButtons(ui)));
        QTRY_COMPARE(movies->filterState().played, Kinefin::PlayedState::Unplayed);
        QVERIFY(openFilterDialog(ui));
        QVERIFY2(clickActionButtonWhenReady(ui, QStringLiteral("filterClearAction")),
                 qPrintable(describeButtons(ui)));
        QVERIFY2(clickActionButtonWhenReady(ui, QStringLiteral("filterApplyAction")),
                 qPrintable(describeButtons(ui)));
        QTRY_VERIFY(!movies->filtered());
    }

    // Filters kept under a name: saved from the draft, put on the list from the dialog, renamed and deleted with an undo; a name is plain text and a taken one asks to replace
    void theFilterDialogSavesAppliesRenamesAndDeletesFilters()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = shownItem(ui, QStringLiteral("filterSavedButton"))) != nullptr);
        QCOMPARE(movies->filterKind(), QStringLiteral("movies"));
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Unplayed")));

        QObject *saved = ui.popup(QStringLiteral("savedFiltersDialog"));
        QVERIFY(saved);
        ui.clickCenter(button);
        QTRY_VERIFY(saved->property("opened").toBool());
        QQuickItem *empty = ui.item(QStringLiteral("savedFiltersEmpty"));
        QVERIFY(empty && empty->isVisible());
        QQuickItem *name = ui.item(QStringLiteral("savedFilterName"));
        QQuickItem *save = ui.item(QStringLiteral("savedFilterSave"));
        QVERIFY(name && save);
        // Nothing is saved without a name
        QVERIFY(!save->isEnabled());
        QVERIFY(name->setProperty("text", QStringLiteral("  <b>Unwatched</b> & new  ")));
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(save, "click"));
        QTRY_VERIFY(!empty->isVisible());
        const auto sets = [&] { return ui.controller.savedFilters(QStringLiteral("movies")); };
        QCOMPARE(sets().size(), 1);
        // The name is the text as typed, trimmed, and shown as plain text
        const QString typed = QStringLiteral("<b>Unwatched</b> & new");
        QCOMPARE(sets().constFirst().toMap().value(QStringLiteral("name")).toString(), typed);
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("savedFilter_0"))) != nullptr);
        QCOMPARE(row->property("modelData").toMap().value(QStringLiteral("name")).toString(),
                 typed);
        for (QQuickItem *label : allItems(row)) {
            if (label->inherits("QQuickText") && label->isVisible())
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QCOMPARE(name->property("text").toString(), QString());

        // The same name again is taken: the box says so and Replace writes over it
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Unplayed")));
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Played")));
        QVERIFY(name->setProperty("text", typed.toUpper()));
        QTRY_VERIFY(save->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(save, "click"));
        const QQuickItem *problem = nullptr;
        QTRY_VERIFY((problem = shownItem(ui, QStringLiteral("savedFiltersProblem"))) != nullptr);
        QCOMPARE(sets().size(), 1);
        QVERIFY(ui.clickButton(QStringLiteral("Replace")));
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("savedFiltersProblem")));
        QCOMPARE(sets().size(), 1);

        // A set goes on the list and both dialogs close; the sort and the rest stay
        movies->setSortBy(QStringLiteral("DateCreated"));
        QVERIFY(!movies->filtered());
        // The rows are new after the write
        QTRY_VERIFY((row = ui.item(QStringLiteral("savedFilter_0"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(row, "click"));
        QTRY_VERIFY(!saved->property("visible").toBool());
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(movies->filterState().played, Kinefin::PlayedState::Played);
        QCOMPARE(movies->sortBy(), QStringLiteral("DateCreated"));

        // Rename, with the name checked
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY((button = shownItem(ui, QStringLiteral("filterSavedButton"))) != nullptr);
        ui.clickCenter(button);
        QTRY_VERIFY(saved->property("opened").toBool());
        QQuickItem *rename = nullptr;
        QTRY_VERIFY((rename = ui.item(QStringLiteral("savedFilterRename_0"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(rename, "click"));
        // The name turns into a field in its row: no dialog over the dialog
        QQuickItem *field = nullptr;
        QTRY_VERIFY((field = shownItem(ui, QStringLiteral("savedFilterRenameField"))) != nullptr);
        QTRY_VERIFY(field->hasActiveFocus());
        // A replace keeps the name as it was typed the second time
        QCOMPARE(field->property("text").toString(), typed.toUpper());
        // Escape ends the rename and leaves the dialog open
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("savedFilterRenameField")));
        QVERIFY(saved->property("opened").toBool());
        QCOMPARE(sets().constFirst().toMap().value(QStringLiteral("name")).toString(),
                 typed.toUpper());
        // F2 on the list starts it again; Return keeps the new name
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("savedFiltersList")),
                                          "forceActiveFocus"));
        QTest::keyClick(ui.window, Qt::Key_F2);
        QTRY_VERIFY((field = shownItem(ui, QStringLiteral("savedFilterRenameField"))) != nullptr);
        QVERIFY(field->setProperty("text", QStringLiteral("Seen already")));
        QVERIFY(QMetaObject::invokeMethod(field, "accepted"));
        QTRY_COMPARE(sets().constFirst().toMap().value(QStringLiteral("name")).toString(),
                     QStringLiteral("Seen already"));
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("savedFilterRenameField")));

        // Delete offers Undo in the dialog, which a modal dialog's keys can reach
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("savedFilterDelete_0")), "click"));
        QTRY_VERIFY(sets().isEmpty());
        QTRY_VERIFY(empty->isVisible());
        QTRY_VERIFY(shownItem(ui, QStringLiteral("savedFiltersRemoved")) != nullptr);
        QVERIFY(ui.clickButton(QStringLiteral("Undo")));
        QTRY_COMPARE(sets().size(), 1);
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("savedFiltersRemoved")));
        QCOMPARE(sets().constFirst().toMap().value(QStringLiteral("name")).toString(),
                 QStringLiteral("Seen already"));
        QVERIFY(!ui.controller.undoRemoveSavedFilters());
    }

    // The way into the saved filters is under the facet list: Down from the last facet and Up from it are its keys, and Tab goes from the list to the pane as before
    void theSavedFiltersButtonIsReachedByTheArrowKeysAndNotByTab()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.controller.movies()->filterOptions()->available());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QQuickItem *facetList = ui.item(QStringLiteral("filterFacetList"));
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = shownItem(ui, QStringLiteral("filterSavedButton"))) != nullptr);
        QVERIFY(dialog && facetList);
        QTRY_VERIFY(facetList->hasActiveFocus());
        // On the last facet Down moves on to the button, and Up comes back to the list
        QVERIFY(QMetaObject::invokeMethod(dialog, "openFacet",
                                          Q_ARG(QVariant, QStringLiteral("years"))));
        QVERIFY(QMetaObject::invokeMethod(facetList, "forceActiveFocus"));
        QCOMPARE(currentFacetOf(ui), QStringLiteral("years"));
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(button->hasActiveFocus());
        QCOMPARE(currentFacetOf(ui), QStringLiteral("years"));
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(facetList->hasActiveFocus());
        // Tab goes to the pane, not to the button
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QVERIFY(!button->hasActiveFocus());
        QVERIFY(!facetList->hasActiveFocus());
        // Return on the button opens the dialog, and Escape closes it alone
        QVERIFY(QMetaObject::invokeMethod(button, "forceActiveFocus"));
        QObject *saved = ui.popup(QStringLiteral("savedFiltersDialog"));
        QVERIFY(saved);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(saved->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!saved->property("visible").toBool());
        QVERIFY(dialog->property("opened").toBool());
    }

    // Saved Filters is the last row of the dialog: in the left column, under the facet list and level with the buttons, and the line between the facets and their values runs unbroken down to the bottom edge of the dialog
    void theSavedFiltersButtonSitsLevelWithTheButtonsUnderTheFacetList()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.controller.movies()->filterOptions()->available());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        const QQuickItem *facetList = nullptr;
        const QQuickItem *button = nullptr;
        const QQuickItem *upper = nullptr;
        const QQuickItem *lower = nullptr;
        QTRY_VERIFY((facetList = shownItem(ui, QStringLiteral("filterFacetList"))) != nullptr);
        QTRY_VERIFY((button = shownItem(ui, QStringLiteral("filterSavedButton"))) != nullptr);
        QTRY_VERIFY((upper = shownItem(ui, QStringLiteral("filterFacetSeparator"))) != nullptr);
        QTRY_VERIFY((lower = shownItem(ui, QStringLiteral("filterButtonsSeparator"))) != nullptr);
        QQuickItem *apply = nullptr;
        for (QQuickItem *candidate : filterFooterItems(ui)) {
            if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible()
                && candidate->property("text").toString() == QStringLiteral("Apply"))
                apply = candidate;
        }
        QVERIFY(apply);
        const QRectF list = sceneRect(facetList);
        const QRectF saved = sceneRect(button);
        const QRectF buttons = sceneRect(apply);
        // In the left column, under the list, and on the same row as the buttons, which are on the right of it
        QVERIFY(saved.left() >= list.left() - 0.5 && saved.right() <= list.right() + 0.5);
        QVERIFY(saved.top() >= list.bottom() - 0.5);
        QVERIFY(qAbs(saved.center().y() - buttons.center().y()) < gridUnitOf(ui) / 2);
        QVERIFY(buttons.left() > list.right());
        // One line from the title bar to the bottom edge: the two parts meet at the same x
        const QRectF top = sceneRect(upper);
        const QRectF bottom = sceneRect(lower);
        QVERIFY(qAbs(top.center().x() - bottom.center().x()) < 0.5);
        QVERIFY(qAbs(top.bottom() - bottom.top()) < 1);
        const qreal dialogBottom =
            dialog->property("y").toReal() + dialog->property("height").toReal();
        QVERIFY(dialogBottom - bottom.bottom() < 2);
    }

    // The Favorites pages filter the session's snapshot and keep nothing: their dialog has no saved filters
    void theFavoritesFilterDialogHasNoSavedFilters()
    {
        Ui ui(m_home->path());
        auto data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            favoritesOfType(QStringLiteral("Movie"), QStringLiteral("Movie"), 101, 3);
        serveFavorites(ui, data);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openFavorites(ui));
        QTRY_VERIFY(favoritesRowShows(ui, QStringLiteral("Movie")));
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterFacetList")) != nullptr);
        QQuickItem *button = ui.item(QStringLiteral("filterSavedButton"));
        QVERIFY(button);
        QVERIFY(!button->isVisible());
    }

    // The dialog opens on its facet list: Up and Down change the facet, Tab or Right go into the pane, Shift+Tab or Left come back, Space switches a value and Return applies from anywhere
    void theFilterDialogKeysMoveBetweenFacetsAndValues()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QVERIFY(!movies->filtered());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QQuickItem *facetList = ui.item(QStringLiteral("filterFacetList"));
        QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
        QVERIFY(dialog && facetList && list);
        const auto played = [&] {
            return dialog->property("draft").toMap().value(QStringLiteral("played")).toString();
        };
        const auto facetCount = [&](const QString &key) -> QString {
            QQuickItem *entry = ui.item(QStringLiteral("filterFacet_") + key);
            const QQuickItem *label =
                entry ? Ui::itemIn(entry, QStringLiteral("filterFacetCount")) : nullptr;
            return label && label->isVisible() ? label->property("text").toString() : QString();
        };

        // It opens with the facet list focused on Status
        QTRY_VERIFY(facetList->hasActiveFocus());
        QCOMPARE(currentFacetOf(ui), QStringLiteral("status"));

        // Up and Down change the facet and the pane follows; Up on the first one stays
        QTest::keyClick(ui.window, Qt::Key_Up);
        QCOMPARE(currentFacetOf(ui), QStringLiteral("status"));
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(currentFacetOf(ui), QStringLiteral("features"));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_features_Subtitles")) != nullptr);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_COMPARE(currentFacetOf(ui), QStringLiteral("status"));
        QVERIFY(facetList->hasActiveFocus());

        // Right goes into the values of a facet that has no search field; Space switches the current one and the dialog stays open
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        QCOMPARE(played(), QStringLiteral("Any"));
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_COMPARE(played(), QStringLiteral("Played"));
        QVERIFY(dialog->property("opened").toBool());
        // Left comes back to the facet list, which counts the value
        QTest::keyClick(ui.window, Qt::Key_Left);
        QTRY_VERIFY(facetList->hasActiveFocus());
        QTRY_COMPARE(facetCount(QStringLiteral("status")), QStringLiteral("1"));
        QCOMPARE(currentFacetOf(ui), QStringLiteral("status"));

        // Down to Genres, which has a search field: Tab and Right go to it, Down from it enters the values
        for (const QString &key : {QStringLiteral("features"), QStringLiteral("quality"),
                                   QStringLiteral("videoType"), QStringLiteral("genres")}) {
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_COMPARE(currentFacetOf(ui), key);
        }
        QQuickItem *field = nullptr;
        QTRY_VERIFY((field = shownItem(ui, QStringLiteral("filterSearch"))) != nullptr);
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(field->hasActiveFocus());
        // Shift+Tab goes back to the facet list, Right goes to the field again
        QTest::keyClick(ui.window, Qt::Key_Backtab, Qt::ShiftModifier);
        QTRY_VERIFY(facetList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        // End, Home, Page Down and Page Up walk a long list in strides
        const int last = list->property("count").toInt() - 1;
        QVERIFY(last > 0);
        QTest::keyClick(ui.window, Qt::Key_End);
        QTRY_COMPARE(list->property("currentIndex").toInt(), last);
        QTest::keyClick(ui.window, Qt::Key_Home);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        QTest::keyClick(ui.window, Qt::Key_PageDown);
        QTRY_VERIFY(list->property("currentIndex").toInt() > 0);
        QTest::keyClick(ui.window, Qt::Key_PageUp);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        // Up on the first value returns to the field
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(field->hasActiveFocus());
        // Left in the list goes back to the facet list
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Left);
        QTRY_VERIFY(facetList->hasActiveFocus());

        // Return applies from the facet list, and nothing was applied before
        QVERIFY(!movies->filtered());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_VERIFY(movies->filtered());
        QCOMPARE(movies->filterState().played, Kinefin::PlayedState::Played);

        // Return applies from the values, and from the field, as well
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY(facetList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY(facetList->hasActiveFocus());
        QVERIFY(showFacet(ui, QStringLiteral("genres")));
        QQuickItem *genreField = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(genreField);
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(genreField->hasActiveFocus());
        // "/" is text in the field, not the Search shortcut
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
        QTRY_COMPARE(genreField->property("text").toString(), QStringLiteral("/"));
        QVERIFY(!ui.searchPopupOpen());
        QVERIFY(dialog->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Backspace);
        QTRY_COMPARE(genreField->property("text").toString(), QString());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("opened").toBool());
    }

    void aFilterValueThatWouldMakeTheQueryTooLongIsBlocked()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        const QString tag = QStringLiteral("restored-master");
        // A tag row is named by its place in the list, not by its text
        QString rowName;
        QTRY_VERIFY([&] {
            for (const QVariant &entry : optionRowsOf(ui)) {
                const QVariantMap row = entry.toMap();
                if (row.value(QStringLiteral("facet")).toString() == QLatin1String("tags")
                    && row.value(QStringLiteral("value")).toString() == tag)
                    rowName = QStringLiteral("filterOption_")
                              + row.value(QStringLiteral("key")).toString();
            }
            return !rowName.isEmpty();
        }());
        const QString hint = QStringLiteral("Too many filters selected: remove one to add this");
        // The tag is a row of the Tags facet, which shows; the row is looked up on every wait: a changed draft may rebuild it
        QQuickItem *option = nullptr;
        const auto rowShown = [&] {
            revealTag(ui, tag);
            return (option = shownItem(ui, rowName)) != nullptr;
        };
        QTRY_VERIFY(rowShown());
        QVERIFY(!option->property("blocked").toBool());
        QVERIFY(option->isEnabled());
        QVERIFY(!ui.showsText(hint));
        // A draft that leaves no room for the tag
        Kinefin::LibraryFilterState full = tagsFillingTheQuery(*movies);
        QVERIFY(!full.tags.isEmpty());
        Kinefin::LibraryFilterState withTag = full;
        withTag.tags.append(tag);
        QVERIFY(!movies->filtersFit(Kinefin::LibraryItemsModel::filtersToVariant(withTag)));
        QVERIFY(dialog->setProperty("draft", Kinefin::LibraryItemsModel::filtersToVariant(full)));
        QTRY_VERIFY(rowShown() && option->property("blocked").toBool());
        QVERIFY(!option->isEnabled());
        QCOMPARE(option->property("hint").toString(), hint);
        QTRY_VERIFY(ui.showsText(hint));
        // Neither a click nor the toggle of the dialog adds it
        const auto draftTags = [&] {
            return dialog->property("draft").toMap().value(QStringLiteral("tags")).toList();
        };
        QCOMPARE(draftTags().size(), full.tags.size());
        ui.clickCenter(option);
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), tag));
        QCOMPARE(draftTags().size(), full.tags.size());
        QVERIFY(!draftTags().contains(tag));
        QVERIFY(!option->property("selected").toBool());
        // Taking one tag off makes room again
        Kinefin::LibraryFilterState fewer = full;
        // As many tags off as it takes for this one to fit
        const auto fitsWithTag = [&] {
            Kinefin::LibraryFilterState probe = fewer;
            probe.tags.append(tag);
            return movies->filtersFit(Kinefin::LibraryItemsModel::filtersToVariant(probe));
        };
        while (!fewer.tags.isEmpty() && !fitsWithTag())
            fewer.tags.removeFirst();
        QVERIFY(fitsWithTag());
        QVERIFY(dialog->setProperty("draft", Kinefin::LibraryItemsModel::filtersToVariant(fewer)));
        QTRY_VERIFY(rowShown() && !option->property("blocked").toBool());
        QVERIFY(option->isEnabled());
        QTRY_VERIFY(!ui.showsText(hint));
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), tag));
        QTRY_VERIFY(rowShown() && option->property("selected").toBool());
    }

    void aChoiceThatIsNoListIsBlockedWhenTheQueryHasNoRoomForIt()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        const QString hint = QStringLiteral("Too many filters selected: remove one to add this");
        const QString rowName = QStringLiteral("filterOption_played_Played");
        QQuickItem *option = nullptr;
        const auto rowShown = [&] {
            revealFilterEntry(ui, QStringLiteral("played"), QStringLiteral("Played"));
            return (option = shownItem(ui, rowName)) != nullptr;
        };
        QTRY_VERIFY(rowShown());
        QVERIFY(!option->property("blocked").toBool());

        // A draft that leaves no room for the status filter, as a saved view at the limit does
        Kinefin::LibraryFilterState full = tagsFillingTheQuery(*movies);
        QVERIFY(!full.tags.isEmpty());
        Kinefin::LibraryFilterState played = full;
        played.played = Kinefin::PlayedState::Played;
        QVERIFY(!movies->filtersFit(Kinefin::LibraryItemsModel::filtersToVariant(played)));
        QVERIFY(dialog->setProperty("draft", Kinefin::LibraryItemsModel::filtersToVariant(full)));
        QTRY_VERIFY(rowShown() && option->property("blocked").toBool());
        QVERIFY(!option->isEnabled());
        QCOMPARE(option->property("hint").toString(), hint);
        QTRY_VERIFY(ui.showsText(hint));
        // Neither a click nor the toggle of the dialog switches it
        ui.clickCenter(option);
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Played")));
        QCOMPARE(dialog->property("draft").toMap().value(QStringLiteral("played")).toString(),
                 QStringLiteral("Any"));
        QVERIFY(!option->property("selected").toBool());

        // Without the tags there is room again
        QVERIFY(dialog->setProperty(
            "draft", Kinefin::LibraryItemsModel::filtersToVariant(Kinefin::LibraryFilterState{})));
        QTRY_VERIFY(rowShown() && !option->property("blocked").toBool());
        QVERIFY(option->isEnabled());
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Played")));
        QTRY_VERIFY(rowShown() && option->property("selected").toBool());
    }

    void theTagsFacetListsTheFirstTagsAndItsSearchFindsTheOthers()
    {
        Ui ui(m_home->path());
        QJsonArray tags;
        for (int i = 0; i < 350; ++i)
            tags.append(QStringLiteral("tag %1").arg(i, 3, 10, QLatin1Char('0')));
        ui.server.listingRawBody.insert(
            QStringLiteral("Filters"),
            QJsonDocument(QJsonObject{{QStringLiteral("Genres"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Id"), kSciFi},
                                           {QStringLiteral("Name"), QStringLiteral("Sci-Fi")}}}},
                                      {QStringLiteral("Tags"), tags}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        // The model keeps every tag, the dialog lists the first 300 and says how many it leaves out
        QCOMPARE(movies->filterOptions()->tagCount(), 350);
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        // The tag rows come with the facet that holds them: Status has none
        QVERIFY(!ui.item(QStringLiteral("filterOption_tags_0")));
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        const auto rows = [&] { return optionRowsOf(ui); };
        const auto note = [&] { return dialog->property("note").toString(); };
        const auto draftTags = [&] {
            return dialog->property("draft").toMap().value(QStringLiteral("tags")).toStringList();
        };
        QCOMPARE(rows().size(), 300);
        QCOMPARE(note(), QStringLiteral("50 more tags: use the search to find them"));

        // The field says what it searches for assistive technology; the first tag rows and the note are plain text
        QQuickItem *field = nullptr;
        const auto fieldShown = [&] {
            return (field = shownItem(ui, QStringLiteral("filterSearch"))) != nullptr;
        };
        QTRY_VERIFY(fieldShown());
        QVERIFY(!accessibleNameOf(field).isEmpty());
        QCOMPARE(QQmlProperty(field, QStringLiteral("Accessible.description"), qmlContext(field))
                     .read()
                     .toString(),
                 QStringLiteral("Tags"));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_tags_0")) != nullptr);
        const QQuickItem *noteLabel = shownItem(ui, QStringLiteral("filterTagsNote"));
        QVERIFY(noteLabel);
        QCOMPARE(noteLabel->property("textFormat").toInt(), int(Qt::PlainText));
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("tag 000"))) {
            QVERIFY2(label->inherits("QQuickText"), qPrintable(Ui::describe(label)));
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        }

        // The search is case-insensitive and reaches the tags beyond the first 300
        QVERIFY(field->setProperty("text", QStringLiteral("TAG 33")));
        QTRY_COMPARE(rows().size(), 10);
        QCOMPARE(rows().constFirst().toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("tag 330"));
        QCOMPARE(rows().constFirst().toMap().value(QStringLiteral("key")).toString(),
                 QStringLiteral("tags_330"));
        QVERIFY(note().isEmpty());
        QTRY_VERIFY(fieldShown() && shownItem(ui, QStringLiteral("filterOption_tags_330")));
        QTRY_VERIFY(!ui.item(QStringLiteral("filterOption_tags_0")));

        // A checked tag stays listed and checked when a search no longer matches it
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("tag 335")));
        QCOMPARE(draftTags(), QStringList{QStringLiteral("tag 335")});
        QVERIFY(field->setProperty("text", QStringLiteral("nothing like it")));
        QTRY_COMPARE(rows().size(), 1);
        QCOMPARE(rows().constFirst().toMap().value(QStringLiteral("value")).toString(),
                 QStringLiteral("tag 335"));
        QCOMPARE(draftTags(), QStringList{QStringLiteral("tag 335")});
        QVERIFY(note().isEmpty());

        // Unchecked and searched again, nothing is left and the note says so
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("tag 335")));
        QVERIFY(draftTags().isEmpty());
        QVERIFY(field->setProperty("text", QStringLiteral("still nothing")));
        QTRY_COMPARE(rows().size(), 0);
        QCOMPARE(note(), QStringLiteral("No values match the search"));
        // It is a placeholder in the middle of the pane, not a line under it
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterNoMatch")) != nullptr);
        QVERIFY(!shownItem(ui, QStringLiteral("filterTagsNote")));

        // Without a search the first 300 are back
        QVERIFY(field->setProperty("text", QString()));
        QTRY_COMPARE(rows().size(), 300);
        QTRY_VERIFY(!shownItem(ui, QStringLiteral("filterNoMatch")));
        QCOMPARE(note(), QStringLiteral("50 more tags: use the search to find them"));
    }

    void theFacetListCountsTheCheckedValues()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        const auto entry = [&](const QString &key) {
            return shownItem(ui, QStringLiteral("filterFacet_") + key);
        };
        // The count shows with the first checked value of a facet and follows the draft; the entry tells it to assistive technology as well
        const auto count = [&](const QString &key) -> QString {
            QQuickItem *row = entry(key);
            const QQuickItem *label =
                row ? Ui::itemIn(row, QStringLiteral("filterFacetCount")) : nullptr;
            return label && label->isVisible() ? label->property("text").toString() : QString();
        };
        const auto spoken = [&](const QString &key) -> QString {
            QQuickItem *row = entry(key);
            if (!row)
                return QString();
            return QQmlProperty(row, QStringLiteral("Accessible.description"), qmlContext(row))
                .read()
                .toString();
        };
        for (const QString &key : facetKeys(ui)) {
            QTRY_VERIFY2(entry(key) != nullptr, qPrintable(key));
            QVERIFY2(count(key).isEmpty(), qPrintable(key));
        }
        QCOMPARE(accessibleNameOf(entry(QStringLiteral("tags"))), QStringLiteral("Tags"));
        QVERIFY(spoken(QStringLiteral("tags")).isEmpty());

        const QString tags = QStringLiteral("tags");
        QVERIFY(toggleOption(ui, tags, QStringLiteral("restored-master")));
        QTRY_COMPARE(count(tags), QStringLiteral("1"));
        QCOMPARE(spoken(tags), QStringLiteral("1 selected"));
        QVERIFY(toggleOption(ui, tags, QStringLiteral("director-cut")));
        QTRY_COMPARE(count(tags), QStringLiteral("2"));
        QCOMPARE(spoken(tags), QStringLiteral("2 selected"));
        QVERIFY(toggleOption(ui, tags, QStringLiteral("restored-master")));
        QTRY_COMPARE(count(tags), QStringLiteral("1"));
        QVERIFY(toggleOption(ui, tags, QStringLiteral("director-cut")));
        QTRY_VERIFY(count(tags).isEmpty());
        QVERIFY(spoken(tags).isEmpty());

        // Each facet counts its own values: a status, two flags and a choice of video quality, a genre and a year
        QVERIFY(toggleOption(ui, QStringLiteral("played"), QStringLiteral("Unplayed")));
        QTRY_COMPARE(count(QStringLiteral("status")), QStringLiteral("1"));
        QVERIFY(toggleOption(ui, QStringLiteral("quality"), QStringLiteral("HD")));
        QVERIFY(toggleOption(ui, QStringLiteral("is4K"), true));
        QTRY_COMPARE(count(QStringLiteral("quality")), QStringLiteral("2"));
        QVERIFY(toggleOption(ui, QStringLiteral("genreIds"), kSciFi));
        QTRY_COMPARE(count(QStringLiteral("genres")), QStringLiteral("1"));
        QVERIFY(toggleOption(ui, QStringLiteral("years"), 2024));
        QTRY_COMPARE(count(QStringLiteral("years")), QStringLiteral("1"));
        QVERIFY(count(tags).isEmpty());
        QVERIFY(count(QStringLiteral("features")).isEmpty());
        // Clear takes every count away
        QVERIFY(triggerAction(ui, QStringLiteral("filterClearAction")));
        for (const QString &key : facetKeys(ui))
            QTRY_VERIFY2(count(key).isEmpty(), qPrintable(key));

        // A tag the model already filters by is counted from the opening
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("tags"), QStringList{QStringLiteral("director-cut")}}});
        QTRY_COMPARE(movies->filterState().tags, QStringList{QStringLiteral("director-cut")});
        QVERIFY(openFilterDialog(ui));
        QTRY_COMPARE(count(tags), QStringLiteral("1"));
    }

    void theTagsFacetListsTheSelectedTagsFirstAndAToggleDoesNotReorderThem()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        // The server lists restored-master, black-and-white and director-cut: the last one is checked when the dialog opens
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("tags"), QStringList{QStringLiteral("director-cut")}}});
        QTRY_COMPARE(movies->filterState().tags, QStringList{QStringLiteral("director-cut")});
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(field);
        const QStringList atOpening{QStringLiteral("director-cut"),
                                    QStringLiteral("restored-master"),
                                    QStringLiteral("black-and-white")};
        QCOMPARE(tagRowValues(ui), atOpening);
        // The rows show in that order, the server's position names them
        const auto top = [&](int at) {
            const QQuickItem *row =
                shownItem(ui, QStringLiteral("filterOption_tags_") + QString::number(at));
            return row ? row->mapToScene(QPointF(0, 0)).y() : -1.0;
        };
        const auto selected = [&](int at) {
            const QQuickItem *row =
                shownItem(ui, QStringLiteral("filterOption_tags_") + QString::number(at));
            return row && row->property("selected").toBool();
        };
        QTRY_VERIFY(top(2) >= 0 && top(0) > top(2) && top(1) > top(0));
        QVERIFY(selected(2));
        const qreal restoredAt = top(0);

        // A toggle changes the draft and moves no row
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("restored-master")));
        QTRY_VERIFY(selected(0));
        QCOMPARE(tagRowValues(ui), atOpening);
        QCOMPARE(top(0), restoredAt);
        // A tag taken off stays listed where it was
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("director-cut")));
        QTRY_VERIFY(top(2) >= 0 && !selected(2));
        QCOMPARE(tagRowValues(ui), atOpening);
        QCOMPARE(top(0), restoredAt);

        // The next search takes the tags checked by then as the first rows
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("restored-master")));
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("director-cut")));
        QVERIFY(field->setProperty("text", QStringLiteral("-")));
        QTRY_COMPARE(tagRowValues(ui), atOpening);
        QVERIFY(field->setProperty("text", QStringLiteral("white")));
        QTRY_COMPARE(tagRowValues(ui), (QStringList{QStringLiteral("director-cut"),
                                                    QStringLiteral("black-and-white")}));
    }

    void theSearchOfTheTagsFacetNarrowsItsList()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QQuickItem *facetList = ui.item(QStringLiteral("filterFacetList"));
        QVERIFY(facetList);
        QTRY_VERIFY(facetList->hasActiveFocus());
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *tagList = ui.item(QStringLiteral("filterOptionsList"));
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(tagList && field);
        QTRY_COMPARE(tagList->property("count").toInt(), 3);
        // Tab goes from the facet list to the field: typing narrows the list
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(field->hasActiveFocus());
        ui.type(QStringLiteral("black"));
        QTRY_COMPARE(tagList->property("count").toInt(), 1);
        QCOMPARE(tagRowValues(ui), QStringList{QStringLiteral("black-and-white")});
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_tags_1")) != nullptr);
        QTRY_VERIFY(!ui.item(QStringLiteral("filterOption_tags_0")));
        // A search without a match says so, and an empty one lists every tag again
        QVERIFY(field->setProperty("text", QStringLiteral("zzz")));
        QTRY_COMPARE(tagList->property("count").toInt(), 0);
        QTRY_VERIFY(ui.showsText(QStringLiteral("No values match the search")));
        QVERIFY(field->setProperty("text", QString()));
        QTRY_COMPARE(tagList->property("count").toInt(), 3);
        QTRY_VERIFY(!ui.showsText(QStringLiteral("No values match the search")));
    }

    void spaceSwitchesATagOfTheTagsFacetAndApplyReturnsIt()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QQuickItem *tagList = ui.item(QStringLiteral("filterOptionsList"));
        QVERIFY(field && tagList);
        const auto draftTags = [&] {
            return dialog->property("draft").toMap().value(QStringLiteral("tags")).toStringList();
        };
        const auto current = [&] { return tagList->property("currentIndex").toInt(); };
        QTRY_COMPARE(tagList->property("count").toInt(), 3);

        // Tab goes to the field, Down from it enters the list, Space switches the current tag
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(field->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(tagList->hasActiveFocus());
        QCOMPARE(current(), 0);
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_COMPARE(draftTags(), QStringList{QStringLiteral("restored-master")});
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_VERIFY(draftTags().isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_COMPARE(draftTags(), QStringList{QStringLiteral("restored-master")});
        // Clear takes the tags with the other choices
        QVERIFY(triggerAction(ui, QStringLiteral("filterClearAction")));
        QTRY_VERIFY(draftTags().isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_COMPARE(draftTags(), QStringList{QStringLiteral("restored-master")});

        // Down on the last tag stays, Up on the first one goes back to the field
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(current(), 2);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QCOMPARE(current(), 2);
        QVERIFY(tagList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_COMPARE(current(), 0);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(field->hasActiveFocus());

        // Return in the list applies the dialog with the tag
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(tagList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(movies->filterState().tags, QStringList{QStringLiteral("restored-master")});
        QTRY_COMPARE(lastItemsQuery(ui).queryItemValue(QStringLiteral("tags")),
                     QStringLiteral("restored-master"));
    }

    // Typing in a search field narrows the values; Escape clears the text first and cancels the dialog on the second press
    void escapeClearsTheSearchFirstThenCancels()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(list && field);
        QVERIFY(QMetaObject::invokeMethod(field, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(field->hasActiveFocus());
        ui.type(QStringLiteral("black"));
        QTRY_COMPARE(list->property("count").toInt(), 1);

        // The first Escape clears the field and keeps the dialog and the focus
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(field->hasActiveFocus());

        // From the values as well: Down enters the list, Escape clears the search there
        ui.type(QStringLiteral("black"));
        QTRY_COMPARE(list->property("count").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(field->property("text").toString(), QString());
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(list->hasActiveFocus());

        // With no search left, Escape cancels: the dialog closes and the choice made in it is dropped
        QVERIFY(toggleOption(ui, QStringLiteral("tags"), QStringLiteral("restored-master")));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!movies->filtered());
        QVERIFY(movies->filterState().tags.isEmpty());
    }

    // A printable key typed in the values goes to the search field with its character; a facet without a field leaves the keys alone
    void typingInAValueListMovesToItsSearch()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(list && field);
        QTRY_COMPARE(list->property("count").toInt(), 3);
        QVERIFY(QMetaObject::invokeMethod(list, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(list->hasActiveFocus());
        // Of the three tags only black-and-white has a b
        QTest::keyClick(ui.window, 'b');
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("text").toString(), QStringLiteral("b"));
        QTRY_COMPARE(list->property("count").toInt(), 1);
        // The field goes on from there
        ui.type(QStringLiteral("la"));
        QTRY_COMPARE(field->property("text").toString(), QStringLiteral("bla"));
        QCOMPARE(list->property("count").toInt(), 1);
        // A key with Ctrl is a shortcut and not text: it stays with the list
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, 'x', Qt::ControlModifier);
        QCOMPARE(field->property("text").toString(), QStringLiteral("bla"));
        QVERIFY(list->hasActiveFocus());

        // Status has no search field: the same key does not move the focus
        QVERIFY(showFacet(ui, QStringLiteral("status")));
        QVERIFY(!shownItem(ui, QStringLiteral("filterSearch")));
        QVERIFY(QMetaObject::invokeMethod(list, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, 'b');
        QVERIFY(list->hasActiveFocus());
    }

    // Where the window cannot give the dialog its width the facet list shows alone, a facet opens in its place and Back (or Escape) returns
    void inANarrowWindowAFacetOpensInPlaceAndBackReturns()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->available());
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QVERIFY(openFilterDialog(ui));
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QQuickItem *facetList = ui.item(QStringLiteral("filterFacetList"));
        QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
        QVERIFY(dialog && facetList && list);
        QVERIFY(dialog->property("narrow").toBool());
        // The facet list shows alone, and it has the focus
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterFacetList")) != nullptr);
        QTRY_VERIFY(facetList->hasActiveFocus());
        QVERIFY(!list->isVisible());
        QVERIFY(!shownItem(ui, QStringLiteral("filterBack")));
        const qreal height = dialog->property("height").toReal();
        // A facet row says that it opens in place of the list
        QQuickItem *genresRow = nullptr;
        QTRY_VERIFY((genresRow = shownItem(ui, QStringLiteral("filterFacet_genres"))) != nullptr);
        const QQuickItem *chevron = Ui::itemIn(genresRow, QStringLiteral("filterFacetChevron"));
        QVERIFY(chevron && chevron->isVisible());

        // A click on a facet opens it in the place of the list, with the search field focused
        QQuickItem *genres = nullptr;
        QTRY_VERIFY((genres = shownItem(ui, QStringLiteral("filterFacet_genres"))) != nullptr);
        ui.clickCenter(genres);
        QTRY_VERIFY(dialog->property("facetOpen").toBool());
        QCOMPARE(currentFacetOf(ui), QStringLiteral("genres"));
        QTRY_VERIFY(list->isVisible());
        QVERIFY(!facetList->isVisible());
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOption_genreIds_") + kSciFi) != nullptr);
        QQuickItem *field = shownItem(ui, QStringLiteral("filterSearch"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(dialog->property("height").toReal(), height);

        // Back returns to the facet list, which keeps the facet and takes the focus
        QQuickItem *back = nullptr;
        QTRY_VERIFY((back = shownItem(ui, QStringLiteral("filterBack"))) != nullptr);
        QCOMPARE(back->property("text").toString(), QStringLiteral("Back"));
        QVERIFY(QMetaObject::invokeMethod(back, "click"));
        QTRY_VERIFY(!dialog->property("facetOpen").toBool());
        QTRY_VERIFY(facetList->isVisible() && facetList->hasActiveFocus());
        QVERIFY(!list->isVisible());
        QCOMPARE(currentFacetOf(ui), QStringLiteral("genres"));
        QCOMPARE(dialog->property("height").toReal(), height);

        // Right opens the current facet from the keyboard, and Escape acts as Back, first clearing a search
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(dialog->property("facetOpen").toBool());
        QTRY_VERIFY(field->hasActiveFocus());
        ui.type(QStringLiteral("sci"));
        QTRY_COMPARE(optionRowsOf(ui).size(), 1);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(field->property("text").toString(), QString());
        QVERIFY(dialog->property("facetOpen").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("facetOpen").toBool());
        QTRY_VERIFY(facetList->hasActiveFocus());
        QVERIFY(dialog->property("opened").toBool());
        // The next Escape cancels the dialog
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(!movies->filtered());

        // A window wide enough shows both panes again
        QVERIFY(ui.opensWindowOfWidth(1000));
        QTRY_VERIFY(!dialog->property("narrow").toBool());
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterFacetList")) != nullptr);
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterOptionsList")) != nullptr);
        QVERIFY(!shownItem(ui, QStringLiteral("filterBack")));
        // Both panes show: no arrow on the rows, and the values have the name of their facet over them
        QQuickItem *wideRow = nullptr;
        QTRY_VERIFY((wideRow = shownItem(ui, QStringLiteral("filterFacet_genres"))) != nullptr);
        const QQuickItem *wideChevron = Ui::itemIn(wideRow, QStringLiteral("filterFacetChevron"));
        QVERIFY(wideChevron && !wideChevron->isVisible());
        QQuickItem *heading = nullptr;
        QTRY_VERIFY((heading = shownItem(ui, QStringLiteral("filterPaneHeading"))) != nullptr);
        const QQuickItem *current = ui.item(QStringLiteral("filterFacet_") + currentFacetOf(ui));
        QVERIFY(current);
        QVERIFY(!heading->property("text").toString().isEmpty());
        QCOMPARE(heading->property("text").toString(), current->property("text").toString());
    }

    // Both dialogs that use the shared title bar have the same room at the start of the bar and around the close button
    void theDialogTitleBarHasEvenInsets()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        for (const QString &name :
             {QStringLiteral("filterDialog"), QStringLiteral("shortcutsDialog")}) {
            QObject *dialog = ui.popup(name);
            QVERIFY2(dialog, qPrintable(name));
            QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
            QTRY_VERIFY2(dialog->property("opened").toBool(), qPrintable(name));
            auto *bar = dialog->property("header").value<QQuickItem *>();
            QVERIFY2(bar, qPrintable(name));
            const QQuickItem *icon = Ui::itemIn(bar, QStringLiteral("dialogTitleIcon"));
            const QQuickItem *title = Ui::itemIn(bar, QStringLiteral("dialogTitleText"));
            const QQuickItem *button = Ui::itemIn(bar, QStringLiteral("dialogCloseButton"));
            QVERIFY2(icon && title && button, qPrintable(name));
            QTRY_VERIFY2(title->width() > 0 && button->width() > 0, qPrintable(name));
            // The first thing of the bar is the icon, or the title when there is none
            const QQuickItem *first = icon->isVisible() ? icon : title;
            const qreal start = first->mapToItem(bar, QPointF(0, 0)).x();
            const qreal end =
                bar->width() - button->mapToItem(bar, QPointF(button->width(), 0)).x();
            QVERIFY2(start > 0, qPrintable(name));
            QVERIFY2(qAbs(start - end) <= 1,
                     qPrintable(QStringLiteral("%1: %2 at the start, %3 at the end")
                                    .arg(name)
                                    .arg(start)
                                    .arg(end)));
            // The same room above and below
            const qreal top = first->mapToItem(bar, QPointF(0, 0)).y();
            const qreal bottom =
                bar->height() - first->mapToItem(bar, QPointF(0, first->height())).y();
            // The bar's top padding is one pixel more than its bottom one (the dialog's border)
            QVERIFY2(top > 0 && bottom > 0 && qAbs((top - 1) - bottom) <= 1, qPrintable(name));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY2(!dialog->property("visible").toBool(), qPrintable(name));
        }
    }

    void aQueryTooLongForTheServerOffersClearFiltersInTheFailureBox()
    {
        Ui ui(m_home->path());
        // A failed facet list prunes nothing, so the tags below stay
        ui.server.listingStatus.insert(QStringLiteral("Filters"), 500);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_COMPARE(movies->filterOptions()->status(), Kinefin::FilterOptionsModel::Failed);
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        const QString message =
            QStringLiteral("The filters are too long for the server: clear the filters");
        QVERIFY(!ui.showsText(message));
        // The editor fills the query with tags and takes no more; a saved view that holds one tag more is restored as it is, and no longer fits
        const Kinefin::LibraryFilterState full = tagsFillingTheQuery(*movies);
        movies->setFilterState(full);
        QVERIFY(movies->filterState() == full);
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        Kinefin::LibraryFilterState saved = full;
        saved.tags.append(QString(125, QChar(0x00e9)) + QStringLiteral("999"));
        QVERIFY(!movies->filtersFit(Kinefin::LibraryItemsModel::filtersToVariant(saved)));
        movies->replaceFilters(Kinefin::LibraryItemsModel::filtersToVariant(saved));
        QCOMPARE(movies->filterState().tags.size(), saved.tags.size());
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Failed);
        QVERIFY(movies->queryTooLong());
        QTRY_VERIFY(ui.showsText(message));
        QObject *clear = ui.popup(QStringLiteral("libraryFailedClearFilters"));
        QVERIFY(clear);
        QTRY_VERIFY(clear->property("visible").toBool());
        // Clear Filters takes the filters, and the query fits again
        QVERIFY(triggerAction(ui, QStringLiteral("libraryFailedClearFilters")));
        QTRY_VERIFY(movies->filterState().isEmpty());
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        QVERIFY(!movies->queryTooLong());
        QTRY_VERIFY(!ui.showsText(message));
        QTRY_VERIFY(!clear->property("visible").toBool());
    }

    void chipsRemoveOneFilterAndClearFiltersLeavesTheRest()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *movies = ui.controller.movies();
        movies->setSortBy(QStringLiteral("Runtime"));
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("played"), QStringLiteral("Unplayed")},
                        {QStringLiteral("favorites"), true},
                        {QStringLiteral("features"), QStringList{QStringLiteral("Subtitles")}}});
        QTRY_VERIFY(shownItem(ui, QStringLiteral("filterChip_2")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("filterChip_3")));
        // One chip, one remove button: Favorites goes, the other filters stay
        QQuickItem *remove = nullptr;
        QTRY_VERIFY((remove = shownItem(ui, QStringLiteral("filterChipRemove_1"))) != nullptr);
        // The chips are laid out a moment after they exist: a click at the spot of a button that has not moved yet would land on another one (Clear Filters, say), so the button is clicked by itself
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(!movies->filterState().favorites);
        QCOMPARE(movies->filterState().played, Kinefin::PlayedState::Unplayed);
        QVERIFY(movies->filterState().features.testFlag(Kinefin::LibraryFeature::Subtitles));
        QTRY_VERIFY(!ui.item(QStringLiteral("filterChip_2")));
        // Clear Filters takes the filters and nothing else: not the sort or the library
        QQuickItem *clear = nullptr;
        QTRY_VERIFY((clear = shownItem(ui, QStringLiteral("clearFiltersButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(clear, "click"));
        QTRY_VERIFY(movies->filterState().isEmpty());
        QCOMPARE(movies->sortBy(), QStringLiteral("Runtime"));
        QTRY_VERIFY(!ui.item(QStringLiteral("filterChip_0")));
    }

    void theSortMenuOffersTheKeysOfTheScopeAndRandomOffersReshuffle()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QStringList offered;
        for (const QString &token :
             {QStringLiteral("SortName"), QStringLiteral("DateCreated"),
              QStringLiteral("DateLastContentAdded"), QStringLiteral("PremiereDate"),
              QStringLiteral("OfficialRating"), QStringLiteral("AiredEpisodeOrder"),
              QStringLiteral("CommunityRating"), QStringLiteral("CriticRating"),
              QStringLiteral("Runtime"), QStringLiteral("DatePlayed"),
              QStringLiteral("SeriesDatePlayed"), QStringLiteral("PlayCount"),
              QStringLiteral("Random")}) {
            QObject *action = ui.popup(QStringLiteral("sortKey_") + token);
            QVERIFY2(action, qPrintable(token));
            if (action->property("visible").toBool())
                offered << token;
        }
        QStringList keys = movies->sortKeys();
        offered.sort();
        keys.sort();
        QCOMPARE(offered.size(), 10);
        QCOMPARE(offered, keys);

        movies->setFilterValues(
            QVariantMap{{QStringLiteral("played"), QStringLiteral("Unplayed")}});
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        QVERIFY(triggerAction(ui, QStringLiteral("sortKey_Runtime")));
        QCOMPARE(movies->sortBy(), QStringLiteral("Runtime"));
        QVERIFY(triggerAction(ui, QStringLiteral("sortDescending")));
        QVERIFY(movies->descending());
        QTRY_COMPARE(lastItemsQuery(ui).queryItemValue(QStringLiteral("sortOrder")),
                     QStringLiteral("Descending"));
        QVERIFY(!ui.popup(QStringLiteral("reshuffleAction"))->property("visible").toBool());

        // Random is one page of at most 100 items, with the filters kept, and Reshuffle asks for another
        QVERIFY(triggerAction(ui, QStringLiteral("sortKey_Random")));
        QVERIFY(movies->isRandom());
        QTRY_COMPARE(movies->status(), Kinefin::LibraryItemsModel::Ready);
        QTRY_VERIFY(ui.popup(QStringLiteral("reshuffleAction"))->property("visible").toBool());
        QVERIFY(!ui.popup(QStringLiteral("sortAscending"))->property("enabled").toBool());
        QUrlQuery query = lastItemsQuery(ui);
        QCOMPARE(query.queryItemValue(QStringLiteral("sortBy")), QStringLiteral("Random"));
        QCOMPARE(query.queryItemValue(QStringLiteral("startIndex")), QStringLiteral("0"));
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
        QVERIFY(
            query.queryItemValue(QStringLiteral("filters")).contains(QStringLiteral("IsUnplayed")));
        const qsizetype before = ui.server.itemsRoutes.size();
        QVERIFY(triggerAction(ui, QStringLiteral("reshuffleAction")));
        QTRY_COMPARE(ui.server.itemsRoutes.size(), before + 1);
        query = lastItemsQuery(ui);
        QCOMPARE(query.queryItemValue(QStringLiteral("sortBy")), QStringLiteral("Random"));
        QVERIFY(
            query.queryItemValue(QStringLiteral("filters")).contains(QStringLiteral("IsUnplayed")));

        QVERIFY(triggerAction(ui, QStringLiteral("sortKey_SortName")));
        QTRY_VERIFY(!ui.popup(QStringLiteral("reshuffleAction"))->property("visible").toBool());
    }

    void theViewModeIsKeptPerLibraryAndTheListShowsRows()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 12;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        // The scope the Home tile opened: the list mode is kept under it
        const QString first =
            movies->libraryId().isEmpty() ? QStringLiteral("*") : movies->libraryId();
        QVERIFY(triggerAction(ui, QStringLiteral("viewModeListAction")));
        QCOMPARE(movies->viewMode(), QStringLiteral("list"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryList")) != nullptr);
        QTRY_VERIFY(!ui.item(QStringLiteral("libraryGrid")));
        QTRY_VERIFY(!ui.itemsStartingWith(QStringLiteral("listRow_")).isEmpty());
        QTRY_VERIFY(ui.itemsStartingWith(QStringLiteral("mediaCard_")).isEmpty());
        // Another library has its own view, and the first one comes back as it was left
        QVERIFY(ui.controller.openType(QStringLiteral("movies"), kMovies2));
        QCOMPARE(movies->viewMode(), QStringLiteral("grid"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        QVERIFY(ui.controller.openType(QStringLiteral("movies"), first));
        QCOMPARE(movies->viewMode(), QStringLiteral("list"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryList")) != nullptr);
        QVERIFY(triggerAction(ui, QStringLiteral("viewModeGridAction")));
        QCOMPARE(movies->viewMode(), QStringLiteral("grid"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
    }

    void theViewOptionsReachTheCards()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 6;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        // A new image type of the cards asks the server again: the cards go and come back, so a property of the first card is read when there is one
        const auto firstCard = [&ui](const char *name) {
            const QList<QQuickItem *> cards = ui.itemsStartingWith(QStringLiteral("mediaCard_"));
            return cards.isEmpty() ? QVariant() : cards.constFirst()->property(name);
        };
        QTRY_VERIFY(firstCard("posterAspect").isValid());
        QCOMPARE(firstCard("posterAspect").toReal(), 1.5);
        QVERIFY(triggerAction(ui, QStringLiteral("imageType_Banner")));
        QCOMPARE(movies->imageType(), QStringLiteral("Banner"));
        QTRY_VERIFY(firstCard("posterAspect").isValid()
                    && qAbs(firstCard("posterAspect").toReal() - 0.185) < 0.01);
        QVERIFY(triggerAction(ui, QStringLiteral("showTitleAction")));
        QVERIFY(triggerAction(ui, QStringLiteral("showYearAction")));
        QVERIFY(triggerAction(ui, QStringLiteral("cardLayoutAction")));
        QVERIFY(!movies->showTitle());
        QVERIFY(!movies->showYear());
        QVERIFY(!movies->cardLayout());
        QTRY_VERIFY(firstCard("cardLayout").isValid() && !firstCard("cardLayout").toBool());
        QTRY_VERIFY(firstCard("showTitle").isValid() && !firstCard("showTitle").toBool());
    }

    void theListOpensAnItemWithTheKeyboardAndBackKeepsTheMode()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(triggerAction(ui, QStringLiteral("viewModeListAction")));
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("libraryList"))) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("listRow_") + kMovieId) != nullptr);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QVERIFY(QMetaObject::invokeMethod(list, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(list->hasActiveFocus());
        // Return opens the current row: on a loaded machine the row can exist while the list has not made it current yet
        QTRY_VERIFY(list->property("currentItem").value<QQuickItem *>() != nullptr);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(ui.controller.movies()->viewMode(), QStringLiteral("list"));
    }

    void anEmptyLibraryAndAnEmptyFilteredListAreTold()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 0;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(shownItem(ui, QStringLiteral("libraryEmpty")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("libraryFilteredEmpty"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("There are no movies yet")));
        // A filter that leaves nothing is not an empty library, and has its own way out
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("played"), QStringLiteral("Unplayed")}});
        QTRY_VERIFY(shownItem(ui, QStringLiteral("libraryFilteredEmpty")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("libraryEmpty"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("No item matches the selected filters")));
        QQuickItem *clear = nullptr;
        QTRY_VERIFY((clear = [&]() -> QQuickItem * {
                        for (QQuickItem *candidate :
                             allItems(ui.item(QStringLiteral("libraryFilteredEmpty")))) {
                            if (candidate->property("text").toString()
                                    == QStringLiteral("Clear Filters")
                                && candidate->isVisible() && candidate->width() > 0)
                                return candidate;
                        }
                        return nullptr;
                    }())
                    != nullptr);
        QVERIFY(QMetaObject::invokeMethod(clear, "click"));
        QTRY_VERIFY(!movies->filtered());
        QTRY_VERIFY(shownItem(ui, QStringLiteral("libraryEmpty")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("libraryFilteredEmpty"))->isVisible());
    }

    void aFailedFacetShowsRetryAndKeepsTheSelection()
    {
        Ui ui(m_home->path());
        ui.server.listingStatus.insert(QStringLiteral("Filters"), 500);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_COMPARE(movies->filterOptions()->status(), Kinefin::FilterOptionsModel::Failed);
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("played"), QStringLiteral("Unplayed")}});
        QVERIFY(openFilterDialog(ui));
        // The failed source has one entry of its own, with a warning; the other source has its facets
        QTRY_VERIFY(facetKeys(ui).contains(QStringLiteral("genresAndTags")));
        QVERIFY(facetKeys(ui).contains(QStringLiteral("ratings")));
        QVERIFY(!facetKeys(ui).contains(QStringLiteral("genres")));
        QVERIFY(facetTitles(ui).contains(QStringLiteral("Genres and Tags")));
        QQuickItem *entry = nullptr;
        QTRY_VERIFY((entry = shownItem(ui, QStringLiteral("filterFacet_genresAndTags")))
                    != nullptr);
        QCOMPARE(QQmlProperty(entry, QStringLiteral("Accessible.description"), qmlContext(entry))
                     .read()
                     .toString(),
                 QStringLiteral("Could not load these filters"));
        // Its pane has Retry
        QVERIFY(showFacet(ui, QStringLiteral("genresAndTags")));
        QQuickItem *retry = nullptr;
        QTRY_VERIFY((retry = shownItem(ui, QStringLiteral("filterRetry_genres"))) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("filterOption_genreIds_") + kSciFi));
        ui.server.listingStatus.remove(QStringLiteral("Filters"));
        ui.clickCenter(retry);
        QTRY_COMPARE(movies->filterOptions()->status(), Kinefin::FilterOptionsModel::Ready);
        // The pane moves from the entry that went to the genres
        QTRY_COMPARE(currentFacetOf(ui), QStringLiteral("genres"));
        QVERIFY(!facetKeys(ui).contains(QStringLiteral("genresAndTags")));
        QVERIFY(facetKeys(ui).contains(QStringLiteral("tags")));
        QTRY_VERIFY((revealFilterEntry(ui, QStringLiteral("genreIds"), kSciFi),
                     ui.item(QStringLiteral("filterOption_genreIds_") + kSciFi) != nullptr));
        // The selection was never touched
        QCOMPARE(movies->filterState().played, Kinefin::PlayedState::Unplayed);
    }

    void savedFiltersStillResolvingShowAsLoading()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *movies = ui.controller.movies();
        // The source of the tags holds its answer: the saved tag cannot be named yet
        ui.server.heldFamilies.insert(QStringLiteral("Filters"));
        Kinefin::LibraryItemsModel::ViewState saved;
        saved.pendingTagHashes = {
            Kinefin::BrowseStateStore::hashText(QStringLiteral("restored-master"))};
        QVERIFY(movies->open(QString(), QStringLiteral("movies"), QStringLiteral("Movies"), saved));
        QVERIFY(movies->resolvingFacets());
        QTRY_VERIFY(shownItem(ui, QStringLiteral("resolvingFiltersLabel")) != nullptr);
        QVERIFY(shownItem(ui, QStringLiteral("libraryLoading")) != nullptr);
        QVERIFY(ui.showsText(QStringLiteral("Applying the saved filters…")));
        // No list is shown as if it were filtered, and Clear Filters ends the wait
        QCOMPARE(movies->rowCount(), 0);
        QQuickItem *clear = nullptr;
        QTRY_VERIFY((clear = shownItem(ui, QStringLiteral("clearFiltersButton"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(clear, "click"));
        QTRY_VERIFY(!movies->resolvingFacets());
        QTRY_VERIFY(!ui.item(QStringLiteral("resolvingFiltersLabel"))
                    || !ui.item(QStringLiteral("resolvingFiltersLabel"))->isVisible());
    }

    void tagsRatingsAndTheirChipsStayPlainText()
    {
        Ui ui(m_home->path());
        const QString tag = QStringLiteral("<b>Noir</b> & <img src=\"http://evil.invalid/t.png\">");
        const QString rating = QStringLiteral("<i>R</i><img src=\"http://evil.invalid/r.png\">");
        ui.server.listingRawBody.insert(
            QStringLiteral("Filters"),
            QJsonDocument(QJsonObject{{QStringLiteral("Genres"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Id"), kSciFi},
                                           {QStringLiteral("Name"), QStringLiteral("Sci-Fi")}}}},
                                      {QStringLiteral("Tags"), QJsonArray{tag}}})
                .toJson(QJsonDocument::Compact));
        ui.server.listingRawBody.insert(
            QStringLiteral("FiltersLegacy"),
            QJsonDocument(QJsonObject{{QStringLiteral("OfficialRatings"), QJsonArray{rating}},
                                      {QStringLiteral("Years"), QJsonArray{2024}}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QTRY_VERIFY(movies->filterOptions()->ratingsAvailable());
        // The chips of the selected values
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("tags"), QStringList{tag}},
                        {QStringLiteral("officialRatings"), QStringList{rating}}});
        QTRY_VERIFY(!ui.itemsWithText(tag).isEmpty());
        QTRY_VERIFY(!ui.itemsWithText(rating).isEmpty());
        // And the options of the dialog: the rating in the Ratings facet and the tag in the Tags facet
        const auto plainText = [&](const QString &text) {
            for (QQuickItem *label : ui.itemsWithText(text)) {
                QVERIFY2(label->inherits("QQuickText"), qPrintable(Ui::describe(label)));
                QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
            }
        };
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("ratings")));
        QTRY_VERIFY(ui.itemsWithText(rating).size() >= 2);
        plainText(rating);
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QTRY_VERIFY(ui.itemsWithText(tag).size() >= 2);
        plainText(tag);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void theSubtabEntriesFollowTheSettingsWhileTheAppRuns()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *subtabs = ui.controller.subtabs();
        // Favorites and Collections are on at first, and the main list is no entry
        QTRY_COMPARE(subtabIds(ui),
                     (QStringList{QStringLiteral("favorites"), QStringLiteral("collections")}));
        settleToolbar(ui);
        setSubtabSetting(ui, QStringLiteral("movies.genres"), true);
        QTRY_COMPARE(subtabIds(ui),
                     (QStringList{QStringLiteral("favorites"), QStringLiteral("collections"),
                                  QStringLiteral("genres")}));
        // The Genres entry takes the place of the Browse by Genre button
        QTRY_VERIFY(toolbarButton(ui, QStringLiteral("browseGenresAction")) == nullptr);
        settleToolbar(ui);
        setSubtabSetting(ui, QStringLiteral("movies.favorites"), false);
        QTRY_COMPARE(subtabIds(ui),
                     (QStringList{QStringLiteral("collections"), QStringLiteral("genres")}));
        settleToolbar(ui);
        // A sub-tab turned off while it shows gives way to the main one
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("genres")) != nullptr);
        QVERIFY(selectSubtab(ui, QStringLiteral("genres")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("genres"));
        settleToolbar(ui);
        setSubtabSetting(ui, QStringLiteral("movies.genres"), false);
        QTRY_COMPARE(subtabs->current(), QStringLiteral("main"));
        settleToolbar(ui);
        // No sub-tab on: no entry, the toolbar keeps the list actions
        setSubtabSetting(ui, QStringLiteral("movies.collections"), false);
        QTRY_VERIFY(subtabIds(ui).isEmpty());
        QTRY_VERIFY(toolbarButton(ui, QStringLiteral("filtersAction")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        settleToolbar(ui);
    }

    // The active sub-tab is session state: leaving the type tab for another one and coming back shows the scope that was chosen, also with two libraries of the type
    void theSubtabOfATypeComesBackWhenYouReturnToItsTab()
    {
        struct Case {
            const char *state, *detour, *subtab;
        };
        for (const Case &c : {Case{"library", "Home", "favorites"},
                              Case{"moviesTwoLibraries", "Shows", "collections"}}) {
            Ui ui(m_home->path());
            QVERIFY(ui.load());
            QVERIFY(buildState(ui, QString::fromLatin1(c.state)));
            auto *subtabs = ui.controller.subtabs();
            const QString subtab = QString::fromLatin1(c.subtab);
            QTRY_VERIFY(subtabButton(ui, subtab) != nullptr);
            settleToolbar(ui);
            QVERIFY(selectSubtab(ui, subtab));
            QTRY_COMPARE(subtabs->current(), subtab);
            QTRY_COMPARE(ui.tabButtons().size(), 6);
            QVERIFY(ui.clickTab(QString::fromLatin1(c.detour)));
            QTRY_VERIFY(ui.rootTab() != QStringLiteral("movies"));
            QVERIFY(ui.clickTab(QStringLiteral("Movies")));
            QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
            QTest::qWait(200);
            QCOMPARE(subtabs->current(), subtab);
        }
    }

    // The divider between the sub-tab buttons and Shuffle stands as far from the button before it as from the one after it, on Movies and on Shows
    void theToolbarDividerHasTheSameGapOnBothSides()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        // What the eye sees: the drawn line of the separator and the frames of the buttons
        const auto drawn = [](QQuickItem *item) {
            auto *shown =
                item->property(item->inherits("QQuickToolSeparator") ? "contentItem" : "background")
                    .value<QQuickItem *>();
            if (!shown || !shown->isVisible() || shown->width() <= 0)
                shown = item;
            return shown->mapRectToScene(QRectF(0, 0, shown->width(), shown->height()));
        };
        const auto dividerProblem = [&]() -> QString {
            QQuickItem *bar = ui.item(QStringLiteral("libraryToolbar"));
            QQuickItem *shuffle = toolbarButton(ui, QStringLiteral("libraryShuffleAction"));
            if (!bar || !shuffle)
                return QStringLiteral("no toolbar or no Shuffle button");
            QQuickItem *divider = nullptr;
            QList<QQuickItem *> buttons;
            for (QQuickItem *item : allItems(bar)) {
                if (!item->isVisible() || item->width() <= 0 || item->height() <= 0)
                    continue;
                if (item->inherits("QQuickToolSeparator"))
                    divider = item;
                else if (item->inherits("QQuickAbstractButton") && item != shuffle)
                    buttons.append(item);
            }
            if (!divider)
                return QStringLiteral("no divider");
            const QRectF line = drawn(divider);
            qreal before = -1;
            for (QQuickItem *button : std::as_const(buttons)) {
                const QRectF frame = drawn(button);
                if (frame.right() <= line.left() + 0.5)
                    before = std::max(before, frame.right());
            }
            if (before < 0)
                return QStringLiteral("no button before the divider");
            const qreal left = line.left() - before;
            const qreal right = drawn(shuffle).left() - line.right();
            if (std::abs(left - right) > 1)
                return QStringLiteral("gap before the divider %1, after it %2")
                    .arg(left)
                    .arg(right);
            return {};
        };
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("collections")) != nullptr);
        settleToolbar(ui);
        QTRY_VERIFY2(dividerProblem().isEmpty(), qPrintable(dividerProblem()));
        QVERIFY(ui.clickTab(QStringLiteral("Shows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_VERIFY(toolbarButton(ui, QStringLiteral("libraryShuffleAction")) != nullptr);
        settleToolbar(ui);
        QTRY_VERIFY2(dividerProblem().isEmpty(), qPrintable(dividerProblem()));
    }

    void aSubtabEntryTogglesBackToTheMainList()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *subtabs = ui.controller.subtabs();
        const auto marked = [&](const QString &id) {
            const QQuickItem *button = subtabButton(ui, id);
            return button && button->property("checked").toBool();
        };
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("favorites")) != nullptr);
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("collections")) != nullptr);
        settleToolbar(ui);
        QCOMPARE(subtabs->current(), QStringLiteral("main"));
        QVERIFY(!marked(QStringLiteral("favorites")));
        QVERIFY(selectSubtab(ui, QStringLiteral("favorites")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("favorites"));
        QTRY_VERIFY(marked(QStringLiteral("favorites")));
        QVERIFY(!marked(QStringLiteral("collections")));
        settleToolbar(ui);
        // Another entry takes the mark from it
        QVERIFY(selectSubtab(ui, QStringLiteral("collections")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("collections"));
        QTRY_VERIFY(marked(QStringLiteral("collections")));
        QTRY_VERIFY(!marked(QStringLiteral("favorites")));
        settleToolbar(ui);
        // The entry that is checked leads back to the main list, and no entry is marked
        QVERIFY(selectSubtab(ui, QStringLiteral("collections")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("main"));
        QTRY_VERIFY(!marked(QStringLiteral("collections")));
        QVERIFY(!marked(QStringLiteral("favorites")));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        settleToolbar(ui);
    }

    void theRootTabPageHasNoTitleRow_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("title");
        QTest::newRow("movies") << QStringLiteral("library") << QStringLiteral("Movies");
        QTest::newRow("shows") << QStringLiteral("tvTab") << QStringLiteral("Shows");
    }

    void theRootTabPageHasNoTitleRow()
    {
        QFETCH(QString, state);
        QFETCH(QString, title);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, state));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        const QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        QVERIFY(page);
        // The title stays: the page property, the window title and the accessible name of the list
        QCOMPARE(page->property("title").toString(), title);
        QCOMPARE(ui.window->title(), QStringLiteral("Kinefin"));
        const QQuickItem *content = ui.item(QStringLiteral("listContent"));
        QVERIFY(content);
        QTRY_VERIFY(content->property("item").value<QObject *>() != nullptr);
        QCOMPARE(
            content->property("item").value<QObject *>()->property("accessibleName").toString(),
            title);
        // No toolbar row above the page, and no label of the page that repeats the tab's name (the rail has its own)
        QTRY_VERIFY(page->mapToScene(QPointF(0, 0)).y() <= ui.headerHeight() + 1);
        for (const QQuickItem *label : ui.itemsWithText(title)) {
            if (label->isVisible() && !ui.shellHeader()->isAncestorOf(label)
                && !ui.sidebar()->isAncestorOf(label))
                QFAIL(
                    qPrintable(QStringLiteral("a title label shows: %1").arg(Ui::describe(label))));
        }
        // Back and the header keep working from here: the page is the first of the stack
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.tabButtons().size() >= 2);
    }

    void aHiddenSubtabAsksTheServerForNothing()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // Favorites and Collections are on and not showing: no request for them, none for the others
        for (const QByteArray &route : std::as_const(ui.server.itemsRoutes)) {
            QVERIFY2(!route.contains("BoxSet") && !route.contains("IsFavorite"), route.constData());
        }
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("MovieRecommendations")).isEmpty());
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("Genres")).isEmpty());
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("collections")) != nullptr);
        QVERIFY(selectSubtab(ui, QStringLiteral("collections")));
        QTRY_COMPARE(ui.controller.subtabs()->current(), QStringLiteral("collections"));
        // The collections of the user, over every library
        QTRY_VERIFY(lastItemsQuery(ui).queryItemValue(QStringLiteral("includeItemTypes"))
                    == QStringLiteral("BoxSet"));
        QVERIFY(lastItemsQuery(ui).queryItemValue(QStringLiteral("parentId")).isEmpty());
        QVERIFY(ui.server.listingRoutes.value(QStringLiteral("MovieRecommendations")).isEmpty());
        // Suggestions load when they show, as cards in rows with the wording built from the kind
        setSubtabSetting(ui, QStringLiteral("movies.suggestions"), true);
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("suggestions")) != nullptr);
        QVERIFY(selectSubtab(ui, QStringLiteral("suggestions")));
        QTRY_VERIFY(
            !ui.server.listingRoutes.value(QStringLiteral("MovieRecommendations")).isEmpty());
        QTRY_VERIFY(ui.item(QStringLiteral("recommendationRow_0")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Because you watched Hollow Interval")));
        // The list of Collections is gone from the page
        QTRY_VERIFY(!ui.item(QStringLiteral("libraryGrid")));
        settleToolbar(ui);
    }

    void theFavoritesSubtabIsALibraryListWithAFixedFavoritesFilter()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *subtabs = ui.controller.subtabs();
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("favorites")) != nullptr);
        QVERIFY(selectSubtab(ui, QStringLiteral("favorites")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("favorites"));
        QTRY_COMPARE(subtabs->status(), Kinefin::LibrarySubtabController::Ready);
        auto *list = subtabs->activeList();
        QVERIFY(list);
        QVERIFY(list != ui.controller.movies());
        QUrlQuery query = lastItemsQuery(ui);
        QCOMPARE(query.queryItemValue(QStringLiteral("includeItemTypes")), QStringLiteral("Movie"));
        QVERIFY(
            query.queryItemValue(QStringLiteral("filters")).contains(QStringLiteral("IsFavorite")));
        // The fixed filter is neither a chip nor an option of the dialog
        QVERIFY(!ui.item(QStringLiteral("filterChip_0")));
        QVERIFY(openFilterDialog(ui));
        QTRY_VERIFY(ui.item(QStringLiteral("filterOption_played_Unplayed")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("filterOption_favorites_true")));
        QVERIFY(!facetTitles(ui).isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.popup(QStringLiteral("filterDialog"))->property("visible").toBool());
        // A filter of the user joins it, and clearing the filters leaves it
        list->setFilter(Kinefin::LibraryItemsModel::Unplayed);
        QTRY_VERIFY(lastItemsQuery(ui)
                        .queryItemValue(QStringLiteral("filters"))
                        .contains(QStringLiteral("IsUnplayed")));
        QVERIFY(lastItemsQuery(ui)
                    .queryItemValue(QStringLiteral("filters"))
                    .contains(QStringLiteral("IsFavorite")));
        list->clearFilters();
        QTRY_COMPARE(lastItemsQuery(ui).queryItemValue(QStringLiteral("filters")),
                     QStringLiteral("IsFavorite"));
        // It is a list of the library page, not the global Favorites page
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QCOMPARE(ui.rootTab(), QStringLiteral("movies"));
    }

    void selectingANetworkOpensItsSeriesAndBackReturns()
    {
        Ui ui(m_home->path());
        const QString studioId = QStringLiteral("aa00000000000000000000000000ff11");
        const QString hostile = QStringLiteral("<u>Net</u><img src=\"http://evil.invalid/s.png\">");
        ui.server.listingRawBody.insert(
            QStringLiteral("Studios"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Name"), hostile},
                                           {QStringLiteral("Id"), studioId},
                                           {QStringLiteral("Type"), QStringLiteral("Studio")}}}},
                                      {QStringLiteral("TotalRecordCount"), 1}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("tvTab")));
        setSubtabSetting(ui, QStringLiteral("tv.networks"), true);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("networks")) != nullptr);
        settleToolbar(ui);
        auto *subtabs = ui.controller.subtabs();
        QVERIFY(selectSubtab(ui, QStringLiteral("networks")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("networks"));
        QTRY_COMPARE(subtabs->status(), Kinefin::LibrarySubtabController::Ready);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = shownItem(ui, QStringLiteral("mediaCard_") + studioId)) != nullptr);
        // The network's name is server text: plain text only, and the studio has no card menu
        QVERIFY(!ui.itemsWithText(hostile).isEmpty());
        for (QQuickItem *label : ui.itemsWithText(hostile)) {
            QVERIFY2(label->inherits("QQuickText"), qPrintable(Ui::describe(label)));
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QVERIFY(!shownItem(ui, QStringLiteral("cardMenuButton")));
        ui.clickCenter(card);
        QTRY_COMPARE(subtabs->networkId(), studioId);
        QTRY_VERIFY(shownItem(ui, QStringLiteral("networkBackButton")) != nullptr);
        QTRY_COMPARE(lastItemsQuery(ui).queryItemValue(QStringLiteral("studioIds")), studioId);
        // The toolbar stays the top row: the way back sits in it, and no caption row comes above
        QQuickItem *back = shownItem(ui, QStringLiteral("networkBackButton"));
        QQuickItem *toolbar = shownItem(ui, QStringLiteral("libraryToolbar"));
        QVERIFY(toolbar);
        QVERIFY(qAbs(back->mapToScene(QPointF(0, back->height() / 2)).y()
                     - toolbar->mapToScene(QPointF(0, toolbar->height() / 2)).y())
                < 1);
        QVERIFY(!shownItem(ui, QStringLiteral("crossLibraryLabel")));
        // The network open is named beside the way back, as plain text
        QQuickItem *networkName = shownItem(ui, QStringLiteral("networkNameLabel"));
        QVERIFY(networkName);
        QCOMPARE(networkName->property("textFormat").toInt(), int(Qt::PlainText));
        QVERIFY(networkName->property("text").toString().contains(hostile));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryGrid")) != nullptr);
        QTRY_VERIFY(!ui.item(QStringLiteral("networksGrid"))
                    || !ui.item(QStringLiteral("networksGrid"))->isVisible());
        // The way back shows the networks again
        QVERIFY(
            QMetaObject::invokeMethod(shownItem(ui, QStringLiteral("networkBackButton")), "click"));
        QTRY_VERIFY(subtabs->networkId().isEmpty());
        QTRY_VERIFY(shownItem(ui, QStringLiteral("networksGrid")) != nullptr);
        settleToolbar(ui);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void tvShowsSubtabsMatchMovies()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("tvTab")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        auto *subtabs = ui.controller.subtabs();
        // Favorites and Collections are on at first, as in Movies, and the main list is no entry
        QTRY_COMPARE(subtabIds(ui),
                     (QStringList{QStringLiteral("favorites"), QStringLiteral("collections")}));
        settleToolbar(ui);
        QVERIFY(selectSubtab(ui, QStringLiteral("favorites")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("favorites"));
        QTRY_COMPARE(subtabs->status(), Kinefin::LibrarySubtabController::Ready);
        QCOMPARE(subtabs->activeList(), subtabs->showList());
        const QUrlQuery query = lastItemsQuery(ui);
        QCOMPARE(query.queryItemValue(QStringLiteral("includeItemTypes")),
                 QStringLiteral("Series"));
        QVERIFY(
            query.queryItemValue(QStringLiteral("filters")).contains(QStringLiteral("IsFavorite")));
        QCOMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        settleToolbar(ui);
        // The switches turn them off, and the showing one gives way to the main list
        setSubtabSetting(ui, QStringLiteral("tv.favorites"), false);
        QTRY_COMPARE(subtabs->current(), QStringLiteral("main"));
        QTRY_COMPARE(subtabIds(ui), QStringList{QStringLiteral("collections")});
        settleToolbar(ui);
        setSubtabSetting(ui, QStringLiteral("tv.collections"), false);
        QTRY_VERIFY(subtabIds(ui).isEmpty());
        settleToolbar(ui);
    }

    void theEpisodesSubtabShowsTheCountAndItsOwnFilters()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 40;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("tvTab")));
        setSubtabSetting(ui, QStringLiteral("tv.episodes"), true);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("episodes")) != nullptr);
        settleToolbar(ui);
        auto *subtabs = ui.controller.subtabs();
        QVERIFY(selectSubtab(ui, QStringLiteral("episodes")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("episodes"));
        // The count is the server's own, from a request of its own
        QTRY_COMPARE(subtabs->episodeCount(), 40);
        QTRY_VERIFY(shownItem(ui, QStringLiteral("episodeCountLabel")) != nullptr);
        QVERIFY(ui.showsText(QStringLiteral("40 episodes")));
        // The filters of an episode list: the kinds of episode and the video quality, no series status
        QTRY_VERIFY(facetTitles(ui).contains(QStringLiteral("Episodes")));
        QVERIFY(facetTitles(ui).contains(QStringLiteral("Video Quality")));
        QVERIFY(!facetTitles(ui).contains(QStringLiteral("Series Status")));
        QCOMPARE(subtabs->activeList()->sortKeys().size(), 7);
        settleToolbar(ui);
    }

    void reopeningTheOpenLibraryKeepsItsPage()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QPointer<QQuickItem> library = ui.item(QStringLiteral("libraryPage"));
        QVERIFY(library);
        ui.controller.movies()->setFilter(Kinefin::LibraryItemsModel::Unplayed);
        // The tab already in front is not opened again: its page, filter and stack stay
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openTab",
                                          Q_ARG(QVariant, QStringLiteral("movies")),
                                          Q_ARG(QVariant, kMovies)));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTest::qWait(500);
        QCOMPARE(ui.currentDetails(), library.data());
        QCOMPARE(ui.controller.movies()->filter(), Kinefin::LibraryItemsModel::Unplayed);
        QCOMPARE(ui.stackDepth(), 1);
    }

    void typeTabsShowOnlyWithLibraries()
    {
        Ui ui(m_home->path());
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")}});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Home, the library types the server has, then what no library decides
        const QStringList always{QStringLiteral("Favorites"), QStringLiteral("Playlists"),
                                 QStringLiteral("Downloads")};
        QTRY_COMPARE(ui.tabNames(),
                     (QStringList{QStringLiteral("Home"), QStringLiteral("Movies")} + always));
        // Only series: the Movies entry goes and Shows takes its place
        ui.serveViews({{kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabNames(),
                     (QStringList{QStringLiteral("Home"), QStringLiteral("Shows")} + always));
        // Neither: the rail holds Home and the entries no library type decides
        ui.serveViews({{kSeries, QStringLiteral("Music"), QStringLiteral("music")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabNames(), (QStringList{QStringLiteral("Home")} + always));
        // Home keeps the first block apart from the personal one
        QVERIFY(ui.item(QStringLiteral("sidebarDivider"))->isVisible());
        // A type that vanishes while its entry shows sends the user to Home
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabNames(),
                     (QStringList{QStringLiteral("Home"), QStringLiteral("Movies")} + always));
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        // The page is built before it goes: a page destroyed while its toolbar is incubating warns
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QTest::qWait(300);
        ui.serveViews({{kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) == nullptr);
        QCOMPARE(ui.stackDepth(), 1);
    }

    void returnToTopSitsAtTheRightAndScrollsBack()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 300;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_COMPARE(grid->property("count").toInt(), 300);
        QObject *action = ui.item(QStringLiteral("libraryPage"))
                              ->findChild<QObject *>(QStringLiteral("returnToTopAction"));
        QQuickItem *button = ui.item(QStringLiteral("returnToTopButton"));
        QQuickItem *toolbar = ui.item(QStringLiteral("libraryToolbar"));
        QVERIFY(action && button && toolbar);
        // Right of the toolbar, outside it, and with nothing to do at the first row
        QQmlListReference actions(toolbar, "actions");
        for (qsizetype i = 0; i < actions.count(); ++i)
            QVERIFY(actions.at(i) != action);
        QTRY_VERIFY(button->isVisible() && button->width() > 0);
        QVERIFY(button->mapToScene(QPointF(0, 0)).x()
                >= toolbar->mapToScene(QPointF(toolbar->width(), 0)).x() - 0.5);
        QVERIFY(!button->isEnabled());
        grid->setProperty("currentIndex", 40);
        grid->setProperty("contentY", 6000.0);
        QTRY_VERIFY(button->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        // An animation brings it to the very start, the top margin included, then the first card is the current one
        QTRY_VERIFY(grid->property("atYBeginning").toBool());
        QTRY_COMPARE(grid->property("contentY").toReal(),
                     grid->property("originY").toReal() - grid->property("topMargin").toReal());
        QTRY_COMPARE(grid->property("currentIndex").toInt(), 0);
        QTRY_VERIFY(!button->isEnabled());
        // The keys go to the grid, not away with the button that turned off
        QTRY_VERIFY(grid->hasActiveFocus());
    }

    // A narrowing window takes the label of Return to Top first: while the button shows its label, every action of the toolbar shows its own; there is a width where the button is an icon and the toolbar still whole, and a narrower one where the toolbar gives way too
    void returnToTopGivesUpItsLabelBeforeTheToolbar()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        // Wide enough for the whole toolbar with its labels, Shuffle and the overflow button of the library's edits included
        const int wide = 1600;
        QVERIFY(ui.opensWindowOfWidth(wide));
        // The library selector and the Genres sub-tab ask for room enough that the toolbar gives way within the wide header
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        setSubtabSetting(ui, QStringLiteral("movies.genres"), true);
        QTRY_VERIFY(subtabButton(ui, QStringLiteral("genres")) != nullptr);
        QQuickItem *button = ui.item(QStringLiteral("returnToTopButton"));
        QQuickItem *toolbar = ui.item(QStringLiteral("libraryToolbar"));
        QVERIFY(button && toolbar);
        const auto labelled = [&] {
            return button->property("display").toInt() == int(Qt::ToolButtonTextBesideIcon);
        };
        const auto toolbarWhole = [&] {
            return toolbar->width() >= toolbar->property("maximumContentWidth").toReal() - 0.5;
        };
        settleToolbar(ui);
        QTRY_VERIFY(labelled());
        QVERIFY(toolbarWhole());
        bool iconWithWholeToolbar = false;
        bool toolbarGaveWay = false;
        const int least = ui.window->property("wideLimit").toInt();
        for (int width = wide; width >= least; width -= 20) {
            QVERIFY(ui.opensWindowOfWidth(width));
            settleToolbar(ui);
            QVERIFY2(!labelled() || toolbarWhole(),
                     qPrintable(QStringLiteral(
                                    "at %1 the button keeps its label while the toolbar gives way")
                                    .arg(width)));
            iconWithWholeToolbar = iconWithWholeToolbar || (!labelled() && toolbarWhole());
            toolbarGaveWay = toolbarGaveWay || !toolbarWhole();
        }
        QVERIFY(iconWithWholeToolbar);
        QVERIFY(toolbarGaveWay);
        // Wide again, the label comes back
        QVERIFY(ui.opensWindowOfWidth(wide));
        settleToolbar(ui);
        QTRY_VERIFY(labelled());
    }

    void selectorFromTwoLibraries()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(selector);
        QVERIFY(isChoiceBox(selector));
        // The selector sits in the toolbar's row: the filter bar stays the page's top row
        QQuickItem *toolbar = ui.item(QStringLiteral("libraryToolbar"));
        QVERIFY(toolbar);
        QTRY_VERIFY(qAbs(selector->mapToScene(QPointF(0, selector->height() / 2)).y()
                         - toolbar->mapToScene(QPointF(0, toolbar->height() / 2)).y())
                    < 1);
        // All libraries and the two names; the tile of the first library chose it
        QCOMPARE(selector->property("count").toInt(), 3);
        QCOMPARE(selector->property("currentIndex").toInt(), 1);
        QCOMPARE(selector->property("displayText").toString(), QStringLiteral("Movies"));
        QCOMPARE(ui.controller.movies()->libraryId(), kMovies);
        QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 2)));
        QTRY_COMPARE(ui.controller.movies()->libraryId(), kMovies2);
        QTRY_COMPARE(selector->property("currentIndex").toInt(), 2);
        QCOMPARE(selector->property("displayText").toString(), QStringLiteral("Films"));
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(ui.controller.movies()->libraryId(), QString());
        QTRY_COMPARE(selector->property("currentIndex").toInt(), 0);
        // The six entries come first in the Tab order, then the queue and the user button of the rail, the selector and the grid after them
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        const QList<QQuickItem *> tabs = ui.tabButtons();
        QCOMPARE(tabs.size(), 6);
        tabs.first()->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(tabs.first()->hasActiveFocus());
        const QList<QQuickItem *> visited = ui.tabCycle();
        for (qsizetype i = 1; i < tabs.size(); ++i)
            QCOMPARE(visited.value(i - 1), tabs.at(i));
        const qsizetype selectorAt = visited.indexOf(selector);
        // The grid holds the focus itself or through the tile it made current
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        qsizetype gridAt = -1;
        for (qsizetype i = 0; i < visited.size() && gridAt < 0; ++i) {
            if (visited.at(i) == grid || grid->isAncestorOf(visited.at(i)))
                gridAt = i;
        }
        // Kirigami puts the header of a page after its content in the Tab order, so the selector follows the grid
        QVERIFY(selectorAt > 8);
        QVERIFY(gridAt > 8);
    }

    // The library actions of the toolbar act on the library the page shows: the one chosen in the selector, none for All libraries (Shuffle alone stays, over the whole type), the tab's only one, a collections library opened from its tile; Edit Metadata… reads that library, Refresh Metadata… starts from a scan of it, and Shuffle makes one page of its videos the queue and plays it
    void libraryActionsFollowTheScope()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 5;
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                       {kMovies2, QStringLiteral("Films"), QStringLiteral("movies")},
                       {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")},
                       {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")}});
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        // The id of the library the page in front acts on, empty for none
        const auto target = [&ui] {
            const QQuickItem *page = ui.currentDetails();
            const QVariant value = page ? page->property("targetLibrary") : QVariant();
            if (value.metaType() == QMetaType::fromType<QJSValue>()) {
                const QJSValue library = value.value<QJSValue>();
                return library.isObject() ? library.property(QStringLiteral("id")).toString()
                                          : QString();
            }
            return value.toMap().value(QStringLiteral("id")).toString();
        };
        const auto action = [&ui](const QString &name) {
            QQuickItem *page = ui.currentDetails();
            return page ? page->findChild<QObject *>(name) : nullptr;
        };
        const auto shown = [&action](const QString &name) {
            const QObject *found = action(name);
            return found && found->property("visible").toBool();
        };
        const QString shuffleName = QStringLiteral("libraryShuffleAction");
        const QString editName = QStringLiteral("libraryEditMenuAction");

        const QString refreshName = QStringLiteral("libraryRefreshAction");
        const QString editMetadataName = QStringLiteral("libraryEditMetadataAction");
        const QString addName = QStringLiteral("libraryAddToPlaylistAction");

        // The tile chose the first library
        QTRY_COMPARE(target(), kMovies);
        QVERIFY(shown(shuffleName));
        QVERIFY(shown(addName));
        QVERIFY(shown(editName));
        QVERIFY(shown(editMetadataName));
        QVERIFY(shown(QStringLiteral("libraryEditImagesAction")));
        QVERIFY(shown(refreshName));
        QCOMPARE(action(shuffleName)->property("tooltip").toString(),
                 QStringLiteral("Play random videos from this library"));
        // Its Edit Metadata… reads that library for the dialog
        QVERIFY(QMetaObject::invokeMethod(action(editMetadataName), "trigger"));
        QTRY_VERIFY(std::any_of(ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                                [](const QByteArray &route) {
                                    return FakeJellyfin::capturedListingQuery(route).queryItemValue(
                                               QStringLiteral("ids"))
                                           == kMovies;
                                }));
        // Its refresh asks first and starts from a scan for new and updated files
        QVERIFY(QMetaObject::invokeMethod(action(refreshName), "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("refreshMetadataDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        const QQuickItem *scan = ui.item(QStringLiteral("refreshModeScan"));
        QVERIFY(scan && scan->property("checked").toBool());
        const QQuickItem *note = ui.item(QStringLiteral("refreshMetadataLibraryNote"));
        QVERIFY(note && note->isVisible());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("refreshMetadataConfirm")),
                                          "trigger"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_COMPARE(ui.server.refreshRequests.size(), 1);
        QVERIFY(ui.server.refreshRequests.constFirst().contains(
            QByteArray("/Items/" + kMovies.toUtf8() + "/Refresh?")));
        const QUrlQuery refreshQuery =
            FakeJellyfin::capturedListingQuery(ui.server.refreshRequests.constFirst());
        QCOMPARE(refreshQuery.queryItemValue(QStringLiteral("metadataRefreshMode")),
                 QStringLiteral("Default"));
        QCOMPARE(refreshQuery.queryItemValue(QStringLiteral("imageRefreshMode")),
                 QStringLiteral("Default"));
        // All libraries: Shuffle alone, over every movie
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(selector);
        QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 0)));
        QTRY_COMPARE(ui.controller.movies()->libraryId(), QString());
        QTRY_COMPARE(target(), QString());
        QVERIFY(shown(shuffleName));
        QVERIFY(!shown(addName));
        QVERIFY(!shown(editName));
        QVERIFY(!shown(editMetadataName));
        QVERIFY(!shown(refreshName));
        QCOMPARE(action(shuffleName)->property("tooltip").toString(),
                 QStringLiteral("Play random movies from every library"));
        // A tab with one library acts on it
        QVERIFY(ui.clickTab(QStringLiteral("Shows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_COMPARE(target(), kSeries);
        QVERIFY(shown(shuffleName));
        QVERIFY(shown(addName));
        QVERIFY(shown(editName));
        QVERIFY(shown(editMetadataName));
        QVERIFY(shown(refreshName));
        // A collections library opened from its tile acts on itself, and its Shuffle plays one page of its videos
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QVERIFY(ui.openLibraryTile(kCollections));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QTRY_COMPARE(target(), kCollections);
        QVERIFY(shown(addName));
        QObject *shuffle = action(shuffleName);
        QVERIFY(shuffle);
        QTRY_VERIFY(shuffle->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(shuffle, "trigger"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 0")));
        QCOMPARE(ui.controller.queue()->count(), 5);
        const auto shuffled =
            std::find_if(ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                         [](const QByteArray &route) { return route.contains("sortBy=Random"); });
        QVERIFY(shuffled != ui.server.itemsRoutes.cend());
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(*shuffled);
        QCOMPARE(query.queryItemValue(QStringLiteral("parentId")), kCollections);
        QCOMPARE(query.queryItemValue(QStringLiteral("limit")), QStringLiteral("100"));
    }

    // Select Items from a tile's menu opens the library in the Select mode: a click puts an item in the selection instead of opening it, the bar at the foot acts on the selection, and Esc leaves the mode
    void theSelectModeActsOnTheChosenItems()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 5;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("libraryCard_") + kMovies)) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(root, "openLibraryMenuFrom",
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(tile)),
                                          Q_ARG(QVariant, tile->property("library"))));
        QObject *selectEntry = ui.popup(QStringLiteral("libraryMenuSelect"));
        QTRY_VERIFY(selectEntry && selectEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(selectEntry, "click"));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QQuickItem *page = ui.currentDetails();
        QVERIFY(page);
        QTRY_VERIFY(page->property("selecting").toBool());
        auto *movies = ui.controller.movies();
        // The fake's item of a row
        const auto idOf = [](int row) {
            return QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('0'));
        };
        const auto card = [&](int row) {
            return Ui::itemIn(page, QStringLiteral("mediaCard_") + idOf(row));
        };
        QTRY_VERIFY(card(0) && card(2) && card(4));
        QQuickItem *bar = Ui::itemIn(page, QStringLiteral("selectionBar"));
        QTRY_VERIFY(bar && bar->isVisible());
        QTRY_VERIFY(Ui::itemIn(card(0), QStringLiteral("cardSelect")) != nullptr);
        QVERIFY(ui.showsText(QStringLiteral("No items selected")));

        ui.clickCenter(card(0));
        ui.clickCenter(card(2));
        QTRY_COMPARE(movies->selectedCount(), 2);
        QCOMPARE(ui.currentDetails(), page);
        QTRY_VERIFY(ui.showsText(QStringLiteral("2 items selected")));
        QTRY_VERIFY(
            Ui::itemIn(card(0), QStringLiteral("cardSelect"))->property("checked").toBool());
        QVERIFY(!Ui::itemIn(card(1), QStringLiteral("cardSelect"))->property("checked").toBool());

        // Mark as Watched writes each item of the selection, one after the other
        QObject *watched = page->findChild<QObject *>(QStringLiteral("selectionMarkWatched"));
        QVERIFY(watched && watched->property("visible").toBool());
        QTRY_VERIFY(watched->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(watched, "trigger"));
        QTRY_COMPARE(ui.server.playedWrites.size(), 2);
        QVERIFY(ui.server.playedWrites.at(0).route.contains(idOf(0).toLatin1()));
        QVERIFY(ui.server.playedWrites.at(1).route.contains(idOf(2).toLatin1()));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Marked 2 items as watched")));

        // Refresh Metadata… asks first; a refusal of the server is said as one, not as a lost connection
        ui.server.refreshStatus = 403;
        QObject *refresh = page->findChild<QObject *>(QStringLiteral("selectionRefresh"));
        QVERIFY(refresh && refresh->property("visible").toBool());
        QTRY_VERIFY(refresh->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QObject *refreshDialog = ui.popup(QStringLiteral("refreshMetadataDialog"));
        QTRY_VERIFY(refreshDialog && refreshDialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("refreshMetadataConfirm")),
                                          "trigger"));
        QTRY_COMPARE(ui.server.refreshRequests.size(), 2);
        QTRY_VERIFY(ui.showsText(QStringLiteral("The server did not allow a metadata refresh")));
        ui.server.refreshStatus = 204;

        // Select All takes the other rows; Add to Playlist… leaves out what the playlist holds
        QObject *all = page->findChild<QObject *>(QStringLiteral("selectionSelectAll"));
        QVERIFY(all);
        QTRY_VERIFY(all->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(all, "trigger"));
        QTRY_COMPARE(movies->selectedCount(), 5);
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), {idOf(1)});
        QObject *add = page->findChild<QObject *>(QStringLiteral("selectionAddToPlaylist"));
        QVERIFY(add && add->property("visible").toBool());
        QTRY_VERIFY(add->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(add, "trigger"));
        QObject *picker = ui.popup(QStringLiteral("addToPlaylistDialog"));
        QTRY_VERIFY(picker && picker->property("opened").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("addToPlaylistRow_0")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(picker, "pick", Q_ARG(QVariant, evening)));
        QTRY_COMPARE(ui.server.playlistItemIds(evening),
                     (QStringList{idOf(1), idOf(0), idOf(2), idOf(3), idOf(4)}));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Added 4 items to the playlist")));
        QTRY_VERIFY(!picker->property("visible").toBool());

        // Esc leaves the mode and drops the selection; the page stays
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!page->property("selecting").toBool());
        QCOMPARE(movies->selectedCount(), 0);
        QTRY_VERIFY(!bar->isVisible());
        QCOMPARE(ui.currentDetails(), page);
        QObject *select = page->findChild<QObject *>(QStringLiteral("librarySelectAction"));
        QVERIFY(select && select->property("visible").toBool()
                && select->property("enabled").toBool());
    }

    // Group Versions in the selection bar is for administrators and a selection of movies, episodes or videos of one kind: for 2 to 8 items it sends the ids after a confirmation, then the Select mode ends and the list is read again, and for another count it says the range; a refusal keeps the selection and says why
    void groupVersionsIsOfferedToAdministratorsForTwoToEightMovies()
    {
        for (const bool administrator : {false, true}) {
            Ui ui(m_home->path());
            ui.server.administrator = administrator;
            ui.server.generatedItemTotal = 10;
            QVERIFY(ui.load());
            QVERIFY(ui.signIn());
            QVERIFY(ui.clickTab(QStringLiteral("Movies")));
            QQuickItem *page = nullptr;
            QTRY_VERIFY((page = ui.currentDetails()) != nullptr
                        && page->objectName() == QStringLiteral("libraryPage"));
            auto *movies = ui.controller.movies();
            QTRY_COMPARE(movies->rowCount(), 10);
            QVERIFY(QMetaObject::invokeMethod(page, "startSelecting"));
            QTRY_VERIFY(page->property("selecting").toBool());
            QObject *group = page->findChild<QObject *>(QStringLiteral("selectionGroupVersions"));
            QVERIFY(group);
            // The bar's literal is the client's limit
            QQuickItem *bar = Ui::itemIn(page, QStringLiteral("selectionBar"));
            QVERIFY(bar);
            QCOMPARE(bar->property("maxVersions").toInt(), Kinefin::MaxMergeVersions);
            QVERIFY(movies->toggleSelected(0));
            QVERIFY(movies->toggleSelected(1));
            if (!administrator) {
                QTest::qWait(50);
                QVERIFY(!group->property("visible").toBool());
                continue;
            }
            QTRY_VERIFY(group->property("visible").toBool());
            QTRY_VERIFY(group->property("enabled").toBool());
            QObject *dialog = page->findChild<QObject *>(QStringLiteral("groupVersionsDialog"));
            QVERIFY(dialog);
            // One item, or more than 8, cannot be grouped: the action says the range and asks nothing
            QVERIFY(movies->toggleSelected(1));
            QCOMPARE(movies->selectedCount(), 1);
            QTRY_VERIFY(group->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(group, "trigger"));
            QTRY_VERIFY(ui.showsText(
                QStringLiteral("Select between 2 and 8 items to group them as versions")));
            QVERIFY(movies->selectAll());
            QCOMPARE(movies->selectedCount(), 10);
            QVERIFY(QMetaObject::invokeMethod(group, "trigger"));
            QTest::qWait(300);
            QVERIFY(!dialog->property("visible").toBool());
            QVERIFY(ui.server.versionWrites.isEmpty());
            movies->clearSelection();
            for (int row = 0; row < 8; ++row)
                QVERIFY(movies->toggleSelected(row));
            QVERIFY(QMetaObject::invokeMethod(group, "trigger"));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QCOMPARE(dialog->property("itemIds").toStringList().size(), 8);
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("visible").toBool());
            movies->clearSelection();

            // A refusal says why and keeps the mode and the selection
            QVERIFY(movies->toggleSelected(0));
            QVERIFY(movies->toggleSelected(1));
            QTRY_VERIFY(group->property("enabled").toBool());
            const QStringList ids = movies->selectedIds();
            ui.server.versionWriteStatus = 400;
            QVERIFY(QMetaObject::invokeMethod(group, "trigger"));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QCOMPARE(dialog->property("itemIds").toStringList(), ids);
            QVERIFY(ui.server.versionWrites.isEmpty());
            QVERIFY(QMetaObject::invokeMethod(dialog, "confirm"));
            QTRY_COMPARE(ui.server.versionWrites.size(), 1);
            QTRY_VERIFY(
                ui.showsText(QStringLiteral("The server could not group these items as versions")));
            QVERIFY(page->property("selecting").toBool());
            QCOMPARE(movies->selectedCount(), 2);

            // Grouped: the ids go out in one request, the mode ends and the list is read again
            ui.server.versionWriteStatus = 204;
            const qsizetype reads = ui.server.itemsRoutes.size();
            QTRY_VERIFY(group->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(group, "trigger"));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog, "confirm"));
            QTRY_COMPARE(ui.server.versionWrites.size(), 2);
            const QByteArray write = ui.server.versionWrites.constLast();
            QVERIFY(write.startsWith("POST /jellyfin/Videos/MergeVersions?"));
            QCOMPARE(QUrlQuery(QUrl(QString::fromLatin1(write.mid(5))))
                         .queryItemValue(QStringLiteral("ids")),
                     ids.join(QLatin1Char(',')));
            QTRY_VERIFY(ui.showsText(QStringLiteral("Versions grouped")));
            QTRY_VERIFY(!page->property("selecting").toBool());
            QCOMPARE(movies->selectedCount(), 0);
            QTRY_VERIFY(ui.server.itemsRoutes.size() > reads);
        }
    }

    // Add to Playlist… in the toolbar's overflow menu opens the picker for the library the page shows; the notification says what went in: nothing new, the first videos of a library whose listing stopped short of its total, nothing from a library with no video, or a failure
    void aLibraryGoesIntoAPlaylistFromItsToolbar()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 3;
        QStringList videos;
        for (int row = 0; row < 4; ++row)
            videos.append(QStringLiteral("%1").arg(row + 1, 32, 16, QLatin1Char('0')));
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), videos.first(3));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QObject *add = nullptr;
        QTRY_VERIFY((add = ui.currentDetails()->findChild<QObject *>(
                         QStringLiteral("libraryAddToPlaylistAction")))
                    != nullptr);
        QTRY_VERIFY(add->property("visible").toBool());
        QObject *picker = ui.popup(QStringLiteral("addToPlaylistDialog"));
        QVERIFY(picker);
        // Picks Evening in the picker the action opens; true once the add has ended
        const auto addToEvening = [&] {
            if (!QMetaObject::invokeMethod(add, "trigger")
                || !qWaitForScaled([picker] { return picker->property("opened").toBool(); }, 5000)
                || picker->property("itemId").toString() != kMovies
                || !picker->property("library").toBool()
                || !QMetaObject::invokeMethod(picker, "pick", Q_ARG(QVariant, evening)))
                return false;
            return qWaitForScaled(
                [&] {
                    return !picker->property("visible").toBool()
                           && !ui.controller.playlists()->writing();
                },
                5000);
        };

        QVERIFY(addToEvening());
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("The playlist already holds every video of the library")));
        QCOMPARE(ui.server.playlistItemIds(evening), videos.first(3));

        ui.server.generatedItemTotal = 5000;
        ui.server.generatedAvailable = 4;
        QVERIFY(addToEvening());
        QTRY_VERIFY(ui.showsText(QStringLiteral(
            "The playlist holds the first 4 videos of the library: the others were not added")));
        QCOMPARE(ui.server.playlistItemIds(evening), videos);

        ui.server.generatedItemTotal = 0;
        ui.server.generatedAvailable = -1;
        QVERIFY(addToEvening());
        QTRY_VERIFY(ui.showsText(QStringLiteral("The library holds no videos to add")));

        ui.server.itemsResponder = [](const QByteArray &route) {
            return route.contains("filters=IsNotFolder") ? std::pair<int, QByteArray>{500, {}}
                                                         : std::pair<int, QByteArray>{};
        };
        QVERIFY(addToEvening());
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("The library could not be added to the playlist: "
                                        "check the connection to the server and try again")));
        QCOMPARE(ui.server.playlistItemIds(evening), videos);
    }

    // A playlist whose one reply passes the response cap has its entries read page by page for the duplicate check; one with more entries than that read takes fails the add: the notification says why, and nothing is sent
    void aLibraryIsNotAddedToAPlaylistTooLargeToCheck()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 3;
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), {kMovieId});
        FakeJellyfin::FakePlaylist *playlist = ui.server.playlistById(evening);
        QVERIFY(playlist);
        // The copies of one entry share its strings: 300,001 of them cost little
        const FakeJellyfin::FakePlaylistEntry entry = playlist->entries.constFirst();
        playlist->entries.reserve(Kinefin::PlaylistsController::MaxScanEntries + 1);
        while (playlist->entries.size() <= Kinefin::PlaylistsController::MaxScanEntries)
            playlist->entries.append(entry);
        // The server's reply to the whole-playlist read is past the 1 MiB cap (the client stops at the cap and does not parse it)
        ui.server.playlistRawBody = QByteArray(R"({"OpenAccess":false,"Shares":[],"ItemIds":[]})")
                                    + QByteArray(2 * 1024 * 1024, ' ');
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QObject *add = nullptr;
        QTRY_VERIFY((add = ui.currentDetails()->findChild<QObject *>(
                         QStringLiteral("libraryAddToPlaylistAction")))
                    != nullptr);
        QTRY_VERIFY(add->property("visible").toBool());
        QObject *picker = ui.popup(QStringLiteral("addToPlaylistDialog"));
        QVERIFY(picker);
        QVERIFY(QMetaObject::invokeMethod(add, "trigger"));
        QTRY_VERIFY(picker->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(picker, "pick", Q_ARG(QVariant, evening)));
        QTRY_VERIFY(ui.showsText(QStringLiteral(
            "This playlist is too large to check for duplicates, so nothing was added")));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTRY_VERIFY(!ui.controller.playlists()->writing());
        // The entries were read page by page, in pages of ids, and no write went out
        const QByteArray pageSize =
            QByteArray("limit=") + QByteArray::number(Kinefin::MaxPlaylistIdPageSize);
        QVERIFY(std::any_of(ui.server.playlistRequests.cbegin(), ui.server.playlistRequests.cend(),
                            [&pageSize](const auto &request) {
                                return request.method == "GET" && request.route.contains("/Items?")
                                       && request.route.contains(pageSize);
                            }));
        QVERIFY(std::none_of(ui.server.playlistRequests.cbegin(), ui.server.playlistRequests.cend(),
                             [](const auto &request) { return request.method != "GET"; }));
        QCOMPARE(ui.server.playlistById(evening)->entries.size(),
                 qsizetype(Kinefin::PlaylistsController::MaxScanEntries) + 1);
    }

    void selectorNamesArePlainText()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>Films</b><img src=\"http://evil.invalid/x.png\">");
        ui.serveTwoMovieLibraries(hostile);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(selector);
        QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 2)));
        QTRY_COMPARE(selector->property("displayText").toString(), hostile);
        // The popup builds its entries: the name shows in the box and in the list
        auto *popup = selector->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(popup->property("opened").toBool());
        // The rows of the list are menu items, which hold the name as data: the labels that draw it are the ones that matter, the box's and the row's
        const auto drawn = [&ui, &hostile] {
            QList<const QQuickItem *> labels;
            for (const QQuickItem *label : ui.itemsWithText(hostile)) {
                if (!label->inherits("QQuickAbstractButton"))
                    labels.append(label);
            }
            return labels;
        };
        QTRY_VERIFY(drawn().size() >= 2);
        for (const QQuickItem *label : drawn())
            QVERIFY2(showsPlainText(label), qPrintable(Ui::describe(label)));
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void aVeryLongLibraryNameKeepsTheSelectorWithinItsCap()
    {
        Ui ui(m_home->path());
        ui.serveTwoMovieLibraries(QString(200, QLatin1Char('W')));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(selector);
        QVERIFY(QMetaObject::invokeMethod(selector, "activated", Q_ARG(int, 2)));
        QTRY_VERIFY(selector->property("displayText").toString().size() >= 200);
        QTest::qWait(200);
        const qreal cap = gridUnitOf(ui) * 16;
        QTRY_VERIFY2(selector->width() <= cap + 1,
                     qPrintable(QStringLiteral("selector is %1 wide").arg(selector->width())));
        QTRY_VERIFY(selector->width() < ui.window->width() / 2);
    }

    // Search is the popup's at every width: a tab has no field of its own (a Compact window had one under its toolbar), and what is typed in the popup never reaches the list of a tab
    void noTabHasASearchFieldAtAnyWidth()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 40;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        const auto hasField = [&ui] {
            return ui.item(QStringLiteral("librarySearchField")) != nullptr
                   || ui.item(QStringLiteral("headerSearchField")) != nullptr;
        };
        QTRY_VERIFY(libraryViewBuilt(ui));
        QVERIFY(!ui.window->property("compactHeader").toBool());
        QVERIFY(!hasField());
        // A Compact window has no rail with the Search entry, and the page still carries no field: one built for the new layout would come a moment after it
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QTRY_VERIFY(libraryViewBuilt(ui));
        QTest::qWait(300);
        QVERIFY(!hasField());
        QVERIFY(ui.clickTab(QStringLiteral("Shows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) != nullptr);
        QTest::qWait(300);
        QVERIFY(!hasField());
        // Typing goes to the search popup and to no list
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("ab"));
        QTRY_COMPARE(ui.controller.search()->term(), QStringLiteral("ab"));
        QCOMPARE(ui.controller.movies()->searchTerm(), QString());
        QCOMPARE(ui.controller.shows()->searchTerm(), QString());
        QVERIFY(ui.closeSearchPopup());
        QVERIFY(!hasField());
    }

    void browseStateSurvivesRestart()
    {
        {
            Ui ui(m_home->path());
            ui.server.generatedItemTotal = 10;
            ui.serveTwoMovieLibraries();
            QVERIFY(ui.load());
            QVERIFY(buildState(ui, QStringLiteral("moviesTwoLibraries")));
            QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("librarySelector")),
                                              "activated", Q_ARG(int, 2)));
            QTRY_COMPARE(ui.controller.movies()->libraryId(), kMovies2);
            ui.controller.movies()->setSortKey(Kinefin::LibraryItemsModel::DateAdded);
            ui.controller.movies()->setDescending(true);
            ui.controller.movies()->setFilter(Kinefin::LibraryItemsModel::Unplayed);
            QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        }
        // A new run of the application on the same profile: the library and the view come back
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        ui.serveTwoMovieLibraries();
        QVERIFY(ui.load());
        // The startup restore of the stored server fails first, as the first run's port is closed; the new address then signs in with the saved session, or the login is asked
        QTRY_VERIFY(!ui.controller.errorText().isEmpty());
        ui.controller.connectTo(address(ui.server));
        QTRY_VERIFY(ui.controller.state() == ConnectionController::NeedsLogin
                    || ui.controller.state() == ConnectionController::Authenticated);
        if (ui.controller.state() == ConnectionController::NeedsLogin)
            ui.controller.login(QStringLiteral("fixture-user"), QStringLiteral("fixture-password"));
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        // The tabs of the libraries appear with the views: a click before that lands on a tab that moves
        QTRY_COMPARE(ui.tabNames().size(), 6);
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QTRY_COMPARE(ui.controller.movies()->libraryId(), kMovies2);
        QCOMPARE(ui.controller.movies()->sortKey(), Kinefin::LibraryItemsModel::DateAdded);
        QVERIFY(ui.controller.movies()->descending());
        QCOMPARE(ui.controller.movies()->filter(), Kinefin::LibraryItemsModel::Unplayed);
        // The search term is never kept
        QCOMPARE(ui.controller.movies()->searchTerm(), QString());
    }

    void theFilterRowsAndTheirTintStayClearOfTheScrollBar_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    // The bar sits over the edge of its list: the rows are as wide as the list minus the bar, so neither a row nor the tint of the current one reaches it
    void theFilterRowsAndTheirTintStayClearOfTheScrollBar()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        // Enough tags for the list to scroll
        QJsonArray tags;
        for (int i = 0; i < 100; ++i)
            tags.append(QStringLiteral("tag %1").arg(i, 3, 10, QLatin1Char('0')));
        ui.server.listingRawBody.insert(
            QStringLiteral("Filters"),
            QJsonDocument(QJsonObject{{QStringLiteral("Genres"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Id"), kSciFi},
                                           {QStringLiteral("Name"), QStringLiteral("Sci-Fi")}}}},
                                      {QStringLiteral("Tags"), tags}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        auto *movies = ui.controller.movies();
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
        QVERIFY(list);
        // The tint shows on the current row of a list that has the focus
        QVERIFY(QMetaObject::invokeMethod(list, "forceActiveFocus",
                                          Q_ARG(Qt::FocusReason, Qt::TabFocusReason)));
        QTRY_VERIFY(list->hasActiveFocus());
        const QQuickItem *bar = nullptr;
        QTRY_VERIFY((bar = shownItem(ui, QStringLiteral("filterOptionsListScrollBar"))) != nullptr);
        QQuickItem *tint = nullptr;
        QTRY_VERIFY((tint = shownItem(ui, QStringLiteral("filterRowTint"))) != nullptr);
        // The side that faces the bar: the right edge, the left one in a mirrored layout
        const auto clearOf = [rightToLeft](const QRectF &rect, const QRectF &barRect) {
            return rightToLeft ? rect.left() >= barRect.right() - 0.5
                               : rect.right() <= barRect.left() + 0.5;
        };
        const QRectF barRect = sceneRect(bar);
        QVERIFY(barRect.width() > 0);
        QCOMPARE(barRect.x() > list->mapToScene(QPointF(0, 0)).x(), !rightToLeft);
        int rows = 0;
        // The rows the view has taken: a delegate still being built for its cache buffer sits unplaced at the origin of the list until the view takes it
        for (int index = 0; index < list->property("count").toInt(); ++index) {
            QQuickItem *row = nullptr;
            QVERIFY(QMetaObject::invokeMethod(list, "itemAtIndex", Q_RETURN_ARG(QQuickItem *, row),
                                              Q_ARG(int, index)));
            if (!row || !row->isVisible() || row->width() <= 0)
                continue;
            ++rows;
            QVERIFY2(clearOf(sceneRect(row), barRect),
                     qPrintable(row->objectName()
                                + QStringLiteral(" reaches the bar: row %1,%2 %3 wide, bar %4,%5 "
                                                 "%6 wide, list %7,%8 %9 wide")
                                      .arg(sceneRect(row).x())
                                      .arg(sceneRect(row).y())
                                      .arg(sceneRect(row).width())
                                      .arg(barRect.x())
                                      .arg(barRect.y())
                                      .arg(barRect.width())
                                      .arg(list->mapToScene(QPointF(0, 0)).x())
                                      .arg(list->mapToScene(QPointF(0, 0)).y())
                                      .arg(list->width())));
        }
        QVERIFY(rows > 3);
        // The tint is inside its row, within the insets and the radius of the style's own hover
        const QRectF tintRect = sceneRect(tint);
        QVERIFY(clearOf(tintRect, barRect));
        const QQuickItem *current = tint->parentItem();
        QVERIFY(current);
        const QRectF rowRect = sceneRect(current);
        QVERIFY(tintRect.left() >= rowRect.left() + current->property("leftInset").toReal() - 0.5);
        QVERIFY(tintRect.right()
                <= rowRect.right() - current->property("rightInset").toReal() + 0.5);
        QVERIFY(tint->property("radius").toReal() > 0);

        // The facet list keeps its rows clear of its own bar while the bar shows, and has the room for itself when the list fits
        const QQuickItem *facetBar = ui.item(QStringLiteral("filterFacetListScrollBar"));
        QVERIFY(facetBar);
        const bool facetBarShows = facetBar->property("size").toReal() < 1;
        const QRectF facetBarRect = sceneRect(facetBar);
        QQuickItem *facetList = ui.item(QStringLiteral("filterFacetList"));
        QVERIFY(facetList);
        int entries = 0;
        // The rows the view has taken, as above: the entries are read through the view and not by their names, which a delegate still being built for the cache buffer carries too
        for (int index = 0; index < facetList->property("count").toInt(); ++index) {
            QQuickItem *row = nullptr;
            QVERIFY(QMetaObject::invokeMethod(facetList, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, index)));
            if (!row || !row->isVisible() || row->width() <= 0)
                continue;
            ++entries;
            if (facetBarShows)
                QVERIFY2(clearOf(sceneRect(row), facetBarRect),
                         qPrintable(row->objectName() + QStringLiteral(" reaches the bar")));
            else
                QVERIFY2(!clearOf(sceneRect(row), facetBarRect),
                         qPrintable(row->objectName()
                                    + QStringLiteral(" leaves room for a bar that is not shown")));
        }
        QVERIFY(entries > 3);
    }

    void theFilterListsScrollByTheSystemStepAndStopAtTheirEnds()
    {
        Ui ui(m_home->path());
        // Enough tags for the values to scroll
        QJsonArray tags;
        for (int i = 0; i < 100; ++i)
            tags.append(QStringLiteral("tag %1").arg(i, 3, 10, QLatin1Char('0')));
        ui.server.listingRawBody.insert(
            QStringLiteral("Filters"),
            QJsonDocument(QJsonObject{{QStringLiteral("Genres"),
                                       QJsonArray{QJsonObject{
                                           {QStringLiteral("Id"), kSciFi},
                                           {QStringLiteral("Name"), QStringLiteral("Sci-Fi")}}}},
                                      {QStringLiteral("Tags"), tags}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        // A height below the shell's least one, which holds every facet, makes the facet list scroll as well
        const int low = 20 * int(gridUnitOf(ui));
        ui.window->setMinimumHeight(low);
        ui.window->resize(1000, low);
        QTRY_COMPARE(ui.window->height(), low);
        auto *movies = ui.controller.movies();
        QTRY_COMPARE(movies->filterOptions()->legacyStatus(), Kinefin::FilterOptionsModel::Ready);
        QTRY_VERIFY(movies->filterOptions()->tagsAvailable());
        QVERIFY(openFilterDialog(ui));
        QVERIFY(showFacet(ui, QStringLiteral("tags")));
        const auto wheel = [&ui](const QQuickItem *view, const QPoint &pixels, int angle) {
            const QPoint at =
                view->mapToScene(QPointF(view->width() / 2, view->height() / 2)).toPoint();
            QWheelEvent event(at, ui.window->mapToGlobal(at), pixels, QPoint(0, angle),
                              Qt::NoButton, Qt::NoModifier,
                              pixels.isNull() ? Qt::NoScrollPhase : Qt::ScrollUpdate, false);
            QCoreApplication::sendEvent(ui.window, &event);
        };
        const auto checkList = [&](const QString &name) {
            QQuickItem *list = ui.item(name);
            // Kirigami's handler scrolls the list: its step is the system's
            QObject *handler =
                list ? list->findChild<QObject *>(name + QStringLiteral("Wheel")) : nullptr;
            QVERIFY2(list && handler, qPrintable(name));
            const qreal step = handler->property("verticalStepSize").toReal();
            QVERIFY2(step > 0, qPrintable(name));
            const auto contentY = [list] { return list->property("contentY").toReal(); };
            // The list builds its rows as it scrolls, and its origin and content height follow: both are read again each time
            const auto top = [list] {
                return list->property("originY").toReal() - list->property("topMargin").toReal();
            };
            const auto bottom = [list] {
                return list->property("originY").toReal() + list->property("contentHeight").toReal()
                       + list->property("bottomMargin").toReal() - list->height();
            };
            const auto at = [&](qreal wanted) { return qAbs(contentY() - wanted) < 1; };
            const qreal start = top();
            // The list shows the current facet: it may start scrolled
            list->setProperty("contentY", start);
            QVERIFY2(bottom() - start > step + 1,
                     qPrintable(name + QStringLiteral(" is too short")));
            QTRY_VERIFY(at(start));
            // One notch down moves it by the step of the handler, one up brings it back
            wheel(list, QPoint(), -120);
            QTRY_VERIFY2(
                at(start + step),
                qPrintable(
                    QStringLiteral("%1: %2 of %3").arg(name).arg(contentY() - start).arg(step)));
            wheel(list, QPoint(), 120);
            QTRY_VERIFY(at(start));
            // A touchpad moves it by the pixels of its event, less than a notch (the handler scales them)
            wheel(list, QPoint(0, -30), -30);
            QTRY_VERIFY2(contentY() - start > 5 && contentY() - start < step, qPrintable(name));
            wheel(list, QPoint(0, 30), 30);
            QTRY_VERIFY2(at(start), qPrintable(name));
            // Past the start it stops there (the wait is for a move that must not come)
            wheel(list, QPoint(), 120);
            QTest::qWait(300);
            QVERIFY2(at(start), qPrintable(name));
            // A notch at a time with the layout in between, as a wheel comes
            for (int i = 0; i < 80 && contentY() < bottom() - 0.5; ++i) {
                wheel(list, QPoint(), -120);
                QTest::qWait(20);
            }
            QTRY_VERIFY2(at(bottom()), qPrintable(name));
            wheel(list, QPoint(), -120);
            QTest::qWait(300);
            QVERIFY2(at(bottom()), qPrintable(name));
        };
        checkList(QStringLiteral("filterOptionsList"));
        checkList(QStringLiteral("filterFacetList"));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiLibrary>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_library.moc"
