// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the servers page, sign-in, the user picker, sign-out and the loss of the session
#include "UiHarness.h"

namespace {
// A name as the server may spell it: an override control inside and a direction mark at the end; the pages show it by the display rule, the control as U+FFFD and the trailing mark dropped
const QString kBidiName =
    QStringLiteral("Eve") + QChar(0x202E) + QStringLiteral("live") + QChar(0x200F);
const QString kBidiShown = QStringLiteral("Eve") + QChar(0xFFFD) + QStringLiteral("live");

// The users page that the avatar of the rail opens in a session: the tile of the signed-in user, or null when the page did not come up
QQuickItem *openSessionUsersPage(Ui &ui)
{
    ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
    if (!qWaitForScaled([&ui] {
            return ui.currentDetails()
                   && ui.currentDetails()->objectName() == QLatin1String("userPickerPage");
        }))
        return nullptr;
    QQuickItem *tile = nullptr;
    const QString id = ui.controller.currentUserId();
    if (!qWaitForScaled([&] { return (tile = ui.userTile(id)) != nullptr && tile->isVisible(); })
        || !ui.pageMotionEnded())
        return nullptr;
    return tile;
}

// Chooses an entry of the menu of a tile through the button of the tile, as a user does
bool chooseFromTileMenu(Ui &ui, QQuickItem *tile, const QString &entryName)
{
    QObject *menu = ui.popup(QStringLiteral("userMenu"));
    QQuickItem *button = Ui::itemIn(tile, QStringLiteral("userMenuButton"));
    if (!menu || !button)
        return false;
    ui.clickCenter(button);
    if (!qWaitForScaled([menu] { return menu->property("opened").toBool(); }))
        return false;
    QQuickItem *entry = ui.item(entryName);
    return entry && entry->isVisible() && QMetaObject::invokeMethod(entry, "click");
}

// A dialog of the users page once it is open, null when it did not come up
QObject *openedDialog(const Ui &ui, const QString &name)
{
    QObject *dialog = ui.popup(name);
    return dialog && qWaitForScaled([dialog] { return dialog->property("opened").toBool(); })
               ? dialog
               : nullptr;
}

// The sign-in page of a saved account that the server calls `name` (the second user of the table): it signed in, was set to ask for its password and was chosen on the picker; false when a step did not come up
bool openSignInOfSavedAccount(Ui &ui, const QString &name)
{
    ui.serveUsers(name);
    ui.controller.connectTo(address(ui.server));
    if (!ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage"))
        || !ui.signInAs(name) || !qWaitForScaled([&ui] { return ui.savedUsers().size() == 1; }))
        return false;
    ui.controller.switchUser();
    if (!ui.reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage")))
        return false;
    ui.controller.setUserAskPassword(kBobId, true);
    QQuickItem *tile = nullptr;
    if (!qWaitForScaled([&] {
            tile = ui.userTile(kBobId);
            const QQuickItem *lock = tile ? Ui::itemIn(tile, QStringLiteral("userLock")) : nullptr;
            return lock && lock->isVisible();
        }))
        return false;
    ui.clickCenter(tile);
    return ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage"));
}
} // namespace

class TestUiSignIn : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void theSignInFieldsKeepTheirFocus()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        QTest::qWait(300);
        QVERIFY(ui.window->activeFocusItem());
        QVERIFY2(ui.window->activeFocusItem()->inherits("QQuickTextInput"),
                 qPrintable(Ui::describe(ui.window->activeFocusItem())));
        QVERIFY(buildState(ui, QStringLiteral("login")));
        QTest::qWait(300);
        QVERIFY(ui.window->activeFocusItem());
        QVERIFY2(ui.window->activeFocusItem()->inherits("QQuickTextInput"),
                 qPrintable(Ui::describe(ui.window->activeFocusItem())));
    }

    // "/" is text in the server address (a server can sit under a path) and in the field the login page focuses, never the Search shortcut
    void slashIsTextInTheSignInFields()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        for (const QString &state : {QStringLiteral("servers"), QStringLiteral("login")}) {
            QVERIFY(buildState(ui, state));
            // The page that comes to the front gives the keyboard to one of its fields once it has settled (the password field when the user name is known), as in theSignInFieldsKeepTheirFocus
            QTest::qWait(300);
            const QQuickItem *page = ui.item(state + QStringLiteral("Page"));
            QVERIFY(page);
            QQuickItem *field = ui.window->activeFocusItem();
            QVERIFY(field && field->inherits("QQuickTextInput") && page->isAncestorOf(field));
            const QString before = field->property("text").toString();
            QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
            QTRY_COMPARE(field->property("text").toString(), before + QStringLiteral("/"));
            QVERIFY2(field->hasActiveFocus(),
                     qPrintable(state + QStringLiteral(": ")
                                + Ui::describe(ui.window->activeFocusItem())));
            QVERIFY(!ui.searchPopupOpen());
        }
    }

    // The labels of the sign-in fields hang at the left of the column in a wide window, and stand above their fields where there is no room for them there: never a placeholder, which goes once the user types
    void theSignInLabelsStandAboveTheFieldsInANarrowWindow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("login")));
        QQuickItem *field = nullptr;
        QTRY_VERIFY((field = ui.item(QStringLiteral("usernameField"))) != nullptr);
        QQuickItem *above = ui.item(QStringLiteral("usernameAboveLabel"));
        QVERIFY(above);
        QTRY_VERIFY(!above->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("Username:")));
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_VERIFY(above->isVisible());
        QVERIFY(ui.item(QStringLiteral("passwordAboveLabel"))->isVisible());
        QTRY_VERIFY(sceneRect(above).bottom() <= sceneRect(field).top());
        QVERIFY(field->property("placeholderText").toString().isEmpty());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
    }

    void serverFormAndMainHeaderWorkAtCompactAndWideWidths()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        auto *page = ui.item(QStringLiteral("serversPage"));
        QVERIFY(page);
        QVERIFY(ui.item(QStringLiteral("serverHostField")));
        const QQuickItem *port = ui.item(QStringLiteral("serverPortField"));
        QVERIFY(port);
        QVERIFY(port->property("text").toString().isEmpty());
        QVERIFY(!port->property("placeholderText").toString().isEmpty());
        QVERIFY(!ui.item(QStringLiteral("serverProtocolSelector")));
        QVERIFY(ui.item(QStringLiteral("testNewServerButton")));
        QVERIFY(ui.item(QStringLiteral("connectNewServerButton")));
        for (int width : {440, 1000, 1600}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTRY_COMPARE(page->property("splitLayout").toBool(), width >= 720);
            QTRY_VERIFY2(ui.layoutProblems().isEmpty(),
                         qPrintable(ui.layoutProblems().join(QLatin1Char('\n'))));
        }
    }

    void theServerFormBuildsAnAddress()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        auto *page = ui.item(QStringLiteral("serversPage"));
        QObject *host = ui.item(QStringLiteral("serverHostField"));
        QObject *port = ui.item(QStringLiteral("serverPortField"));
        QVERIFY(page && host && port);
        const auto address = [&](const QString &hostText, const QString &portText) {
            host->setProperty("text", hostText);
            port->setProperty("text", portText);
            return page->property("formAddress").toString();
        };
        QCOMPARE(address(QString(), QString()), QString());
        QCOMPARE(address(QStringLiteral("jellyfin.example.org"), QString()),
                 QStringLiteral("jellyfin.example.org"));
        QCOMPARE(address(QStringLiteral(" 192.168.1.5 "), QStringLiteral(" 8096 ")),
                 QStringLiteral("192.168.1.5:8096"));
        QCOMPARE(address(QStringLiteral("::1"), QStringLiteral("8096")),
                 QStringLiteral("[::1]:8096"));
        QCOMPARE(address(QStringLiteral("[::1]"), QStringLiteral("8920")),
                 QStringLiteral("[::1]:8920"));
        QCOMPARE(address(QStringLiteral("[::1]"), QString()), QStringLiteral("[::1]"));
        // One colon is a host with its port, not an IPv6 host
        QCOMPARE(address(QStringLiteral("jf.lan:8096"), QString()), QStringLiteral("jf.lan:8096"));
        QQuickItem *problem = ui.item(QStringLiteral("serverAddressProblem"));
        QVERIFY(problem);
        QVERIFY(!problem->isVisible());
        // A port that is not a number in 1..65535 leaves no address, and so no enabled Connect or Test, and the box says why
        for (const QString &bad : {QStringLiteral("0"), QStringLiteral("65536"),
                                   QStringLiteral("80a"), QStringLiteral("-1")}) {
            QCOMPARE(address(QStringLiteral("jellyfin.example.org"), bad), QString());
            QVERIFY(!ui.item(QStringLiteral("connectNewServerButton"))->isEnabled());
            QVERIFY(!ui.item(QStringLiteral("testNewServerButton"))->isEnabled());
            QTRY_VERIFY(problem->isVisible());
            QVERIFY(problem->property("text").toString().contains(QStringLiteral("port")));
        }
        // A server under a base path behind a reverse proxy: the port goes between the host and the path, trailing slashes go
        QCOMPARE(address(QStringLiteral("example.org/jellyfin"), QString()),
                 QStringLiteral("example.org/jellyfin"));
        QCOMPARE(address(QStringLiteral("example.org/jellyfin/"), QStringLiteral("8443")),
                 QStringLiteral("example.org:8443/jellyfin"));
        QCOMPARE(address(QStringLiteral("example.org/"), QString()), QStringLiteral("example.org"));
        QCOMPARE(address(QStringLiteral("fe80::1/media/jf"), QString()),
                 QStringLiteral("[fe80::1]/media/jf"));
        QCOMPARE(address(QStringLiteral("example.org/my%20jellyfin"), QString()),
                 QStringLiteral("example.org/my%20jellyfin"));
        // A pasted URL keeps its scheme, lower-cased, and so names that endpoint only
        QCOMPARE(address(QStringLiteral("HTTPS://example.org/jellyfin"), QString()),
                 QStringLiteral("https://example.org/jellyfin"));
        QCOMPARE(address(QStringLiteral("http://jf.lan"), QStringLiteral("8096")),
                 QStringLiteral("http://jf.lan:8096"));
        QCOMPARE(address(QStringLiteral("https://example.org:8920/jellyfin"), QString()),
                 QStringLiteral("https://example.org:8920/jellyfin"));
        QVERIFY(ui.item(QStringLiteral("connectNewServerButton"))->isEnabled());
        QTRY_VERIFY(!problem->isVisible());
        // Addresses that are not addresses
        for (const QString &bad :
             {QStringLiteral("ftp://example.org"), QStringLiteral("https:///jellyfin"),
              QStringLiteral("/jellyfin"), QStringLiteral("user@example.org"),
              QStringLiteral("user@example.org/jellyfin"), QStringLiteral("exa mple.org"),
              QStringLiteral("example.org/jelly fin"), QStringLiteral("example.org/jellyfin?x=1"),
              QStringLiteral("example.org/#/home"), QStringLiteral("example.org\\jellyfin"),
              QStringLiteral("example.org/../jellyfin"), QStringLiteral("example.org/jellyfin/."),
              QStringLiteral("example.org/a://b"), QStringLiteral("example.org/%2e%2E/x"),
              QStringLiteral("example.org/a%2f..%2fb")}) {
            QCOMPARE(address(bad, QString()), QString());
            QVERIFY(!ui.item(QStringLiteral("connectNewServerButton"))->isEnabled());
            QTRY_VERIFY(problem->isVisible());
            QVERIFY(problem->property("text").toString().contains(QStringLiteral("example.org")));
        }
        // A scheme or a port on its way is not a mistake yet, though it is no address either
        for (const QString &typing :
             {QStringLiteral("https:"), QStringLiteral("HTTP:/"), QStringLiteral("https://"),
              QStringLiteral("jf.lan:"), QStringLiteral("[::1]:")}) {
            QCOMPARE(address(typing, QString()), QString());
            QTRY_VERIFY(!problem->isVisible());
        }
        // An IPv6 host that ends in two colons is a host, not one waiting for its port
        QCOMPARE(address(QStringLiteral("fd00::"), QStringLiteral("8096")),
                 QStringLiteral("[fd00::]:8096"));
        // A port in the address and in the port field too: the box says to keep one
        for (const QString &twice : {QStringLiteral("https://jf.example:8920/jellyfin"),
                                     QStringLiteral("jf.lan:8096"), QStringLiteral("[::1]:8096")}) {
            QCOMPARE(address(twice, QStringLiteral("8920")), QString());
            QTRY_VERIFY(problem->isVisible());
            QVERIFY(problem->property("text").toString().contains(QStringLiteral("not in both")));
        }
        QCOMPARE(address(QStringLiteral("[::1]"), QStringLiteral("8920")),
                 QStringLiteral("[::1]:8920"));
        QCOMPARE(address(QStringLiteral("example.org"), QStringLiteral("8096")),
                 QStringLiteral("example.org:8096"));
        QVERIFY(ui.item(QStringLiteral("connectNewServerButton"))->isEnabled());
        QTRY_VERIFY(!problem->isVisible());
        // An empty form is no mistake
        QCOMPARE(address(QString(), QString()), QString());
        QVERIFY(!problem->isVisible());
    }

    void savedServersAreOneCardEachInTheirOwnColumn()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(saveServerAndShowServers(ui));
        auto *page = ui.item(QStringLiteral("serversPage"));
        for (int width : {1000, 440}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QTRY_COMPARE(page->property("splitLayout").toBool(), width >= 720);
            const bool split = page->property("splitLayout").toBool();
            QQuickItem *column = ui.item(QStringLiteral("savedServersColumn"));
            QQuickItem *add = ui.item(QStringLiteral("addServerCard"));
            QQuickItem *separator = ui.item(QStringLiteral("serversColumnSeparator"));
            QVERIFY(column && add && separator);
            QVERIFY(!ui.item(QStringLiteral("savedServerCard")));
            const QList<QQuickItem *> entries =
                Ui::allItemsNamed(column, QStringLiteral("savedServerEntry"));
            QCOMPARE(entries.size(), ui.controller.servers().size());
            for (QQuickItem *entry : entries)
                QCOMPARE(entry->parentItem(), column);
            QTRY_VERIFY(separator->isVisible());
            if (split) {
                QTRY_VERIFY(separator->height() > separator->width());
                const QRectF a = add->mapRectToScene(add->boundingRect());
                const QRectF c = column->mapRectToScene(column->boundingRect());
                const QRectF s = separator->mapRectToScene(separator->boundingRect());
                QVERIFY(a.right() <= s.left() && s.right() <= c.left());
                // The line between the columns runs down to the bottom of the page
                const qreal bottom = page->mapRectToScene(page->boundingRect()).bottom()
                                     - page->property("bottomPadding").toReal();
                QTRY_VERIFY2(separator->mapRectToScene(separator->boundingRect()).bottom()
                                 >= bottom - 1,
                             qPrintable(QStringLiteral("%1 < %2").arg(s.bottom()).arg(bottom)));
            } else {
                QTRY_VERIFY(separator->width() > separator->height());
                const QRectF a = add->mapRectToScene(add->boundingRect());
                const QRectF c = column->mapRectToScene(column->boundingRect());
                const QRectF s = separator->mapRectToScene(separator->boundingRect());
                QVERIFY(a.bottom() <= s.top() && s.bottom() <= c.top());
            }
            QTRY_VERIFY2(ui.layoutProblems().isEmpty(),
                         qPrintable(ui.layoutProblems().join(QLatin1Char('\n'))));
        }
    }

    void connectingASavedServerWithASessionEndsOnHome()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.controller.cancel();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        QQuickItem *connect = nullptr;
        QTRY_VERIFY((connect = buttonLabelled(ui.item(QStringLiteral("savedServerEntry")),
                                              QStringLiteral("Connect")))
                    != nullptr);
        // Every frame from the click on: Home never shows through a cover that is still wanted, so the loading screen is the one thing between the Servers page and a ready Home
        QQuickItem *cover = ui.item(QStringLiteral("startupCover"));
        QVERIFY(cover);
        QStringList seen;
        const auto watch = QObject::connect(ui.window, &QQuickWindow::frameSwapped, ui.window, [&] {
            const bool wanted = ui.window->property("startupVisible").toBool();
            const bool home = ui.item(QStringLiteral("homePage")) != nullptr;
            if (wanted && home && cover->opacity() < 0.999)
                seen.append(QStringLiteral("Home under a cover at %1").arg(cover->opacity()));
        });
        const auto unwatch = qScopeGuard([&] { QObject::disconnect(watch); });
        ui.clickCenter(connect);
        QVERIFY(ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(!ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(!cover->isVisible());
        QVERIFY(ui.controller.librariesLoaded());
        QVERIFY2(seen.isEmpty(), qPrintable(seen.join(QLatin1String(", "))));
    }

    // Needs the scheme-less attempts of the core: HTTPS first, then HTTP on the given port
    void connectingFromTheFormShowsTheStartupCover()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        QObject *host = ui.item(QStringLiteral("serverHostField"));
        QObject *port = ui.item(QStringLiteral("serverPortField"));
        host->setProperty("text", QStringLiteral("127.0.0.1"));
        port->setProperty("text", QString::number(ui.server.url().port()));
        QQuickItem *connect = ui.item(QStringLiteral("connectNewServerButton"));
        QTRY_VERIFY(connect->isEnabled());
        ui.clickCenter(connect);
        QVERIFY(ui.window->property("startupVisible").toBool());
        // It is there at once, whole: nothing of the page behind shows through
        QVERIFY(ui.item(QStringLiteral("startupCover"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("startupCover"))->opacity(), 1.0);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QTRY_VERIFY(!ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
    }

    // Needs the scheme-less attempts of the core: the tests of the form reach the server through them
    void testingFromTheFormShowsTheAddressThatAnswered()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        ui.item(QStringLiteral("serverHostField"))
            ->setProperty("text", QStringLiteral("127.0.0.1"));
        ui.item(QStringLiteral("serverPortField"))
            ->setProperty("text", QString::number(ui.server.url().port()));
        QQuickItem *test = ui.item(QStringLiteral("testNewServerButton"));
        QTRY_VERIFY(test->isEnabled());
        ui.clickCenter(test);
        // A passive notification names the address that answered, once
        const QString answered = QStringLiteral("127.0.0.1:%1").arg(ui.server.url().port());
        QQuickItem *note = nullptr;
        QTRY_VERIFY([&] {
            const QList<QQuickItem *> found =
                ui.itemsWithText(QStringLiteral("Jellyfin server reachable"), false);
            note = found.isEmpty() ? nullptr : found.constFirst();
            return note && note->isVisible();
        }());
        QVERIFY(note->property("text").toString().contains(answered));
        QCOMPARE(note->property("text").toString().count(answered), 1);
    }

    // Opening the page tests nothing: a saved server is tested by its Test button, and a passive notification names it with the result
    void aSavedServerIsTestedOnlyOnRequest()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(saveServerAndShowServers(ui));
        QTest::qWait(300);
        QVERIFY(ui.controller.serverReachability().isEmpty());
        QQuickItem *entry = ui.item(QStringLiteral("savedServerEntry"));
        QVERIFY(entry);
        QQuickItem *test = Ui::itemIn(entry, QStringLiteral("testSavedServerButton"));
        QQuickItem *connect = Ui::itemIn(entry, QStringLiteral("connectSavedServerButton"));
        QVERIFY(test && connect);
        QTRY_VERIFY(connect->width() > 0);
        // Connect neither moves, resizes nor changes its state while a test runs, frame by frame
        const QRectF connectRect = sceneRect(connect);
        bool connectEnabled = connect->isEnabled();
        QStringList changes;
        const auto watch = QObject::connect(ui.window, &QQuickWindow::frameSwapped, ui.window, [&] {
            if (sceneRect(connect) != connectRect)
                changes.append(QStringLiteral("rect"));
            if (connect->isEnabled() != connectEnabled)
                changes.append(QStringLiteral("enabled"));
        });
        const auto unwatch = qScopeGuard([&] { QObject::disconnect(watch); });
        ui.clickCenter(test);
        const QString url =
            ui.controller.servers().constFirst().toMap().value(QStringLiteral("url")).toString();
        QTRY_VERIFY(ui.showsText(url + QStringLiteral(": Jellyfin server reachable")));
        QVERIFY2(changes.isEmpty(), qPrintable(changes.join(QLatin1String(", "))));
        QVERIFY(connect->isEnabled());
        // A test that finds no server turns Connect off once it has ended, and only then: while it runs (the server holds its answer) the spinner turns inside Test, which keeps its size, and Connect stays as it was
        QQuickItem *failure = Ui::itemIn(entry, QStringLiteral("savedServerTestFailure"));
        QQuickItem *busy = Ui::itemIn(entry, QStringLiteral("testSavedServerButtonBusy"));
        QVERIFY(failure && busy && !failure->isVisible() && !busy->isVisible());
        const QRectF testRect = sceneRect(test);
        changes.clear();
        ui.server.holdPublicInfo = true;
        ui.clickCenter(test);
        QTRY_VERIFY(busy->isVisible());
        QVERIFY(sceneRect(busy).intersects(testRect));
        QTest::qWait(300);
        QCOMPARE(sceneRect(test), testRect);
        QVERIFY(connect->isEnabled());
        QVERIFY2(changes.isEmpty(), qPrintable(changes.join(QLatin1String(", "))));
        // The client gives up on the silent server: Connect turns off, and the card says why for as long as it is
        QTRY_VERIFY_WITH_TIMEOUT(!connect->isEnabled(), scaled(15000));
        QVERIFY(!busy->isVisible());
        QCOMPARE(sceneRect(test), testRect);
        QTRY_VERIFY(failure->isVisible());
        QVERIFY(!failure->property("text").toString().isEmpty());
        QCOMPARE(
            QQmlProperty(connect, QStringLiteral("Accessible.description"), qmlContext(connect))
                .read()
                .toString(),
            failure->property("text").toString());
        QVERIFY2(!changes.contains(QStringLiteral("rect")),
                 qPrintable(changes.join(QLatin1String(", "))));
    }

    void anUnreachableServerEndsOnTheServersPageWithTheErrorAndNoCover()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        const quint16 closed = closedPort();
        QVERIFY(closed != 0);
        ui.item(QStringLiteral("serverHostField"))
            ->setProperty("text", QStringLiteral("127.0.0.1"));
        ui.item(QStringLiteral("serverPortField"))->setProperty("text", QString::number(closed));
        QQuickItem *connect = ui.item(QStringLiteral("connectNewServerButton"));
        QTRY_VERIFY(connect->isEnabled());
        ui.clickCenter(connect);
        QVERIFY(ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(!ui.controller.errorText().isEmpty());
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(!ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
        QVERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        QVERIFY(!ui.controller.errorText().isEmpty());
    }

    // The question before credentials go over plain HTTP to another host is a modal dialog: Esc and Cancel refuse it, Continue Anyway goes on to the sign-in
    void plainHttpToAnotherHostAsksInAModalDialog()
    {
        const QHostAddress lan = otherHostAddress();
        if (lan.isNull())
            QSKIP("no non-loopback IPv4 address on this machine");
        FakeJellyfin lanServer;
        QVERIFY(lanServer.listen(QHostAddress::AnyIPv4));
        const QString url =
            QStringLiteral("http://%1:%2/jellyfin").arg(lan.toString()).arg(lanServer.url().port());
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        // The sign-in page replaces the Servers page that owns the dialog
        const QPointer<QObject> dialog = ui.popup(QStringLiteral("insecureDialog"));
        QVERIFY(dialog);
        QVERIFY(!dialog->property("visible").toBool());
        const QString warning = QStringLiteral("%1 does not use HTTPS: your username, password, "
                                               "and session would travel unencrypted")
                                    .arg(url);

        ui.controller.connectTo(url);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ConfirmInsecure);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(dialog->property("modal").toBool());
        QCOMPARE(dialog->property("title").toString(),
                 QStringLiteral("Connect Without Encryption"));
        QTRY_VERIFY(ui.showsText(warning));
        int found = 0;
        QVERIFY(ui.notPlainText(warning, &found).isEmpty());
        QVERIFY(found > 0);
        // Esc refuses: nothing was sent and the connection is gone
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(lanServer.successfulLogins, 0);

        ui.controller.connectTo(url);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ConfirmInsecure);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(clickInDialog(ui, QStringLiteral("insecureDialog"), QStringLiteral("Cancel")));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(!dialog->property("visible").toBool());

        ui.controller.connectTo(url);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ConfirmInsecure);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(
            clickInDialog(ui, QStringLiteral("insecureDialog"), QStringLiteral("Continue Anyway")));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
    }

    // Return and the keypad's Enter press the dialog button that has the keyboard, not another one: Cancel refuses, Continue Anyway goes on
    void returnPressesTheFocusedButtonOfADialog()
    {
        const QHostAddress lan = otherHostAddress();
        if (lan.isNull())
            QSKIP("no non-loopback IPv4 address on this machine");
        FakeJellyfin lanServer;
        QVERIFY(lanServer.listen(QHostAddress::AnyIPv4));
        const QString url =
            QStringLiteral("http://%1:%2/jellyfin").arg(lan.toString()).arg(lanServer.url().port());
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        QObject *dialog = ui.popup(QStringLiteral("insecureDialog"));
        QVERIFY(dialog);
        const auto focusButton = [&ui, dialog](const QString &text) {
            const auto *content = dialog->property("contentItem").value<QQuickItem *>();
            for (QQuickItem *candidate : allItems(content ? content->parentItem() : nullptr)) {
                if (candidate->property("text").toString() == text && candidate->isVisible()
                    && candidate->isEnabled()) {
                    candidate->forceActiveFocus();
                    return candidate->hasActiveFocus();
                }
            }
            return false;
        };

        ui.controller.connectTo(url);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(focusButton(QStringLiteral("Cancel")));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(lanServer.successfulLogins, 0);

        ui.controller.connectTo(url);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(focusButton(QStringLiteral("Continue Anyway")));
        QTest::keyClick(ui.window, Qt::Key_Enter, Qt::KeypadModifier);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
    }

    // An address typed without a scheme whose HTTPS attempt failed reaches the HTTP endpoint: the dialog names that address, as plain text, and opens with the connect cover already gone
    void theFallbackToPlainHttpNamesTheAddressInTheDialog()
    {
        const QHostAddress lan = otherHostAddress();
        if (lan.isNull())
            QSKIP("no non-loopback IPv4 address on this machine");
        FakeJellyfin lanServer;
        QVERIFY(lanServer.listen(QHostAddress::AnyIPv4));
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        const QPointer<QObject> dialog = ui.popup(QStringLiteral("insecureDialog"));
        QVERIFY(dialog);
        const QString warning =
            QStringLiteral("The server answered at http://%1:%2, which does not use HTTPS: your "
                           "username, password, and session would travel unencrypted")
                .arg(lan.toString())
                .arg(lanServer.url().port());
        ui.item(QStringLiteral("serverHostField"))->setProperty("text", lan.toString());
        ui.item(QStringLiteral("serverPortField"))
            ->setProperty("text", QString::number(lanServer.url().port()));
        QQuickItem *connect = ui.item(QStringLiteral("connectNewServerButton"));
        QTRY_VERIFY(connect->isEnabled());
        ui.clickCenter(connect);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ConfirmInsecure);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(!ui.window->property("startupVisible").toBool());
        QVERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
        QCOMPARE(lanServer.tlsAttempts, 1);
        QTRY_VERIFY(ui.showsText(warning));
        int found = 0;
        QVERIFY(ui.notPlainText(warning, &found).isEmpty());
        QVERIFY(found > 0);
        QVERIFY(clickInDialog(ui, QStringLiteral("insecureDialog"), QStringLiteral("Cancel")));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
    }

    // A server under a base path, typed with its port in the port field, reaches the sign-in and keeps the path in its address
    void theFormConnectsToAServerUnderABasePath()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        ui.item(QStringLiteral("serverHostField"))
            ->setProperty("text", QStringLiteral("127.0.0.1/jellyfin/"));
        ui.item(QStringLiteral("serverPortField"))
            ->setProperty("text", QString::number(ui.server.url().port()));
        QQuickItem *connect = ui.item(QStringLiteral("connectNewServerButton"));
        QTRY_VERIFY(connect->isEnabled());
        ui.clickCenter(connect);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QCOMPARE(QUrl(ui.controller.serverUrl()), ui.server.url(QStringLiteral("/jellyfin")));
    }

    void theConnectCoverCancelsASilentServer()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        // A host that takes the connection and never answers keeps the attempts going
        QTcpServer silent;
        QVERIFY(silent.listen(QHostAddress::LocalHost));
        ui.item(QStringLiteral("serverHostField"))
            ->setProperty("text", QStringLiteral("127.0.0.1"));
        ui.item(QStringLiteral("serverPortField"))
            ->setProperty("text", QString::number(silent.serverPort()));
        QQuickItem *connect = ui.item(QStringLiteral("connectNewServerButton"));
        QTRY_VERIFY(connect->isEnabled());
        ui.clickCenter(connect);
        QQuickItem *cancel = ui.item(QStringLiteral("startupCoverCancel"));
        QVERIFY(cancel);
        QTRY_VERIFY(ui.item(QStringLiteral("startupCover"))->isVisible() && cancel->isVisible());
        // The click waits for the end of the fade: before it the column may not have placed the button yet
        QTRY_COMPARE(ui.item(QStringLiteral("startupCover"))->opacity(), 1.0);
        QTRY_VERIFY(cancel->width() > 0 && ui.insideWindow(cancel));
        QCOMPARE(ui.controller.state(), ConnectionController::Connecting);
        // The cover gives way to the page after 8 s by design, which a loaded runner can spend before this point: the deadline starts again, so the click lands on the cover
        QVERIFY(QMetaObject::invokeMethod(ui.window, "showConnectCover"));
        QTRY_COMPARE(ui.item(QStringLiteral("startupCover"))->opacity(), 1.0);
        // The column of the cover centres its items again once Cancel is placed: the click waits until the button holds still
        QPointF before(-1, -1);
        QVERIFY(qWaitForScaled(
            [&] {
                const QPointF now = cancel->mapToScene(QPointF(0, 0));
                const bool still = now == before;
                before = now;
                QTest::qWait(60);
                return still;
            },
            3000));
        ui.clickCenter(cancel);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(!ui.window->property("startupVisible").toBool());
        QTRY_VERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
        QVERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        // The cover of the app's start has no Cancel
        QVERIFY(!ui.window->property("connectCover").toBool());
    }

    void anInvalidAddressNeverShowsTheCover()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        // The cover of the start has faded out before the test begins
        QTRY_VERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
        auto *page = ui.item(QStringLiteral("serversPage"));
        // The form refuses it: Connect stays disabled
        ui.item(QStringLiteral("serverHostField"))->setProperty("text", QStringLiteral("exa mple"));
        QVERIFY(!ui.item(QStringLiteral("connectNewServerButton"))->isEnabled());
        // And an address that gets past the page is refused by the core without a connection
        QVERIFY(QMetaObject::invokeMethod(page, "connectAddress",
                                          Q_ARG(QVariant, QStringLiteral("exa mple")),
                                          Q_ARG(QVariant, true)));
        QVERIFY(ui.controller.state() != ConnectionController::Connecting);
        QVERIFY(!ui.window->property("startupVisible").toBool());
        QTest::qWait(100);
        QVERIFY(!ui.window->property("startupVisible").toBool());
        QVERIFY(!ui.item(QStringLiteral("startupCover"))->isVisible());
    }

    void theHeaderDisablesWhatNeedsASession()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("servers")));
        // Sections that need a session are there but dead; there is nothing to choose from, so the rail and the bar are hidden and the pages start at the top
        QVERIFY(!ui.shellAction(QStringLiteral("homeTabAction"))->property("enabled").toBool());
        QVERIFY(!ui.railShows());
        QVERIFY(!ui.headerShows());
        QCOMPARE(ui.headerHeight(), 0.0);
        QVERIFY(!ui.item(QStringLiteral("queueButton"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("navigationButton"))->isVisible());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        for (const char *name : {"downloadsTabAction", "favoritesTabAction", "playlistsTabAction",
                                 "moviesTabAction", "tvShowsTabAction"})
            QVERIFY2(!ui.shellAction(QLatin1String(name))->property("enabled").toBool(), name);
        // Settings and About work without one
        QVERIFY(ui.shellAction(QStringLiteral("settingsAction"))->property("enabled").toBool());
        QVERIFY(ui.shellAction(QStringLiteral("aboutAction"))->property("enabled").toBool());
        // The server and session commands have nothing to act on yet
        QVERIFY(
            !ui.shellAction(QStringLiteral("adminDashboardAction"))->property("visible").toBool());
        QVERIFY(!ui.shellAction(QStringLiteral("refreshAction"))->property("visible").toBool());
        QVERIFY(
            !ui.shellAction(QStringLiteral("remoteSessionsAction"))->property("visible").toBool());

        QVERIFY(buildState(ui, QStringLiteral("login")));
        // The bar stays hidden on the sign-in page, and the session commands still have nothing to act on
        QVERIFY(!ui.headerShows());
        QVERIFY(
            !ui.shellAction(QStringLiteral("remoteSessionsAction"))->property("visible").toBool());
    }

    // The avatar at the foot of the rail opens the user picker as a mode of the shell: the page is the only one of the stack, with no rail and no way back, and the lone corner menu stands in; the session and the server stay until another user is chosen
    void theAvatarOpensThePickerAloneAndTheSignedInUserGoesBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(!ui.store.tokens.isEmpty());
        const int logins = ui.server.successfulLogins;
        QVERIFY(ui.railShows());
        QVERIFY(ui.window->property("signedIn").toBool());
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_COMPARE(ui.stackDepth(), 1);
        QVERIFY(!ui.window->property("signedIn").toBool());
        // No rail, no entry of the rail and nothing to open a drawer with: the menu button alone is in the corner
        QTRY_VERIFY(!ui.railShows());
        QTRY_VERIFY(!ui.item(QStringLiteral("sidebarUserButton"))->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("mainMenuButton"))->parentItem(),
                 ui.item(QStringLiteral("cornerMenuSlot")));
        QVERIFY(ui.item(QStringLiteral("cornerMenuSlot"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("navigationButton"))->isVisible());
        QVERIFY(!ui.store.tokens.isEmpty());
        QCOMPARE(ui.controller.servers().size(), 1);
        QCOMPARE(ui.savedUsers().size(), 1);
        QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
        QVERIFY(grid);
        // The saved user, marked as the one signed in, and the server with Switch Server
        QTRY_COMPARE(grid->property("count").toInt(), 1);
        QQuickItem *tile = ui.firstUserTile();
        QVERIFY(tile);
        QCOMPARE(tile->property("caption").toString(), QStringLiteral("Signed in"));
        QQuickItem *server = ui.item(QStringLiteral("userPickerServer"));
        QVERIFY(server && server->isVisible());
        QCOMPARE(server->property("text").toString(), ui.controller.serverUrl());
        QCOMPARE(server->property("textFormat").toInt(), int(Qt::PlainText));
        QVERIFY(ui.item(QStringLiteral("userSwitchServerButton"))->isVisible());
        // Opened with the pointer, no tile is lit: the current one shows its ring once a key is pressed, and the style's fill never shows
        QTRY_VERIFY(grid->hasActiveFocus());
        QVERIFY(tile->property("highlighted").toBool());
        QVERIFY(!tile->property("ring").toBool());
        QQuickItem *background = Ui::itemIn(tile, QStringLiteral("userTileBackground"));
        QVERIFY(background);
        QCOMPARE(QQmlProperty(background, QStringLiteral("border.width")).read().toInt(), 0);
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(tile->property("ring").toBool());
        QCOMPARE(QQmlProperty(background, QStringLiteral("border.width")).read().toInt(), 2);
        // Nothing leads back but a user: Esc, Alt+Left and the back button of the mouse leave the picker where it is
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier,
                          QPoint(ui.window->width() / 2, 4));
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QVERIFY(ui.item(QStringLiteral("homePage")) == nullptr);
        // Choosing the signed-in user goes back to Home without signing in again, and Home fades in as after a sign-in
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        PropertyRecorder opacity(stack, "opacity");
        PropertyRecorder switching(ui.window, "tabSwitching");
        ui.clickCenter(tile);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) == nullptr);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(switching.values.contains(1.0));
        QVERIFY(!opacity.values.isEmpty());
        QCOMPARE(opacity.values.first(), 0.0);
        QTRY_COMPARE(stack->property("opacity").toReal(), 1.0);
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QCOMPARE(ui.server.successfulLogins, logins);
        QCOMPARE(ui.stackDepth(), 1);
        // The session's pages are back: the rail with its entries
        QVERIFY(ui.window->property("signedIn").toBool());
        QTRY_VERIFY(ui.railShows());
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        QVERIFY(ui.item(QStringLiteral("sidebarUserButton"))->isVisible());
    }

    void theSessionPickerStopsPlayback_data()
    {
        QTest::addColumn<QString>("mode");
        QTest::newRow("mini player") << QStringLiteral("mini");
        QTest::newRow("picture in picture") << QStringLiteral("pip");
        QTest::newRow("mini player in a Compact window") << QStringLiteral("compact");
    }

    // The picker takes the whole window and nothing plays behind it: the mini player and the picture in picture window close, and Home of the session that goes on is not asked for its rows again while it is out of sight
    void theSessionPickerStopsPlayback()
    {
        QFETCH(QString, mode);
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.controller.homeRows()->rowCount() > 0);
        QPointer<QQuickWindow> pip;
        if (mode == QLatin1String("pip")) {
            pip = openPictureInPicture(ui, stub);
            QVERIFY(pip);
        } else {
            QVERIFY(openMiniPlayer(ui, stub));
        }
        QVERIFY(stub.active);
        const auto resumeReads = [&ui] {
            return ui.server.listingRoutes.value(QStringLiteral("Resume")).size();
        };
        const qsizetype resumeBefore = resumeReads();
        if (mode == QLatin1String("compact")) {
            QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
            QTRY_VERIFY(ui.window->property("compactHeader").toBool());
            QVERIFY(ui.openNavigationDrawer());
            ui.clickCenter(ui.item(QStringLiteral("drawerUser")));
            QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
            QTRY_VERIFY(!drawer->property("visible").toBool());
        } else {
            ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        }
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("stop")));
        QTRY_COMPARE(ui.window->property("playbackMode").toString(), QStringLiteral("none"));
        QTRY_VERIFY(!shownMiniPlayer(ui));
        QTRY_VERIFY(ui.item(QStringLiteral("videoRenderer")) == nullptr);
        QTRY_VERIFY(pictureInPictureWindow(ui) == nullptr);
        if (mode == QLatin1String("pip"))
            QTRY_VERIFY(pip.isNull());
        QVERIFY(!stub.active);
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        if (mode == QLatin1String("compact")) {
            // The drawer has no button to open it again, and the keyboard is on the page
            QTRY_VERIFY(!ui.item(QStringLiteral("navigationButton"))->isVisible());
            QTRY_VERIFY(ui.window->activeFocusItem() != nullptr
                        && (ui.window->activeFocusItem() == ui.currentDetails()
                            || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
        }
        QTest::qWait(300);
        QCOMPARE(resumeReads(), resumeBefore);
    }

    // With the picker of the session in front nothing of the session answers: not Search, not the shortcuts of the sections, not Home of a remote control, not the Play commands that another device sends. Back in Home, the same ones work
    void theSessionPickerIgnoresShortcutsAndRemoteCommands()
    {
        PlayerStub stub;
        RemoteStub remote;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(attach(ui, "remoteInput", &remote));
        QVERIFY(attach(ui, "player", &stub));
        Kinefin::RemoteCommands *commands = ui.controller.remoteCommands();
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY(!ui.tabSwitching());
        const auto picker = [&ui] {
            return ui.stackDepth() == 1 && ui.currentDetails()
                   && ui.currentDetails()->objectName() == QStringLiteral("userPickerPage");
        };
        const auto pending = [&ui] {
            const QVariant value = ui.window->property("remotePending");
            return value.canConvert<QJSValue>()
                       ? value.value<QJSValue>().property(QStringLiteral("length")).toInt()
                       : int(value.toList().size());
        };
        QTest::keyClick(ui.window, Qt::Key_F, Qt::ControlModifier);
        QTest::keyClick(ui.window, Qt::Key_Tab, Qt::ControlModifier);
        QTest::keyClick(ui.window, Qt::Key_PageDown, Qt::ControlModifier);
        QTest::keyClick(ui.window, Qt::Key_1, Qt::ControlModifier);
        Q_EMIT remote.actionRequested(QStringLiteral("home"));
        Q_EMIT remote.actionRequested(QStringLiteral("nexttab"));
        commands->handlePlay({QStringLiteral("PlayNow"), {kMovieId}, 300, -1, {}});
        commands->handlePlay({QStringLiteral("PlayLast"), {kMovieId}, -1, -1, {}});
        QCOMPARE(pending(), 0);
        QTest::qWait(300);
        QVERIFY(!ui.searchPopupOpen());
        QVERIFY(picker());
        QCOMPARE(pending(), 0);
        QVERIFY(!ui.window->property("remotePlayWaiting").toBool());
        QVERIFY(!stub.calls.contains(QStringLiteral("playItem ") + kMovieId));
        QCOMPARE(ui.window->property("playbackMode").toString(), QStringLiteral("none"));
        QVERIFY(ui.controller.queue()->itemIds().isEmpty());
        // The signed-in user goes back to Home, where Search and a Play command work again
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        ui.clickCenter(tile);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(ui.openSearchPopup() != nullptr);
        QVERIFY(ui.closeSearchPopup());
        commands->handlePlay({QStringLiteral("PlayNow"), {kMovieId}, 300, -1, {}});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playItem ") + kMovieId));
    }

    // The lone menu of the picker has what a window without a session has: Settings, Keyboard Shortcuts and About, nothing that needs the session; Settings opens above the picker and Back returns to it
    void theCornerMenuOfTheSessionPickerOffersSettingsAndAbout()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // In the session these are there, Quick Connect once the server has answered that it is on
        for (const char *name : {"refreshAction", "adminDashboardAction", "remoteSessionsAction"})
            QVERIFY2(ui.shellAction(QLatin1String(name))->property("visible").toBool(), name);
        QTRY_VERIFY(
            ui.shellAction(QStringLiteral("quickConnectAction"))->property("visible").toBool());
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY(!ui.railShows());
        for (const char *name : {"refreshAction", "adminDashboardAction", "quickConnectAction",
                                 "remoteSessionsAction", "syncPlayAction"})
            QTRY_VERIFY2(!ui.shellAction(QLatin1String(name))->property("visible").toBool(), name);
        QQuickItem *button = ui.item(QStringLiteral("mainMenuButton"));
        QVERIFY(button);
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(button->parentItem(), ui.item(QStringLiteral("cornerMenuSlot")));
        QVERIFY(!ui.headerShows());
        QObject *menu = ui.openMainMenuByClick();
        QVERIFY(menu);
        QCOMPARE(
            ui.shownMenuNames(QStringLiteral("mainMenu")),
            QStringList({QStringLiteral("menuSettingsItem"), QStringLiteral("menuShortcutsItem"),
                         QStringLiteral("menuAboutItem")}));
        QVERIFY(Ui::closeMenu(menu));
        // Settings opens above the picker, and the back button of the mouse returns to it
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QTRY_COMPARE(ui.stackDepth(), 2);
        QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier,
                          QPoint(ui.window->width() / 2, ui.window->height() / 2));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) == nullptr);
        QVERIFY(!ui.railShows());
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
    }

    // Add User from the picker of a session ends the session and shows the sign-in; Choose Another User there comes back to the picker of the saved users, the signed-out one: no rail, the corner menu, no caption on the tiles, and choosing the user opens a session again
    void addUserFromTheSessionPickerReturnsToTheSamePicker()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QQuickItem *add = nullptr;
        QTRY_VERIFY((add = ui.userTile(QString())) != nullptr && add->isVisible());
        ui.clickCenter(add);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QVERIFY(!ui.window->property("userPickerOpen").toBool());
        QVERIFY(!ui.railShows());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Choose Another User")));
        QVERIFY(ui.clickButton(QStringLiteral("Choose Another User")));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ChoosingUser);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) == nullptr);
        QCOMPARE(ui.stackDepth(), 1);
        QVERIFY(!ui.railShows());
        QTRY_VERIFY(ui.item(QStringLiteral("mainMenuButton"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("mainMenuButton"))->parentItem(),
                 ui.item(QStringLiteral("cornerMenuSlot")));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        QVERIFY(tile->property("caption").toString().isEmpty());
        ui.clickCenter(tile);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(ui.railShows());
    }

    void aChosenUserKeepsItsPageUntilTheLibrariesAreListed_data()
    {
        QTest::addColumn<QString>("way");
        QTest::addColumn<bool>("withSettings");
        QTest::newRow("saved user on the picker") << QStringLiteral("picker") << false;
        QTest::newRow("saved user on the picker, Settings above it")
            << QStringLiteral("picker") << true;
        QTest::newRow("sign-in") << QStringLiteral("sign-in") << false;
        QTest::newRow("sign-in, Settings above it") << QStringLiteral("sign-in") << true;
        QTest::newRow("user chosen on the picker of a session")
            << QStringLiteral("session") << false;
    }

    // A session that opens on the picker or the sign-in keeps that page until its libraries are listed, so that Home never shows empty: no Home page, no rail and no session pages meanwhile (the sign-in page stays busy), and once the libraries are listed Home fades in whole with the rail
    void aChosenUserKeepsItsPageUntilTheLibrariesAreListed()
    {
        QFETCH(QString, way);
        QFETCH(bool, withSettings);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QString kept;
        int views = 0;
        if (way == QLatin1String("sign-in")) {
            ui.serveUsers();
            ui.controller.connectTo(address(ui.server));
            QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
            kept = QStringLiteral("loginPage");
            views = ui.server.viewRequests;
            ui.server.holdViews = true;
            ui.controller.login(QStringLiteral("Alice"), QStringLiteral("fixture-password"));
        } else {
            QVERIFY(ui.openPickerWithTwoUsers());
            kept = QStringLiteral("userPickerPage");
            QQuickItem *chosen = ui.userTile(kAliceId);
            if (way == QLatin1String("session")) {
                // Alice's session first, then Bob from the picker its avatar opens
                ui.clickCenter(chosen);
                QVERIFY(ui.reach(ConnectionController::Authenticated, QStringLiteral("homePage")));
                QTRY_COMPARE(ui.tabButtons().size(), 6);
                QTRY_VERIFY(!ui.tabSwitching());
                ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
                QTRY_COMPARE(ui.currentDetails()->objectName(), kept);
                QTRY_VERIFY([&ui] {
                    const QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
                    return grid && grid->property("count").toInt() == 2;
                }());
                QTRY_VERIFY((chosen = ui.userTile(kBobId)) != nullptr);
            }
            QTRY_VERIFY(!ui.tabSwitching());
            views = ui.server.viewRequests;
            ui.server.holdViews = true;
            ui.clickCenter(chosen);
        }
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        // The libraries are asked for and never answered
        QTRY_VERIFY(ui.server.viewRequests > views);
        const auto busy = [&ui] {
            for (QQuickItem *candidate : allItems(ui.currentDetails())) {
                if (QString::fromLatin1(candidate->metaObject()->className())
                        .contains(QLatin1String("BusyIndicator"))
                    && candidate->isVisible() && candidate->property("running").toBool())
                    return true;
            }
            return false;
        };
        // The page is busy while its session waits for the libraries, and the picker takes no other choice meanwhile
        QTRY_VERIFY(busy());
        if (way != QLatin1String("sign-in")) {
            QVERIFY(!ui.item(QStringLiteral("userPickerGrid"))->isEnabled());
            QVERIFY(!ui.item(QStringLiteral("userAddButton"))->isEnabled());
        }
        auto *stack = ui.window->property("pageStack").value<QObject *>();
        QVERIFY(stack);
        if (withSettings) {
            QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")),
                                              "trigger"));
            QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
            QTRY_COMPARE(ui.stackDepth(), 2);
        }
        QTest::qWait(300);
        QTRY_VERIFY(!ui.tabSwitching());
        QTRY_COMPARE(stack->property("opacity").toReal(), 1.0);
        QVERIFY(ui.window->property("sessionOpening").toBool());
        QVERIFY(!ui.window->property("signedIn").toBool());
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        QVERIFY(!ui.controller.librariesLoaded());
        QVERIFY(ui.item(QStringLiteral("homePage")) == nullptr);
        QVERIFY(!ui.railShows());
        QCOMPARE(ui.currentDetails()->objectName(),
                 withSettings ? QStringLiteral("settingsPage") : kept);
        QCOMPARE(ui.stackDepth(), withSettings ? 2 : 1);
        QVERIFY(ui.item(kept) != nullptr);
        if (way == QLatin1String("sign-in")) {
            // The form is busy: nothing of it can be pressed or typed in
            QVERIFY(!ui.item(QStringLiteral("usernameField"))->isEnabled());
            QVERIFY(!ui.item(QStringLiteral("passwordField"))->isEnabled());
        } else {
            // The tiles keep the layout they had: no caption names the signed-in user
            for (QQuickItem *tile : ui.itemsStartingWith(QStringLiteral("userTile_")))
                QVERIFY2(tile->property("caption").toString().isEmpty(),
                         qPrintable(tile->objectName()));
        }
        // The libraries answer: Home fades in whole, with the rail, in place of what held the window
        PropertyRecorder opacity(stack, "opacity");
        PropertyRecorder switching(ui.window, "tabSwitching");
        ui.server.holdViews = false;
        ui.controller.reloadLibraries();
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QVERIFY(ui.controller.librariesLoaded());
        QTRY_VERIFY(!ui.tabSwitching());
        QVERIFY(switching.values.contains(1.0));
        QVERIFY(!opacity.values.isEmpty());
        QCOMPARE(opacity.values.first(), 0.0);
        QTRY_COMPARE(stack->property("opacity").toReal(), 1.0);
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        QTRY_VERIFY(ui.window->property("signedIn").toBool());
        QTRY_VERIFY(ui.railShows());
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(ui.item(kept) == nullptr);
    }

    // A Quick Connect approval opens the session on the sign-in page: while it lists its libraries the page only shows that it is busy, with neither the code, which is gone, nor the form, which had no part in it
    void aQuickConnectApprovalWaitsWithoutTheForm()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.controller.setQuickConnectPollInterval(std::chrono::milliseconds(50));
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QQuickItem *page = ui.item(QStringLiteral("loginPage"));
        QQuickItem *username = ui.item(QStringLiteral("usernameField"));
        QQuickItem *busy = ui.item(QStringLiteral("loginQuickOpeningBusy"));
        QVERIFY(page && username && busy);
        QVERIFY(username->isVisible());
        ui.controller.startQuickConnect();
        QTRY_VERIFY(page->property("quick").toBool());
        QTRY_VERIFY(!ui.controller.quickConnectCode().isEmpty());
        QVERIFY(!username->isVisible());
        const int views = ui.server.viewRequests;
        ui.server.holdViews = true;
        ui.server.approveQuickConnect = true;
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.server.viewRequests > views);
        QCOMPARE(ui.currentDetails(), page);
        QVERIFY(ui.controller.quickConnectCode().isEmpty());
        QTRY_VERIFY(page->property("quickOpening").toBool());
        QVERIFY(!page->property("quick").toBool());
        QTRY_VERIFY(busy->isVisible() && busy->property("running").toBool());
        QVERIFY(!username->isVisible());
        // The libraries answer: Home comes, and the page that waited goes
        ui.server.holdViews = false;
        ui.controller.reloadLibraries();
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) == nullptr);
    }

    // The sign-in asks the server whether Quick Connect is on, without credentials, and offers Use Quick Connect only after a clear yes: off, or an answer that is not one, hides it
    void theSignInHidesQuickConnectWhenTheServerHasItOff()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.server.disableQuickConnect = true;
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QQuickItem *button = ui.item(QStringLiteral("useQuickConnectButton"));
        QVERIFY(button);
        QTRY_COMPARE(ui.server.quickEnabledRequests, 1);
        QVERIFY(!ui.server.lastQuickEnabledAuth.contains("Token="));
        QTest::qWait(200);
        QVERIFY(!ui.controller.quickConnectAvailable());
        QVERIFY(!button->isVisible());
        QVERIFY(ui.item(QStringLiteral("usernameField"))->isVisible());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // On: the button comes with the next answer
        ui.server.disableQuickConnect = false;
        ui.controller.checkQuickConnect();
        QTRY_VERIFY(button->isVisible());
        QVERIFY(ui.controller.quickConnectAvailable());
        // An answer that is not a boolean counts as off
        ui.server.quickConnectEnabledRawBody = "{\"Enabled\":true}";
        ui.controller.checkQuickConnect();
        QTRY_VERIFY(!button->isVisible());
        // Leaving the server forgets the answer: the next sign-in asks again
        ui.server.quickConnectEnabledRawBody.clear();
        ui.controller.checkQuickConnect();
        QTRY_VERIFY(ui.controller.quickConnectAvailable());
        ui.controller.cancel();
        QVERIFY(!ui.controller.quickConnectAvailable());
        const int asked = ui.server.quickEnabledRequests;
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QTRY_VERIFY(ui.server.quickEnabledRequests > asked);
        QTRY_VERIFY(ui.item(QStringLiteral("useQuickConnectButton"))
                    && ui.item(QStringLiteral("useQuickConnectButton"))->isVisible());
    }

    // Forgot Password… starts from the name typed on the page, shows where the server wrote the PIN (server text, plain) and until when it is valid, and after the reset of one user signs in with the PIN, which is that user's password now
    void forgotPasswordGoesFromTheNameToThePinAndSignsIn()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        const QString path = QStringLiteral("/srv/") + kHostileName + QStringLiteral("/pin.json");
        ui.server.forgotPasswordRawBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Action"), QStringLiteral("PinCode")},
                                      {QStringLiteral("PinFile"), path},
                                      {QStringLiteral("PinExpirationDate"),
                                       QStringLiteral("2026-11-30T12:30:00.0000000Z")}})
                .toJson(QJsonDocument::Compact);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        ui.item(QStringLiteral("usernameField"))->setProperty("text", QStringLiteral("demo"));
        QQuickItem *forgot = ui.item(QStringLiteral("forgotPasswordButton"));
        QVERIFY(forgot && forgot->isVisible());
        QVERIFY(QMetaObject::invokeMethod(forgot, "click"));
        QObject *dialog = ui.popup(QStringLiteral("forgotPasswordDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *name = ui.item(QStringLiteral("forgotPasswordUserField"));
        QCOMPARE(name->property("text").toString(), QStringLiteral("demo"));
        QTRY_VERIFY(name->hasActiveFocus());
        QQuickItem *request = nullptr;
        QTRY_VERIFY((request = footerButtonOf(ui, QStringLiteral("forgotPasswordDialog"),
                                              QStringLiteral("forgotPasswordRequestPin")))
                    && request->isVisible() && request->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(request, "click"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("pin"));
        QCOMPARE(ui.server.forgotPasswordBodies,
                 QList<QByteArray>{QByteArray("{\"EnteredUsername\":\"demo\"}")});
        QVERIFY(!ui.server.lastPasswordResetAuth.contains("Token="));
        QTRY_VERIFY(ui.item(QStringLiteral("forgotPasswordPinFile"))->isVisible());
        QVERIFY(!name->isVisible());
        QVERIFY(ui.item(QStringLiteral("forgotPasswordExpiry"))->isVisible());
        int found = 0;
        const QStringList notPlain = ui.notPlainText(path, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        QQuickItem *pin = ui.item(QStringLiteral("forgotPasswordPinField"));
        QTRY_VERIFY(pin->hasActiveFocus());
        pin->setProperty("text", QStringLiteral("1A-2B-3C-4D"));
        QQuickItem *reset = footerButtonOf(ui, QStringLiteral("forgotPasswordDialog"),
                                           QStringLiteral("forgotPasswordReset"));
        QTRY_VERIFY(reset && reset->isVisible() && reset->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(reset, "click"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("done"));
        QCOMPARE(ui.item(QStringLiteral("forgotPasswordResult"))->property("text").toString(),
                 QStringLiteral("The password of demo is now the PIN. Sign in with it, then "
                                "choose a new password with Change Password… in the menu of your "
                                "tile, if the server allows it"));
        QQuickItem *signIn = nullptr;
        QTRY_VERIFY((signIn = footerButtonOf(ui, QStringLiteral("forgotPasswordDialog"),
                                             QStringLiteral("forgotPasswordSignIn")))
                    && signIn->isVisible());
        QVERIFY(QMetaObject::invokeMethod(signIn, "click"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), QStringLiteral("demo"));
        QCOMPARE(login.value(QStringLiteral("Pw")).toString(), QStringLiteral("1A-2B-3C-4D"));
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    // What the server says instead of a PIN shows as the dialog's end, never as an address to open: ask the administrator, or try from the server's network
    void forgotPasswordAsksForTheAdministrator()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QObject *dialog = ui.popup(QStringLiteral("forgotPasswordDialog"));
        QVERIFY(dialog);
        const QList<std::pair<QJsonObject, QString>> cases{
            {{{QStringLiteral("Action"), QStringLiteral("ContactAdmin")}},
             QStringLiteral("Ask the administrator of the server to reset your password")},
            {{{QStringLiteral("Action"), QStringLiteral("PinCode")},
              {QStringLiteral("PinFile"), QStringLiteral("https://reset.example.org/pin")}},
             QStringLiteral("Ask the administrator of the server to reset your password")},
            {{{QStringLiteral("Action"), QStringLiteral("InNetworkRequired")}},
             QStringLiteral("Try again from a device on the same network as the server")}};
        for (const auto &[reply, text] : cases) {
            ui.server.forgotPasswordRawBody = QJsonDocument(reply).toJson(QJsonDocument::Compact);
            QVERIFY(QMetaObject::invokeMethod(dialog, "openFor",
                                              Q_ARG(QString, QStringLiteral("demo"))));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QObject *request = ui.popup(QStringLiteral("forgotPasswordRequestPin"));
            QVERIFY(request);
            QTRY_VERIFY(request->property("enabled").toBool());
            QVERIFY(QMetaObject::invokeMethod(request, "trigger"));
            QQuickItem *result = ui.item(QStringLiteral("forgotPasswordResult"));
            QTRY_VERIFY(result->isVisible());
            QCOMPARE(result->property("text").toString(), text);
            QVERIFY(!ui.item(QStringLiteral("forgotPasswordPinField"))->isVisible());
            QVERIFY(!ui.item(QStringLiteral("forgotPasswordPinFile"))->isVisible());
            QCOMPARE(dialog->property("step").toString() == QLatin1String("network"),
                     text.startsWith(QLatin1String("Try again")));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("visible").toBool());
        }
        QCOMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
    }

    // A wrong PIN says so and keeps the PIN step; a PIN that resets several users names them all (server text, plain) and leaves the sign-in to the user
    void aWrongPinSaysSo()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QObject *dialog = ui.popup(QStringLiteral("forgotPasswordDialog"));
        QVERIFY(dialog);
        QVERIFY(
            QMetaObject::invokeMethod(dialog, "openFor", Q_ARG(QString, QStringLiteral("demo"))));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("forgotPasswordRequestPin")),
                                          "trigger"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("pin"));
        QQuickItem *pin = ui.item(QStringLiteral("forgotPasswordPinField"));
        QObject *reset = ui.popup(QStringLiteral("forgotPasswordReset"));
        QQuickItem *error = ui.item(QStringLiteral("forgotPasswordError"));
        QVERIFY(pin && reset && error);
        QVERIFY(!error->isVisible());
        pin->setProperty("text", QStringLiteral("00-00-00-00"));
        QTRY_VERIFY(reset->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(reset, "trigger"));
        QTRY_VERIFY(error->isVisible());
        QCOMPARE(error->property("text").toString(),
                 QStringLiteral("The PIN is wrong or has expired"));
        QCOMPARE(dialog->property("step").toString(), QStringLiteral("pin"));
        QVERIFY(pin->isVisible());
        // Right, for two users at once
        ui.server.resetPinRawBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Success"), true},
                                      {QStringLiteral("UsersReset"),
                                       QJsonArray{QStringLiteral("demo"), kHostileName}}})
                .toJson(QJsonDocument::Compact);
        pin->setProperty("text", QStringLiteral("1A-2B-3C-4D"));
        QTRY_VERIFY(reset->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(reset, "trigger"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("done"));
        QVERIFY(!error->isVisible());
        QCOMPARE(ui.item(QStringLiteral("forgotPasswordResult"))->property("text").toString(),
                 QStringLiteral("The password of these users is now the PIN: demo, ") + kHostileName
                     + QStringLiteral(". Sign in with it, then choose a new password with Change "
                                      "Password… in the menu of your tile, if the server allows "
                                      "it"));
        int found = 0;
        const QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        QVERIFY(!ui.popup(QStringLiteral("forgotPasswordSignIn"))->property("visible").toBool());
        QCOMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
    }

    // The libraries that never answer do not keep a session off Home for ever: the wait ends at its deadline and Home shows without them. The next session waits again, the end of the first one's wait is not the end of every wait
    void aSessionWhoseLibrariesNeverAnswerOpensHomeAtTheDeadline()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers();
        ui.server.holdViews = true;
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        ui.controller.login(QStringLiteral("Alice"), QStringLiteral("fixture-password"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.server.viewRequests > 0);
        QVERIFY(ui.item(QStringLiteral("homePage")) == nullptr);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("loginPage"));
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        // The deadline is 8 s: Home shows without the libraries, with its rail
        QTRY_VERIFY_WITH_TIMEOUT(ui.item(QStringLiteral("homePage")) != nullptr, scaled(15000));
        QVERIFY(ui.window->property("sessionOpeningExpired").toBool());
        QVERIFY(!ui.controller.librariesLoaded());
        QTRY_VERIFY(ui.window->property("signedIn").toBool());
        QTRY_VERIFY(ui.railShows());
        // Another session: the wait starts over and holds the sign-in page again
        ui.controller.addUser();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        const int views = ui.server.viewRequests;
        ui.controller.login(QStringLiteral("Bob"), QStringLiteral("fixture-password"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.server.viewRequests > views);
        QTest::qWait(300);
        QVERIFY(ui.item(QStringLiteral("homePage")) == nullptr);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("loginPage"));
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        ui.server.holdViews = false;
        ui.controller.reloadLibraries();
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
    }

    // A failed listing of the libraries ends the wait at once, not at its deadline: Home shows with the error of the listing
    void aFailedLibraryListingReleasesTheOpeningOfASessionAtOnce()
    {
        Ui ui(m_home->path());
        ui.server.viewsRawBody = QByteArrayLiteral("{}");
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(!ui.window->property("sessionOpeningExpired").toBool());
        QTRY_VERIFY(!ui.controller.errorText().isEmpty());
        QVERIFY(!ui.controller.librariesLoaded());
        QTRY_VERIFY(ui.railShows());
        QTRY_VERIFY(ui.showsText(ui.controller.errorText()));
    }

    // A saved user chosen on the picker keeps the picker for as long as its session is being restored, and the picker gives way to the Servers page when the connection ends instead
    void thePickerGivesWayWhenTheConnectionOfAChosenUserEnds()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        QQuickItem *chosen = ui.userTile(kAliceId);
        QVERIFY(chosen);
        // The keyring does not answer: the connection stays on Connecting
        ui.store.hold = true;
        ui.clickCenter(chosen);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Connecting);
        QTest::qWait(300);
        QVERIFY(ui.item(QStringLiteral("serversPage")) == nullptr);
        QVERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QCOMPARE(ui.controller.state(), ConnectionController::Connecting);
        ui.controller.cancel();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) == nullptr);
        ui.store.release();
    }

    // The server and Switch Server stand at the foot of the users page, centred and as far from the bottom as the heading is from the top, under Add User; Down from Add User reaches Switch Server and Up comes back
    void theUsersPageShowsTheServerAtItsFoot()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.item(QStringLiteral("userPickerPage"))) != nullptr);
        QTRY_VERIFY(!ui.tabSwitching());
        QQuickItem *server = ui.item(QStringLiteral("userPickerServer"));
        QQuickItem *button = ui.item(QStringLiteral("userSwitchServerButton"));
        QQuickItem *addUser = ui.item(QStringLiteral("userAddButton"));
        QVERIFY(server && button && addUser);
        QTRY_VERIFY(server->isVisible() && button->isVisible());
        QQuickItem *heading = nullptr;
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("Who is watching?"))) {
            if (page->isAncestorOf(label) && label->isVisible())
                heading = label;
        }
        QVERIFY(heading);
        const auto layout = [&] {
            const QRectF area = sceneRect(page);
            const QRectF title = sceneRect(heading);
            const QRectF row = sceneRect(server).united(sceneRect(button));
            const qreal fromTop = title.top() - area.top();
            const qreal fromBottom = area.bottom() - row.bottom();
            if (qAbs(fromTop - fromBottom) > 1)
                return QStringLiteral("heading %1 from the top, server row %2 from the bottom")
                    .arg(fromTop)
                    .arg(fromBottom);
            if (qAbs(row.center().x() - area.center().x()) > 1)
                return QStringLiteral("server row centred on %1, page on %2")
                    .arg(row.center().x())
                    .arg(area.center().x());
            if (qAbs(sceneRect(server).center().y() - sceneRect(button).center().y()) > 1)
                return QStringLiteral("the address and the button are not on one line");
            if (sceneRect(addUser).bottom() > row.top())
                return QStringLiteral("Add User reaches into the server row");
            return QString();
        };
        QString problem;
        QTRY_VERIFY2((problem = layout()).isEmpty(), qPrintable(problem));
        addUser->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(addUser->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(button->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(addUser->hasActiveFocus());
    }

    void theTileMenuLinesUpItsIconsWithTheCheckBox()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        QObject *menu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(menu);
        ui.clickCenter(Ui::itemIn(tile, QStringLiteral("userMenuButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        // The menu of the signed-in user has the five entries, the picture and the password among them (the server lets the fixture user change both): the four icons stand in the column of the check box, and the five labels start at one edge
        QQuickItem *ask = ui.item(QStringLiteral("userMenuAskPassword"));
        QVERIFY(ask);
        const QQuickItem *box = ask->property("indicator").value<QQuickItem *>();
        QVERIFY(box && box->isVisible());
        const QQuickItem *askLabel = nullptr;
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("Ask for"), false)) {
            if (ask->isAncestorOf(label))
                askLabel = label;
        }
        QVERIFY(askLabel);
        const auto centreX = [](const QQuickItem *item) {
            return item->mapToScene(QPointF(item->width() / 2, 0)).x();
        };
        const auto left = [](const QQuickItem *item) {
            return item->mapToScene(QPointF(0, 0)).x();
        };
        for (const QString &name :
             {QStringLiteral("userMenuSignOut"), QStringLiteral("userMenuChangePassword"),
              QStringLiteral("userMenuRemove")}) {
            QQuickItem *entry = ui.item(name);
            QVERIFY(entry && entry->isVisible());
            const QQuickItem *icon = Ui::itemIn(entry, name + QStringLiteral("Icon"));
            const QQuickItem *label = Ui::itemIn(entry, name + QStringLiteral("Label"));
            QVERIFY(icon && icon->isVisible() && label);
            QVERIFY2(qAbs(centreX(icon) - centreX(box)) <= 0.5,
                     qPrintable(QStringLiteral("%1: icon at %2, check box at %3")
                                    .arg(name)
                                    .arg(centreX(icon))
                                    .arg(centreX(box))));
            QVERIFY2(qAbs(left(label) - left(askLabel)) <= 0.5,
                     qPrintable(QStringLiteral("%1: label at %2, Ask for Password at %3")
                                    .arg(name)
                                    .arg(left(label))
                                    .arg(left(askLabel))));
        }
    }

    void pickerNamesArePlainText()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers(kHostileName));
        QQuickItem *tile = ui.userTile(kBobId);
        QVERIFY(tile);
        const QQuickItem *label = Ui::itemIn(tile, QStringLiteral("userName"));
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), kHostileName);
        int found = 0;
        const QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
    }

    void pickerLoadsTheAvatarsOfTheUsersThatHaveOne()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        // Alice has an avatar tag, Bob has none and so asks for no image
        QTRY_VERIFY(ui.server.userImageRequests > 0);
        QVERIFY(ui.server.lastUserImageRoute.contains(kAliceId.toUtf8()));
        QVERIFY(!ui.server.lastUserImageRoute.contains(kBobId.toUtf8()));
        QVERIFY(ui.server.lastUserImageAuth.isEmpty());
    }

    void theRailShowsTheAvatarOfTheUser()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers();
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        // Not signed in yet: no rail and no bar, the menu button stands alone in the top corner
        QQuickItem *button = ui.item(QStringLiteral("mainMenuButton"));
        QVERIFY(button);
        QCOMPARE(accessibleNameOf(button), QStringLiteral("Main Menu"));
        QVERIFY(ui.signInAs(QStringLiteral("Alice")));
        const QQuickItem *avatar = nullptr;
        QTRY_VERIFY((avatar = ui.item(QStringLiteral("sidebarUserButtonAvatar"))) != nullptr
                    && avatar->isVisible());
        // Alice has an image, the avatar asks for it; the user list reaches the header just after the session does
        QTRY_COMPARE(avatar->property("name").toString(), QStringLiteral("Alice"));
        QTRY_VERIFY(!avatar->property("source").toUrl().isEmpty());
        // No label: the name is only in the accessible name
        QQuickItem *user = ui.item(QStringLiteral("sidebarUserButton"));
        QVERIFY(user->property("text").toString().isEmpty());
        QCOMPARE(accessibleNameOf(user), QStringLiteral("Switch User, signed in as Alice"));
    }

    void theRailShowsTheInitialsOfAUserWithoutAnImage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Bob")));
        const QQuickItem *avatar = nullptr;
        QTRY_VERIFY((avatar = ui.item(QStringLiteral("sidebarUserButtonAvatar"))) != nullptr
                    && avatar->isVisible());
        // No image: the source stays empty and the avatar draws the initials of the name, once the user list reached the header
        QTRY_COMPARE(avatar->property("name").toString(), QStringLiteral("Bob"));
        QVERIFY(avatar->property("source").toUrl().isEmpty());
        QTRY_COMPARE(accessibleNameOf(ui.item(QStringLiteral("sidebarUserButton"))),
                     QStringLiteral("Switch User, signed in as Bob"));
    }

    void pickerChoosesWithEnter_data()
    {
        QTest::addColumn<int>("key");
        QTest::newRow("Return") << int(Qt::Key_Return);
        QTest::newRow("Enter") << int(Qt::Key_Enter);
        QTest::newRow("Space") << int(Qt::Key_Space);
    }

    void pickerChoosesWithEnter()
    {
        QFETCH(int, key);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
        QTRY_VERIFY(grid->hasActiveFocus());
        const int logins = ui.server.successfulLogins;
        // Bob signed in last: the arrow keys reach the other user, and the key chooses it without a password
        QVERIFY(ui.selectTile(kAliceId));
        ui.server.lastUsersMeAuth.clear();
        QTest::keyClick(ui.window, Qt::Key(key));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QCOMPARE(ui.server.successfulLogins, logins);
        QTRY_VERIFY(ui.server.lastUsersMeAuth.contains("token-alice"));
    }

    void addUserOpensAFreshSignInAndChooseAnotherUserComesBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerGrid"))->hasActiveFocus());
        // Down from the last row of tiles reaches Add User, and Return presses it
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(ui.userTile(QString())->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) == nullptr);
        QQuickItem *username = ui.item(QStringLiteral("usernameField"));
        QVERIFY(username);
        QVERIFY(username->property("text").toString().isEmpty());
        QTRY_VERIFY(username->hasActiveFocus());
        // Users are saved, so the way back to the picker is offered
        QTRY_VERIFY(ui.showsText(QStringLiteral("Choose Another User")));
        QVERIFY(ui.clickButton(QStringLiteral("Choose Another User")));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ChoosingUser);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) == nullptr);
        QCOMPARE(ui.savedUsers().size(), 2);
    }

    void aUserThatAsksForThePasswordLocksItsTileAndPrefillsTheSignIn()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        const auto locked = [&ui](const QString &id) {
            const QQuickItem *lock = Ui::itemIn(ui.userTile(id), QStringLiteral("userLock"));
            return lock && lock->isVisible();
        };
        QVERIFY(!locked(kAliceId));
        QVERIFY(!locked(kBobId));
        ui.controller.setUserAskPassword(kBobId, true);
        QTRY_VERIFY(locked(kBobId));
        QVERIFY(!locked(kAliceId));
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerGrid"))->hasActiveFocus());
        QVERIFY(ui.selectTile(kBobId));
        QTest::keyClick(ui.window, Qt::Key_Return);
        // The sign-in is for that user: the name is filled in and the password has the focus
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("loginPage")) != nullptr);
        QQuickItem *username = ui.item(QStringLiteral("usernameField"));
        QVERIFY(username);
        QCOMPARE(username->property("text").toString(), QStringLiteral("Bob"));
        // The name shows as fixed text and the field is out of the page
        const QQuickItem *fixed = ui.item(QStringLiteral("usernameFixed"));
        QVERIFY(fixed);
        QTRY_VERIFY(fixed->isVisible());
        QCOMPARE(fixed->property("text").toString(), QStringLiteral("Bob"));
        QVERIFY(!username->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());
        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    void theSignInListsTheUsersOfTheServer()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers(kHostileName);
        const FakeJellyfin::FakeUser hidden{
            kHiddenId, "token-hidden", QStringLiteral("Hidden"), {}, true};
        ui.server.users.append(hidden);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        // The server lists Alice and the hostile name, not the hidden user
        QQuickItem *strip = ui.item(QStringLiteral("publicUsersStrip"));
        QVERIFY(strip);
        QTRY_VERIFY(strip->isVisible() && strip->property("count").toInt() == 2);
        QTRY_VERIFY(ui.item(QStringLiteral("publicUser_") + kBobId) != nullptr);
        QVERIFY(ui.item(QStringLiteral("publicUser_") + kHiddenId) == nullptr);
        int found = 0;
        const QStringList notPlain = ui.notPlainText(kHostileName, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        // A tile fills in the username and moves on to the password
        QQuickItem *username = ui.item(QStringLiteral("usernameField"));
        QVERIFY(username);
        QVERIFY(username->property("text").toString().isEmpty());
        QQuickItem *tile = ui.item(QStringLiteral("publicUser_") + kBobId);
        QTRY_VERIFY([&] {
            if (username->property("text").toString() != kHostileName)
                ui.clickCenter(tile);
            return username->property("text").toString() == kHostileName;
        }());
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());
        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    // A tile fills the username with the name as the account spells it, which the server needs to find the account: a name with a joiner (common in Persian) or a direction mark signs in from its tile
    void aPublicUserWhoseNameHasInvisibleCharactersSignsInFromItsTile()
    {
        const QString name = QStringLiteral("می") + QChar(0x200c) + QStringLiteral("خواهم")
                             + QChar(0x200f) + QStringLiteral("x");
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers(name);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QQuickItem *username = ui.item(QStringLiteral("usernameField"));
        QVERIFY(username);
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("publicUser_") + kBobId)) != nullptr);
        QTRY_VERIFY([&] {
            if (username->property("text").toString() != name)
                ui.clickCenter(tile);
            return username->property("text").toString() == name;
        }());
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());
        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    // The sign-in of a saved account shows its name as fixed plain text, by the display rule, in place of the field, and sends the name as the server spells it; Sign In needs no typed name
    void aSavedAccountSignsInUnderItsFixedName()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(openSignInOfSavedAccount(ui, kBidiName));
        QCOMPARE(ui.controller.loginUserName(), kBidiName);
        QCOMPARE(ui.controller.loginDisplayName(), kBidiShown);
        QVERIFY(ui.controller.loginNameFixed());
        QQuickItem *fixed = ui.item(QStringLiteral("usernameFixed"));
        QQuickItem *field = ui.item(QStringLiteral("usernameField"));
        QQuickItem *other = ui.item(QStringLiteral("otherUsernameButton"));
        QQuickItem *above = ui.item(QStringLiteral("usernameAboveLabel"));
        QVERIFY(fixed && field && other && above);
        QTRY_VERIFY(fixed->isVisible());
        QCOMPARE(fixed->property("text").toString(), kBidiShown);
        QCOMPARE(fixed->property("textFormat").toInt(), int(Qt::PlainText));
        QCOMPARE(accessibleNameOf(fixed), QStringLiteral("Signing in as ") + kBidiShown);
        QCOMPARE(other->property("text").toString(), QStringLiteral("Use Another Username"));
        QVERIFY(other->isVisible());
        // The field is out of the page, with the account's own spelling in it, and so is its label above
        QVERIFY(!field->isVisible());
        QVERIFY(!above->isVisible());
        QCOMPARE(field->property("text").toString(), kBidiName);
        QVERIFY(!ui.showsText(kBidiName, false));
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());

        const int logins = ui.server.successfulLogins;
        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QCOMPARE(ui.server.successfulLogins, logins + 1);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), kBidiName);
        QCOMPARE(login.value(QStringLiteral("Pw")).toString(), QStringLiteral("pw"));
    }

    // A tile of the server's users fixes the name of its account the same way, as the server spells it, and Sign In sends that spelling; a fresh sign-in shows the field and no fixed name
    void aPublicUserSignsInUnderItsFixedName()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.serveUsers(kBidiName);
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QQuickItem *fixed = ui.item(QStringLiteral("usernameFixed"));
        QQuickItem *field = ui.item(QStringLiteral("usernameField"));
        QVERIFY(fixed && field);
        QVERIFY(field->isVisible());
        QVERIFY(!fixed->isVisible());
        QVERIFY(!ui.item(QStringLiteral("otherUsernameButton"))->isVisible());
        QVERIFY(!ui.controller.loginNameFixed());
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.item(QStringLiteral("publicUser_") + kBobId)) != nullptr);
        QCOMPARE(Ui::itemIn(tile, QStringLiteral("userName"))->property("text").toString(),
                 kBidiShown);
        QCOMPARE(accessibleNameOf(tile), QStringLiteral("Use ") + kBidiShown);
        // The tile may move while the page lays out: the click repeats until the name is fixed
        QTRY_VERIFY([&] {
            if (!ui.controller.loginNameFixed())
                ui.clickCenter(tile);
            return ui.controller.loginNameFixed();
        }());
        QCOMPARE(ui.controller.loginUserName(), kBidiName);
        QCOMPARE(ui.controller.loginDisplayName(), kBidiShown);
        QTRY_VERIFY(fixed->isVisible());
        QCOMPARE(fixed->property("text").toString(), kBidiShown);
        QVERIFY(!field->isVisible());
        QVERIFY(ui.item(QStringLiteral("otherUsernameButton"))->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());

        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), kBidiName);
        QCOMPARE(login.value(QStringLiteral("Pw")).toString(), QStringLiteral("pw"));
    }

    // Use Another Username swaps the fixed name for the empty field with the keys in it; a tile of another user of the server fixes that user's name in its place
    void useAnotherUsernameBringsTheEditableFieldBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(openSignInOfSavedAccount(ui, kBidiName));
        QQuickItem *fixed = ui.item(QStringLiteral("usernameFixed"));
        QQuickItem *field = ui.item(QStringLiteral("usernameField"));
        QQuickItem *other = ui.item(QStringLiteral("otherUsernameButton"));
        QVERIFY(fixed && field && other);
        QTRY_VERIFY(fixed->isVisible());
        QVERIFY(!field->isVisible());
        QVERIFY(QMetaObject::invokeMethod(other, "click"));
        QTRY_VERIFY(field->isVisible());
        QVERIFY(!fixed->isVisible());
        QVERIFY(!other->isVisible());
        QVERIFY(field->property("text").toString().isEmpty());
        QTRY_VERIFY(field->hasActiveFocus());
        QVERIFY(!ui.controller.loginNameFixed());
        QVERIFY(ui.controller.loginUserName().isEmpty());

        // Alice is a user of the server that is not saved: her tile fixes her name
        QQuickItem *alice = nullptr;
        QTRY_VERIFY((alice = ui.item(QStringLiteral("publicUser_") + kAliceId)) != nullptr);
        QTRY_VERIFY([&] {
            if (!ui.controller.loginNameFixed())
                ui.clickCenter(alice);
            return ui.controller.loginNameFixed();
        }());
        QTRY_VERIFY(fixed->isVisible());
        QCOMPARE(fixed->property("text").toString(), QStringLiteral("Alice"));
        QVERIFY(!field->isVisible());
        QVERIFY(other->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("passwordField"))->hasActiveFocus());
        ui.type(QStringLiteral("pw"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), QStringLiteral("Alice"));
    }

    // Forgot Password… of a known account asks the server for the name as the server spells it and names the account as the page shows it; after the reset the page signs in under the spelling the server gave
    void forgotPasswordOfAFixedNameAsksForTheServersSpelling()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.server.forgotPasswordRawBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Action"), QStringLiteral("PinCode")},
                                      {QStringLiteral("PinFile"), QStringLiteral("/srv/pin.json")},
                                      {QStringLiteral("PinExpirationDate"),
                                       QStringLiteral("2026-11-30T12:30:00.0000000Z")}})
                .toJson(QJsonDocument::Compact);
        ui.server.resetPinRawBody =
            QJsonDocument(QJsonObject{{QStringLiteral("Success"), true},
                                      {QStringLiteral("UsersReset"), QJsonArray{kBidiName}}})
                .toJson(QJsonDocument::Compact);
        QVERIFY(openSignInOfSavedAccount(ui, kBidiName));
        QQuickItem *forgot = ui.item(QStringLiteral("forgotPasswordButton"));
        QVERIFY(forgot && forgot->isVisible());
        QVERIFY(QMetaObject::invokeMethod(forgot, "click"));
        QObject *dialog = openedDialog(ui, QStringLiteral("forgotPasswordDialog"));
        QVERIFY(dialog);
        QCOMPARE(ui.item(QStringLiteral("forgotPasswordUserField"))->property("text").toString(),
                 kBidiName);
        QObject *request = ui.popup(QStringLiteral("forgotPasswordRequestPin"));
        QVERIFY(request);
        QTRY_VERIFY(request->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(request, "trigger"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("pin"));
        QCOMPARE(ui.server.forgotPasswordBodies.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(ui.server.forgotPasswordBodies.constFirst())
                     .object()
                     .value(QStringLiteral("EnteredUsername"))
                     .toString(),
                 kBidiName);
        QCOMPARE(ui.item(QStringLiteral("forgotPasswordPinFileText"))->property("text").toString(),
                 QStringLiteral("If ") + kBidiShown
                     + QStringLiteral(" has an account on this server, the PIN is in this file on "
                                      "the server computer:"));

        QQuickItem *pin = ui.item(QStringLiteral("forgotPasswordPinField"));
        QObject *reset = ui.popup(QStringLiteral("forgotPasswordReset"));
        QVERIFY(pin && reset);
        pin->setProperty("text", QStringLiteral("1A-2B-3C-4D"));
        QTRY_VERIFY(reset->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(reset, "trigger"));
        QTRY_COMPARE(dialog->property("step").toString(), QStringLiteral("done"));
        QCOMPARE(ui.item(QStringLiteral("forgotPasswordResult"))->property("text").toString(),
                 QStringLiteral("The password of ") + kBidiShown
                     + QStringLiteral(" is now the PIN. Sign in with it, then choose a new "
                                      "password with Change Password… in the menu of your tile, "
                                      "if the server allows it"));
        QObject *signIn = ui.popup(QStringLiteral("forgotPasswordSignIn"));
        QVERIFY(signIn);
        QTRY_VERIFY(signIn->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(signIn, "trigger"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), kBidiName);
        QCOMPARE(login.value(QStringLiteral("Pw")).toString(), QStringLiteral("1A-2B-3C-4D"));
    }

    // Many public users show two rows of tiles, so that the form stays in reach; Show All lists the rest and Show Less folds them again
    void theSignInShowsTwoRowsOfPublicUsersUntilShowAll()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        ui.server.users.clear();
        for (int i = 0; i < 40; ++i) {
            ui.server.users.append({QStringLiteral("%1").arg(i + 1, 32, 16, QLatin1Char('0')),
                                    "token",
                                    QStringLiteral("User %1").arg(i),
                                    {},
                                    false});
        }
        ui.controller.connectTo(address(ui.server));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QQuickItem *strip = ui.item(QStringLiteral("publicUsersStrip"));
        QVERIFY(strip);
        QTRY_COMPARE(strip->property("count").toInt(), 40);
        const auto shownTiles = [strip] {
            int shown = 0;
            for (QQuickItem *candidate : allItems(strip)) {
                if (candidate->objectName().startsWith(QStringLiteral("publicUser_"))
                    && candidate->isVisible())
                    ++shown;
            }
            return shown;
        };
        const auto twoRows = [strip] { return strip->property("maxColumns").toInt() * 2; };
        QTRY_VERIFY(twoRows() >= 2 && twoRows() < 40);
        QTRY_COMPARE(shownTiles(), twoRows());
        QQuickItem *toggle = ui.item(QStringLiteral("publicUsersToggle"));
        QVERIFY(toggle);
        QVERIFY(toggle->isVisible());
        ui.clickCenter(toggle);
        QTRY_COMPARE(shownTiles(), 40);
        // The rows push the toggle down, past the window when the page has not scrolled to it: scroll to it as a user would, again while the layout still moves under load
        QVERIFY(ui.revealAndClickUntil(ui.item(QStringLiteral("loginPage")), toggle,
                                       [&] { return shownTiles() == twoRows(); }));
    }

    void theMenuOfATileAsksForThePasswordAndRemovesTheUser()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers(kHostileName));
        QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
        QTRY_VERIFY(grid->hasActiveFocus());
        QObject *menu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(menu);
        const auto menuOpen = [menu] { return menu->property("opened").toBool(); };
        const auto menuClosed = [menu] { return !menu->property("visible").toBool(); };
        const auto askPassword = [&ui](const QString &id) {
            for (const QVariant &user : ui.savedUsers()) {
                if (user.toMap().value(QStringLiteral("id")).toString() == id)
                    return user.toMap().value(QStringLiteral("askPassword")).toBool();
            }
            return false;
        };

        // The button of the tile, a right click, the Menu key and Shift+F10 open the menu; Escape closes it
        QVERIFY(ui.selectTile(kBobId));
        QQuickItem *tile = ui.userTile(kBobId);
        ui.clickCenter(Ui::itemIn(tile, QStringLiteral("userMenuButton")));
        QTRY_VERIFY(menuOpen());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(menuClosed());
        const QPointF point = tile->mapToScene(QPointF(tile->width() / 2, tile->height() / 3));
        QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, point.toPoint());
        QTRY_VERIFY(menuOpen());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(menuClosed());
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuOpen());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(menuClosed());
        QTest::keyClick(ui.window, Qt::Key_F10, Qt::ShiftModifier);
        QTRY_VERIFY(menuOpen());

        // Ask for Password is checkable and applies at once, and the current tile stays on the same user
        QQuickItem *ask = ui.item(QStringLiteral("userMenuAskPassword"));
        QVERIFY(ask);
        QVERIFY(ask->property("checkable").toBool());
        QVERIFY(!ask->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(ask, "click"));
        QTRY_VERIFY(menuClosed());
        QTRY_VERIFY(askPassword(kBobId));
        QVERIFY(!askPassword(kAliceId));
        QTRY_VERIFY(grid->property("currentItem").value<QObject *>() == ui.userTile(kBobId));
        QTRY_VERIFY(grid->hasActiveFocus());

        // Remove asks first, with the name as plain text, and Escape cancels
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuOpen());
        QVERIFY(ui.item(QStringLiteral("userMenuAskPassword"))->property("checked").toBool());
        QQuickItem *remove = ui.item(QStringLiteral("userMenuRemove"));
        QVERIFY(remove);
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QObject *dialog = ui.popup(QStringLiteral("removeUserDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        const QString question =
            QStringLiteral("Remove %1 and the saved queue from this system? The account on "
                           "the server is not changed")
                .arg(kHostileName);
        QTRY_VERIFY(ui.showsText(question));
        for (QQuickItem *label : ui.itemsWithText(question))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.savedUsers().size(), 2);

        // Confirming removes the user
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menuOpen());
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("userMenuRemove")), "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *confirm = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : ui.itemsWithText(QStringLiteral("Remove"))) {
                if (candidate->isVisible() && candidate->width() > 0
                    && candidate->metaObject()->indexOfMethod("click()") >= 0)
                    confirm = candidate;
            }
            return confirm != nullptr;
        }());
        QVERIFY(QMetaObject::invokeMethod(confirm, "click"));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
    }

    void pickerWrapsInNarrowWindow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        const QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
        QVERIFY(grid);
        const int cell = int(grid->property("cellWidth").toReal());
        const QStringList tiles{kAliceId, kBobId};
        const auto distinct = [&ui, &tiles](bool rows) {
            QSet<int> positions;
            for (const QString &id : tiles) {
                // A tile the grid has not built yet counts as nowhere, so the checks wait for it
                const QQuickItem *tile = ui.userTile(id);
                if (!tile)
                    return -1;
                const QPointF origin = tile->mapToScene(QPointF(0, 0));
                positions.insert(qRound(rows ? origin.y() : origin.x()));
            }
            return int(positions.size());
        };
        const auto tilesInside = [&ui, &tiles] {
            for (const QString &id : tiles) {
                const QQuickItem *tile = ui.userTile(id);
                if (!tile)
                    return false;
                const QRectF rect =
                    tile->mapRectToScene(QRectF(0, 0, tile->width(), tile->height()));
                if (rect.left() < -1 || rect.right() > ui.window->width() + 1)
                    return false;
            }
            return true;
        };
        // The tiles are square
        const QQuickItem *first = ui.userTile(kAliceId);
        QVERIFY(first);
        QCOMPARE(first->width(), first->height());
        // Two columns hold the two tiles in one row, centred in the window; the narrowest window the shell allows keeps as many columns as whole cells fit
        QVERIFY(ui.opensWindowOfWidth(cell * 2 + 240));
        QTRY_COMPARE(distinct(true), 1);
        QTRY_COMPARE(distinct(false), 2);
        QTRY_VERIFY(tilesInside());
        QTRY_VERIFY([&] {
            const QQuickItem *a = ui.userTile(kAliceId);
            const QQuickItem *b = ui.userTile(kBobId);
            const qreal left =
                qMin(a->mapToScene(QPointF(0, 0)).x(), b->mapToScene(QPointF(0, 0)).x());
            const qreal right = qMax(a->mapToScene(QPointF(a->width(), 0)).x(),
                                     b->mapToScene(QPointF(b->width(), 0)).x());
            const QPointF middle = grid->mapToScene(QPointF(grid->width() / 2, 0));
            return qAbs((left + right) / 2 - middle.x()) <= 2;
        }());
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_COMPARE(grid->width() <= ui.window->width(), true);
        const int columns = grid->property("columns").toInt();
        QVERIFY(columns >= 1 && columns <= 2);
        QTRY_COMPARE(distinct(true), (2 + columns - 1) / columns);
        QTRY_VERIFY(tilesInside());
    }

    void signOutKeepsTheTileAndAsksForThePassword()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Sign Out is the first entry of the menu of the signed-in user's tile, on the users page the avatar opens
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QQuickItem *tile = nullptr;
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        QObject *menu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(menu);
        const auto openSignOut = [&] {
            ui.clickCenter(Ui::itemIn(tile, QStringLiteral("userMenuButton")));
            if (!qWaitForScaled([menu] { return menu->property("opened").toBool(); }, 5000))
                return false;
            const QList<QQuickItem *> entries = ui.menuItems(QStringLiteral("userMenu"));
            QQuickItem *first = nullptr;
            for (QQuickItem *entry : entries) {
                if (entry->isVisible() && !first)
                    first = entry;
            }
            return first && first->objectName() == QLatin1String("userMenuSignOut")
                   && QMetaObject::invokeMethod(first, "click");
        };
        QVERIFY(openSignOut());
        QObject *dialog = ui.popup(QStringLiteral("signOutDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        const QString question =
            QStringLiteral("Sign out %1? Saved credentials and the local queue will be removed. "
                           "The server account stays unchanged.")
                .arg(ui.savedUsers().constFirst().toMap().value(QStringLiteral("name")).toString());
        QTRY_VERIFY(ui.showsText(question));
        for (QQuickItem *label : ui.itemsWithText(question))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        // Escape cancels: the session stays
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QVERIFY(!ui.store.tokens.isEmpty());

        // Confirming signs out: the session ends on the picker, where the tile stays with its lock
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(openSignOut());
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(ui.showsText(question));
        QQuickItem *confirm = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : ui.itemsWithText(QStringLiteral("Sign Out"))) {
                if (candidate->isVisible() && candidate->width() > 0
                    && candidate->metaObject()->indexOfMethod("click()") >= 0)
                    confirm = candidate;
            }
            return confirm != nullptr;
        }());
        // The picker state brings a page of its own: the users page of the session goes, with its menu
        const QPointer<QQuickItem> sessionPage = ui.item(QStringLiteral("userPickerPage"));
        QVERIFY(sessionPage);
        QVERIFY(QMetaObject::invokeMethod(confirm, "click"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::ChoosingUser);
        QTRY_VERIFY(!sessionPage);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        QTRY_VERIFY(ui.store.tokens.isEmpty());
        QCOMPARE(ui.controller.servers().size(), 1);
        QCOMPARE(ui.savedUsers().size(), 1);
        QVERIFY(!ui.savedUsers().constFirst().toMap().value(QStringLiteral("remembered")).toBool());
        QTRY_VERIFY((tile = ui.firstUserTile()) != nullptr);
        QTRY_VERIFY(Ui::itemIn(tile, QStringLiteral("userLock"))->isVisible());
        // Signed out, the tile has nothing left to sign out
        menu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(menu);
        ui.clickCenter(Ui::itemIn(tile, QStringLiteral("userMenuButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(!ui.item(QStringLiteral("userMenuSignOut"))->isVisible());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        // Choosing it asks for the password
        ui.clickCenter(tile);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
    }

    // The keyboard and a gamepad reach the pencil of the signed-in tile, which the list of tiles keeps out of the tab chain: Up or Tab from the tile, Return opens Change Picture, Down goes back to the tile and Tab on to Add User
    void theKeyboardReachesThePencilOfTheSignedInTile()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Bob")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
        QQuickItem *pencil = Ui::itemIn(tile, QStringLiteral("userEditPictureButton"));
        QQuickItem *addUser = ui.item(QStringLiteral("userAddButton"));
        QVERIFY(grid && pencil && addUser);
        QTRY_VERIFY(pencil->isVisible());
        grid->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(pencil->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(grid->hasActiveFocus());
        // Escape and Shift+Tab leave the pencil for its tile too, and the arrows of the list move nothing while it has the keyboard
        const int current = grid->property("currentIndex").toInt();
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(pencil->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTest::keyClick(ui.window, Qt::Key_End);
        QVERIFY(pencil->hasActiveFocus());
        QCOMPARE(grid->property("currentIndex").toInt(), current);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(grid->hasActiveFocus());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(pencil->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Backtab);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(pencil->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(addUser->hasActiveFocus());
        grid->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(grid->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(pencil->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QVERIFY(openedDialog(ui, QStringLiteral("profilePictureDialog")));
    }

    // The tile of the signed-in user on the users page of its session has the pencil of the picture, and the menu of the tile has Change Password…: for that user only, and only while the server lets it change its profile (an administrator always can); no other tile has them, nor has a picker nobody is signed in on
    void thePictureAndThePasswordAreOfferedOnTheSignedInTileOnly()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.openPickerWithTwoUsers());
        const auto pencil = [&ui](const QString &id) {
            QQuickItem *tile = ui.userTile(id);
            return tile ? Ui::itemIn(tile, QStringLiteral("userEditPictureButton")) : nullptr;
        };
        // The entries of the profile that the menu of a tile shows, opened through its button
        const auto profileEntries = [&ui](const QString &id) -> QStringList {
            QObject *menu = ui.popup(QStringLiteral("userMenu"));
            QQuickItem *tile = ui.userTile(id);
            QQuickItem *button =
                tile ? Ui::itemIn(tile, QStringLiteral("userMenuButton")) : nullptr;
            if (!menu || !button)
                return {QStringLiteral("no menu")};
            ui.clickCenter(button);
            if (!qWaitForScaled([menu] { return menu->property("opened").toBool(); }))
                return {QStringLiteral("the menu did not open")};
            QStringList shown;
            for (const QString &name : {QStringLiteral("userMenuChangePassword")}) {
                const QQuickItem *entry = ui.item(name);
                if (entry && entry->isVisible())
                    shown << name;
            }
            Ui::closeMenu(menu);
            return shown;
        };
        // The picture is changed from the pencil only: the menu has the password entry
        const QStringList both{QStringLiteral("userMenuChangePassword")};
        QVERIFY(!ui.item(QStringLiteral("userMenuChangePicture")));

        // Nobody is signed in: no tile has the pencil, and the menu has neither entry
        for (const QString &id : {kAliceId, kBobId}) {
            QQuickItem *button = pencil(id);
            QVERIFY(button);
            QVERIFY(!button->isVisible());
        }
        QCOMPARE(profileEntries(kBobId), QStringList());

        // Alice signs in and opens the users page: her tile has the pencil and Bob's has none
        ui.clickCenter(ui.userTile(kAliceId));
        QVERIFY(ui.reach(ConnectionController::Authenticated, QStringLiteral("homePage")));
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        QTRY_VERIFY(!ui.tabSwitching());
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("userPickerPage"));
        QTRY_VERIFY([&ui] {
            const QQuickItem *grid = ui.item(QStringLiteral("userPickerGrid"));
            return grid && grid->property("count").toInt() == 2;
        }());
        QTRY_VERIFY(pencil(kAliceId) && pencil(kAliceId)->isVisible());
        QVERIFY(pencil(kBobId) && !pencil(kBobId)->isVisible());
        QCOMPARE(accessibleNameOf(pencil(kAliceId)), QStringLiteral("Change Picture of Alice"));
        QCOMPARE(profileEntries(kAliceId), both);
        QCOMPARE(profileEntries(kBobId), QStringList());

        // The pencil opens the dialog of the picture, the entry of the menu the one of the password
        ui.clickCenter(pencil(kAliceId));
        QObject *pictureDialog = openedDialog(ui, QStringLiteral("profilePictureDialog"));
        QVERIFY(pictureDialog);
        QCOMPARE(pictureDialog->property("title").toString(), QStringLiteral("Change Picture"));
        QVERIFY(QMetaObject::invokeMethod(pictureDialog, "close"));
        QTRY_VERIFY(!pictureDialog->property("visible").toBool());
        QVERIFY(chooseFromTileMenu(ui, ui.userTile(kAliceId),
                                   QStringLiteral("userMenuChangePassword")));
        QObject *passwordDialog = openedDialog(ui, QStringLiteral("changePasswordDialog"));
        QVERIFY(passwordDialog);
        QCOMPARE(passwordDialog->property("title").toString(), QStringLiteral("Change Password"));
        QVERIFY(QMetaObject::invokeMethod(passwordDialog, "close"));
        QTRY_VERIFY(!passwordDialog->property("visible").toBool());

        // The server withdraws the right and a check of the session brings it to the page: the pencil and the entries go; the flag brings them back, and an administrator has them without it
        const auto setRights = [&ui](bool editProfile, bool administrator) {
            ui.server.canEditProfile = editProfile;
            ui.server.users[0].administrator = administrator;
            return ui.controller.playbackClient().verifySession();
        };
        QVERIFY(setRights(false, false));
        QTRY_VERIFY(!ui.controller.currentUserCanEditProfile());
        QTRY_VERIFY(!pencil(kAliceId)->isVisible());
        QCOMPARE(profileEntries(kAliceId), QStringList());
        QVERIFY(setRights(true, false));
        QTRY_VERIFY(pencil(kAliceId)->isVisible());
        QCOMPARE(profileEntries(kAliceId), both);
        QVERIFY(setRights(false, false));
        QTRY_VERIFY(!pencil(kAliceId)->isVisible());
        QVERIFY(setRights(false, true));
        QTRY_VERIFY(pencil(kAliceId)->isVisible());
        QCOMPARE(profileEntries(kAliceId), both);
    }

    // A picture set from the dialog of the pencil reaches the preview of the dialog, the tile of the users page, the avatar of the rail and the picker of the server through the session check that follows the upload; a file that is no image, and an upload the server refuses, say so in the dialog
    void aNewPictureReachesTheTileTheRailAndThePicker()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Bob")));
        // The record of the user is written once the keyring has taken the token
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QQuickItem *pencil = Ui::itemIn(tile, QStringLiteral("userEditPictureButton"));
        QVERIFY(pencil);
        QTRY_VERIFY(pencil->isVisible());
        ui.clickCenter(pencil);
        QObject *dialog = openedDialog(ui, QStringLiteral("profilePictureDialog"));
        QVERIFY(dialog);
        QQuickItem *preview = ui.item(QStringLiteral("profileAvatar"));
        QQuickItem *error = ui.item(QStringLiteral("profilePictureError"));
        QQuickItem *remove = ui.item(QStringLiteral("profileRemovePicture"));
        QQuickItem *choose = ui.item(QStringLiteral("profileChoosePicture"));
        // The picker builds its tiles again when the record of the user changes: the tile's avatar is looked up each time
        const auto tileAvatarSource = [&ui] {
            QQuickItem *current = ui.userTile(kBobId);
            const QQuickItem *avatar =
                current ? Ui::itemIn(current, QStringLiteral("userAvatar")) : nullptr;
            return avatar ? avatar->property("source").toUrl() : QUrl();
        };
        QVERIFY(preview && error && remove && choose);
        QVERIFY(Ui::itemIn(tile, QStringLiteral("userAvatar")));
        QCOMPARE(preview->property("name").toString(), QStringLiteral("Bob"));
        QVERIFY(preview->property("source").toUrl().isEmpty());
        QVERIFY(tileAvatarSource().isEmpty());
        QVERIFY(choose->isVisible() && choose->isEnabled());
        QVERIFY(!remove->isVisible());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const auto write = [&](const QString &name, const QByteArray &bytes) {
            QFile file(dir.filePath(name));
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size()
                       ? QUrl::fromLocalFile(file.fileName())
                       : QUrl();
        };
        // The file dialog cannot be driven offscreen: the dialog's own upload, with the file it would pick
        const auto upload = [&](const QUrl &file) {
            return QMetaObject::invokeMethod(dialog, "uploadPicture",
                                             Q_ARG(QVariant, QVariant::fromValue(file)));
        };
        QVERIFY(upload(write(QStringLiteral("notes.png"), QByteArray("not an image"))));
        QTRY_VERIFY(error->isVisible());
        QCOMPARE(error->property("text").toString(),
                 QStringLiteral("Choose a JPEG, PNG, or WebP image of at most 20 MiB"));
        QVERIFY(ui.server.userImageWrites.isEmpty());
        const QUrl picture = write(QStringLiteral("me.png"), kTinyPng);
        ui.server.userImageWriteStatus = 500;
        QVERIFY(upload(picture));
        QTRY_COMPARE(error->property("text").toString(),
                     QStringLiteral("The server did not accept the picture"));
        QVERIFY(preview->property("source").toUrl().isEmpty());
        ui.server.userImageWriteStatus = 204;
        QVERIFY(upload(picture));
        QTRY_VERIFY(!error->isVisible());
        QTRY_VERIFY(!preview->property("source").toUrl().isEmpty());
        QCOMPARE(ui.server.userImageUploadBodies.constLast(), kTinyPng);
        QVERIFY(preview->property("source").toUrl().query().contains(QStringLiteral("tag=avatar")));
        QTRY_VERIFY(!tileAvatarSource().isEmpty());
        QTRY_VERIFY(remove->isVisible());

        // Home brings the rail back, with the new picture
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        ui.clickCenter(ui.userTile(kBobId));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        const QQuickItem *rail = nullptr;
        QTRY_VERIFY((rail = ui.item(QStringLiteral("sidebarUserButtonAvatar"))) != nullptr);
        QTRY_VERIFY(!rail->property("source").toUrl().isEmpty());
        // The picker of the server shows it too
        ui.controller.switchUser();
        QVERIFY(ui.reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage")));
        QQuickItem *pickerTile = nullptr;
        QTRY_VERIFY((pickerTile = ui.userTile(kBobId)) != nullptr);
        QQuickItem *pickerAvatar = Ui::itemIn(pickerTile, QStringLiteral("userAvatar"));
        QVERIFY(pickerAvatar);
        QTRY_VERIFY(!pickerAvatar->property("source").toUrl().isEmpty());
    }

    // Remove Picture… asks first, in the dialog itself: Cancel keeps the picture and sends nothing, Remove takes it off the server and the preview shows the initials again
    void removePictureAsksFirstInTheDialog()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QQuickItem *pencil = Ui::itemIn(tile, QStringLiteral("userEditPictureButton"));
        QVERIFY(pencil);
        QTRY_VERIFY(pencil->isVisible());
        ui.clickCenter(pencil);
        QObject *dialog = openedDialog(ui, QStringLiteral("profilePictureDialog"));
        QVERIFY(dialog);
        QQuickItem *remove = ui.item(QStringLiteral("profileRemovePicture"));
        QQuickItem *choose = ui.item(QStringLiteral("profileChoosePicture"));
        QQuickItem *question = ui.item(QStringLiteral("profileRemoveConfirm"));
        QQuickItem *preview = ui.item(QStringLiteral("profileAvatar"));
        QObject *confirm = ui.popup(QStringLiteral("confirmRemovePicture"));
        QObject *cancel = ui.popup(QStringLiteral("cancelRemovePicture"));
        QVERIFY(remove && choose && question && preview && confirm && cancel);
        // Alice has a picture
        QTRY_VERIFY(remove->isVisible());
        QTRY_VERIFY(!preview->property("source").toUrl().isEmpty());
        QVERIFY(!question->isVisible());
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(question->isVisible());
        QCOMPARE(question->property("text").toString(),
                 QStringLiteral("Remove your picture from the server? No Jellyfin app shows it any "
                                "more"));
        // The two buttons wait for the answer
        QVERIFY(!remove->isEnabled());
        QVERIFY(!choose->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(cancel, "trigger"));
        QTRY_VERIFY(!question->isVisible());
        QTRY_VERIFY(remove->isEnabled() && choose->isEnabled());
        QTest::qWait(100);
        QVERIFY(ui.server.userImageWrites.isEmpty());
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(!preview->property("source").toUrl().isEmpty());

        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(question->isVisible());
        QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
        QTRY_COMPARE(ui.server.userImageWrites.size(), 1);
        QVERIFY(ui.server.userImageWrites.constFirst().startsWith("DELETE "));
        QTRY_VERIFY(preview->property("source").toUrl().isEmpty());
        QTRY_VERIFY(!remove->isVisible());
        QVERIFY(!question->isVisible());
        QVERIFY(!ui.item(QStringLiteral("profilePictureError"))->isVisible());
        QVERIFY(dialog->property("opened").toBool());
    }

    // The new password must be typed twice alike, an administrator's may not be empty, and a wrong current password says that wrong attempts can disable the account; the session and the dialog stay, and the fields keep no password after an answer, nor once the dialog is closed
    void changePasswordChecksTheConfirmationAndReportsAWrongPassword()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QVERIFY(chooseFromTileMenu(ui, tile, QStringLiteral("userMenuChangePassword")));
        QObject *dialog = openedDialog(ui, QStringLiteral("changePasswordDialog"));
        QVERIFY(dialog);
        QCOMPARE(dialog->property("title").toString(), QStringLiteral("Change Password"));
        QQuickItem *current = ui.item(QStringLiteral("profileCurrentPassword"));
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QQuickItem *confirm = ui.item(QStringLiteral("profileConfirmPassword"));
        QObject *change = ui.popup(QStringLiteral("profileChangePassword"));
        QQuickItem *warning = ui.item(QStringLiteral("profilePasswordWarning"));
        QQuickItem *result = ui.item(QStringLiteral("profilePasswordResult"));
        QQuickItem *note = ui.item(QStringLiteral("profilePasswordSignOut"));
        QVERIFY(current && fresh && confirm && change && warning && result && note);
        QTRY_VERIFY(current->hasActiveFocus());
        QVERIFY(current->isVisible());
        QCOMPARE(change->property("text").toString(), QStringLiteral("Change Password"));
        QVERIFY(!change->property("enabled").toBool());
        QVERIFY(!warning->isVisible());
        QVERIFY(!result->isVisible());
        // The dialog says beforehand what the change does on this device and on the others
        QVERIFY(note->isVisible());
        QCOMPARE(note->property("text").toString(),
                 QStringLiteral("After the change this device signs you out and asks for the new "
                                "password. Other devices have to sign in again"));
        // The fixture user is an administrator: no empty password
        current->setProperty("text", QStringLiteral("old"));
        QTRY_VERIFY(warning->isVisible());
        QCOMPARE(warning->property("text").toString(),
                 QStringLiteral("An administrator account needs a password"));
        QVERIFY(!change->property("enabled").toBool());
        fresh->setProperty("text", QStringLiteral("one"));
        confirm->setProperty("text", QStringLiteral("two"));
        QTRY_COMPARE(warning->property("text").toString(),
                     QStringLiteral("The new passwords do not match"));
        QVERIFY(warning->isVisible());
        QVERIFY(!change->property("enabled").toBool());
        confirm->setProperty("text", QStringLiteral("one"));
        QTRY_VERIFY(!warning->isVisible());
        QTRY_VERIFY(change->property("enabled").toBool());
        ui.server.passwordChangeStatus = 403;
        QVERIFY(QMetaObject::invokeMethod(change, "trigger"));
        QTRY_VERIFY(result->isVisible());
        QCOMPARE(result->property("text").toString(),
                 QStringLiteral("The current password is wrong. Too many wrong attempts can "
                                "disable the account"));
        QCOMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QStringLiteral("old"));
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QStringLiteral("one"));
        for (const QQuickItem *field : {current, fresh, confirm})
            QVERIFY(field->property("text").toString().isEmpty());
        // The session and the dialog stay, with the keys in the first field again, and nothing says that the password changed
        QCOMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QVERIFY(!ui.store.tokens.isEmpty());
        QVERIFY(dialog->property("opened").toBool());
        QVERIFY(!warning->isVisible());
        QTRY_VERIFY(current->hasActiveFocus());
        QVERIFY(!ui.showsText(QStringLiteral("Password changed. Sign in with the new password")));

        // Typed and left: nothing of it waits on return, and the answer of the last time is gone
        fresh->setProperty("text", QStringLiteral("second"));
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QVERIFY(fresh->property("text").toString().isEmpty());
        QVERIFY(chooseFromTileMenu(ui, ui.userTile(ui.controller.currentUserId()),
                                   QStringLiteral("userMenuChangePassword")));
        QVERIFY(openedDialog(ui, QStringLiteral("changePasswordDialog")) == dialog);
        QVERIFY(fresh->property("text").toString().isEmpty());
        QVERIFY(!result->isVisible());
    }

    // A user who is no administrator may leave the new password empty, which removes the password: the dialog says so before the change is sent
    void anEmptyNewPasswordWarnsThatItRemovesThePassword()
    {
        Ui ui(m_home->path());
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QVERIFY(chooseFromTileMenu(ui, tile, QStringLiteral("userMenuChangePassword")));
        // The sign-out that follows the change destroys the page and its dialog
        const QPointer<QObject> dialog = openedDialog(ui, QStringLiteral("changePasswordDialog"));
        QVERIFY(dialog);
        QQuickItem *current = ui.item(QStringLiteral("profileCurrentPassword"));
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QObject *change = ui.popup(QStringLiteral("profileChangePassword"));
        QQuickItem *warning = ui.item(QStringLiteral("profilePasswordWarning"));
        QVERIFY(current && fresh && change && warning);
        QTRY_VERIFY(current->hasActiveFocus());
        QVERIFY(!warning->isVisible());
        current->setProperty("text", QStringLiteral("old"));
        QTRY_VERIFY(warning->isVisible());
        QCOMPARE(warning->property("text").toString(),
                 QStringLiteral("Leaving the new password empty removes the password"));
        QVERIFY(change->property("enabled").toBool());
        fresh->setProperty("text", QStringLiteral("one"));
        QTRY_VERIFY(!warning->isVisible());
        QVERIFY(!change->property("enabled").toBool());
        fresh->setProperty("text", QString());
        QTRY_VERIFY(warning->isVisible());
        QVERIFY(change->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(change, "trigger"));
        QTRY_COMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QStringLiteral("old"));
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QString());
        // The change signs the account out of the device, and the dialog goes with the session
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(dialog.isNull() || !dialog->property("visible").toBool());
    }

    // An account without a password sets one: the entry of the menu and the dialog say Set Password, there is no current password to type, and Return in the last field sends the change
    void anAccountWithoutAPasswordSetsOne()
    {
        Ui ui(m_home->path());
        ui.server.hasPassword = false;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QObject *menu = ui.popup(QStringLiteral("userMenu"));
        QQuickItem *button = Ui::itemIn(tile, QStringLiteral("userMenuButton"));
        QVERIFY(menu && button);
        ui.clickCenter(button);
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = ui.item(QStringLiteral("userMenuChangePassword"));
        QVERIFY(entry && entry->isVisible());
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Set Password…"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QObject *dialog = openedDialog(ui, QStringLiteral("changePasswordDialog"));
        QVERIFY(dialog);
        QCOMPARE(dialog->property("title").toString(), QStringLiteral("Set Password"));
        QQuickItem *current = ui.item(QStringLiteral("profileCurrentPassword"));
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QQuickItem *confirm = ui.item(QStringLiteral("profileConfirmPassword"));
        QObject *change = ui.popup(QStringLiteral("profileChangePassword"));
        QVERIFY(current && fresh && confirm && change);
        QVERIFY(!current->isVisible());
        QTRY_VERIFY(fresh->hasActiveFocus());
        QCOMPARE(change->property("text").toString(), QStringLiteral("Set Password"));
        fresh->setProperty("text", QStringLiteral("first one"));
        confirm->setProperty("text", QStringLiteral("first one"));
        QTRY_VERIFY(change->property("enabled").toBool());
        confirm->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(confirm->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject body =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(body.value(QStringLiteral("CurrentPw")).toString(), QString());
        QCOMPARE(body.value(QStringLiteral("NewPw")).toString(), QStringLiteral("first one"));
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
    }

    // A changed password signs the account out of this device and keeps its queue: the sign-in page of the account opens with its name, and the users page says in a notification that the new password is wanted; the new password signs in under the same name, and the queue comes back
    void aChangedPasswordSignsTheAccountOutAndAsksForTheNewOne()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signInAsUser(QStringLiteral("Alice")));
        QTRY_COMPARE(ui.savedUsers().size(), 1);
        // A queue that the sign-out must not take away
        auto *queue = ui.controller.queue();
        queue->setSaveDelay(std::chrono::milliseconds(20));
        QVERIFY(queue->add(kMovieId, Kinefin::PlayQueue::Last));
        const QString queuesPath =
            m_home->filePath(QStringLiteral("data/kinefin/profiles/default/queues"));
        const auto queueFiles = [&] {
            return QDir(queuesPath).entryList({QStringLiteral("*.json")}, QDir::Files);
        };
        QTRY_COMPARE(queueFiles().size(), 1);
        QVERIFY(!ui.store.tokens.isEmpty());

        QQuickItem *tile = openSessionUsersPage(ui);
        QVERIFY(tile);
        QVERIFY(chooseFromTileMenu(ui, tile, QStringLiteral("userMenuChangePassword")));
        // The sign-out that follows the change destroys the page and its dialog
        const QPointer<QObject> dialog = openedDialog(ui, QStringLiteral("changePasswordDialog"));
        QVERIFY(dialog);
        QQuickItem *current = ui.item(QStringLiteral("profileCurrentPassword"));
        QQuickItem *fresh = ui.item(QStringLiteral("profileNewPassword"));
        QQuickItem *confirm = ui.item(QStringLiteral("profileConfirmPassword"));
        QObject *change = ui.popup(QStringLiteral("profileChangePassword"));
        QVERIFY(current && fresh && confirm && change);
        current->setProperty("text", QStringLiteral("old password"));
        fresh->setProperty("text", QStringLiteral("new password"));
        confirm->setProperty("text", QStringLiteral("new password"));
        QTRY_VERIFY(change->property("enabled").toBool());
        const int logins = ui.server.successfulLogins;
        QVERIFY(QMetaObject::invokeMethod(change, "trigger"));
        QTRY_COMPARE(ui.server.passwordChanges.size(), 1);
        const QJsonObject changeBody =
            QJsonDocument::fromJson(ui.server.passwordChanges.constFirst().second).object();
        QCOMPARE(changeBody.value(QStringLiteral("CurrentPw")).toString(),
                 QStringLiteral("old password"));
        QCOMPARE(changeBody.value(QStringLiteral("NewPw")).toString(),
                 QStringLiteral("new password"));

        // The account is signed out of the device: the sign-in page of that account, its name fixed, with the keys in the password
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        QTRY_VERIFY(dialog.isNull() || !dialog->property("visible").toBool());
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("Password changed. Sign in with the new password")));
        QTRY_VERIFY(ui.store.tokens.isEmpty());
        QCOMPARE(ui.savedUsers().size(), 1);
        QVERIFY(!ui.savedUsers().constFirst().toMap().value(QStringLiteral("remembered")).toBool());
        QQuickItem *fixed = ui.item(QStringLiteral("usernameFixed"));
        QQuickItem *field = ui.item(QStringLiteral("usernameField"));
        QQuickItem *password = ui.item(QStringLiteral("passwordField"));
        QVERIFY(fixed && field && password);
        QTRY_VERIFY(fixed->isVisible());
        QCOMPARE(fixed->property("text").toString(), QStringLiteral("Alice"));
        QVERIFY(!field->isVisible());
        QCOMPARE(field->property("text").toString(), QStringLiteral("Alice"));
        QTRY_VERIFY(password->hasActiveFocus());
        QVERIFY(password->property("text").toString().isEmpty());
        // The saved queue stays on disk
        QCOMPARE(queueFiles().size(), 1);

        // The new password signs in under the same name, and the queue is back
        ui.type(QStringLiteral("pw2"));
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QCOMPARE(ui.server.successfulLogins, logins + 1);
        const QJsonObject login = QJsonDocument::fromJson(ui.server.lastLoginBody).object();
        QCOMPARE(login.value(QStringLiteral("Username")).toString(), QStringLiteral("Alice"));
        QCOMPARE(login.value(QStringLiteral("Pw")).toString(), QStringLiteral("pw2"));
        QTRY_COMPARE(queue->count(), 1);
    }

    void switchServerKeepsTheSessionAndReturnsToTheServers()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Switch Server is on the users page the avatar opens
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QQuickItem *switchServer = nullptr;
        QTRY_VERIFY((switchServer = ui.item(QStringLiteral("userSwitchServerButton"))) != nullptr
                    && switchServer->isVisible());
        ui.clickCenter(switchServer);
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_VERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
        // The session of the server stays: a start finds it again without a password
        QVERIFY(!ui.store.tokens.isEmpty());
        QCOMPARE(ui.controller.servers().size(), 1);
        ui.controller.start();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Authenticated);
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
    }

    void lossOfTheSessionReturnsToSignIn()
    {
        Ui ui(m_home->path());
        ui.server.generatedItemTotal = 20;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        // The token stops working: the next call ends the session and the stack returns to sign-in
        ui.server.denyViews = true;
        ui.controller.reloadLibraries();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::NeedsLogin);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryPage")) == nullptr);
        QVERIFY(ui.item(QStringLiteral("homePage")) == nullptr);
        QCOMPARE(ui.controller.movies()->status(), Kinefin::LibraryItemsModel::Idle);
        QCOMPARE(ui.controller.homeRows()->rowCount(), 0);
        // The sign-in page shows the avatars of the users of the server, so the origin stays until the connection is dropped
        QVERIFY(!ui.origin->get().isEmpty());
        ui.controller.cancel();
        QTRY_VERIFY(ui.origin->get().isEmpty());
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiSignIn>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_sign_in.moc"
