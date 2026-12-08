// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the shell: the rail, the drawer, the main menu, the header, tabs, Back and Escape and the search popup
#include "UiHarness.h"

namespace {
// The Quick Connect dialog open, reached as a user does: the main menu and its entry; null when it did not come up
QObject *openQuickConnectFromTheMenu(Ui &ui)
{
    QObject *action = ui.shellAction(QStringLiteral("quickConnectAction"));
    QObject *dialog = ui.popup(QStringLiteral("quickConnectDialog"));
    if (!action || !dialog
        || !qWaitForScaled([action] { return action->property("visible").toBool(); }))
        return nullptr;
    if (!ui.openMainMenuByClick())
        return nullptr;
    QQuickItem *entry = nullptr;
    const auto findEntry = [&] {
        for (QQuickItem *candidate : ui.menuItems(QStringLiteral("mainMenu"))) {
            if (candidate->objectName() == QLatin1String("menuQuickConnectItem")
                && candidate->isVisible())
                entry = candidate;
        }
        return entry != nullptr;
    };
    if (!qWaitForScaled(findEntry) || !QMetaObject::invokeMethod(entry, "click"))
        return nullptr;
    return qWaitForScaled([dialog] { return dialog->property("opened").toBool(); }) ? dialog
                                                                                    : nullptr;
}
} // namespace

class TestUiShell : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // The rail with its labels shows a tooltip only where it says what the entry does not: the user's avatar, a count; an entry whose label says it all has none
    void theLabelledRailHasTooltipsOnlyWhereTheySayMore()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200, 900));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *home = ui.item(QStringLiteral("sidebarEntry_home"));
        QQuickItem *menu = ui.item(QStringLiteral("sidebarMenuButton"));
        QQuickItem *queue = ui.item(QStringLiteral("queueButton"));
        QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        QVERIFY(home && menu && queue && user);
        QVERIFY(!ui.item(QStringLiteral("shellSidebar"))->property("compact").toBool());
        for (const QQuickItem *entry : {home, menu, queue, user})
            QVERIFY2(entry->property("railTipNeeded").isValid(), qPrintable(entry->objectName()));
        const auto needed = [](const QQuickItem *entry) {
            return entry->property("railTipNeeded").toBool();
        };
        QVERIFY(!needed(home));
        QVERIFY(!needed(menu));
        QVERIFY(!needed(queue));
        QVERIFY(needed(user));
        ui.fillQueue();
        QTRY_VERIFY(needed(queue));
        ui.controller.queue()->clear();
        QTRY_VERIFY(!needed(queue));

        // Under the pointer: Home stays without a tooltip, the avatar names the user
        const auto tipOf = [](QQuickItem *entry) -> QObject * {
            for (QObject *child : entry->children()) {
                if (child->inherits("QQuickToolTip"))
                    return child;
            }
            return nullptr;
        };
        QObject *homeTip = tipOf(home);
        QObject *userTip = tipOf(user);
        QVERIFY(homeTip && userTip);
        QTest::mouseMove(
            ui.window, home->mapToScene(QPointF(home->width() / 2, home->height() / 2)).toPoint());
        QTRY_VERIFY(home->property("hovered").toBool());
        QTest::qWait(scaled(1500));
        QVERIFY(!homeTip->property("visible").toBool());
        QTest::mouseMove(
            ui.window, user->mapToScene(QPointF(user->width() / 2, user->height() / 2)).toPoint());
        QTRY_VERIFY(userTip->property("visible").toBool());
        QVERIFY(userTip->property("text").toString().startsWith(QStringLiteral("Switch User")));
        QVERIFY(ui.pointerLeaves());
        // The keyboard focus names it too, and not Home
        user->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(userTip->property("visible").toBool());
        home->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(!userTip->property("visible").toBool());
        QTest::qWait(scaled(1500));
        QVERIFY(!homeTip->property("visible").toBool());
    }

    void aPlainToolTipShowsMarkupAsText()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQmlComponent component(&ui.engine);
        component.setData("import QtQuick\nimport org.kde.kinefin\nItem {\n"
                          "    property QtObject tipObject: tip\n"
                          "    PlainToolTip { id: tip; text: \"<b>bold</b> name\" }\n"
                          "}",
                          QUrl());
        std::unique_ptr<QObject> created(component.create());
        QVERIFY2(created, qPrintable(component.errorString()));
        QObject *tip = created->property("tipObject").value<QObject *>();
        QVERIFY(tip);
        auto *content = tip->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        // The label that renders the text reads it as plain text, so a name that starts with a tag stays a name
        bool found = false;
        for (QQuickItem *item : allItems(content)) {
            if (item->property("text").toString() == QStringLiteral("<b>bold</b> name")) {
                found = true;
                QCOMPARE(item->property("textFormat").toInt(), int(Qt::PlainText));
            }
        }
        QVERIFY(found);
    }

    void aMessageBoxIsBuiltWhenItFirstShowsAndKept()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 30;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Ready);
        QQuickItem *box = ui.item(QStringLiteral("libraryFailedBox"));
        QVERIFY(box);
        const auto built = [box] {
            for (const QQuickItem *child : box->childItems()) {
                if (child->inherits("QQuickLoader"))
                    return child->property("item").value<QObject *>() != nullptr;
            }
            return false;
        };
        // A page holds several hidden boxes: none of them builds its Kirigami message
        QVERIFY(!box->isVisible());
        QVERIFY(!built());

        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
        ui.controller.movies()->reload();
        QTRY_VERIFY(box->isVisible());
        QVERIFY(built());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not load this library"), false));

        // Hidden again, the box keeps what it built
        ui.server.listingStatus.clear();
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_VERIFY(!box->isVisible());
        QVERIFY(built());
    }

    void ctrlFOpensTheSearchPopupWithTheFieldInFocusAndOnlyOnce()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const int depth = ui.stackDepth();
        QVERIFY(ui.openSearchPopup() != nullptr);
        QCOMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Empty);
        QVERIFY(ui.showsText(QStringLiteral("Search your libraries")));
        // The search is a popup over the page in front, not a place: the stack gains nothing and the rail keeps the page's section marked
        QCOMPARE(ui.stackDepth(), depth);
        QVERIFY(!ui.item(QStringLiteral("searchPage")));
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        // A second Ctrl+F keeps the field in focus and opens nothing else (an ambiguous shortcut would be a warning, and a failure)
        QTest::keyClick(ui.window, Qt::Key_F, Qt::ControlModifier);
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth);
        QVERIFY(ui.searchPopupOpen());
        QVERIFY(ui.item(QStringLiteral("searchField"))->hasActiveFocus());
        // It stands in the area of the page, clear of the rail, and is not squeezed: the empty state has room
        const QRectF rect = popupRect(ui.searchPopup());
        QVERIFY2(rect.left() >= ui.sidebarWidth() - 0.5, qPrintable(QString::number(rect.left())));
        QVERIFY2(rect.height() >= ui.searchPopup()->property("minimumBodyHeight").toReal(),
                 qPrintable(QString::number(rect.height())));
        // It keeps room on both sides, the one at the page's scroll bar included
        const qreal sideMargin = ui.searchPopup()->property("sideMargin").toReal();
        QVERIFY(sideMargin > 0);
        QVERIFY2(rect.left() - ui.sidebarWidth() >= sideMargin - 0.5,
                 qPrintable(QString::number(rect.left())));
        QVERIFY2(ui.window->width() - rect.right() >= sideMargin - 0.5,
                 qPrintable(QString::number(rect.right())));
    }

    // "/" opens the popup like Ctrl+F; once the search field has the keyboard, a "/" is text in it and opens nothing else
    void slashOpensTheSearchPopupAndIsTextInTheSearchField()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
        QTRY_VERIFY(ui.searchPopupOpen());
        QQuickItem *field = ui.item(QStringLiteral("searchField"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        // The key that opened the popup is not typed into its field
        QCOMPARE(field->property("text").toString(), QString());
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
        QTRY_COMPARE(field->property("text").toString(), QStringLiteral("/"));
        QVERIFY(ui.searchPopupOpen());
        QVERIFY(field->hasActiveFocus());
        QCOMPARE(ui.stackDepth(), depth);
    }

    void theSearchPopupKeepsRoomOnBothSidesOfItsArea_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("wide") << 1000 << false;
        QTest::newRow("least width") << 0 << false;
        QTest::newRow("right to left") << 1000 << true;
        QTest::newRow("right to left, least width") << 0 << true;
    }

    // The popup is centred in the area beside the rail and keeps the room of its side margin on both sides, which the page's scroll bar (at the trailing edge, the leading one when mirrored) never reaches; a width of 0 is the least width of the window
    void theSearchPopupKeepsRoomOnBothSidesOfItsArea()
    {
        QFETCH(int, width);
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        // A page that scrolls is under the popup, so that its scroll bar is there
        QVERIFY(openScrollingLibrary(ui) != nullptr);
        QVERIFY(ui.opensWindowOfWidth(width > 0 ? width : ui.window->minimumWidth()));
        QVERIFY(ui.openSearchPopup() != nullptr);
        QObject *popup = ui.searchPopup();
        const qreal sideMargin = popup->property("sideMargin").toReal();
        QVERIFY(sideMargin > 0);
        const qreal cap = gridUnitOf(ui) * 52;
        // The rail stands at the leading edge, on the right when mirrored: the area is what it leaves
        const auto gapsProblem = [&]() -> QString {
            const qreal rail = ui.sidebarWidth();
            const qreal areaStart = rightToLeft ? 0 : rail;
            const qreal areaEnd = ui.window->width() - (rightToLeft ? rail : 0);
            const QRectF rect = popupRect(popup);
            const qreal before = rect.left() - areaStart;
            const qreal after = areaEnd - rect.right();
            const QString numbers = QStringLiteral("gaps %1 and %2, margin %3, popup %4 wide")
                                        .arg(before)
                                        .arg(after)
                                        .arg(sideMargin)
                                        .arg(rect.width());
            if (rect.width() <= 0 || rect.width() > cap + 0.5)
                return QStringLiteral("the width is off: ") + numbers;
            if (before < sideMargin - 0.5 || after < sideMargin - 0.5)
                return QStringLiteral("less than the side margin: ") + numbers;
            if (qAbs(before - after) > 1)
                return QStringLiteral("not centred: ") + numbers;
            // Narrower than its cap it keeps exactly the margin
            if (rect.width() < cap - 1 && qAbs(before - sideMargin) > 1)
                return QStringLiteral("more than the side margin: ") + numbers;
            return {};
        };
        QTRY_VERIFY2(gapsProblem().isEmpty(), qPrintable(gapsProblem()));
        // The vertical scroll bars of the page in front, when it shows any, are clear of the popup
        const QRectF rect = popupRect(popup);
        for (QQuickItem *item : allItems(ui.currentDetails())) {
            if (!item->inherits("QQuickScrollBar") || !item->isVisible()
                || item->property("orientation").toInt() != int(Qt::Vertical))
                continue;
            const QRectF bar = sceneRect(item);
            QVERIFY2(bar.right() <= rect.left() + 0.5 || bar.left() >= rect.right() - 0.5,
                     qPrintable(QStringLiteral("scroll bar %1 to %2, popup %3 to %4")
                                    .arg(bar.left())
                                    .arg(bar.right())
                                    .arg(rect.left())
                                    .arg(rect.right())));
        }
    }

    void typingShowsTheGroupedResults()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *field = ui.openSearchPopup();
        QVERIFY(field);
        ui.type(QStringLiteral("a"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Keep typing")));
        ui.type(QStringLiteral("byss"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        for (const QString &heading :
             {QStringLiteral("Movies"), QStringLiteral("Series"), QStringLiteral("Episodes"),
              QStringLiteral("Collections"), QStringLiteral("People")})
            QTRY_VERIFY2(ui.showsText(heading), qPrintable(heading));
        QTRY_VERIFY(Ui::itemIn(ui.item(QStringLiteral("searchResults")),
                               QStringLiteral("mediaCard_") + kMovieId)
                    != nullptr);
        QTRY_VERIFY(Ui::itemIn(ui.item(QStringLiteral("searchResults")),
                               QStringLiteral("personCard_a1b2c3d4e5f60718293a4b5c6d7e8f01"))
                    != nullptr);
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("abyss"));
    }

    void choosingAPersonInTheSearchOpensThePersonPage()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        // Only people match: their row is the first with cards, at the top of the results
        ui.server.itemsByType.clear();
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope({}));
        ui.server.personItems.insert(QStringLiteral("Movie,Series"),
                                     QJsonArray{fixtureObject(QStringLiteral("movie_item"))});
        const QString personId = QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01");
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("mira"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTRY_VERIFY(ui.showsText(QStringLiteral("People")));
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("searchRow_4"))) != nullptr);
        QTRY_VERIFY(listBuilt(row));
        // The name is server text, shown as plain text
        QTRY_VERIFY(!ui.itemsWithText(QStringLiteral("Mira Vale"), false).isEmpty());
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("Mira Vale"), false))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        // Down and Return: the person page opens above the page in front, and the popup closes
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(row->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(!ui.searchPopup()->property("visible").toBool());
        QQuickItem *personPage = ui.item(QStringLiteral("personPage"));
        QVERIFY(personPage);
        QCOMPARE(ui.currentDetails(), personPage);
        QCOMPARE(personPage->property("personId").toString(), personId);
        QCOMPARE(personPage->property("personName").toString(), QStringLiteral("Mira Vale"));
        QTRY_VERIFY(std::any_of(ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                                [&](const QByteArray &route) {
                                    return route.contains(
                                        QByteArray("personIds=" + personId.toLatin1()));
                                }));
        QQuickItem *grid = ui.item(QStringLiteral("personItemsGrid"));
        QVERIFY(grid);
        QTRY_VERIFY(grid->property("count").toInt() > 0);
        // Back, then a click on the card of the popup opens the person again
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.stackDepth(), depth);
        QVERIFY(ui.openSearchPopup() != nullptr);
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("searchResults")),
                                       QStringLiteral("personCard_") + personId))
                        != nullptr
                    && card->isVisible());
        ui.clickCenter(card);
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(!ui.searchPopup()->property("visible").toBool());
        QTRY_VERIFY((personPage = ui.item(QStringLiteral("personPage"))) != nullptr);
        QCOMPARE(personPage->property("personId").toString(), personId);
    }

    void downThenReturnOpensTheResultClosesThePopupAndKeepsTheResults()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("arc"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("searchRow_0"))) != nullptr);
        QTRY_VERIFY(row->property("count").toInt() > 0);
        QTRY_VERIFY(listBuilt(row));
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(row->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        // The result opens its details above the page in front, and the popup is gone
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(!ui.searchPopup()->property("visible").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Arcturus (2012)")));
        QTRY_COMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        // Back, then the popup again: the term and the groups belong to the controller
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(QMetaObject::invokeMethod(stack, "pop", Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.stackDepth(), depth);
        QVERIFY(ui.openSearchPopup() != nullptr);
        QCOMPARE(ui.item(QStringLiteral("searchField"))->property("text").toString(),
                 QStringLiteral("arc"));
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("arc"));
        QCOMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTRY_VERIFY(ui.item(QStringLiteral("searchRow_0")) != nullptr);
    }

    void markupInResultsAndInTheTermIsPlainText()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        const QString hostile =
            QStringLiteral("<b>bold</b><img src=\"http://evil.invalid/x.png\">");
        const QJsonObject movie{
            {QStringLiteral("Id"), kMovieId},
            {QStringLiteral("Type"), QStringLiteral("Movie")},
            {QStringLiteral("Name"), QString(hostile + QStringLiteral(" result"))}};
        ui.server.itemsByType.clear();
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{movie}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        // The term itself carries the markup
        ui.type(hostile);
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTRY_VERIFY(
            !ui.itemsWithText(QString(hostile + QStringLiteral(" result")), false).isEmpty());
        for (QQuickItem *label :
             ui.itemsWithText(QString(hostile + QStringLiteral(" result")), false))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        // The typed term is never echoed into a label: only the field itself holds it
        for (QQuickItem *holder : ui.itemsWithText(QStringLiteral("evil.invalid"), false)) {
            const bool isTitleOfResult =
                holder->property("text").toString().contains(QStringLiteral(" result"));
            QVERIFY2(isTitleOfResult || holder->inherits("QQuickTextField")
                         || holder->inherits("QQuickTextInput"),
                     holder->metaObject()->className());
        }
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void anEmptyResultShowsNoResults()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        ui.server.itemsByType.clear();
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope({}));
        ui.server.listingRawBody.insert(QStringLiteral("Persons"), envelope({}));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("zzzz"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("No results")));
    }

    void lossOfTheSessionDuringASearchReturnsToSignIn()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("abyss"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        ui.server.denyViews = true;
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(!ui.searchPopup()->property("visible").toBool());
        QCOMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Empty);
        QCOMPARE(ui.controller.search()->term(), QString());
    }

    void theSearchKeepsItsResultsWhileANewTermIsSearchedAndShowsNoSpinnerPerGroup()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("abyss"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = ui.item(QStringLiteral("searchRow_0"))) != nullptr
                    && row->property("count").toInt() > 0);
        const int cards = row->property("count").toInt();
        QQuickItem *group = ui.item(QStringLiteral("searchGroup_0"));
        QQuickItem *progress = ui.item(QStringLiteral("searchProgress"));
        QVERIFY(group && progress);
        QVERIFY(group->isVisible());
        QVERIFY(!progress->isVisible());
        // The answer to the next term is out: the groups keep their cards and their titles
        ui.server.heldFamilies.insert(QStringLiteral("Items"));
        ui.type(QStringLiteral("x"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Searching);
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("abyssx"));
        QVERIFY(group->isVisible());
        QVERIFY(row->isVisible());
        QCOMPARE(row->property("count").toInt(), cards);
        QVERIFY(ui.showsText(QStringLiteral("Movies")));
        // No spinner of any group: nothing in the results is a busy indicator or a loading placeholder
        const auto spinners = [&ui] {
            QStringList found;
            for (QQuickItem *candidate : allItems(ui.item(QStringLiteral("searchResults")))) {
                const QString type = QString::fromLatin1(candidate->metaObject()->className());
                if (candidate->isVisible()
                    && (type.contains(QLatin1String("BusyIndicator"))
                        || type.contains(QLatin1String("LoadingPlaceholder"))))
                    found << Ui::describe(candidate);
            }
            return found;
        };
        QVERIFY2(spinners().isEmpty(), qPrintable(spinners().join(QLatin1Char('\n'))));
        // A slow search shows the thin bar under the field, and still no spinner in the groups
        QTRY_VERIFY(progress->isVisible());
        QVERIFY2(spinners().isEmpty(), qPrintable(spinners().join(QLatin1Char('\n'))));
        QVERIFY(group->isVisible());
        QCOMPARE(row->property("count").toInt(), cards);
        // The server answers the next term at once: the answer ends the bar
        ui.server.heldFamilies.clear();
        ui.type(QStringLiteral("y"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTRY_VERIFY(!progress->isVisible());
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("abyssxy"));
        QTRY_VERIFY(row->property("count").toInt() > 0);
    }

    void aFastSearchShowsNoProgressBar()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        QQuickItem *progress = ui.item(QStringLiteral("searchProgress"));
        QVERIFY(progress);
        // The bar never shows between the first key and the results: a search the fake server answers at once is faster than the 300 ms of the bar
        bool shown = false;
        NotifyHook hook(progress, "visible", [&] { shown = shown || progress->isVisible(); });
        ui.type(QStringLiteral("abyss"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTest::qWait(500);
        QVERIFY(!shown);
    }

    void closingTheSearchPopupGivesTheKeyboardBack()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        QQuickItem *entry = ui.sectionEntry(QStringLiteral("favorites"));
        QQuickItem *searchEntry = ui.item(QStringLiteral("sidebarSearch"));
        QVERIFY(entry && searchEntry);
        // Ctrl+F from an entry of the rail, and Escape: the entry has the keyboard again
        entry->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(entry->hasActiveFocus());
        QVERIFY(ui.openSearchPopup() != nullptr);
        QVERIFY(!entry->hasActiveFocus());
        QVERIFY(ui.closeSearchPopup());
        QTRY_VERIFY(entry->hasActiveFocus());
        // The Search entry opens the popup and is never marked: Home keeps the mark of the page under it. Escape gives the keyboard back to the entry that was clicked
        ui.clickCenter(searchEntry);
        QTRY_VERIFY(ui.searchPopupOpen());
        QTRY_VERIFY(ui.item(QStringLiteral("searchField"))->hasActiveFocus());
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        QVERIFY(!searchEntry->property("marked").toBool());
        QVERIFY(ui.sectionEntry(QStringLiteral("home"))->property("marked").toBool());
        QVERIFY(ui.closeSearchPopup());
        QVERIFY(!searchEntry->property("marked").toBool());
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("home"));
        QTRY_VERIFY(searchEntry->hasActiveFocus());
        // Ctrl+F from the page: the control of the page that had the keyboard has it again
        QQuickItem *home = ui.item(QStringLiteral("homePage"));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "focusCurrentPage"));
        QTRY_VERIFY(ui.window->activeFocusItem() != nullptr
                    && home->isAncestorOf(ui.window->activeFocusItem()));
        QQuickItem *before = ui.window->activeFocusItem();
        QVERIFY(ui.openSearchPopup() != nullptr);
        QVERIFY(ui.closeSearchPopup());
        QTRY_VERIFY(before->hasActiveFocus());
        // A click outside the popup closes it the same way
        QVERIFY(ui.openSearchPopup() != nullptr);
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier,
                          QPoint(ui.window->width() - 4, ui.window->height() - 4));
        QTRY_VERIFY(!ui.searchPopup()->property("visible").toBool());
        QTRY_VERIFY(before->hasActiveFocus());
    }

    void theSearchTermAndResultsSurviveClosingThePopup()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.openSearchPopup() != nullptr);
        ui.type(QStringLiteral("abyss"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QVERIFY(ui.closeSearchPopup());
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.controller.search()->term(), QStringLiteral("abyss"));
        // Opened again: the field has the term, selected so that typing replaces it, and the groups are there
        QQuickItem *field = ui.openSearchPopup();
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), QStringLiteral("abyss"));
        QCOMPARE(field->property("selectedText").toString(), QStringLiteral("abyss"));
        QCOMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
        QTRY_VERIFY(ui.item(QStringLiteral("searchRow_0")) != nullptr);
        QVERIFY(ui.showsText(QStringLiteral("Movies")));
        ui.type(QStringLiteral("arc"));
        QTRY_COMPARE(ui.controller.search()->term(), QStringLiteral("arc"));
        QTRY_COMPARE(ui.controller.search()->state(), Kinefin::SearchModel::Results);
    }

    void altLeftAndEscapeGoBackAndDestroyThePage_data()
    {
        QTest::addColumn<int>("key");
        QTest::addColumn<int>("modifiers");
        QTest::newRow("Alt+Left") << int(Qt::Key_Left) << int(Qt::AltModifier);
        QTest::newRow("Escape") << int(Qt::Key_Escape) << int(Qt::NoModifier);
    }

    void altLeftAndEscapeGoBackAndDestroyThePage()
    {
        QFETCH(int, key);
        QFETCH(int, modifiers);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("details")));
        QPointer<QQuickItem> details = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(details);
        const int depth = ui.stackDepth();
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTest::keyClick(ui.window, Qt::Key(key), Qt::KeyboardModifiers(modifiers));
        QTRY_COMPARE(ui.stackDepth(), depth - 1);
        // The page is gone, so its models gave their listing channels back
        QTRY_VERIFY(!details);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) != nullptr);
    }

    void escapeOnTheFirstPageDoesNothing()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QCOMPARE(ui.stackDepth(), 1);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    void escapeClosesTheGenreDialogFirst()
    {
        Ui ui(m_home->path());
        ui.server.itemsByGenre.insert(kSciFi, QStringLiteral("items_genre_scifi"));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(ui.controller.movies()->genreOptions()->available());
        QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
    }

    void searchAfterBackOpensOverThePageBackLeftOn()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->setProperty("requestedItemId", kMovieId);
        QTRY_COMPARE(ui.stackDepth(), 2);
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        // Ctrl+F while the page Back left is still sliding out
        QTest::keyClick(ui.window, Qt::Key_F, Qt::ControlModifier);
        QTRY_VERIFY(ui.searchPopupOpen());
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && ui.window->activeFocusItem()->objectName() == QStringLiteral("searchField"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }

    void noSidebarRemains()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // The old shell's drawer and its rows are gone for good
        QVERIFY(!ui.window->property("globalDrawer").value<QObject *>());
        for (QQuickItem *candidate : allItems(ui.window->contentItem()))
            QVERIFY2(!QString::fromLatin1(candidate->metaObject()->className())
                          .contains(QLatin1String("GlobalDrawer")),
                     qPrintable(Ui::describe(candidate)));
    }

    void theShellModesFollowTheWidth()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 10;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // The limits the shell itself derives from grid units, in pixels
        const int compactLimit = ui.window->property("compactLimit").toInt();
        const int wideLimit = ui.window->property("wideLimit").toInt();
        QVERIFY(compactLimit > 0 && wideLimit > compactLimit);
        const struct Mode {
            int width;
            bool wide;
            bool compact;
        } modes[] = {{wideLimit * 2, true, false},
                     {wideLimit + 10, true, false},
                     {compactLimit + 40, false, false},
                     {compactLimit + 1, false, false},
                     {compactLimit - 40, false, true}};
        for (const Mode &mode : modes) {
            QVERIFY2(ui.opensWindowOfWidth(mode.width), qPrintable(QString::number(mode.width)));
            // A resize reaches the QML bindings that read the width on the next event loop pass: QTRY lets them settle
            QTRY_VERIFY2(ui.window->property("compactHeader").toBool() == mode.compact,
                         qPrintable(QStringLiteral("%1 px: compact %2, want %3")
                                        .arg(mode.width)
                                        .arg(ui.window->property("compactHeader").toBool())
                                        .arg(mode.compact)));
            QTRY_VERIFY2(ui.window->property("wideHeader").toBool() == mode.wide,
                         qPrintable(QStringLiteral("%1 px: wide %2, want %3")
                                        .arg(mode.width)
                                        .arg(ui.window->property("wideHeader").toBool())
                                        .arg(mode.wide)));
            QStringList problems;
            QTRY_VERIFY2((problems = ui.modeProblems(mode.compact)).isEmpty(),
                         qPrintable(QStringLiteral("%1 px: %2")
                                        .arg(mode.width)
                                        .arg(problems.join(QLatin1Char('\n')))));
            // The menu carries what the rail hid, and nothing more
            QObject *menu = ui.popup(QStringLiteral("mainMenu"));
            QVERIFY(menu);
            QVERIFY(QMetaObject::invokeMethod(menu, "open"));
            QTRY_VERIFY(menu->property("opened").toBool());
            const QStringList shown = [&ui, &menu] {
                QStringList names;
                for (QQuickItem *entry : ui.menuItems(QStringLiteral("mainMenu"))) {
                    // A separator has no action to name
                    QObject *action =
                        entry ? entry->property("action").value<QObject *>() : nullptr;
                    if (entry && entry->isVisible() && action)
                        names << action->objectName();
                }
                return names;
            }();
            QVERIFY(QMetaObject::invokeMethod(menu, "close"));
            // The desktop style fades a menu out: opening it again before that ends leaves it closed
            QTRY_VERIFY(!menu->property("visible").toBool());
            // The menu holds the same entries in every mode: the queue, the remote sessions and SyncPlay are rail entries or rows of the drawer
            for (const char *name : {"adminDashboardAction", "refreshAction", "settingsAction",
                                     "shortcutsAction", "aboutAction"})
                QVERIFY2(shown.contains(QLatin1String(name)),
                         qPrintable(QStringLiteral("%1 px: %2 missing")
                                        .arg(mode.width)
                                        .arg(QLatin1String(name))));
            for (const char *name : {"remoteSessionsAction", "syncPlayAction"})
                QVERIFY2(!shown.contains(QLatin1String(name)),
                         qPrintable(QStringLiteral("%1 px: %2 shown")
                                        .arg(mode.width)
                                        .arg(QLatin1String(name))));
            // The sections are entries of the rail in every wide mode: their old header buttons and menu entries are gone
            for (const char *name : {"compactFavoritesAction", "playlistsAction"})
                QVERIFY2(!ui.shellAction(QLatin1String(name)), name);
            for (const char *name : {"favoritesButton", "playlistsButton", "accountButton"})
                QVERIFY2(!ui.item(QLatin1String(name)), name);
            // The page keeps its place beside the rail and under the bar in every mode
            QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                         qPrintable(problems.join(QLatin1Char('\n'))));
        }
    }

    void favoritesAndPlaylistsAreStackRoots()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_VERIFY(!ui.controller.libraries().isEmpty());
        const struct {
            const char *label = nullptr;
            Qt::Key key = Qt::Key_unknown;
            const char *root = nullptr;
            const char *page = nullptr;
            int index = 0;
        } tabs[] = {{"Favorites", Qt::Key_4, "favorites", "favoritesPage", 3},
                    {"Playlists", Qt::Key_5, "playlists", "playlistsPage", 4}};
        for (const auto &tab : tabs) {
            for (const bool byKey : {false, true}) {
                const QString root = QString::fromLatin1(tab.root);
                const QString page = QString::fromLatin1(tab.page);
                if (byKey)
                    QTest::keyClick(ui.window, tab.key, Qt::ControlModifier);
                else
                    QVERIFY(ui.clickTab(QString::fromLatin1(tab.label)));
                QTRY_COMPARE(ui.rootTab(), root);
                QTRY_COMPARE(ui.currentDetails()->objectName(), page);
                QTRY_VERIFY(!ui.tabSwitching());
                QCOMPARE(ui.stackDepth(), 1);
                // The type tabs come with the libraries: all six must be there before one is read by its place
                QTRY_COMPARE(ui.tabButtons().size(), 6);
                for (int index = 0; index < 6; ++index)
                    QTRY_COMPARE(ui.tabButtons().value(index)->property("checked").toBool(),
                                 index == tab.index);
                // Back at the root of a tab does nothing, as on Home
                QTest::keyClick(ui.window, Qt::Key_Escape);
                QTest::qWait(200);
                QCOMPARE(ui.stackDepth(), 1);
                QCOMPARE(ui.currentDetails()->objectName(), page);
                // Home between the two ways in, so that each one opens the tab afresh
                QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
                QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
                QTRY_VERIFY(!ui.tabSwitching());
            }
        }
        // A page above the root is popped by a click on the tab of the root
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openItem",
                                          Q_ARG(QVariant, kMovieId), Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("favorites"));
        QTRY_VERIFY(ui.tabButtons().value(3)->property("checked").toBool());
        QVERIFY(ui.clickTab(QStringLiteral("Favorites")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.rootTab(), QStringLiteral("favorites"));
        // The same for the details of an item opened above Playlists
        QVERIFY(ui.clickTab(QStringLiteral("Playlists")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openItem",
                                          Q_ARG(QVariant, kMovieId), Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("playlists"));
        QVERIFY(ui.clickTab(QStringLiteral("Playlists")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
    }

    void theOneMenuHoldsTheAppEntries()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(1200));
        QTRY_VERIFY(!ui.window->property("compactHeader").toBool());
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        // The server has Quick Connect on: its entry comes with the answer to the check of the sign-in or of this opening
        QTRY_VERIFY(ui.shownMenuNames(QStringLiteral("mainMenu"))
                        .contains(QStringLiteral("menuQuickConnectItem")));
        // The entries in the order of the contract, those the session and the mode show: a subsequence of the full list
        const QStringList contract =
            QStringLiteral("leaveOfflineItem menuAdminItem menuQuickConnectItem menuRefreshItem "
                           "menuSettingsItem menuShortcutsItem menuAboutItem")
                .split(QLatin1Char(' '));
        const QStringList shown = ui.shownMenuNames(QStringLiteral("mainMenu"));
        qsizetype at = -1;
        for (const QString &name : shown) {
            const qsizetype position = contract.indexOf(name);
            QVERIFY2(position > at, qPrintable(shown.join(QLatin1Char(' '))));
            at = position;
        }
        for (const QString &name :
             {QStringLiteral("menuRefreshItem"), QStringLiteral("menuSettingsItem"),
              QStringLiteral("menuShortcutsItem"), QStringLiteral("menuAboutItem")})
            QVERIFY2(shown.contains(name), qPrintable(name));
        // The account is on the users page: no header and no account entries in the menu
        for (const char *name :
             {"mainMenuHeader", "switchUserItem", "signOutItem", "switchServerItem"})
            QVERIFY2(!ui.popup(QLatin1String(name)), name);
        // Beside the Menu entry at the foot of the rail, bottom-aligned with it and inside the window
        const QQuickItem *button = ui.item(QStringLiteral("sidebarMenuButton"));
        QVERIFY(button && ui.sidebar()->isAncestorOf(button));
        QTRY_VERIFY2(popupProblem(menu, button, ui.window, false, true).isEmpty(),
                     qPrintable(popupProblem(menu, button, ui.window, false, true)));
        const QRectF rect = popupRect(menu);
        const QRectF buttonRect = button->mapRectToScene(button->boundingRect());
        QVERIFY(rect.left() >= buttonRect.right() - 2);
        QVERIFY(qAbs(rect.bottom() - buttonRect.bottom()) <= 2);
        QVERIFY(Ui::closeMenu(menu));
    }

    void theSignedOutMenuOffersOnlyTheAppEntries()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        // No server chosen yet: the server picker
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        // No bar and no rail here: the menu button stands alone in the top corner, clear of the window's edges
        QQuickItem *button = ui.item(QStringLiteral("mainMenuButton"));
        QVERIFY(button && button->isEnabled());
        QVERIFY(!ui.headerShows() && !ui.railShows());
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(button->parentItem(), ui.item(QStringLiteral("cornerMenuSlot")));
        QRectF corner;
        const auto cornerProblem = [&] {
            corner = button->mapRectToScene(button->boundingRect());
            const bool inCorner = corner.top() >= 0 && corner.right() <= ui.window->width()
                                  && corner.right() > ui.window->width() - 2 * corner.width()
                                  && corner.bottom() < ui.window->height() / 4;
            return inCorner ? QString()
                            : QStringLiteral("%1,%2 %3x%4 in %5x%6")
                                  .arg(corner.x())
                                  .arg(corner.y())
                                  .arg(corner.width())
                                  .arg(corner.height())
                                  .arg(ui.window->width())
                                  .arg(ui.window->height());
        };
        QTRY_VERIFY2(cornerProblem().isEmpty(), qPrintable(cornerProblem()));
        QCOMPARE(accessibleNameOf(button), QStringLiteral("Main Menu"));
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QTRY_VERIFY2(popupProblem(menu, button, ui.window, false).isEmpty(),
                     qPrintable(popupProblem(menu, button, ui.window, false)));
        QStringList shown = ui.shownMenuNames(QStringLiteral("mainMenu"));
        QCOMPARE(shown, QStringList({QStringLiteral("menuSettingsItem"),
                                     QStringLiteral("menuShortcutsItem"),
                                     QStringLiteral("menuAboutItem")}));
        // The hidden header and separators take no room: the first shown entry sits at the top of the list
        const QList<QQuickItem *> entries = ui.menuItems(QStringLiteral("mainMenu"));
        const auto first =
            std::find_if(entries.cbegin(), entries.cend(),
                         [](const QQuickItem *entry) { return entry && entry->isVisible(); });
        QVERIFY(first != entries.cend());
        QVERIFY2((*first)->y() <= 1, qPrintable(QString::number((*first)->y())));
        QVERIFY(Ui::closeMenu(menu));
        // A server is chosen and the sign-in shows: the page has its own Switch Server, and the menu the same entries
        QVERIFY(buildState(ui, QStringLiteral("login")));
        QVERIFY(!ui.headerShows());
        QVERIFY(ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        // A gamepad's Start opens the same menu
        menu = ui.openMainMenuWithoutButton();
        QVERIFY(menu);
        QCOMPARE(ui.shownMenuNames(QStringLiteral("mainMenu")), shown);
        QVERIFY(Ui::closeMenu(menu));
    }

    void theSmallestWindowHasNoBarAndTheCornerButtonStandsInsideIt()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const int minimumWidth = ui.window->minimumWidth();
        const int minimumHeight = ui.window->minimumHeight();
        QVERIFY(minimumWidth > 0 && minimumWidth < ui.window->property("compactLimit").toInt());
        QVERIFY(minimumHeight > 0 && minimumHeight < 640);
        ui.window->resize(minimumWidth, minimumHeight);
        QTRY_COMPARE(ui.window->size(), QSize(minimumWidth, minimumHeight));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        // The rail and the bar are away: the page starts at the top, and the one button that opens the drawer floats in the leading corner, inside the window
        QStringList problems;
        QTRY_VERIFY2((problems = ui.modeProblems(true)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        QVERIFY(!ui.headerShows());
        QCOMPARE(ui.headerHeight(), 0.0);
        QVERIFY(!ui.item(QStringLiteral("headerSearchButton")));
        QQuickItem *button = ui.item(QStringLiteral("navigationButton"));
        QVERIFY(button);
        QTRY_VERIFY(button->isVisible());
        QVERIFY(!button->property("flat").toBool());
        const auto cornerProblem = [&] {
            const QRectF corner = sceneRect(button);
            const bool inCorner = corner.left() >= 0 && corner.top() >= 0
                                  && corner.right() <= ui.window->width()
                                  && corner.center().x() < ui.window->width() / 4
                                  && corner.bottom() < ui.window->height() / 4;
            return inCorner ? QString()
                            : QStringLiteral("%1,%2 %3x%4 in %5x%6")
                                  .arg(corner.x())
                                  .arg(corner.y())
                                  .arg(corner.width())
                                  .arg(corner.height())
                                  .arg(ui.window->width())
                                  .arg(ui.window->height());
        };
        QTRY_VERIFY2(cornerProblem().isEmpty(), qPrintable(cornerProblem()));
        QCOMPARE(button->property("text").toString(), QStringLiteral("Open Navigation"));
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        QTRY_VERIFY2((problems = underTheCornerButton(ui)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        // Search is the drawer's row, which does what Ctrl+F does: the search popup, whose field takes the keyboard
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerSearch")));
        QTRY_VERIFY(ui.searchPopupOpen());
        QTRY_VERIFY(ui.item(QStringLiteral("searchField"))
                    && ui.item(QStringLiteral("searchField"))->hasActiveFocus());
        // The menu no longer offers a search entry
        QVERIFY(!ui.shellAction(QStringLiteral("compactSearchAction")));
    }

    void theCornerButtonOpensTheDrawerAndNoPageLiesUnderIt_data()
    {
        QTest::addColumn<QString>("state");
        QTest::addColumn<QString>("opens");
        QTest::addColumn<QString>("page");
        // A page with a bar of its own (PageToolbar) starts its first control after the button; one without a bar leaves a strip above its content; the library page has a row of its own
        QTest::newRow("home") << "home" << "" << "homePage";
        QTest::newRow("movies") << "library" << "" << "libraryPage";
        QTest::newRow("favorites") << "favorites" << "" << "favoritesPage";
        QTest::newRow("settings") << "home" << "settingsAction" << "settingsPage";
        QTest::newRow("details") << "details" << "" << "itemDetailsPage";
        QTest::newRow("continue watching") << "resume" << "" << "resumeItemsPage";
    }

    // In a Compact window there is no bar: the button in the corner opens the drawer, and the first control of the page in front, or its first heading, is not under it
    void theCornerButtonOpensTheDrawerAndNoPageLiesUnderIt()
    {
        QFETCH(QString, state);
        QFETCH(QString, opens);
        QFETCH(QString, page);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, state));
        if (!opens.isEmpty())
            QVERIFY(QMetaObject::invokeMethod(ui.shellAction(opens), "trigger"));
        QTRY_VERIFY(ui.item(page) != nullptr);
        QQuickItem *button = ui.item(QStringLiteral("navigationButton"));
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(button && drawer);
        // The rail has the corner free: no button, and no strip or room kept for one
        QTRY_VERIFY(ui.railShows());
        QVERIFY(!button->isVisible());
        QTRY_COMPARE(drawer->property("dragMargin").toReal(), 0.0);
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QTRY_VERIFY(button->isVisible());
        QVERIFY(!ui.headerShows());
        QCOMPARE(ui.headerHeight(), 0.0);
        QStringList problems;
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        QTRY_VERIFY2((problems = underTheCornerButton(ui)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        // The swipe from the window edge is on while the drawer is the way to the sections
        QTRY_VERIFY(drawer->property("dragMargin").toReal() > 0);
        // The button opens the drawer; Escape closes it without a choice and the keyboard goes back to the button
        QVERIFY(!drawer->property("visible").toBool());
        QVERIFY(ui.pointerLeaves());
        ui.clickCenter(button);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QTRY_VERIFY(button->hasActiveFocus());
        // The rail takes the corner back with the width
        QVERIFY(ui.opensWindowOfWidth(1000));
        QTRY_VERIFY(ui.railShows());
        QTRY_VERIFY(!button->isVisible());
        QTRY_COMPARE(drawer->property("dragMargin").toReal(), 0.0);
        QTRY_VERIFY2((problems = ui.layoutProblems()).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
    }

    void theRailEntriesShowTheirWholeLabelsAtEveryWidth()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const int compactLimit = ui.window->property("compactLimit").toInt();
        for (const int width : {2400, compactLimit + 1}) {
            // Tall enough for the labelled rail, which a window of 640 px no longer has room for
            QVERIFY(ui.opensWindowOfWidth(width, 900));
            QStringList problems;
            QTRY_VERIFY2((problems = ui.modeProblems(false)).isEmpty(),
                         qPrintable(problems.join(QLatin1Char('\n'))));
            QTRY_COMPARE(ui.tabButtons().size(), 6);
            // The rail is as wide as its longest label asks: none is elided, and each stays inside its entry
            const QQuickItem *rail = ui.sidebar();
            QVERIFY(rail);
            QCOMPARE(rail->width(), ui.sidebarWidth());
            for (QQuickItem *tab : ui.tabButtons()) {
                QQuickItem *label = nullptr;
                for (QQuickItem *candidate : allItems(tab)) {
                    if (candidate->inherits("QQuickText")
                        && candidate->property("text").toString()
                               == tab->property("text").toString())
                        label = candidate;
                }
                QVERIFY2(label, qPrintable(Ui::describe(tab)));
                QTRY_VERIFY2(!label->property("truncated").toBool(),
                             qPrintable(QStringLiteral("%1 px: '%2' is elided")
                                            .arg(width)
                                            .arg(tab->property("text").toString())));
                const QRectF box =
                    label->mapRectToItem(tab, QRectF(0, 0, label->width(), label->height()));
                QVERIFY2(box.left() >= -1 && box.right() <= tab->width() + 1,
                         qPrintable(Ui::describe(label)));
            }
        }
    }

    void theShortcutsDialogListsAllTabs()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *dialog = ui.popup(QStringLiteral("shortcutsDialog"));
        QVERIFY(dialog);
        const QVariantList rows = dialog->property("rows").value<QJSValue>().toVariant().toList();
        QStringList keys;
        QHash<QString, QString> labels;
        for (const QVariant &row : rows) {
            const QVariantList cells = row.toList();
            keys << cells.value(0).toString();
            labels.insert(cells.value(0).toString(), cells.value(1).toString());
        }
        const qsizetype home = keys.indexOf(QStringLiteral("Ctrl+1"));
        QVERIFY(home >= 0);
        const QStringList wanted{QStringLiteral("Home"),      QStringLiteral("Movies"),
                                 QStringLiteral("Shows"),     QStringLiteral("Favorites"),
                                 QStringLiteral("Playlists"), QStringLiteral("Downloads")};
        for (qsizetype i = 0; i < wanted.size(); ++i) {
            QCOMPARE(keys.value(home + i), QStringLiteral("Ctrl+%1").arg(i + 1));
            QCOMPARE(labels.value(keys.value(home + i)), wanted.at(i));
        }
    }

    void theRailHasTheDocumentedOrderAndMarksTheCurrentSection()
    {
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_COMPARE(ui.tabNames(),
                     QStringList({QStringLiteral("Home"), QStringLiteral("Movies"),
                                  QStringLiteral("Shows"), QStringLiteral("Favorites"),
                                  QStringLiteral("Playlists"), QStringLiteral("Downloads")}));
        // Search sits above the sections, with a line under it; the personal group has its own line
        const QQuickItem *search = ui.item(QStringLiteral("sidebarSearch"));
        const QQuickItem *searchDivider = ui.item(QStringLiteral("sidebarSearchDivider"));
        const QQuickItem *divider = ui.item(QStringLiteral("sidebarDivider"));
        QVERIFY(search && searchDivider && divider);
        QTRY_VERIFY(searchDivider->isVisible() && divider->isVisible());
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };
        const auto bottom = [](const QQuickItem *item) {
            return item->mapToScene(QPointF(0, item->height())).y();
        };
        const QList<QQuickItem *> entries = ui.tabButtons();
        QVERIFY(bottom(search) <= top(searchDivider) && bottom(searchDivider) <= top(entries[0]));
        QVERIFY(bottom(entries[2]) <= top(divider) && bottom(divider) <= top(entries[3]));
        // The queue, the remote sessions, SyncPlay when offered, the main menu and the user stand in the rail in that order, under the sections
        const QQuickItem *rail = ui.sidebar();
        QVERIFY(rail);
        QQuickItem *queue = ui.item(QStringLiteral("queueButton"));
        QQuickItem *menuButton = ui.item(QStringLiteral("sidebarMenuButton"));
        QList<QQuickItem *> foot;
        for (const char *name : {"queueButton", "remoteSessionsButton", "syncPlayButton",
                                 "sidebarMenuButton", "sidebarUserButton"}) {
            QQuickItem *entry = ui.item(QLatin1String(name));
            QVERIFY2(entry && rail->isAncestorOf(entry), name);
            if (entry->isVisible())
                foot.append(entry);
        }
        QVERIFY(foot.size() >= 4);
        // Under the sections
        QVERIFY(top(queue) >= bottom(entries.constLast()));
        for (qsizetype i = 1; i < foot.size(); ++i)
            QVERIFY2(top(foot[i]) >= bottom(foot[i - 1]), qPrintable(foot[i]->objectName()));
        // Home marks itself, and only itself, wherever the front page belongs
        const auto tabChecked = [&](int index, bool expected) {
            return ui.tabButtons().value(index)->property("checked").toBool() == expected;
        };
        const auto marked = [&](bool expected) { return tabChecked(0, expected); };
        QTRY_VERIFY(marked(true));
        QVERIFY(ui.openSearchPopup() != nullptr);
        // The popup is no place: Home keeps its mark under it, and Search takes none
        QVERIFY(marked(true));
        QVERIFY(!search->property("marked").toBool());
        QVERIFY(ui.closeSearchPopup());
        QVERIFY(marked(true));
        QVERIFY(!search->property("marked").toBool());
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_VERIFY(marked(false));
        // The Menu entry marks its own pages while one of them shows
        QTRY_VERIFY(menuButton->property("marked").toBool());
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("aboutAction")), "trigger");
        QObject *about = ui.popup(QStringLiteral("aboutDialog"));
        QVERIFY(about);
        QTRY_VERIFY(about->property("opened").toBool());
        QTRY_VERIFY(menuButton->property("marked").toBool());
        QVERIFY(QMetaObject::invokeMethod(about, "close"));
        // A popup still fading out blocks every shortcut outside it: wait for the end of the exit transition
        QTRY_VERIFY(!about->property("visible").toBool());
        // Ctrl+1 back to the same Home: the entry marks it again
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(marked(true));
        QTRY_VERIFY(!menuButton->property("marked").toBool());
        // The Movies tile opens the Movies tab, which alone is marked
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) != nullptr);
        QTRY_VERIFY(marked(false));
        QTRY_VERIFY(tabChecked(1, true));
        QVERIFY(tabChecked(2, false));
        QTRY_VERIFY(!ui.item(QStringLiteral("queueButton"))->property("marked").toBool());
        // A page above the tab belongs to it: Settings marks the menu button and no entry
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_VERIFY(tabChecked(1, false));
        // The Queue entry opens its dialog over the page and takes no state from it, as a button that opens a dialog; the section stays marked
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_VERIFY(tabChecked(1, true));
        ui.clickCenter(queue);
        QObject *queueDialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(queueDialog);
        QTRY_VERIFY(queueDialog->property("opened").toBool());
        QVERIFY(!queue->property("opened").toBool());
        QVERIFY(!queue->property("marked").toBool());
        QVERIFY(tabChecked(1, true));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!queueDialog->property("visible").toBool());
        // The Shows tab replaces the Movies one
        QVERIFY(ui.clickTab(QStringLiteral("Shows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_VERIFY(tabChecked(2, true));
        QVERIFY(tabChecked(1, false));
        QVERIFY(tabChecked(0, false));
        QTRY_VERIFY(!queue->property("marked").toBool());
        // Every other section is a root like the others: each one alone is marked
        const struct {
            int index;
            const char *name;
            const char *root;
        } roots[] = {{3, "Favorites", "favorites"},
                     {4, "Playlists", "playlists"},
                     {5, "Downloads", "downloads"}};
        for (const auto &entry : roots) {
            QVERIFY(ui.clickTab(QLatin1String(entry.name)));
            QTRY_COMPARE(ui.rootTab(), QString::fromLatin1(entry.root));
            for (int other = 0; other < 6; ++other)
                QTRY_VERIFY(tabChecked(other, other == entry.index));
        }
        // The avatar opens the users page as a mode of the shell, not as a section: the rail goes with every entry, and the session goes on
        QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        ui.clickCenter(user);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QTRY_VERIFY(!ui.railShows());
        QTRY_VERIFY(!user->isVisible());
        QTRY_VERIFY(ui.tabButtons().isEmpty());
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
    }

    void aCompactWindowOpensTheSectionsInADrawerThatClosesOnAChoice()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        const QStringList rail = ui.tabNames();
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QStringList problems;
        QTRY_VERIFY2((problems = ui.modeProblems(true)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(drawer);
        QVERIFY(!drawer->property("visible").toBool());
        QQuickItem *hamburger = ui.item(QStringLiteral("navigationButton"));
        QVERIFY(hamburger && hamburger->isVisible());
        // The button opens the drawer: the same entries in the same order, the personal group after its line with no caption, the current section marked and holding the keyboard
        QVERIFY(ui.pointerLeaves());
        ui.clickCenter(hamburger);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QTRY_COMPARE(ui.tabNames(), rail);
        QVERIFY(ui.item(QStringLiteral("drawerDivider"))->isVisible());
        QVERIFY(ui.itemsWithText(QStringLiteral("Personal")).isEmpty());
        QVERIFY(ui.tabButtons().value(0)->property("checked").toBool());
        QTRY_VERIFY(ui.tabButtons().value(0)->hasActiveFocus());
        // A choice opens the section and closes the drawer, and the keyboard goes to the page (Downloads, which asks the server for nothing that could take it later)
        QVERIFY(ui.clickTab(QStringLiteral("Downloads")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("downloads"));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QTRY_VERIFY(!hamburger->hasActiveFocus());
        QTRY_VERIFY(ui.window->activeFocusItem() != nullptr
                    && (ui.window->activeFocusItem() == ui.currentDetails()
                        || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
        // Escape closes it without a choice and hands the keyboard back to the button
        ui.clickCenter(hamburger);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QTRY_VERIFY(ui.sectionEntry(QStringLiteral("downloads"))->property("checked").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QCOMPARE(ui.rootTab(), QStringLiteral("downloads"));
        QTRY_VERIFY(hamburger->hasActiveFocus());
        // A click outside it does the same
        ui.clickCenter(hamburger);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier,
                          QPoint(ui.window->width() - 4, ui.window->height() / 2));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        // The window grows past the limit while the drawer is open: the rail takes over and the drawer goes
        ui.clickCenter(hamburger);
        QTRY_VERIFY(drawer->property("opened").toBool());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QTRY_VERIFY2((problems = ui.modeProblems(false)).isEmpty(),
                     qPrintable(problems.join(QLatin1Char('\n'))));
    }

    // The drawer of a Compact window holds what the rail holds in the rail's order, as rows with the labels beside the icons and no title of its own: Search, the sections, the queue with its count, Remote Sessions, SyncPlay, the main menu and the user; the window has no bar, and the corner button opens the drawer
    void theCompactDrawerHasTheRowsOfTheRailAndNoTitle()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("navigationButton"))->isVisible());
        QVERIFY(!ui.headerShows());
        QVERIFY(!ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        QVERIFY(ui.openNavigationDrawer());
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };
        // No title row: Search, the first row, stands within the height a bar would have, and no label shows the name of the application
        QQuickItem *search = ui.item(QStringLiteral("drawerSearch"));
        QVERIFY(search);
        QVERIFY2(top(search) < 2.5 * gridUnitOf(ui), qPrintable(QString::number(top(search))));
        const QString application = QCoreApplication::applicationName();
        QVERIFY(!application.isEmpty());
        for (QQuickItem *label : ui.itemsWithText(application))
            QVERIFY2(!label->isVisible(), qPrintable(Ui::describe(label)));
        QQuickItem *queue = ui.item(QStringLiteral("drawerQueue"));
        QQuickItem *remote = ui.item(QStringLiteral("drawerRemoteSessions"));
        QQuickItem *syncPlay = ui.item(QStringLiteral("drawerSyncPlay"));
        QQuickItem *menu = ui.item(QStringLiteral("drawerMenu"));
        QQuickItem *user = ui.item(QStringLiteral("drawerUser"));
        QVERIFY(queue && remote && syncPlay && menu && user);
        QTRY_VERIFY(ui.syncPlay.available());
        const QList<QQuickItem *> foot{queue, remote, syncPlay, menu, user};
        for (const QQuickItem *row : foot)
            QTRY_VERIFY2(row->isVisible(), qPrintable(row->objectName()));
        QCOMPARE(search->property("text").toString(), QStringLiteral("Search"));
        QCOMPARE(queue->property("text").toString(), QStringLiteral("Queue"));
        QCOMPARE(remote->property("text").toString(), QStringLiteral("Remote Sessions"));
        QCOMPARE(syncPlay->property("text").toString(), QStringLiteral("SyncPlay"));
        QCOMPARE(menu->property("text").toString(), QStringLiteral("Main Menu"));
        // Search before the sections and the rest after them, in the order of the rail, each as tall and as wide as a section's row and inside the drawer
        QQuickItem *home = ui.sectionEntry(QStringLiteral("home"));
        QQuickItem *downloads = ui.sectionEntry(QStringLiteral("downloads"));
        QVERIFY(home && downloads);
        QVERIFY(top(search) < top(home));
        QVERIFY(top(downloads) < top(queue));
        for (qsizetype i = 1; i < foot.size(); ++i)
            QVERIFY2(top(foot[i - 1]) < top(foot[i]), qPrintable(foot[i]->objectName()));
        const QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(drawer);
        const qreal drawerWidth = drawer->property("width").toReal();
        for (const QQuickItem *row : foot + QList<QQuickItem *>{search}) {
            QCOMPARE(row->height(), downloads->height());
            QVERIFY2(qAbs(row->width() - downloads->width()) < 1, qPrintable(Ui::describe(row)));
            const QRectF rect = row->mapRectToScene(row->boundingRect());
            QVERIFY2(rect.left() >= 0 && rect.right() <= drawerWidth + 0.5,
                     qPrintable(Ui::describe(row)));
        }
        // The count of the queue on its row, as the rail shows it, and in its accessible name
        const QQuickItem *badge = ui.item(QStringLiteral("drawerQueueBadge"));
        QVERIFY(badge && !badge->isVisible());
        QCOMPARE(accessibleNameOf(queue), QStringLiteral("Queue"));
        ui.fillQueue();
        QTRY_COMPARE(ui.controller.queue()->count(), 5);
        QTRY_VERIFY(badge->isVisible());
        QCOMPARE(badge->property("count").toInt(), 5);
        QCOMPARE(accessibleNameOf(queue), QStringLiteral("Queue, 5 items"));
        // The user: the avatar and the name, and an accessible name that says who is signed in
        QTRY_COMPARE(user->property("text").toString(), QStringLiteral("Alice"));
        QTRY_COMPARE(accessibleNameOf(user), QStringLiteral("Switch User, signed in as Alice"));
        const QQuickItem *avatar = nullptr;
        QTRY_VERIFY((avatar = ui.item(QStringLiteral("drawerUserAvatar"))) != nullptr
                    && avatar->isVisible());
        QTRY_COMPARE(avatar->property("name").toString(), QStringLiteral("Alice"));
        // The Main Menu row opens a menu, which the arrow at its end says
        const QQuickItem *chevron = ui.item(QStringLiteral("drawerMenuChevron"));
        QVERIFY(chevron && chevron->isVisible());
        const auto arrowEndsTheRow = [&] {
            const QRectF row = menu->mapRectToScene(menu->boundingRect());
            const QRectF arrow = chevron->mapRectToScene(chevron->boundingRect());
            return row.contains(arrow) && arrow.center().x() > row.center().x();
        };
        QTRY_VERIFY(arrowEndsTheRow());
        // Down and Up walk the sections and the foot as one list
        downloads->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(downloads->hasActiveFocus());
        for (const QQuickItem *next : foot) {
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_VERIFY2(next->hasActiveFocus(), qPrintable(next->objectName()));
        }
        QTest::keyClick(ui.window, Qt::Key_Down);
        QVERIFY(user->hasActiveFocus());
        for (qsizetype i = foot.size() - 2; i >= 0; --i) {
            QTest::keyClick(ui.window, Qt::Key_Up);
            QTRY_VERIFY2(foot[i]->hasActiveFocus(), qPrintable(foot[i]->objectName()));
        }
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(downloads->hasActiveFocus());
        // Up from Home reaches Search, the first row
        home->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(home->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(search->hasActiveFocus());
    }

    // Search, the queue and the user work from the drawer as they do from the rail and the header, and each closes the drawer
    void theCompactDrawerRowsOpenSearchTheQueueAndTheMainMenu()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(drawer);
        // Search opens the popup that Ctrl+F opens, and its field takes the keyboard from the drawer that is going
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerSearch")));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QTRY_VERIFY(ui.searchPopupOpen());
        QTRY_VERIFY(ui.item(QStringLiteral("searchField"))
                    && ui.item(QStringLiteral("searchField"))->hasActiveFocus());
        QVERIFY(ui.closeSearchPopup());
        // The queue opens its dialog once the drawer has gone, and the dialog has the keyboard
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerQueue")));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QObject *queueDialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(queueDialog);
        QTRY_VERIFY(queueDialog->property("opened").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("queueList"))->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!queueDialog->property("visible").toBool());
        QVERIFY(ui.openNavigationDrawer());
        // The Main Menu row opens the main menu of the header beside the row, with the drawer open under it: the window has no bar
        QQuickItem *menuRow = ui.item(QStringLiteral("drawerMenu"));
        QVERIFY(menuRow);
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(menu);
        const auto openMenu = [&] {
            ui.clickCenter(menuRow);
            return qWaitForScaled([menu] { return menu->property("opened").toBool(); }, 5000);
        };
        QVERIFY(openMenu());
        QVERIFY(drawer->property("visible").toBool());
        QVERIFY(ui.shownMenuNames(QStringLiteral("mainMenu"))
                    .contains(QStringLiteral("menuSettingsItem")));
        QVERIFY(!ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        // At the side of the drawer when the window has the room for it there, else above or below the row, never over it
        const auto placement = [&] {
            const qreal room = ui.window->width() - drawer->property("width").toReal();
            return popupProblem(menu, menuRow, ui.window, false, room >= popupRect(menu).width());
        };
        QTRY_VERIFY2(placement().isEmpty(), qPrintable(placement()));
        // Escape closes the menu only: the drawer stays, and its row has the keyboard again
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(drawer->property("visible").toBool());
        QTRY_VERIFY(menuRow->hasActiveFocus());
        // A click outside closes it only too, and the row under the click does not take it
        QVERIFY(openMenu());
        ui.clickCenter(ui.item(QStringLiteral("drawerSearch")));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(drawer->property("visible").toBool());
        QTest::qWait(200);
        QVERIFY(!ui.searchPopupOpen());
        // A choice closes the drawer first and then runs: About opens and has the keyboard
        QVERIFY(openMenu());
        QQuickItem *about = nullptr;
        for (QQuickItem *entry : ui.menuItems(QStringLiteral("mainMenu"))) {
            if (entry->objectName() == QLatin1String("menuAboutItem"))
                about = entry;
        }
        QVERIFY(about);
        ui.clickCenter(about);
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QObject *aboutDialog = ui.popup(QStringLiteral("aboutDialog"));
        QVERIFY(aboutDialog);
        QTRY_VERIFY(aboutDialog->property("opened").toBool());
        // The dialog's own item, the parent of its content, holds the keyboard
        const QQuickItem *aboutContent = aboutDialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(aboutContent && aboutContent->parentItem());
        const auto inAbout = [&] {
            const QQuickItem *focus = ui.window->activeFocusItem();
            const QQuickItem *dialogItem = aboutContent->parentItem();
            return focus && (focus == dialogItem || dialogItem->isAncestorOf(focus));
        };
        QTRY_VERIFY2(inAbout(), qPrintable(Ui::describe(ui.window->activeFocusItem())));
        QVERIFY(QMetaObject::invokeMethod(aboutDialog, "close"));
        QTRY_VERIFY(!aboutDialog->property("visible").toBool());
        // The Remote Sessions row opens its dialog once the drawer has gone
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerRemoteSessions")));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QObject *remote = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(remote);
        QTRY_VERIFY(remote->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(remote, "close"));
        QTRY_VERIFY(!remote->property("visible").toBool());
        // The user's row opens the users page, with the session going on: the page takes the window, the drawer closes and has no button to open it again, and the keyboard goes to the page
        QVERIFY(ui.openNavigationDrawer());
        ui.clickCenter(ui.item(QStringLiteral("drawerUser")));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(!ui.item(QStringLiteral("navigationButton"))->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        QTRY_VERIFY(ui.window->activeFocusItem() != nullptr
                    && (ui.window->activeFocusItem() == ui.currentDetails()
                        || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
    }

    // The SyncPlay row shows while the server offers SyncPlay; while a group is joined it says in words under the label when the playback does not keep in step or the group waits (the label stays at full strength, the icon dims, the dot shows as the rail's entry shows it), ends with an arrow, and the menu of the group hangs from the row while the drawer stays open
    void theCompactDrawerShowsTheSyncPlayGroupWhileOneIsJoined()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(drawer);
        QVERIFY(ui.openNavigationDrawer());
        QQuickItem *group = ui.item(QStringLiteral("drawerSyncPlay"));
        QQuickItem *dot = ui.item(QStringLiteral("drawerSyncPlayWaitingBadge"));
        QQuickItem *label = ui.item(QStringLiteral("drawerSyncPlayLabel"));
        QQuickItem *state = ui.item(QStringLiteral("drawerSyncPlayState"));
        const QQuickItem *chevron = ui.item(QStringLiteral("drawerSyncPlayChevron"));
        QVERIFY(group && dot && label && state && chevron);
        QTRY_VERIFY(ui.syncPlay.available() && ui.server.lastConnection());
        // Outside a group the row opens the dialog: no arrow, no state, its label as its name
        QTRY_VERIFY(group->isVisible());
        QCOMPARE(group->property("text").toString(), QStringLiteral("SyncPlay"));
        QCOMPARE(accessibleNameOf(group), QStringLiteral("SyncPlay"));
        QVERIFY(!chevron->isVisible());
        QVERIFY(!state->isVisible());
        QVERIFY(!dot->isVisible());
        QVERIFY(ui.syncPlay.joinGroup(kSyncPlayGroup));
        const QStringList people{QStringLiteral("Alice"), QStringLiteral("Bob")};
        ui.server.lastConnection()->sendText(syncPlayUpdate(
            QStringLiteral("GroupJoined"),
            QJsonObject{{QStringLiteral("GroupId"), kSyncPlayGroup},
                        {QStringLiteral("GroupName"), QStringLiteral("<b>Night</b> & day")},
                        {QStringLiteral("State"), QStringLiteral("Idle")},
                        {QStringLiteral("Participants"), QJsonArray::fromStringList(people)},
                        {QStringLiteral("LastUpdatedAt"),
                         QStringLiteral("2026-11-16T16:37:42.0164616Z")}}));
        // Between the queue and the user, with the words of its tooltip as the accessible name
        QTRY_VERIFY(!group->property("summary").toString().isEmpty());
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };
        QTRY_VERIFY(top(ui.item(QStringLiteral("drawerQueue"))) < top(group));
        QTRY_VERIFY(top(group) < top(ui.item(QStringLiteral("drawerUser"))));
        QCOMPARE(group->property("text").toString(), QStringLiteral("SyncPlay"));
        QCOMPARE(group->property("summary").toString(),
                 QStringLiteral("SyncPlay group <b>Night</b> & day: 2 people"));
        QCOMPARE(accessibleNameOf(group), group->property("summary").toString());
        QVERIFY(!dot->isVisible());
        // The label stays, with no line under it while the playback keeps in step, and an arrow ends the row at the height of the others
        QCOMPARE(label->property("text").toString(), QStringLiteral("SyncPlay"));
        QVERIFY(label->isVisible());
        QVERIFY(!state->isVisible());
        QTRY_VERIFY(chevron->isVisible());
        const auto arrowEndsTheRow = [&] {
            const QRectF row = group->mapRectToScene(group->boundingRect());
            const QRectF arrow = chevron->mapRectToScene(chevron->boundingRect());
            return row.contains(arrow) && arrow.center().x() > row.center().x();
        };
        QTRY_VERIFY(arrowEndsTheRow());
        QCOMPARE(group->height(), ui.sectionEntry(QStringLiteral("downloads"))->height());
        // The label is never dimmed: not by the row, and not by itself
        const auto opacityOf = [group](const QQuickItem *item) {
            qreal opacity = 1;
            for (; item; item = item->parentItem()) {
                opacity *= item->opacity();
                if (item == group)
                    break;
            }
            return opacity;
        };
        QCOMPARE(opacityOf(label), 1.0);
        QCOMPARE(label->property("color").value<QColor>(),
                 group->property("foreground").value<QColor>());
        QCOMPARE(group->property("iconOpacity").toDouble(), 1.0);
        // The group waits: the words show under the label, inside the row, and the dot shows on the icon
        ui.server.lastConnection()->sendText(
            syncPlayUpdate(QStringLiteral("StateUpdate"),
                           QJsonObject{{QStringLiteral("State"), QStringLiteral("Waiting")},
                                       {QStringLiteral("Reason"), QStringLiteral("Buffer")}}));
        QTRY_VERIFY(dot->isVisible());
        QTRY_VERIFY(state->isVisible());
        QCOMPARE(state->property("text").toString(), QStringLiteral("Waiting for others"));
        QCOMPARE(state->property("textFormat").toInt(), int(Qt::PlainText));
        QVERIFY(
            group->property("summary").toString().endsWith(QStringLiteral("Waiting for others")));
        const auto fitsInTheRow = [&] {
            const QRectF row =
                group->mapRectToScene(group->boundingRect()).adjusted(-0.5, -0.5, 0.5, 0.5);
            const QRectF under = state->mapRectToScene(state->boundingRect());
            const QRectF named = label->mapRectToScene(label->boundingRect());
            return row.contains(under) && row.contains(named)
                   && named.bottom() <= under.top() + 0.5;
        };
        QTRY_VERIFY(fitsInTheRow());
        QCOMPARE(group->height(), ui.sectionEntry(QStringLiteral("downloads"))->height());
        QCOMPARE(opacityOf(label), 1.0);
        // Not following: the words change, the dot goes, the icon dims and the label stays at full strength
        ui.syncPlay.stopFollowing();
        QTRY_COMPARE(state->property("text").toString(), QStringLiteral("Not following"));
        QVERIFY(state->isVisible());
        QTRY_VERIFY(!dot->isVisible());
        QVERIFY(group->property("iconOpacity").toDouble() < 1.0);
        QVERIFY(group->property("summary").toString().endsWith(QStringLiteral("Not following")));
        QTRY_VERIFY(fitsInTheRow());
        QCOMPARE(group->height(), ui.sectionEntry(QStringLiteral("downloads"))->height());
        QCOMPARE(opacityOf(label), 1.0);
        QCOMPARE(opacityOf(state), 1.0);
        ui.syncPlay.resumeFollowing();
        QTRY_COMPARE(group->property("iconOpacity").toDouble(), 1.0);
        // The row opens the menu of the group beside it, and the drawer stays
        QObject *menu = ui.popup(QStringLiteral("syncPlayGroupMenu"));
        QVERIFY(menu);
        ui.clickCenter(group);
        QTRY_VERIFY(menu->property("opened").toBool());
        QTRY_VERIFY(group->property("opened").toBool());
        QVERIFY(drawer->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(menu, group, ui.window, false, true).isEmpty(),
                     qPrintable(popupProblem(menu, group, ui.window, false, true)));
        // The row closes the menu it opened, and opens it again: a press on it does not close the menu for its click to reopen it
        ui.clickCenter(group);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(400);
        QVERIFY(!menu->property("visible").toBool());
        QVERIFY(!group->property("opened").toBool());
        QVERIFY(drawer->property("opened").toBool());
        ui.clickCenter(group);
        QTRY_VERIFY(menu->property("opened").toBool());
        QTRY_VERIFY(group->property("opened").toBool());
        // Leave Group leaves: the row stays for the dialog, without the arrow
        QQuickItem *leave = nullptr;
        for (QQuickItem *entry : ui.menuItems(QStringLiteral("syncPlayGroupMenu"))) {
            if (entry->objectName() == QLatin1String("syncPlayMenuLeave"))
                leave = entry;
        }
        QVERIFY(leave && QMetaObject::invokeMethod(leave, "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("Leave")), 1);
        ui.server.lastConnection()->sendText(
            QString::fromUtf8(fixture(QStringLiteral("ws_syncplay_group_left"))));
        QTRY_VERIFY(!chevron->isVisible());
        QVERIFY(group->isVisible());
        QCOMPARE(accessibleNameOf(group), QStringLiteral("SyncPlay"));
        // The keyboard is on a row that shows
        const auto keyboardOnAShownRow = [&] {
            const QQuickItem *focused = ui.window->activeFocusItem();
            const auto *content = drawer->property("contentItem").value<QQuickItem *>();
            return focused && focused->isVisible() && content && content->isAncestorOf(focused);
        };
        QTRY_VERIFY(keyboardOnAShownRow());
        QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!drawer->property("visible").toBool());
    }

    // Leaving the group with the drawer open keeps the SyncPlay row, which keeps the keyboard; Up and Down go on from there
    void theCompactDrawerKeepsTheKeyboardOnTheSyncPlayRowAfterLeaving()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QVERIFY(syncPlayJoined(ui));
        QVERIFY(ui.openNavigationDrawer());
        QQuickItem *group = ui.item(QStringLiteral("drawerSyncPlay"));
        QQuickItem *remote = ui.item(QStringLiteral("drawerRemoteSessions"));
        QQuickItem *menu = ui.item(QStringLiteral("drawerMenu"));
        const QQuickItem *chevron = ui.item(QStringLiteral("drawerSyncPlayChevron"));
        QVERIFY(group && remote && menu && chevron);
        QTRY_VERIFY(group->isVisible() && chevron->isVisible());
        group->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(group->hasActiveFocus());
        ui.syncPlay.leaveGroup();
        QTRY_VERIFY(!chevron->isVisible());
        QVERIFY(group->isVisible());
        QVERIFY(group->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(menu->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(group->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(remote->hasActiveFocus());
    }

    // At the least height of the window every row of the drawer shows, in the rail's order and none over the next, and Up and Down walk them all
    void theLeastHeightShowsEveryRowOfTheDrawer()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        const int width = ui.window->property("compactLimit").toInt() - 40;
        QVERIFY(ui.opensWindowOfWidth(width));
        const int low = ui.window->minimumHeight();
        QVERIFY(low > 0);
        ui.window->resize(width, low);
        QTRY_COMPARE(ui.window->size(), QSize(width, low));
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QTRY_VERIFY(ui.syncPlay.available());
        QVERIFY(ui.openNavigationDrawer());
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        QList<QQuickItem *> rows{ui.item(QStringLiteral("drawerSearch"))};
        rows += ui.tabButtons();
        for (const char *name :
             {"drawerQueue", "drawerRemoteSessions", "drawerSyncPlay", "drawerMenu", "drawerUser"})
            rows << ui.item(QLatin1String(name));
        for (const QQuickItem *row : rows)
            QTRY_VERIFY2(row && row->isVisible(), qPrintable(Ui::describe(row)));
        for (qsizetype i = 0; i < rows.size(); ++i) {
            const QRectF rect = sceneRect(rows[i]);
            QVERIFY2(rect.top() >= 0 && rect.bottom() <= low + 0.5,
                     qPrintable(Ui::describe(rows[i])));
            if (i > 0)
                QVERIFY2(rect.top() >= sceneRect(rows[i - 1]).bottom() - 0.5,
                         qPrintable(Ui::describe(rows[i])));
        }
        QTRY_VERIFY(ui.sectionEntry(QStringLiteral("home"))->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(rows.constFirst()->hasActiveFocus());
        for (qsizetype i = 1; i < rows.size(); ++i) {
            QTest::keyClick(ui.window, Qt::Key_Down);
            QTRY_VERIFY2(rows[i]->hasActiveFocus(), qPrintable(Ui::describe(rows[i])));
        }
    }

    void theEntriesKeepTheirGeometryWhateverSectionIsCurrent_data()
    {
        QTest::addColumn<int>("width");
        QTest::addColumn<bool>("aboveCompactLimit");
        // A wide window and one a margin over the limit of the compact mode: the rail is the same in both
        QTest::newRow("wide") << 1200 << false;
        QTest::newRow("narrow") << 60 << true;
    }

    void theEntriesKeepTheirGeometryWhateverSectionIsCurrent()
    {
        QFETCH(int, width);
        QFETCH(bool, aboveCompactLimit);
        Ui ui(m_home->path());
        ui.serveSearch();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        if (aboveCompactLimit)
            width += ui.window->property("compactLimit").toInt();
        QVERIFY(ui.opensWindowOfWidth(width));
        QTRY_VERIFY(!ui.window->property("compactHeader").toBool());
        // Inside their column
        const auto geometries = [&ui] {
            QList<QRectF> rects;
            for (QQuickItem *tab : ui.tabButtons())
                rects << QRectF(tab->position(), QSizeF(tab->width(), tab->height()));
            return rects;
        };
        // The bar on the leading edge of the current entry sits in its background, and shows on the checked one only
        const auto indicatorOf = [](QQuickItem *tab) -> QQuickItem * {
            for (QQuickItem *candidate : allItems(tab)) {
                if (candidate->objectName() == QLatin1String("sidebarIndicator"))
                    return candidate;
            }
            return nullptr;
        };
        const auto indicatorShows = [&](QQuickItem *tab) {
            const QQuickItem *bar = indicatorOf(tab);
            return bar && bar->isVisible();
        };
        // The colours drawn by the label and the icon of an entry
        const auto paintedColours = [](QQuickItem *tab) {
            QList<QColor> colours;
            for (QQuickItem *item : allItems(tab)) {
                const bool label =
                    item->inherits("QQuickText") && item->property("text") == tab->property("text");
                const bool icon =
                    item->property("color").isValid()
                    && item->property("source").toString() == tab->property("iconName").toString();
                if (label || icon)
                    colours << item->property("color").value<QColor>();
            }
            return colours;
        };
        const auto checkState = [&](int current, const QList<QRectF> &reference) {
            QTest::mouseMove(ui.window, QPoint(width / 2, 400));
            QTRY_COMPARE(geometries(), reference);
            const QList<QQuickItem *> tabs = ui.tabButtons();
            QCOMPARE(tabs.size(), 6);
            // The current entry is told by its tint and bar, not by the colour of its label and icon
            const QColor text = tabs.constFirst()->property("foreground").value<QColor>();
            for (int i = 0; i < tabs.size(); ++i) {
                QTRY_COMPARE(tabs[i]->property("checked").toBool(), i == current);
                QTRY_COMPARE(indicatorShows(tabs[i]), i == current);
                QCOMPARE(paintedColours(tabs[i]), QList<QColor>(2, text));
            }
            // The bar is the cue that does not rest on a tint alone: 3:1 against the panel and against the tint under it, as WCAG asks of a state indicator
            const QQuickItem *bar = indicatorOf(tabs[current]);
            const QColor barColour = bar->property("color").value<QColor>();
            const QColor panel =
                ui.item(QStringLiteral("shellSidebarPanel"))->property("color").value<QColor>();
            const QColor tint =
                bar->parentItem()->childItems().constFirst()->property("color").value<QColor>();
            QVERIFY(tint.alphaF() > 0);
            QVERIFY2(contrastRatio(barColour, panel) >= 3, qPrintable(barColour.name()));
            QVERIFY2(contrastRatio(barColour, shownOver(tint, panel)) >= 3,
                     qPrintable(barColour.name()));
            // The entries are stacked in one column: they share their left edge and width
            for (const QRectF &rect : reference) {
                QCOMPARE(rect.x(), reference[0].x());
                QCOMPARE(rect.width(), reference[0].width());
            }
        };
        QTRY_VERIFY(geometries().size() == 6);
        QTest::qWait(300);
        const QList<QRectF> reference = geometries();
        checkState(0, reference);
        const struct {
            const char *name;
            const char *root;
            int index;
        } steps[] = {{"Movies", "movies", 1},       {"Shows", "tvshows", 2},
                     {"Downloads", "downloads", 5}, {"Favorites", "favorites", 3},
                     {"Playlists", "playlists", 4}, {"Home", "home", 0}};
        for (const auto &step : steps) {
            QVERIFY(ui.clickTab(QLatin1String(step.name)));
            QTRY_COMPARE(ui.rootTab(), QString::fromLatin1(step.root));
            checkState(step.index, reference);
        }
        // The hover and the keyboard focus frame sit inside the button too
        const QQuickItem *second = ui.tabButtons().value(1);
        QTest::mouseMove(ui.window, second->mapToScene(QPointF(second->width() / 2, 2)).toPoint());
        QTRY_COMPARE(geometries(), reference);
        ui.tabButtons().value(0)->forceActiveFocus(Qt::TabFocusReason);
        QTRY_COMPARE(geometries(), reference);
    }

    void theNextAndPreviousTabShortcutsSkipMissingTypes()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // All six sections, wrapping: Home, Movies, Shows, Favorites, Playlists, Downloads
        for (const char *root :
             {"movies", "tvshows", "favorites", "playlists", "downloads", "home"}) {
            QTest::keyClick(ui.window, Qt::Key_PageDown, Qt::ControlModifier);
            QTRY_COMPARE(ui.rootTab(), QString::fromLatin1(root));
        }
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("downloads"));
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("playlists"));
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("favorites"));

        // The selected root still counts when another page is in front
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);

        // A library type the server does not have leaves the cycle
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        ui.serveViews({{kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabNames(),
                     QStringList({QStringLiteral("Home"), QStringLiteral("Shows"),
                                  QStringLiteral("Favorites"), QStringLiteral("Playlists"),
                                  QStringLiteral("Downloads")}));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTest::keyClick(ui.window, Qt::Key_PageDown, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTest::keyClick(ui.window, Qt::Key_PageUp, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("downloads"));

        // The other sequences go through the same switch, wrapping included
        QTest::keyClick(ui.window, Qt::Key_Tab, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTest::keyClick(ui.window, Qt::Key_BracketRight, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTest::keyClick(ui.window, Qt::Key_BracketLeft, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        // Ctrl+Shift+Tab reaches the window as Backtab
        QTest::keyClick(ui.window, Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("downloads"));
    }

    void theAboutDialogHasMarginsAndLinks()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QObject *dialog = ui.popup(QStringLiteral("aboutDialog"));
        QVERIFY(dialog);
        // The test binary has no application data: an https address shows its entry, any other scheme hides it
        QVERIFY(dialog->setProperty("homepage", QStringLiteral("https://example.org/kinefin")));
        QVERIFY(dialog->setProperty("bugAddress", QStringLiteral("mailto:bugs@example.org")));
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("aboutAction")), "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *column = ui.item(QStringLiteral("aboutDialogColumn"));
        QVERIFY(column);
        QTRY_VERIFY(ui.item(QStringLiteral("aboutHomepageEntry"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("aboutBugEntry"))->isVisible());
        QVERIFY(ui.item(QStringLiteral("aboutLicenseEntry"))->isVisible());

        const qreal margin = dialog->property("contentMargin").toReal();
        const QRectF box(dialog->property("x").toReal(), dialog->property("y").toReal(),
                         dialog->property("width").toReal(), dialog->property("height").toReal());
        QTRY_VERIFY(column->width() > 0);
        const QRectF text = column->mapRectToScene(QRectF(0, 0, column->width(), column->height()));
        QVERIFY2(
            text.left() - box.left() >= margin - 1,
            qPrintable(
                QStringLiteral("left inset %1 < %2").arg(text.left() - box.left()).arg(margin)));
        QVERIFY2(
            box.right() - text.right() >= margin - 1,
            qPrintable(
                QStringLiteral("right inset %1 < %2").arg(box.right() - text.right()).arg(margin)));
        for (QQuickItem *candidate : allItems(column)) {
            if (!candidate->isVisible() || candidate->width() <= 0 || candidate->height() <= 0)
                continue;
            const QRectF rect =
                candidate->mapRectToScene(QRectF(0, 0, candidate->width(), candidate->height()));
            QVERIFY2(rect.left() >= text.left() - 1 && rect.right() <= text.right() + 1
                         && rect.bottom() <= box.bottom() + 1,
                     qPrintable(QStringLiteral("clipped: %1").arg(Ui::describe(candidate))));
            const QVariant contentHeight = candidate->property("contentHeight");
            if (contentHeight.isValid() && candidate->inherits("QQuickText"))
                QVERIFY2(contentHeight.toReal() <= candidate->height() + 1,
                         qPrintable(QStringLiteral("text cut: %1").arg(Ui::describe(candidate))));
        }
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
    }

    // The rail's Menu entry closes the menu it opened, and stays down while the menu shows: a press on the entry does not close the menu for its click to open it again
    void theMenuEntryClosesTheMenuItOpened()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1400));
        QVERIFY(ui.signIn());
        QQuickItem *origin = ui.mainMenuOrigin();
        QVERIFY(origin && origin->objectName() == QLatin1String("sidebarMenuButton"));
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QVERIFY(origin->property("opened").toBool());
        ui.clickCenter(origin);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(400);
        QVERIFY(!menu->property("visible").toBool());
        QVERIFY(!origin->property("opened").toBool());
        ui.clickCenter(origin);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(origin->property("opened").toBool());
        // A press elsewhere still closes it, and so does Escape
        ui.clickCenter(ui.sectionEntry(QStringLiteral("movies")));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(ui.openMainMenuByClick());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        // A Compact window: Start opens the menu at the floating button, whose click opens the drawer, so a press on it closes the menu
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QTRY_VERIFY(ui.window->property("cornerNavigation").toBool());
        QQuickItem *corner = ui.item(QStringLiteral("navigationButton"));
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(corner && drawer);
        QTRY_VERIFY(corner->isVisible());
        QVERIFY(ui.openMainMenuWithoutButton());
        ui.clickCenter(corner);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(drawer->property("opened").toBool());
    }

    void theMainMenuOffersRefreshOnce()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QObject *entry = ui.popup(QStringLiteral("menuRefreshItem"));
        QVERIFY(menu);
        QVERIFY(entry);
        // The entry of a closed menu is never visible: the menu is open while the width changes
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());

        // The menu entry is the one Refresh at every width: the bar has no button of its own
        for (const int width : {2400, 600}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTRY_VERIFY(entry->property("visible").toBool());
            QVERIFY(!ui.item(QStringLiteral("headerRefreshButton")));
        }
        QCOMPARE(entry->property("action").value<QObject *>(),
                 ui.shellAction(QStringLiteral("refreshAction")));
        QVERIFY(entry->property("enabled").toBool());

        // Triggering it reloads the libraries: the views route is asked again
        int before = ui.server.viewRequests;
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(ui.server.viewRequests > before);
        QTRY_VERIFY(!menu->property("visible").toBool());

        // Ctrl+R is the entry's key, with no page action left to make it ambiguous
        before = ui.server.viewRequests;
        QTest::keyClick(ui.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_VERIFY(ui.server.viewRequests > before);
    }

    void mainMenuIsAsWideAsItsWidestEntry()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        // Wide, Medium and Compact (where the menu is longest)
        for (const int width : {2400, 900, 500}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            const qreal paddings =
                menu->property("leftPadding").toReal() + menu->property("rightPadding").toReal();
            qreal widest = 0;
            for (QQuickItem *entry : ui.menuItems(QStringLiteral("mainMenu"))) {
                if (entry->isVisible())
                    widest = qMax(widest, entry->implicitWidth());
            }
            QVERIFY(widest > 0);
            const QString label = QStringLiteral("%1 px").arg(width);
            // No wider than the widest shown entry needs, and inside the window
            QTRY_VERIFY2(menu->property("width").toReal() <= widest + paddings + 2,
                         qPrintable(label));
            QVERIFY2(menu->property("width").toReal() <= width, qPrintable(label));
            // A window narrower than the menu needs caps it: the entries are squeezed by design then
            if (menu->property("width").toReal() + 1 < widest + paddings)
                continue;
            // Every entry gets what it asks for: no label of it (the shortcut included) is squeezed
            for (QQuickItem *entry : ui.menuItems(QStringLiteral("mainMenu"))) {
                if (!entry->isVisible())
                    continue;
                QVERIFY2(entry->width() + 0.5 >= entry->implicitWidth(), qPrintable(label));
                auto *content = entry->property("contentItem").value<QQuickItem *>();
                if (!content)
                    continue;
                for (QQuickItem *part : content->childItems()) {
                    if (part->isVisible() && part->inherits("QQuickText"))
                        QVERIFY2(part->width() + 0.5 >= part->implicitWidth(),
                                 qPrintable(label + QStringLiteral(": ")
                                            + part->property("text").toString()));
                }
            }
        }
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    void adminDashboardEntryIsForAdministratorsOnly()
    {
        const auto shown = [this](bool administrator) {
            Ui ui(m_home->path());
            ui.server.administrator = administrator;
            if (!ui.load() || !buildState(ui, QStringLiteral("home")))
                return QStringLiteral("no session");
            QObject *action = ui.shellAction(QStringLiteral("adminDashboardAction"));
            QObject *menu = ui.popup(QStringLiteral("mainMenu"));
            QObject *entry = ui.popup(QStringLiteral("menuAdminItem"));
            if (!action || !menu || !entry || !QMetaObject::invokeMethod(menu, "open")
                || !QTest::qWaitFor([menu] { return menu->property("opened").toBool(); }, 5000))
                return QStringLiteral("no menu");
            const bool actionVisible = action->property("visible").toBool();
            // The menu entry follows its action
            return entry->property("visible").toBool() == actionVisible
                       ? (actionVisible ? QStringLiteral("shown") : QStringLiteral("hidden"))
                       : QStringLiteral("entry and action disagree");
        };
        QCOMPARE(shown(false), QStringLiteral("hidden"));
        QCOMPARE(shown(true), QStringLiteral("shown"));
    }

    void theQuickConnectEntryFollowsTheServerForEverySignedInUser_data()
    {
        QTest::addColumn<bool>("administrator");
        QTest::newRow("administrator") << true;
        QTest::newRow("ordinary user") << false;
    }

    // Quick Connect is an entry of the main menu for every signed-in user, an administrator or not, under the Admin Dashboard entry where there is one: the server is asked at the sign-in and each time the menu opens, and the entry follows the answer
    void theQuickConnectEntryFollowsTheServerForEverySignedInUser()
    {
        QFETCH(bool, administrator);
        Ui ui(m_home->path());
        ui.server.administrator = administrator;
        QVERIFY(ui.load());
        QObject *action = ui.shellAction(QStringLiteral("quickConnectAction"));
        QObject *entry = ui.popup(QStringLiteral("menuQuickConnectItem"));
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(action && entry && menu);
        QCOMPARE(entry->property("action").value<QObject *>(), action);
        QVERIFY(!action->property("visible").toBool());

        QVERIFY(ui.signIn());
        // The sign-in asked the server: the entry is there before the menu was ever opened
        QTRY_VERIFY(action->property("visible").toBool());
        QCOMPARE(action->property("text").toString(), QStringLiteral("Quick Connect…"));
        QCOMPARE(
            ui.shellAction(QStringLiteral("adminDashboardAction"))->property("visible").toBool(),
            administrator);
        int asked = ui.server.quickEnabledRequests;
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        // The opening asks again; the answer is decided once the server has counted the question
        QTRY_VERIFY(ui.server.quickEnabledRequests > asked);
        QTRY_VERIFY(entry->property("visible").toBool());
        const QStringList names = ui.shownMenuNames(QStringLiteral("mainMenu"));
        const qsizetype at = names.indexOf(QStringLiteral("menuQuickConnectItem"));
        QVERIFY2(at >= 0, qPrintable(names.join(QLatin1Char(' '))));
        QCOMPARE(names.value(at - 1), administrator ? QStringLiteral("menuAdminItem") : QString());
        QCOMPARE(names.value(at + 1), QStringLiteral("menuRefreshItem"));

        // Off on the server: the entry stays until the question that comes with the next opening, and goes with the answer
        ui.server.disableQuickConnect = true;
        QVERIFY(Ui::closeMenu(menu));
        QVERIFY(action->property("visible").toBool());
        asked = ui.server.quickEnabledRequests;
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(ui.server.quickEnabledRequests > asked);
        QTRY_VERIFY(!action->property("visible").toBool());
        QVERIFY(!entry->property("visible").toBool());
        QVERIFY(!ui.shownMenuNames(QStringLiteral("mainMenu"))
                     .contains(QStringLiteral("menuQuickConnectItem")));
        QVERIFY(Ui::closeMenu(menu));

        // On again: back with the answer of the next opening
        ui.server.disableQuickConnect = false;
        asked = ui.server.quickEnabledRequests;
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(ui.server.quickEnabledRequests > asked);
        QTRY_VERIFY(action->property("visible").toBool());
        QTRY_VERIFY(entry->property("visible").toBool());
        QVERIFY(Ui::closeMenu(menu));
    }

    // Nobody who is not signed in has the entry, though the server has Quick Connect on and the sign-in page knows it: not the sign-in page, and not the users page of a session, where the shell has no session commands either
    void theQuickConnectEntryIsAbsentWhereNobodyIsSignedIn()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        QObject *action = ui.shellAction(QStringLiteral("quickConnectAction"));
        QVERIFY(action);
        const QStringList appEntries{QStringLiteral("menuSettingsItem"),
                                     QStringLiteral("menuShortcutsItem"),
                                     QStringLiteral("menuAboutItem")};

        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        // The page asks for its own button
        QTRY_VERIFY(ui.controller.quickConnectAvailable());
        QVERIFY(!action->property("visible").toBool());
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QCOMPARE(ui.shownMenuNames(QStringLiteral("mainMenu")), appEntries);
        QVERIFY(Ui::closeMenu(menu));

        ui.controller.login(QStringLiteral("fixture-user"), QStringLiteral("fixture-password"));
        QVERIFY(ui.reach(ConnectionController::Authenticated, QStringLiteral("homePage")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QTRY_VERIFY(action->property("visible").toBool());

        // The users page of the session is no one's session: the answer stays yes and the entry goes
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY(!ui.railShows());
        QVERIFY(ui.controller.quickConnectAvailable());
        QTRY_VERIFY(!action->property("visible").toBool());
        menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QCOMPARE(ui.shownMenuNames(QStringLiteral("mainMenu")), appEntries);
        QVERIFY(Ui::closeMenu(menu));

        // Back to Home through the tile of the signed-in user: the entry comes back
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        ui.clickCenter(tile);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(action->property("visible").toBool());
    }

    // A code typed in the Quick Connect dialog signs that device in as the user the text names (plain text) and closes the dialog, which the notification of the shell answers; an unknown code, a used one or Quick Connect off say so in the dialog, with the code kept, without ending the session
    void quickConnectAuthorizesACodeAndReportsAnUnknownOne()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers(kHostileName);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QVERIFY(ui.signInAs(kHostileName));
        QObject *dialog = openQuickConnectFromTheMenu(ui);
        QVERIFY(dialog);
        QQuickItem *field = ui.item(QStringLiteral("quickConnectCodeField"));
        QObject *authorize = ui.popup(QStringLiteral("quickConnectAuthorizeButton"));
        QQuickItem *result = ui.item(QStringLiteral("quickConnectResult"));
        QVERIFY(field && authorize && result);
        QCOMPARE(dialog->property("title").toString(), QStringLiteral("Quick Connect"));
        QTRY_VERIFY(field->hasActiveFocus());
        QCOMPARE(field->property("placeholderText").toString(), QStringLiteral("Enter code"));
        QCOMPARE(accessibleNameOf(field), QStringLiteral("Code"));
        QVERIFY(!authorize->property("enabled").toBool());
        QVERIFY(!result->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("quickConnectUserName"))
                        ->property("text")
                        .toString()
                        .contains(kHostileName));
        int found = 0;
        const QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));

        // Five digits are not a code; the spaces between the groups do not count
        field->setProperty("text", QStringLiteral("123 45"));
        QTRY_VERIFY(!authorize->property("enabled").toBool());
        field->setProperty("text", QStringLiteral("123 456"));
        QTRY_VERIFY(authorize->property("enabled").toBool());

        const auto refused = [&](int status, const QString &text) {
            ui.server.quickConnectAuthorizeStatus = status;
            field->setProperty("text", QStringLiteral("654321"));
            if (!qWaitForScaled([&] { return authorize->property("enabled").toBool(); }, 5000)
                || !QMetaObject::invokeMethod(authorize, "trigger"))
                return false;
            return qWaitForScaled(
                       [&] {
                           return result->isVisible()
                                  && result->property("text").toString() == text;
                       },
                       5000)
                   && field->property("text").toString() == QLatin1String("654321")
                   && dialog->property("opened").toBool();
        };
        QVERIFY(refused(404, QStringLiteral("This code is unknown or has expired")));
        QVERIFY(refused(
            500,
            QStringLiteral("The code could not be authorized: it may have been used already")));
        QVERIFY(refused(403, QStringLiteral("The server does not allow this")));
        // Off on the server it answers 401, which leaves the session alone once /Users/Me answers
        ui.server.quickConnectAuthorizeStatus = 200;
        ui.server.disableQuickConnect = true;
        field->setProperty("text", QStringLiteral("111111"));
        QTRY_VERIFY(authorize->property("enabled").toBool());
        const int sessionChecks = ui.server.usersMeRequests;
        QVERIFY(QMetaObject::invokeMethod(authorize, "trigger"));
        QTRY_COMPARE(result->property("text").toString(),
                     QStringLiteral("Quick Connect is off on this server"));
        QTRY_VERIFY(ui.server.usersMeRequests > sessionChecks);
        QTest::qWait(300);
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QVERIFY(dialog->property("opened").toBool());

        // An authorized code closes the dialog, and the notification says whom the device is signed in as: the name as plain text, as a notification would read a tag as HTML
        ui.server.disableQuickConnect = false;
        field->setProperty("text", QStringLiteral("123 456"));
        QTRY_VERIFY(authorize->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(authorize, "trigger"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(ui.server.quickConnectAuthorizeRoutes.constLast().endsWith("?code=123456"));
        QTRY_VERIFY(ui.showsText(
            QStringLiteral("The device is signed in as %1b>x%1/b>").arg(QChar(0x2039))));
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);

        // The dialog opens empty again: no code and no answer of the last time
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("quickConnectAction")),
                                          "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(!result->isVisible());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
    }

    // The session that ends takes the Quick Connect dialog with it and what was typed in it; the next session finds it empty
    void theQuickConnectDialogClosesWhenTheSessionEnds()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *dialog = openQuickConnectFromTheMenu(ui);
        QVERIFY(dialog);
        QQuickItem *field = ui.item(QStringLiteral("quickConnectCodeField"));
        QVERIFY(field);
        field->setProperty("text", QStringLiteral("123456"));
        QObject *action = ui.shellAction(QStringLiteral("quickConnectAction"));
        QVERIFY(action);

        ui.controller.signOut();
        QTRY_VERIFY(ui.controller.state() != ConnectionController::Authenticated);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(!action->property("visible").toBool());

        QVERIFY(ui.signIn());
        QVERIFY(openQuickConnectFromTheMenu(ui) == dialog);
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(!ui.item(QStringLiteral("quickConnectResult"))->isVisible());
    }

    void theMainMenuRefreshReloadsTheFavoritesPage()
    {
        Ui ui(m_home->path());
        serveFavorites(ui);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openFavorites(ui));
        QVERIFY(ui.shellAction(QStringLiteral("refreshAction"))->property("visible").toBool());

        // The page in front refreshes itself: the favorites scan runs again and the libraries are left alone
        const int scans = ui.server.itemsRoutes.size();
        const int views = ui.server.viewRequests;
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("refreshAction")), "trigger"));
        QTRY_VERIFY(ui.server.itemsRoutes.size() > scans);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
        QCOMPARE(ui.server.viewRequests, views);
        // And so does Ctrl+R, the entry's key
        const int menuScans = ui.server.itemsRoutes.size();
        QTest::keyClick(ui.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_VERIFY(ui.server.itemsRoutes.size() > menuScans);
        QTRY_COMPARE(ui.controller.favorites()->status(), Kinefin::FavoritesModel::Complete);
    }

    void theMainMenuRefreshReloadsTheLibraryAndIsOffWhereThereIsNothingToRefresh()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QObject *refresh = ui.shellAction(QStringLiteral("refreshAction"));
        QVERIFY(refresh);
        QTRY_VERIFY(refresh->property("enabled").toBool());

        // The main list asks for its first page again and the libraries are left alone
        const int views = ui.server.viewRequests;
        int items = ui.server.itemsRoutes.size();
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QTRY_VERIFY(ui.server.itemsRoutes.size() > items);
        QTRY_VERIFY(ui.controller.movies()->status() != Kinefin::LibraryItemsModel::Loading);
        QCOMPARE(ui.server.viewRequests, views);

        // A sub-tab list is asked for again too
        auto *subtabs = ui.controller.subtabs();
        QVERIFY(subtabs->select(QStringLiteral("favorites")));
        QTRY_COMPARE(subtabs->current(), QStringLiteral("favorites"));
        QTRY_VERIFY(subtabs->activeList()->status() != Kinefin::LibraryItemsModel::Loading);
        items = ui.server.itemsRoutes.size();
        QVERIFY(QMetaObject::invokeMethod(refresh, "trigger"));
        QTRY_VERIFY(ui.server.itemsRoutes.size() > items);
        QCOMPARE(ui.server.viewRequests, views);

        // Settings has nothing to refresh: the entry is there but off
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QTRY_VERIFY(!refresh->property("enabled").toBool());
    }

    void theMainMenuRefreshReloadsTheDetailsPage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("details")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        const auto detailRequests = [&ui] {
            return std::count_if(
                ui.server.itemsRoutes.cbegin(), ui.server.itemsRoutes.cend(),
                [](const QByteArray &route) { return route.contains("Chapters"); });
        };
        const auto before = detailRequests();
        QTRY_VERIFY(ui.shellAction(QStringLiteral("refreshAction"))->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(page, "refreshPage"));
        QTRY_VERIFY(detailRequests() > before);
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("refreshAction")), "trigger"));
        QTRY_VERIFY(detailRequests() > before + 1);
        // Ctrl+R is the main menu's: the page has no Refresh of its own to make it ambiguous
        const auto afterMenu = detailRequests();
        QTest::keyClick(ui.window, Qt::Key_R, Qt::ControlModifier);
        QTRY_VERIFY(detailRequests() > afterMenu);
    }

    void theMenuAndTheUserStandAtTheFootOfTheRailAndNameThemselves()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QVERIFY(ui.opensWindowOfWidth(1200));
        // Tall enough for the labelled rail, where the avatar is larger than the icons
        ui.window->resize(1200, 900);
        QTRY_VERIFY(!ui.sidebar()->property("compact").toBool());
        QQuickItem *menuEntry = ui.item(QStringLiteral("sidebarMenuButton"));
        QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        QQuickItem *queue = ui.item(QStringLiteral("queueButton"));
        QVERIFY(menuEntry && user && queue);
        QTRY_VERIFY(menuEntry->isVisible() && user->isVisible() && queue->isVisible());
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };

        // The foot of the rail, as wide as the queue: the menu above the user, the user last
        QTRY_COMPARE(menuEntry->width(), queue->width());
        QTRY_COMPARE(user->width(), queue->width());
        QVERIFY(ui.sidebar()->isAncestorOf(menuEntry) && ui.sidebar()->isAncestorOf(user));
        QVERIFY(top(menuEntry) > top(queue) && top(user) > top(menuEntry));
        QVERIFY(menuEntry->mapToScene(QPointF(0, 0)).x() < ui.window->width() / 2);

        // The menu has a short label under its icon and names itself in full
        QCOMPARE(menuEntry->property("text").toString(), QStringLiteral("Menu"));
        QCOMPARE(accessibleNameOf(menuEntry), QStringLiteral("Main Menu"));
        // The user has no label: the avatar is larger than an icon, and the name says who is signed in (the user list reaches the header just after the session does)
        QVERIFY(user->property("text").toString().isEmpty());
        QTRY_COMPARE(accessibleNameOf(user), QStringLiteral("Switch User, signed in as Alice"));
        const QQuickItem *avatar = ui.item(QStringLiteral("sidebarUserButtonAvatar"));
        QVERIFY(avatar && avatar->isVisible());
        QVERIFY(avatar->width() > queue->property("iconSize").toReal());
        QCOMPARE(avatar->width(), avatar->height());
        // The avatar stands in the middle of its entry, with no room kept for a label under it
        const QPointF avatarCentre =
            avatar->mapToScene(QPointF(avatar->width() / 2, avatar->height() / 2));
        const QPointF entryCentre =
            user->mapToScene(QPointF(user->width() / 2, user->height() / 2));
        QVERIFY2(qAbs(avatarCentre.x() - entryCentre.x()) <= 0.5
                     && qAbs(avatarCentre.y() - entryCentre.y()) <= 0.5,
                 qPrintable(QStringLiteral("avatar centre %1,%2, entry centre %3,%4")
                                .arg(avatarCentre.x())
                                .arg(avatarCentre.y())
                                .arg(entryCentre.x())
                                .arg(entryCentre.y())));
        for (QQuickItem *entry : {menuEntry, user}) {
            QVERIFY(entry->property("visualFocus").isValid());
            QVERIFY(!entry->property("visualFocus").toBool());
            entry->forceActiveFocus(Qt::TabFocusReason);
            QTRY_VERIFY(entry->property("visualFocus").toBool());
        }

        // A Compact window has no bar and no rail: the bar's button stays in the hidden header, and the main menu hangs from the button of the corner, which is framed like it and as tall
        QQuickItem *button = ui.item(QStringLiteral("mainMenuButton"));
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QQuickItem *corner = ui.item(QStringLiteral("navigationButton"));
        QVERIFY(corner);
        QVERIFY(ui.shellHeader()->isAncestorOf(button));
        QTRY_VERIFY(corner->isVisible() && !button->isVisible());
        QVERIFY(!button->property("flat").toBool());
        QVERIFY(!corner->property("flat").toBool());
        QTRY_COMPARE(corner->height(), button->property("implicitHeight").toReal());
        // The style's own background, so that hover, press and keyboard focus look the same (the build image has no Breeze QStyle to draw them offscreen)
        const auto *background = button->property("background").value<QQuickItem *>();
        const auto *cornerBackground = corner->property("background").value<QQuickItem *>();
        QVERIFY(background && cornerBackground);
        QCOMPARE(QString::fromLatin1(background->metaObject()->className()),
                 QString::fromLatin1(cornerBackground->metaObject()->className()));
    }

    void theMenuEntryTakesTheClickAndOpensTheMenu()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *button = ui.mainMenuOrigin();
        QVERIFY(button);
        QVERIFY(ui.insideWindow(button));
        // A real click at its center must reach it
        ui.clickCenter(button);
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    void theMouseBackButtonGoesBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QPoint middle(ui.window->width() / 2, ui.window->height() / 2);
        // The first page has nowhere to go back to
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier, middle);
        QTest::qWait(100);
        QCOMPARE(ui.stackDepth(), 1);
        // A page above Home goes away with the back button, wherever the pointer is over the window
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_COMPARE(ui.stackDepth(), 2);
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier, middle);
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
    }

    void theHeaderShortcutsOpenTheirPages()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Ctrl+, opens Settings without a menu
        QTest::keyClick(ui.window, Qt::Key_Comma, Qt::ControlModifier);
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QTRY_COMPARE(ui.stackDepth(), 2);
        // Ctrl+Shift+/ shows the dialog of the shortcuts
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::ControlModifier | Qt::ShiftModifier);
        QObject *dialog = ui.popup(QStringLiteral("shortcutsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // The same key with the modifiers is not the "/" of Search: only the dialog opens
        QTest::qWait(300);
        QVERIFY(!ui.searchPopupOpen());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Go Back")));
        // The rows: every action the shell answers with, and the keys of the row that shows two modifiers (the keys sit in their own boxes, one label per part)
        for (const QString &action :
             {QStringLiteral("Quit Kinefin"), QStringLiteral("Search"), QStringLiteral("Home"),
              QStringLiteral("Settings"), QStringLiteral("Show Keyboard Shortcuts"),
              QStringLiteral("Player"), QStringLiteral("Play or Pause"),
              QStringLiteral("Mute or Unmute"),
              QStringLiteral("Cancel Up Next, Leave Full Screen, or Go Back"),
              QStringLiteral("Skip Forward 1 Minute"), QStringLiteral("Previous Chapter"),
              QStringLiteral("Next Chapter")})
            QTRY_VERIFY2(ui.showsText(action), qPrintable(action));
        for (const QString &key :
             {QStringLiteral("Ctrl"), QStringLiteral("Shift"), QStringLiteral("/")})
            QTRY_VERIFY2(ui.showsText(key), qPrintable(key));
        // The "+" of Volume Up is a key in its own box, not the separator of a combination
        bool plusKey = false;
        for (const QQuickItem *part : ui.itemsStartingWith(QStringLiteral("shortcutsKeyPart"))) {
            if (part->property("plus").toBool())
                continue;
            for (const QQuickItem *label : part->childItems())
                plusKey = plusKey || label->property("text").toString() == QLatin1String("+");
        }
        QVERIFY(plusKey);
        // Every sequence the header answers with is listed, read from the actions and the tab shortcuts rather than written down here
        QSet<QKeySequence> listed;
        for (const QVariant &row : dialog->property("rows").value<QJSValue>().toVariant().toList())
            listed.insert(
                QKeySequence(row.toList().constFirst().toString(), QKeySequence::PortableText));
        const auto sequenceOf = [](const QVariant &value) {
            return value.metaType().id() == QMetaType::QString
                       ? QKeySequence(value.toString(), QKeySequence::PortableText)
                       : value.value<QKeySequence>();
        };
        QList<QKeySequence> answered;
        for (const QString &name :
             {QStringLiteral("homeTabAction"), QStringLiteral("moviesTabAction"),
              QStringLiteral("tvShowsTabAction"), QStringLiteral("favoritesTabAction"),
              QStringLiteral("playlistsTabAction"), QStringLiteral("settingsAction"),
              QStringLiteral("shortcutsAction")}) {
            QObject *action = ui.shellAction(name);
            QVERIFY2(action, qPrintable(name));
            answered.append(sequenceOf(action->property("shortcut")));
        }
        for (const QString &name :
             {QStringLiteral("previousTabShortcut"), QStringLiteral("nextTabShortcut")}) {
            QObject *shortcut = ui.shellAction(name);
            QVERIFY2(shortcut, qPrintable(name));
            for (const QVariant &sequence : shortcut->property("sequences").toList())
                answered.append(sequenceOf(sequence));
        }
        QVERIFY(answered.size() >= 11);
        for (const QKeySequence &sequence : std::as_const(answered)) {
            if (!sequence.isEmpty())
                QVERIFY2(listed.contains(sequence), qPrintable(sequence.toString()));
        }
        // Escape closes the dialog first, and nothing else moved
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
        // Ctrl+1 goes back to Home
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_COMPARE(ui.stackDepth(), 1);
    }

    void theShortcutsDialogScrollsToItsLastRowInAShortWindow_data()
    {
        QTest::addColumn<int>("height");
        QTest::newRow("short") << 360;
        QTest::newRow("normal") << 640;
        QTest::newRow("tall") << 1000;
    }

    void theShortcutsDialogScrollsToItsLastRowInAShortWindow()
    {
        QFETCH(int, height);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.window->resize(1000, height);
        QTRY_COMPARE(ui.window->height(), height);
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("shortcutsAction")), "trigger");
        QObject *dialog = ui.popup(QStringLiteral("shortcutsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // The opening animation moves the dialog; a binding loop shows as a warning (the harness fails the test on any)
        QTest::qWait(500);
        const QString lastRow = QStringLiteral("Show or Hide Playback Info");
        QQuickItem *label = nullptr;
        for (QQuickItem *candidate : ui.itemsWithText(lastRow)) {
            if (candidate->isVisible() && candidate->inherits("QQuickText"))
                label = candidate;
        }
        QVERIFY(label);
        QQuickItem *flickable = Ui::enclosingFlickable(label);
        QVERIFY(flickable);
        const qreal contentHeight = flickable->property("contentHeight").toReal();
        const qreal viewHeight = flickable->height();
        // The dialog stays inside the window
        QVERIFY(dialog->property("height").toReal() <= height);
        if (height < 700)
            QVERIFY2(contentHeight > viewHeight, "a short window has to scroll");
        flickable->setProperty("contentY", qMax<qreal>(0, contentHeight - viewHeight));
        QTRY_VERIFY(flickable->mapFromItem(label, QPointF(0, label->height())).y()
                    <= viewHeight + 1);
        QVERIFY(flickable->mapFromItem(label, QPointF(0, 0)).y() >= -1);
        QTest::qWait(200);
    }

    void shortcutsDialogAlignsTheKeysAndTheDescriptions()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("shortcutsAction")), "trigger");
        QObject *dialog = ui.popup(QStringLiteral("shortcutsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTest::qWait(500);
        const QList<QQuickItem *> parts = ui.itemsStartingWith(QStringLiteral("shortcutsKeyPart"));
        QVERIFY(!parts.isEmpty());
        QMap<QQuickItem *, QList<QQuickItem *>> rows;
        for (QQuickItem *part : parts)
            rows[part->parentItem()].append(part);
        const auto left = [](const QQuickItem *item) {
            return item->mapToScene(QPointF(0, 0)).x();
        };
        qreal gap = -1;
        int combinations = 0;
        for (QList<QQuickItem *> &row : rows) {
            std::sort(row.begin(), row.end(),
                      [&](const QQuickItem *a, const QQuickItem *b) { return left(a) < left(b); });
            if (row.size() > 1)
                ++combinations;
            for (qsizetype i = 1; i < row.size(); ++i) {
                const qreal between =
                    left(row.at(i)) - (left(row.at(i - 1)) + row.at(i - 1)->width());
                if (gap < 0)
                    gap = between;
                QVERIFY2(qAbs(between - gap) <= 1, qPrintable(QString::number(between)));
            }
        }
        QVERIFY(combinations > 1);
        const QList<QQuickItem *> descriptions =
            ui.itemsStartingWith(QStringLiteral("shortcutsDescription"));
        QCOMPARE(descriptions.size(), rows.size());
        for (const QQuickItem *description : descriptions)
            QVERIFY(qAbs(left(description) - left(descriptions.constFirst())) <= 1);
    }

    void homeReturnsToTheSameHomePage()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QPointer<QQuickItem> home = ui.item(QStringLiteral("homePage"));
        QVERIFY(home);
        // A page above Home gives way to the same Home page
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_COMPARE(ui.stackDepth(), 2);
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.currentDetails(), home.data());
        // From a type tab Home is a page of its own, and the stack holds nothing else
        QVERIFY(ui.openLibraryTile(kMovies));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) == nullptr);
        QCOMPARE(ui.stackDepth(), 1);
    }

    void theHeaderKeepsThePageWholeWhileTheWidthChanges()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        // The modes flip as the width crosses the grid-unit lines; whatever the mode, the page in
        // front keeps the keyboard focus and fills the window under the bar
        for (const int width : {1000, 440, 1000, 560, 1600, 640, 440, 1200}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTRY_VERIFY2(ui.layoutProblems().isEmpty(),
                         qPrintable(ui.layoutProblems().join(QLatin1Char('\n'))));
            QTRY_VERIFY(ui.window->activeFocusItem()
                        && (ui.window->activeFocusItem() == ui.currentDetails()
                            || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
        }
    }

    void aboutIsAPopupAndDoesNotReplaceTheCurrentPage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("aboutAction")), "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("aboutDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
    }

    void sectionsNeverGrowTheStack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        for (const char *name :
             {"settingsAction", "aboutAction", "settingsAction", "aboutAction", "settingsAction"}) {
            QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QLatin1String(name)), "trigger"));
            if (QLatin1String(name) == QLatin1String("aboutAction")) {
                QObject *dialog = ui.popup(QStringLiteral("aboutDialog"));
                QVERIFY(dialog);
                QTRY_VERIFY(dialog->property("opened").toBool());
                QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
                QTRY_COMPARE(ui.stackDepth(), 2);
                QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            } else {
                QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
                QTRY_COMPARE(ui.stackDepth(), 2);
            }
        }
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("homeTabAction")), "trigger"));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(!ui.tabSwitching());
        // The search popup and the queue dialog leave the stack as it is
        QVERIFY(ui.openSearchPopup() != nullptr);
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.closeSearchPopup());
        QObject *queueDialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(queueDialog);
        for (int round = 0; round < 2; ++round) {
            ui.clickCenter(ui.item(QStringLiteral("queueButton")));
            QTRY_VERIFY(queueDialog->property("opened").toBool());
            QCOMPARE(ui.stackDepth(), 1);
            QTest::keyClick(ui.window, Qt::Key_Escape);
            QTRY_VERIFY(!queueDialog->property("visible").toBool());
            QCOMPARE(ui.stackDepth(), 1);
        }
        // Favorites and Playlists are roots: opening them again and again keeps one page
        for (const char *name :
             {"favoritesTabAction", "playlistsTabAction", "favoritesTabAction"}) {
            QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QLatin1String(name)), "trigger"));
            QTRY_VERIFY(!ui.tabSwitching());
            QCOMPARE(ui.stackDepth(), 1);
        }
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("favorites"));
    }

    void aTextFieldShowsTheIBeamCursorUnderThePointer()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *field = ui.openSearchPopup();
        QVERIFY(field && field->isVisible());
        const QPoint away(4, ui.window->height() - 4);
        const QPoint over =
            field->mapToScene(QPointF(field->width() / 2, field->height() / 2)).toPoint();
        QTest::mouseMove(ui.window, away);
        QTest::mouseMove(ui.window, over);
        QTRY_COMPARE(ui.window->cursor().shape(), Qt::IBeamCursor);
        QTest::mouseMove(ui.window, away);
        QTRY_VERIFY(ui.window->cursor().shape() != Qt::IBeamCursor);
    }

    void aTabIsTheStackRoot()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 300;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QCOMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("libraryPage"));
        QCOMPARE(ui.currentDetails()->property("title").toString(), QStringLiteral("Movies"));
        // One library of the type: no selector
        QQuickItem *selector = ui.item(QStringLiteral("librarySelector"));
        QVERIFY(!selector || !selector->isVisible());
        QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
        QVERIFY(grid);
        QTRY_COMPARE(grid->property("count").toInt(), 300);
        // The tile and the scroll position the user left behind
        grid->setProperty("currentIndex", 7);
        grid->setProperty("contentY", 600.0);
        QTRY_COMPARE(grid->property("contentY").toReal(), 600.0);
        QVERIFY(ui.clickTab(QStringLiteral("Shows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QCOMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.currentDetails()->property("title").toString(), QStringLiteral("Shows"));
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("movies"));
        QCOMPARE(ui.stackDepth(), 1);
        QQuickItem *again = nullptr;
        QTRY_VERIFY((again = ui.item(QStringLiteral("libraryGrid"))) != nullptr);
        QTRY_COMPARE(again->property("count").toInt(), 300);
        QTRY_COMPARE(again->property("currentIndex").toInt(), 7);
        QTRY_VERIFY(qAbs(again->property("contentY").toReal() - 600.0) < 2.0);
        // A page above the tab leaves it in place: Home is a page of its own
        QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger");
        QTRY_COMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.rootTab(), QStringLiteral("movies"));
    }

    void aTabFadesInWithItsToolbarAndGridAtOnce()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 12;
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(!ui.tabSwitching());
        // The wait has a cap for a page that never gets ready: a loaded machine must not reach it here
        QObject *wait = ui.window->findChild<QObject *>(QStringLiteral("tabReadyWait"));
        QVERIFY(wait);
        wait->setProperty("limit", 30000);
        // What the new tab holds the moment its motion starts: the toolbar builds its buttons and the grid its cards over a few frames
        int starts = 0;
        bool toolbarShown = false;
        bool gridShown = false;
        NotifyHook hook(ui.window, "tabMotionQueued", [&] {
            if (ui.window->property("tabMotionQueued").toBool())
                return;
            ++starts;
            QQuickItem *toolbar = ui.item(QStringLiteral("libraryToolbar"));
            for (QQuickItem *candidate : toolbar ? allItems(toolbar) : QList<QQuickItem *>{}) {
                if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible()
                    && candidate->width() > 0
                    && candidate->property("text").toString() == QStringLiteral("Filters…"))
                    toolbarShown = true;
            }
            QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
            gridShown = grid && grid->property("currentItem").value<QObject *>() != nullptr;
        });
        QVERIFY(ui.clickTab(QStringLiteral("Movies")));
        QTRY_COMPARE(starts, 1);
        QVERIFY(toolbarShown);
        QVERIFY(gridShown);
    }

    // The animators of the render thread write only their end value back: the row is dark from the switch (before the push) and whole again at the end
    void aTabSwitchFadesTheNewPageIn()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(!ui.tabSwitching());
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        PropertyRecorder opacity(stack, "opacity");
        PropertyRecorder switching(ui.window, "tabSwitching");
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(!opacity.values.isEmpty());
        QCOMPARE(opacity.values.first(), 0.0);
        QTRY_COMPARE(stack->property("opacity").toReal(), 1.0);
        QVERIFY(switching.values.contains(1.0));
        QCOMPARE(switching.values.last(), 0.0);
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }

    void aTabSwitchSlidesFromTheTabSide_data()
    {
        QTest::addColumn<QString>("fromLabel");
        QTest::addColumn<QString>("fromTab");
        QTest::addColumn<QString>("toLabel");
        QTest::addColumn<QString>("toTab");
        QTest::addColumn<bool>("rightToLeft");
        QTest::addColumn<bool>("entersFromRight");
        const QString home = QStringLiteral("home"), movies = QStringLiteral("movies"),
                      shows = QStringLiteral("tvshows"), favorites = QStringLiteral("favorites"),
                      playlists = QStringLiteral("playlists");
        QTest::newRow("home to movies") << "Home" << home << "Movies" << movies << false << true;
        QTest::newRow("movies to home") << "Movies" << movies << "Home" << home << false << false;
        QTest::newRow("movies to shows") << "Movies" << movies << "Shows" << shows << false << true;
        QTest::newRow("shows to home") << "Shows" << shows << "Home" << home << false << false;
        QTest::newRow("movies to favorites")
            << "Movies" << movies << "Favorites" << favorites << false << true;
        QTest::newRow("favorites to playlists")
            << "Favorites" << favorites << "Playlists" << playlists << false << true;
        QTest::newRow("playlists to shows")
            << "Playlists" << playlists << "Shows" << shows << false << false;
        QTest::newRow("favorites to home")
            << "Favorites" << favorites << "Home" << home << false << false;
        QTest::newRow("home to movies, right to left")
            << "Home" << home << "Movies" << movies << true << false;
        QTest::newRow("shows to movies, right to left")
            << "Shows" << shows << "Movies" << movies << true << true;
        QTest::newRow("movies to favorites, right to left")
            << "Movies" << movies << "Favorites" << favorites << true << false;
        QTest::newRow("playlists to favorites, right to left")
            << "Playlists" << playlists << "Favorites" << favorites << true << true;
    }

    // The new tab comes in from the side it has in the tab bar (mirrored in right-to-left): the sign of every offset the slide takes
    void aTabSwitchSlidesFromTheTabSide()
    {
        QFETCH(QString, fromLabel);
        QFETCH(QString, fromTab);
        QFETCH(QString, toLabel);
        QFETCH(QString, toTab);
        QFETCH(bool, rightToLeft);
        QFETCH(bool, entersFromRight);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        // A click on a mirrored tab bar does not switch tabs offscreen: the right-to-left rows switch through the shell, as the tab actions do
        const auto switchTo = [&ui, rightToLeft](const QString &label, const QString &tab) {
            if (!rightToLeft)
                return ui.clickTab(label);
            return QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openTab",
                                             Q_ARG(QVariant, tab), Q_ARG(QVariant, QString()));
        };
        if (fromTab != QLatin1String("movies")) {
            QVERIFY(switchTo(fromLabel, fromTab));
            QTRY_COMPARE(ui.rootTab(), fromTab);
        }
        QTRY_VERIFY(!ui.tabSwitching());
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        const QQmlListReference transforms(stack, "transform");
        QVERIFY(transforms.isValid() && transforms.count() == 1);
        QObject *shift = transforms.at(0);
        PropertyRecorder offsets(shift, "x");
        QVERIFY(switchTo(toLabel, toTab));
        QTRY_COMPARE(ui.rootTab(), toTab);
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(!offsets.values.isEmpty());
        QVERIFY(std::any_of(offsets.values.cbegin(), offsets.values.cend(),
                            [](qreal x) { return qAbs(x) > 1; }));
        const bool onTheRightSide =
            std::all_of(offsets.values.cbegin(), offsets.values.cend(),
                        [entersFromRight](qreal x) { return entersFromRight ? x >= 0 : x <= 0; });
        QVERIFY(onTheRightSide);
        QCOMPARE(shift->property("x").toReal(), 0.0);
    }

    // A switch that begins while the first one still runs ends the first at once: one page at the root, the row whole and in place
    void aSecondTabClickDuringTheSwitchEndsOnTheSecondTab()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QTRY_VERIFY(!ui.tabSwitching());
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        const QQmlListReference transforms(stack, "transform");
        QVERIFY(transforms.isValid() && transforms.count() == 1);
        QObject *shift = transforms.at(0);
        QObject *root = ui.engine.rootObjects().constFirst();
        const auto openTab = [root](const QString &name) {
            return QMetaObject::invokeMethod(root, "openTab", Q_ARG(QVariant, name),
                                             Q_ARG(QVariant, QString()));
        };
        // Back to back, then with the first motion under way
        QVERIFY(openTab(QStringLiteral("tvshows")));
        QVERIFY(openTab(QStringLiteral("home")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("home"));
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(openTab(QStringLiteral("movies")));
        QTest::qWait(60);
        QVERIFY(openTab(QStringLiteral("tvshows")));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("tvshows"));
        QTRY_VERIFY(!ui.tabSwitching());
        QCOMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(stack->property("opacity").toReal(), 1.0);
        QTRY_COMPARE(shift->property("x").toReal(), 0.0);
    }

    void ctrlNumberSelectsTabsByPosition()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const struct {
            Qt::Key key = Qt::Key_unknown;
            const char *root = nullptr;
        } all[] = {{Qt::Key_2, "movies"},    {Qt::Key_3, "tvshows"},   {Qt::Key_4, "favorites"},
                   {Qt::Key_5, "playlists"}, {Qt::Key_6, "downloads"}, {Qt::Key_1, "home"}};
        for (const auto &step : all) {
            QTest::keyClick(ui.window, step.key, Qt::ControlModifier);
            QTRY_COMPARE(ui.rootTab(), QString::fromLatin1(step.root));
        }
        // Without a Movies entry, Shows moves one place down
        ui.serveViews({{kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.tabNames(),
                     QStringList({QStringLiteral("Home"), QStringLiteral("Shows"),
                                  QStringLiteral("Favorites"), QStringLiteral("Playlists"),
                                  QStringLiteral("Downloads")}));
        const struct {
            Qt::Key key = Qt::Key_unknown;
            const char *root = nullptr;
        } fewer[] = {{Qt::Key_2, "tvshows"},
                     {Qt::Key_3, "favorites"},
                     {Qt::Key_4, "playlists"},
                     {Qt::Key_5, "downloads"}};
        for (const auto &step : fewer) {
            QTest::keyClick(ui.window, step.key, Qt::ControlModifier);
            QTRY_COMPARE(ui.rootTab(), QString::fromLatin1(step.root));
        }
        // The sixth position is gone
        QTest::keyClick(ui.window, Qt::Key_6, Qt::ControlModifier);
        QTest::qWait(200);
        QCOMPARE(ui.rootTab(), QStringLiteral("downloads"));
    }

    void theRailAndTheCornerButtonFadeWithThePlayerPageSlide_data()
    {
        QTest::addColumn<bool>("compact");
        QTest::newRow("rail") << false;
        QTest::newRow("corner button") << true;
    }

    void theRailAndTheCornerButtonFadeWithThePlayerPageSlide()
    {
        QFETCH(bool, compact);
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        if (compact) {
            QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
            // The rail slides out while the button fades in: the player's slide starts once both are over
            QTRY_VERIFY(!ui.railChanging());
        }
        // What fades: the rail on a wide window, the button of the corner in a Compact one; either keeps its size while it fades (a resize of the row would end the slide at once)
        QQuickItem *header = compact ? ui.item(QStringLiteral("navigationButton")) : ui.sidebar();
        QVERIFY(header);
        const auto extent = [&] { return compact ? header->height() : header->width(); };
        QTRY_VERIFY(header->isVisible() && header->opacity() == 1.0);
        const qreal headerHeight = extent();
        QVERIFY(headerHeight > 0);
        QCOMPARE(compact ? ui.sidebarWidth() : ui.headerHeight(), 0.0);
        const int depth = ui.stackDepth();
        QObject *root = ui.engine.rootObjects().constFirst();
        auto *column = root->property("pageStack")
                           .value<QObject *>()
                           ->property("columnView")
                           .value<QObject *>();
        QVERIFY(column);
        // The push slides the row step by step while the header fades against the arriving player, and the header keeps its height all along (a resize of the row would end the slide at once)
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVariant shown;
        QVERIFY(QMetaObject::invokeMethod(root, "playItem", Q_RETURN_ARG(QVariant, shown),
                                          Q_ARG(QVariant, kMovieId), Q_ARG(QVariant, 0)));
        QVERIFY(shown.toBool());
        struct Sample {
            qreal contentX;
            qreal opacity;
            bool moving;
        };
        const auto sampleSlide = [&] {
            QList<Sample> samples;
            QElapsedTimer clock;
            clock.start();
            while (clock.elapsed() < 1500) {
                samples.append({column->property("contentX").toReal(), header->opacity(),
                                column->property("moving").toBool()});
                if (extent() != headerHeight)
                    return QList<Sample>();
                QTest::qWait(10);
            }
            return samples;
        };
        // The header only ever fades one way during a slide: a step back would be a flash
        const auto oneWay = [](const QList<Sample> &samples, bool out) {
            for (qsizetype i = 1; i < samples.size(); ++i) {
                const qreal step = samples.at(i).opacity - samples.at(i - 1).opacity;
                if (out ? step > 1e-9 : step < -1e-9)
                    return false;
            }
            return true;
        };
        const auto halfway = [](const QList<Sample> &samples, qreal from, qreal to) {
            return std::any_of(samples.cbegin(), samples.cend(), [from, to](const Sample &s) {
                return s.moving && s.contentX > std::min(from, to)
                       && s.contentX < std::max(from, to) && s.opacity > 0 && s.opacity < 1;
            });
        };
        const QList<Sample> pushed = sampleSlide();
        QVERIFY2(!pushed.isEmpty(), "the header changed its size during the slide");
        QQuickItem *page = ui.currentDetails();
        QTRY_VERIFY((page = ui.currentDetails())
                    && page->objectName() == QStringLiteral("playerPage")
                    && header->opacity() == 0.0);
        const qreal endX = column->property("contentX").toReal();
        QVERIFY(endX > 0);
        QVERIFY2(halfway(pushed, 0, endX),
                 "no frame of the slide had the row between its ends with the header half faded");
        QVERIFY(oneWay(pushed, true));
        // At rest the header is still there, transparent and disabled, and the player's video spans the window across its band
        QCOMPARE(extent(), headerHeight);
        QCOMPARE(header->opacity(), 0.0);
        QVERIFY(!header->isEnabled());
        // Nor does a swipe from the edge open the drawer over the player
        if (compact)
            QTRY_COMPARE(
                ui.popup(QStringLiteral("navigationDrawer"))->property("dragMargin").toReal(), 0.0);
        const auto *slot = page->property("videoSlot").value<QQuickItem *>();
        QVERIFY(slot);
        QCOMPARE(sceneRect(slot).top(), 0.0);
        QCOMPARE(sceneRect(slot).height(), qreal(ui.window->height()));
        QCOMPARE(sceneRect(slot).left(), 0.0);
        QCOMPARE(sceneRect(slot).width(), qreal(ui.window->width()));
        // Back under the mini player: the header comes back with Home, the player page leaves the stack and Home keeps the keyboard
        QVERIFY(chooseShowMiniPlayer(ui));
        const QList<Sample> back = sampleSlide();
        QVERIFY2(!back.isEmpty(), "the header changed its size during the slide back");
        QVERIFY2(halfway(back, endX, 0), "no frame of the slide back had the header half faded");
        QVERIFY(oneWay(back, false));
        QTRY_VERIFY(header->opacity() == 1.0 && header->isEnabled());
        QCOMPARE(extent(), headerHeight);
        QTRY_COMPARE(ui.stackDepth(), depth);
        QQuickItem *home = ui.currentDetails();
        QCOMPARE(home->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && (ui.window->activeFocusItem() == home
                        || home->isAncestorOf(ui.window->activeFocusItem())));
        // Expanded again and left at once, before the row settled: the header ends opaque with Home in front
        QVERIFY(QMetaObject::invokeMethod(ui.window, "showPlayerPage"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playerPage"));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "escapeBack"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), depth);
        QTRY_VERIFY(header->opacity() == 1.0 && header->isEnabled());
        QCOMPARE(extent(), headerHeight);
    }

    void aChangeOfFormResizesThePageRowOnce_data()
    {
        QTest::addColumn<QString>("change");
        QTest::addColumn<bool>("rightToLeft");
        for (const bool rightToLeft : {false, true}) {
            for (const char *change : {"labelled to compact", "compact to labelled",
                                       "rail to corner button", "corner button to rail"})
                QTest::addRow("%s, %s", change, rightToLeft ? "right to left" : "left to right")
                    << QString::fromLatin1(change) << rightToLeft;
        }
    }

    // A change of form moves only the paint of the rail: its own item and the page row take their new width in the first frame and never follow the motion, since a resize of the row ends the slide of a page. The painted edge glides between the two widths with the entries laid out in the new form; the whole rail slides out past the leading edge while the corner button fades in, or slides back in
    void aChangeOfFormResizesThePageRowOnce()
    {
        QFETCH(QString, change);
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_VERIFY(ui.syncPlay.available());
        QTRY_VERIFY(railHoldsEveryEntry(ui));
        QQuickItem *rail = ui.sidebar();
        QVERIFY(rail);
        QVERIFY2(rail->property("formAnimated").toBool(),
                 "the motions of the rail are off: Kirigami.Units.longDuration is 0");
        const qreal labelledWidth = rail->property("labelledWidth").toReal();
        const qreal compactWidth = rail->property("compactWidth").toReal();
        QVERIFY(labelledWidth > compactWidth && compactWidth > 0);
        // A tall window has the labelled rail and one at the least height the compact rail; a wide window has the rail and a narrow one the corner button
        const QSize tall(1000, 900);
        const QSize low(1000, ui.window->minimumHeight());
        const QSize narrow(ui.window->property("compactLimit").toInt() - 40, 900);
        const struct {
            const char *name = nullptr;
            QSize from;
            bool fromCompact = false;
            bool fromCorner = false;
            QSize to;
            bool toCompact = false;
            bool toCorner = false;
        } changes[] = {{"labelled to compact", tall, false, false, low, true, false},
                       {"compact to labelled", low, true, false, tall, false, false},
                       {"rail to corner button", tall, false, false, narrow, false, true},
                       {"corner button to rail", narrow, false, true, tall, false, false}};
        const auto *step =
            std::find_if(std::begin(changes), std::end(changes), [&change](const auto &entry) {
                return change == QLatin1String(entry.name);
            });
        QVERIFY(step != std::end(changes));
        const RailWatch watch(ui, rightToLeft);
        QVERIFY(watch.ready());
        QVERIFY(settleRailAt(ui, step->from));
        QTRY_COMPARE(rail->property("compact").toBool(), step->fromCompact);
        QTRY_COMPARE(ui.window->property("compactHeader").toBool(), step->fromCorner);
        QVERIFY(settleRailAt(ui, step->from));
        // The first look is the rail at rest in the old form; the series goes on until the window has its new size and the rail has been still in the new form
        QList<RailSample> samples{watch.sample()};
        ui.window->resize(step->to);
        int quiet = 0;
        const bool settled = sampleRailUntil(watch, samples, [&](const RailSample &s) {
            const bool still = RailWatch::arrived(s, step->to, step->toCompact, step->toCorner)
                               && !s.changing && !s.leaving;
            quiet = still ? quiet + 1 : 0;
            return quiet >= 8;
        });
        QVERIFY2(settled, "the rail did not settle in its new form");
        const auto firstFlipped =
            std::find_if(samples.cbegin(), samples.cend(), [&](const RailSample &s) {
                return RailWatch::arrived(s, step->to, step->toCompact, step->toCorner);
            });
        QVERIFY(firstFlipped != samples.cend());
        const QList<RailSample> post(firstFlipped, samples.cend());
        const RailSample &before = samples.constFirst();
        const RailSample &after = samples.constLast();
        const bool slideOut = !step->fromCorner && step->toCorner;
        const bool slideIn = step->fromCorner && !step->toCorner;
        // A change of the width of the window comes with a step of its own for the page row: up to three widths in all, never the many of an animation
        QStringList problems = railWidthProblems(samples, slideOut || slideIn ? 3 : 2);
        const auto note = [&problems](bool wrong, const QString &message) {
            if (wrong && !problems.contains(message))
                problems << message;
        };
        note(std::none_of(post.cbegin(), post.cend(),
                          [](const RailSample &s) { return s.changing; }),
             QStringLiteral("the rail was never in motion"));
        if (slideOut || slideIn) {
            QList<qreal> leads;
            QList<qreal> fades;
            for (const RailSample &s : post) {
                note(qAbs(s.panelWidth - labelledWidth) > 0.1,
                     QStringLiteral("the panel changed width during the slide"));
                note(s.lead < -0.1 || s.lead > labelledWidth + 0.1,
                     QStringLiteral("the rail went somewhere other than past the leading edge"));
                fades << s.cornerOpacity;
                if (slideOut) {
                    note(!s.cornerVisible,
                         QStringLiteral("the corner button was hidden while the rail slid out"));
                    if (s.leaving) {
                        leads << s.lead;
                        note(!s.railVisible,
                             QStringLiteral("the rail was hidden while it slid out"));
                        note(s.railEnabled,
                             QStringLiteral("the rail took input while it slid out"));
                        note(!s.railIgnored,
                             QStringLiteral("the rail was read out while it slid out"));
                    }
                } else {
                    leads << s.lead;
                    note(s.cornerVisible,
                         QStringLiteral("the corner button stayed while the rail came in"));
                    note(!s.railVisible, QStringLiteral("the rail was hidden while it came in"));
                    note(!s.railEnabled, QStringLiteral("the rail was disabled while it came in"));
                    note(s.leaving, QStringLiteral("the rail was leaving while it came in"));
                }
            }
            // The slide goes one way, from the edge toward the window's leading edge when the rail leaves and from there back to its place when it comes
            note(!movesOneWay(leads, slideOut ? 1 : -1),
                 QStringLiteral("the slide went back on itself"));
            note(std::none_of(leads.cbegin(), leads.cend(), [](qreal lead) { return lead > 1; }),
                 QStringLiteral("the rail never stood outside its place"));
            note(qAbs(after.lead) > 0.5, QStringLiteral("the rail did not end in its place"));
            if (slideOut) {
                note(after.railVisible, QStringLiteral("the rail still showed after the slide"));
                note(!movesOneWay(fades, 1),
                     QStringLiteral("the fade of the corner button stepped back"));
                note(std::none_of(fades.cbegin(), fades.cend(),
                                  [](qreal opacity) { return opacity > 0.01 && opacity < 0.99; }),
                     QStringLiteral("the corner button did not fade in along with the slide"));
                note(qAbs(after.cornerOpacity - 1) > 0.01,
                     QStringLiteral("the corner button did not end whole"));
            }
        } else {
            const qreal oldWidth = step->fromCompact ? compactWidth : labelledWidth;
            const qreal newWidth = step->toCompact ? compactWidth : labelledWidth;
            const qreal lowest = qMin(oldWidth, newWidth);
            const qreal highest = qMax(oldWidth, newWidth);
            QList<qreal> edge;
            for (const RailSample &s : post) {
                edge << s.panelWidth;
                note(s.panelWidth < lowest - 0.1 || s.panelWidth > highest + 0.1,
                     QStringLiteral("the painted edge left the range between the two forms"));
                note(qAbs(s.lead) > 0.1, QStringLiteral("the rail slid during a glide"));
            }
            note(!movesOneWay(edge, newWidth > oldWidth ? 1 : -1),
                 QStringLiteral("the painted edge stepped back"));
            note(std::none_of(edge.cbegin(), edge.cend(),
                              [lowest, highest](qreal width) {
                                  return width > lowest + 0.5 && width < highest - 0.5;
                              }),
                 QStringLiteral("the painted edge never stood between the two forms"));
            note(qAbs(after.panelWidth - newWidth) > 0.1,
                 QStringLiteral("the painted edge did not end at the width of the new form"));
            // Within a hundredth of a pixel: right to left the panel stands at a fractional offset during the glide, and the scene transforms carry float rounding of that order
            const auto samePlaces = [](const QList<QRectF> &a, const QList<QRectF> &b) {
                if (a.size() != b.size())
                    return false;
                for (qsizetype i = 0; i < a.size(); ++i) {
                    if (qAbs(a[i].x() - b[i].x()) > 0.01 || qAbs(a[i].y() - b[i].y()) > 0.01
                        || qAbs(a[i].width() - b[i].width()) > 0.01
                        || qAbs(a[i].height() - b[i].height()) > 0.01)
                        return false;
                }
                return true;
            };
            // The entries stand in the new form from the first layout on: no look shows them in between, and none shows them back in the old one after the new
            bool reached = false;
            for (const RailSample &s : samples) {
                if (samePlaces(s.entries, after.entries)) {
                    reached = true;
                    continue;
                }
                note(reached, QStringLiteral("the entries moved after they stood in the new form"));
                note(!samePlaces(s.entries, before.entries),
                     QStringLiteral("the entries stood between their old and their new places"));
            }
            note(before.entries == after.entries,
                 QStringLiteral("the entries did not change with the form"));
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
        // At rest nothing is left of the motion, and the shell is in the mode of the window
        QVERIFY(!rail->property("formChanging").toBool());
        QVERIFY(!rail->property("leaving").toBool());
        QCOMPARE(rail->property("widthLag").toReal(), 0.0);
        QCOMPARE(rail->property("cornerOpacity").toReal(), 1.0);
        QStringList modeIssues;
        QTRY_VERIFY2((modeIssues = ui.modeProblems(step->toCorner)).isEmpty(),
                     qPrintable(modeIssues.join(QLatin1Char('\n'))));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void aDragBackAndForthAcrossAThresholdNeverJumps_data()
    {
        QTest::addColumn<bool>("byHeight");
        QTest::newRow("height") << true;
        QTest::newRow("width") << false;
    }

    // The window turns back while the rail is still moving: the motion goes on from where it is, so that no step between two looks is larger than the speed of the animation allows for the time between them, and the rail ends at rest in the form of the window
    void aDragBackAndForthAcrossAThresholdNeverJumps()
    {
        QFETCH(bool, byHeight);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_VERIFY(ui.syncPlay.available());
        QTRY_VERIFY(railHoldsEveryEntry(ui));
        QQuickItem *rail = ui.sidebar();
        QVERIFY(rail);
        QVERIFY2(rail->property("formAnimated").toBool(),
                 "the motions of the rail are off: Kirigami.Units.longDuration is 0");
        const int duration = longDurationOf(ui);
        QVERIFY(duration > 0);
        const qreal labelledWidth = rail->property("labelledWidth").toReal();
        const qreal compactWidth = rail->property("compactWidth").toReal();
        QVERIFY(labelledWidth > compactWidth && compactWidth > 0);
        const QSize tall(1000, 900);
        const QSize away = byHeight ? QSize(1000, ui.window->minimumHeight())
                                    : QSize(ui.window->property("compactLimit").toInt() - 40, 900);
        const RailWatch watch(ui, false);
        QVERIFY(watch.ready());
        QVERIFY(settleRailAt(ui, tall));
        QTRY_VERIFY(!rail->property("compact").toBool());
        QVERIFY(!ui.window->property("compactHeader").toBool());
        // What the first motion moves: the painted edge between the two widths for the height, the whole rail out of the window by its width for the width
        const qreal range = byHeight ? labelledWidth - compactWidth : labelledWidth;
        const auto progress = [&](const RailSample &s) {
            return byHeight ? (labelledWidth - s.panelWidth) / range : s.lead / range;
        };
        QList<RailSample> samples{watch.sample()};
        ui.window->resize(away);
        bool reversed = false;
        int quiet = 0;
        const bool settled = sampleRailUntil(watch, samples, [&](const RailSample &s) {
            if (!reversed && RailWatch::arrived(s, away, byHeight, !byHeight) && s.changing
                && progress(s) >= 0.25) {
                reversed = true;
                ui.window->resize(tall);
                return false;
            }
            const bool back =
                reversed && RailWatch::arrived(s, tall, false, false) && !s.changing && !s.leaving;
            quiet = back ? quiet + 1 : 0;
            return quiet >= 8;
        });
        QVERIFY2(reversed, "the motion was over before the window turned back");
        QVERIFY2(settled, "the rail did not settle once the window was back");
        // The window goes there and back: the page row has the width of each form and no other, but for one step of its own with each change of the window's width
        QStringList problems = railWidthProblems(samples, byHeight ? 2 : 4);
        const auto note = [&problems](bool wrong, const QString &message) {
            if (wrong && !problems.contains(message))
                problems << message;
        };
        // A motion steps once a frame and the looks come more often: a step is measured against the time since the value before it first showed
        const auto since = [&samples](qsizetype i, qreal (*value)(const RailSample &)) {
            qsizetype start = i - 1;
            while (start > 0 && value(samples.at(start - 1)) == value(samples.at(i - 1)))
                --start;
            return qreal(samples.at(i).nanos - samples.at(start).nanos) / 1e6;
        };
        const auto edgeOf = [](const RailSample &s) { return s.panelWidth; };
        const auto leadOf = [](const RailSample &s) { return s.lead; };
        for (qsizetype i = 1; i < samples.size(); ++i) {
            const RailSample &a = samples.at(i - 1);
            const RailSample &b = samples.at(i);
            // The fastest an easing moves is three times the mean speed; half as much again is the margin for a look that comes late
            const auto bound = [&](qreal milliseconds) {
                return range * qMin(1.0, 4.5 * milliseconds / duration) + 0.5;
            };
            note(qAbs(b.panelWidth - a.panelWidth) > (byHeight ? bound(since(i, edgeOf)) : 0.5),
                 QStringLiteral("the painted edge jumped between two looks"));
            note(qAbs(b.lead - a.lead) > (byHeight ? 0.5 : bound(since(i, leadOf))),
                 QStringLiteral("the rail jumped between two looks"));
        }
        for (const RailSample &s : samples) {
            note(byHeight ? qAbs(s.lead) > 0.5 : qAbs(s.panelWidth - labelledWidth) > 0.5,
                 QStringLiteral("the motion that belongs to the other threshold moved too"));
            note(s.lead < -0.5 || s.lead > labelledWidth + 0.5,
                 QStringLiteral("the rail went somewhere other than past the leading edge"));
            note(s.panelWidth < compactWidth - 0.5 || s.panelWidth > labelledWidth + 0.5,
                 QStringLiteral("the painted edge left the range between the two forms"));
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
        // Back at rest in the form of the window, with nothing left of either motion
        QVERIFY(!rail->property("formChanging").toBool());
        QVERIFY(!rail->property("leaving").toBool());
        QCOMPARE(rail->property("widthLag").toReal(), 0.0);
        QCOMPARE(rail->property("cornerOpacity").toReal(), 1.0);
        const RailSample &after = samples.constLast();
        QVERIFY(qAbs(after.lead) < 0.5);
        QVERIFY(qAbs(after.panelWidth - labelledWidth) < 0.5);
        QVERIFY(qAbs(after.railWidth - labelledWidth) < 0.5);
        QStringList modeIssues;
        QTRY_VERIFY2((modeIssues = ui.modeProblems(false)).isEmpty(),
                     qPrintable(modeIssues.join(QLatin1Char('\n'))));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    // The keyboard stays on its entry while the rail changes its labels with the height; when the window becomes Compact the rail slides out with the keyboard in it and the corner button takes the keyboard, so that Space on it opens the drawer
    void theKeyboardFollowsTheRailThroughAChangeOfForm()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_VERIFY(ui.syncPlay.available());
        QTRY_VERIFY(railHoldsEveryEntry(ui));
        QQuickItem *rail = ui.sidebar();
        QQuickItem *button = ui.item(QStringLiteral("navigationButton"));
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(rail && button && drawer);
        QVERIFY2(rail->property("formAnimated").toBool(),
                 "the motions of the rail are off: Kirigami.Units.longDuration is 0");
        const QSize tall(1000, 900);
        const QSize low(1000, ui.window->minimumHeight());
        QVERIFY(settleRailAt(ui, tall));
        QTRY_VERIFY(!rail->property("compact").toBool());
        QQuickItem *entry = ui.sectionEntry(QStringLiteral("movies"));
        QVERIFY(entry);
        entry->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(entry->hasActiveFocus());
        // The height that gives the compact rail and the one that gives the labels back: the entry is the same item in both forms and keeps the keyboard
        QVERIFY(settleRailAt(ui, low));
        QTRY_VERIFY(rail->property("compact").toBool());
        QVERIFY(entry->hasActiveFocus());
        QVERIFY(settleRailAt(ui, tall));
        QTRY_VERIFY(!rail->property("compact").toBool());
        QVERIFY(entry->hasActiveFocus());
        // The width that gives the corner button: the rail slides out and is inert, so the button takes the keyboard a turn later
        ui.window->resize(ui.window->property("compactLimit").toInt() - 40, 900);
        QTRY_VERIFY(ui.window->property("compactHeader").toBool());
        QTRY_VERIFY(button->hasActiveFocus());
        QVERIFY(!entry->hasActiveFocus());
        // It still has the keyboard when the slide is over
        QTRY_VERIFY(!ui.railChanging());
        QVERIFY(button->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_VERIFY(drawer->property("opened").toBool());
    }

    void theRailChangesFormAtOnceWhereItIsNotSeen_data()
    {
        QTest::addColumn<bool>("playerInFront");
        QTest::addColumn<bool>("byHeight");
        QTest::newRow("start-up cover, height") << false << true;
        QTest::newRow("start-up cover, width") << false << false;
        QTest::newRow("player page, height") << true << true;
        QTest::newRow("player page, width") << true << false;
    }

    // Under the start-up cover and under the player page nobody would see a motion: the rail takes its new form at once, with no glide, no slide and no lag
    void theRailChangesFormAtOnceWhereItIsNotSeen()
    {
        QFETCH(bool, playerInFront);
        QFETCH(bool, byHeight);
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_VERIFY(ui.syncPlay.available());
        QTRY_VERIFY(railHoldsEveryEntry(ui));
        QQuickItem *rail = ui.sidebar();
        QVERIFY(rail);
        // The motions are on: only the cover or the player stops them
        QVERIFY2(rail->property("formAnimated").toBool(),
                 "the motions of the rail are off: Kirigami.Units.longDuration is 0");
        const qreal compactWidth = rail->property("compactWidth").toReal();
        const QSize tall(1000, 900);
        const QSize away = byHeight ? QSize(1000, ui.window->minimumHeight())
                                    : QSize(ui.window->property("compactLimit").toInt() - 40, 900);
        const RailWatch watch(ui, false);
        QVERIFY(watch.ready());
        QVERIFY(settleRailAt(ui, tall));
        QTRY_VERIFY(!rail->property("compact").toBool());
        if (playerInFront) {
            QVERIFY(openPlayer(ui, stub));
        } else {
            // The minimum time of the cover starts again with it, held long enough that nothing takes it away before the window has changed, however loaded the machine
            QObject *minimum =
                ui.window->findChild<QObject *>(QStringLiteral("startupMinimumTimer"));
            QVERIFY(minimum);
            minimum->setProperty("interval", 60000);
            QVERIFY(ui.window->setProperty("startupMinimumElapsed", false));
            QVERIFY(ui.window->setProperty("startupVisible", true));
        }
        QVERIFY(!rail->property("navigationShowing").toBool());
        QList<RailSample> samples{watch.sample()};
        ui.window->resize(away);
        bool flipped = false;
        bool coverUp = false;
        int quiet = 0;
        const bool settled = sampleRailUntil(watch, samples, [&](const RailSample &s) {
            const bool there = RailWatch::arrived(s, away, byHeight, !byHeight);
            if (there && !flipped) {
                flipped = true;
                coverUp = ui.window->property("startupVisible").toBool();
            }
            quiet = there ? quiet + 1 : 0;
            return quiet >= 8;
        });
        QVERIFY2(settled, "the window did not take its new size");
        QVERIFY2(playerInFront || coverUp, "the cover went before the window changed form: the "
                                           "machine is too slow for this check");
        for (const RailSample &s : samples) {
            QVERIFY2(!s.changing && !s.leaving,
                     qPrintable(QStringLiteral("the rail moved at %1 ms").arg(s.nanos / 1000000)));
            QVERIFY2(qAbs(s.lag) < 0.01 && qAbs(s.lead) < 0.1 && qAbs(s.cornerFade - 1) < 0.01
                         && qAbs(s.panelWidth - s.formWidth) < 0.1,
                     qPrintable(QStringLiteral("lag %1, lead %2, corner fade %3, panel %4 for a "
                                               "form of %5")
                                    .arg(s.lag)
                                    .arg(s.lead)
                                    .arg(s.cornerFade)
                                    .arg(s.panelWidth)
                                    .arg(s.formWidth)));
        }
        // The room the window leaves the page row is that of the new form: the compact rail for the height, none for the width
        QVERIFY(qAbs(samples.constLast().sidebarWidth - (byHeight ? compactWidth : 0.0)) < 0.1);
        QStringList modeIssues;
        if (playerInFront) {
            // Leaving the player brings the header back, and the rail with it in the form it has now, with no motion of its own
            QVERIFY(chooseShowMiniPlayer(ui));
            QList<RailSample> back;
            const bool faded = sampleRailUntil(watch, back, [&](const RailSample &) {
                return ui.window->property("headerOpacity").toReal() == 1.0;
            });
            QVERIFY2(faded, "the header did not come back");
            for (const RailSample &s : back)
                QVERIFY2(!s.changing && !s.leaving, "the rail moved when the player left");
        } else {
            // The window has changed: the cover may go now, at its usual minimum
            ui.window->findChild<QObject *>(QStringLiteral("startupMinimumTimer"))
                ->setProperty("interval", 500);
            QTRY_VERIFY(!ui.window->property("startupVisible").toBool());
            QVERIFY(!rail->property("formChanging").toBool());
        }
        QTRY_VERIFY2((modeIssues = ui.modeProblems(!byHeight)).isEmpty(),
                     qPrintable(modeIssues.join(QLatin1Char('\n'))));
    }

    void everyPageUsesTheRowOfTheTabs()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), {kMovieId});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        const QVariant noTitleRow =
            ui.item(QStringLiteral("homePage"))->property("globalToolBarStyle");
        const auto backShown = [](QQuickItem *page) {
            QQuickItem *back = Ui::itemIn(page, QStringLiteral("pageBackButton"));
            return back && back->isVisible();
        };
        // A section of the header: no title row and no way back, its actions in the row
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QQuickItem *page = ui.currentDetails();
        QCOMPARE(page->property("globalToolBarStyle"), noTitleRow);
        QVERIFY(!backShown(page));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistsToolbar"))->isVisible());
        // A page above another: the way back and the name lead the same row
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        ui.clickCenter(ui.item(QStringLiteral("mediaCard_") + evening));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistPage"));
        page = ui.currentDetails();
        QCOMPARE(page->property("globalToolBarStyle"), noTitleRow);
        QTRY_VERIFY(backShown(page));
        QQuickItem *toolbar = Ui::itemIn(page, QStringLiteral("playlistToolbar"));
        QVERIFY(toolbar);
        // The name sits in the row itself, beside the way back
        QTRY_VERIFY(std::ranges::any_of(
            ui.itemsWithText(QStringLiteral("Evening"), true), [&](QQuickItem *label) {
                return label->isVisible() && label->parentItem() == toolbar->parentItem();
            }));
        ui.clickCenter(Ui::itemIn(page, QStringLiteral("pageBackButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        // The details of an item: the way back and the actions, the hero names it
        page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QCOMPARE(page->property("globalToolBarStyle"), noTitleRow);
        QTRY_VERIFY(backShown(page));
        QTRY_VERIFY(Ui::itemIn(page, QStringLiteral("detailsToolbar"))->isVisible());
        // The Continue Watching list
        QVERIFY(QMetaObject::invokeMethod(root, "goHome"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QVERIFY(QMetaObject::invokeMethod(root, "openResumeItems"));
        QTRY_VERIFY(ui.currentDetails()->objectName() != QLatin1String("homePage"));
        page = ui.currentDetails();
        QCOMPARE(page->property("globalToolBarStyle"), noTitleRow);
        QTRY_VERIFY(backShown(page));
        // The search is a popup over the page in front: the row and the stack stay as they are
        const int depth = ui.stackDepth();
        QVERIFY(QMetaObject::invokeMethod(root, "openSearch"));
        QTRY_VERIFY(ui.searchPopupOpen());
        QCOMPARE(ui.stackDepth(), depth);
        QCOMPARE(ui.currentDetails(), page);
        QVERIFY(ui.closeSearchPopup());
    }

    void aPlaceholderHiddenWhileFadingInLeavesNothingDrawn()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        // The details load while their Loading placeholder still fades in: once hidden, it must not stay drawn over the hero
        QQuickItem *page = openDetails(ui, kMovieId);
        QVERIFY(page);
        QTRY_VERIFY(page->property("showContent").toBool());
        QQuickItem *hero = Ui::itemIn(page, QStringLiteral("detailsHero"));
        QTRY_VERIFY(hero && hero->height() > 100);
        QTest::qWait(600);
        const QImage shot = ui.window->grabWindow();
        QVERIFY(!shot.isNull());
        // The fixture's backdrop is one colour under a vertical fade: every pixel row across the middle of the hero's top is uniform, a leftover text is not
        const QRect top = hero->mapRectToScene(QRectF(0, 0, hero->width(), 48)).toRect();
        const int left = top.left() + top.width() / 4;
        const int right = top.left() + top.width() * 3 / 4;
        for (int y = std::max(0, top.top()); y < std::min(shot.height(), top.bottom()); ++y) {
            const QColor first = shot.pixelColor(left, y);
            for (int x = left; x < right; ++x) {
                const QColor pixel = shot.pixelColor(x, y);
                const int deviation = std::max({std::abs(pixel.red() - first.red()),
                                                std::abs(pixel.green() - first.green()),
                                                std::abs(pixel.blue() - first.blue())});
                QVERIFY2(deviation <= 12,
                         qPrintable(QStringLiteral("something drawn at %1,%2").arg(x).arg(y)));
            }
        }
    }

    void placeholdersFadeInAndEndFullyVisible()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        // Shown again and again, it always ends fully visible
        for (int round = 0; round < 3; ++round) {
            QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
            QQuickItem *empty = nullptr;
            QTRY_VERIFY((empty = ui.item(QStringLiteral("playlistsEmpty"))) && empty->isVisible());
            QTRY_COMPARE(empty->opacity(), 1.0);
            QVERIFY(QMetaObject::invokeMethod(root, "goHome"));
            QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        }
    }

    void headerSectionsFadeInAndBackSlides()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QObject *row = root->property("pageStack").value<QObject *>();
        QVERIFY(row);
        // Each section of the header fades in, also from another section
        for (const char *section : {"openFavorites", "openPlaylists", "openFavorites"}) {
            QVERIFY(QMetaObject::invokeMethod(root, section));
            QTRY_VERIFY(root->property("tabSwitching").toBool());
            QTRY_VERIFY(!root->property("tabSwitching").toBool());
            QCOMPARE(row->property("opacity").toDouble(), 1.0);
        }
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("favoritesPage"));
        QCOMPARE(ui.stackDepth(), 1);
        // The section in front asked again: nothing moves
        QVERIFY(QMetaObject::invokeMethod(root, "openFavorites"));
        QVERIFY(!root->property("tabSwitching").toBool());
        // A page pushed above a section still fading in shows at once, fully visible
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QVERIFY(root->property("tabSwitching").toBool());
        QVERIFY(QMetaObject::invokeMethod(root, "openItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTRY_VERIFY(!root->property("tabSwitching").toBool());
        QCOMPARE(row->property("opacity").toDouble(), 1.0);
        // A section under the page in front comes back with the same fade
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QTRY_VERIFY(!root->property("tabSwitching").toBool());
        QCOMPARE(row->property("opacity").toDouble(), 1.0);
        QTRY_COMPARE(ui.stackDepth(), 1);
        // Home is a tab like the others: the page of Playlists leaves once the stack settles
        QVERIFY(QMetaObject::invokeMethod(root, "goHome"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        // Signing out fades the next page in, and the row ends fully visible
        ui.controller.signOut();
        QTRY_VERIFY(ui.currentDetails()->objectName() != QLatin1String("homePage"));
        QTRY_VERIFY(!root->property("tabSwitching").toBool());
        QCOMPARE(row->property("opacity").toDouble(), 1.0);
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiShell>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_shell.moc"
