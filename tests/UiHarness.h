// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Shared harness of the UI tests (tests/test_ui_*.cpp): the real Main.qml of the application, loaded from the QML module offscreen against the fake server. Any QML warning fails a test except Kirigami's own noise (the same list as tests/shell_smoke.py: keep them in step)
#pragma once

#include "FakeJellyfin.h"
#include "MemoryTokenStore.h"

#include "app/BlurHashImageProvider.h"
#include "app/ColorSchemeSetting.h"
#include "app/ConnectionController.h"
#include "app/HdrOutput.h"
#include "app/ImageNetworkFactory.h"
#include "app/PipSurface.h"
#include "downloads/DownloadStore.h"
#include "imagecache/ImageOrigin.h"
#include "integration/RemoteInputServer.h"
#include "models/SearchModel.h"
#include "player/PlayerController.h"
#include "player/ThemeMediaController.h"
#include "settings/ClientSettings.h"
#include "syncplay/SyncPlayController.h"

#include <KLocalizedQmlContext>

#include <QApplication>
#include <QClipboard>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QDBusUnixFileDescriptor>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QFontMetricsF>
#include <QGuiApplication>
#include <QImage>
#include <QJSValue>
#include <QJsonArray>
#include <QKeySequence>
#include <QLocale>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlContext>
#include <QQmlIncubator>
#include <QQmlListReference>
#include <QQmlProperty>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QScopeGuard>
#include <QSet>
#include <QStyleHints>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <QtTest/QtTest>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <functional>

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

using Kinefin::ConnectionController;

// Qt's QTRY_* wait 5000 ms; these wait as long, scaled (kTimeoutScale below)
#undef QTRY_VERIFY
#undef QTRY_VERIFY2
#undef QTRY_COMPARE
#define QTRY_VERIFY(expr) QTRY_VERIFY_WITH_TIMEOUT((expr), scaled(5000))
#define QTRY_VERIFY2(expr, messageExpression)                                                      \
    QTRY_VERIFY2_WITH_TIMEOUT((expr), (messageExpression), scaled(5000))
#define QTRY_COMPARE(actual, expected) QTRY_COMPARE_WITH_TIMEOUT((actual), (expected), scaled(5000))

namespace {
// Every wait of the UI tests scales with KINEFIN_TEST_TIMEOUT_SCALE (integer 1 to 10, default 1): a CI runner is several times slower than a development machine
const int kTimeoutScale =
    std::clamp(qEnvironmentVariableIntValue("KINEFIN_TEST_TIMEOUT_SCALE"), 1, 10);

inline int scaled(int ms)
{
    return ms * kTimeoutScale;
}

template <typename Predicate> bool qWaitForScaled(Predicate &&predicate, int timeoutMs = 5000)
{
    return QTest::qWaitFor(std::forward<Predicate>(predicate), scaled(timeoutMs));
}

QStringList gWarnings;
// The message handler also runs on QML's network thread
QMutex gWarningsMutex;
QtMessageHandler gPreviousHandler = nullptr;

const QStringList kKnownNoise = {
    // Kirigami's PageRow warns about pushed pages in the offscreen test environment
    QStringLiteral("Created graphical object was not placed in the graphics scene"),
    // The animation driver of a window destroyed while a page slide is settling is stopped once too often (Qt 6.11.2, offscreen)
    QStringLiteral("QUnifiedTimer::stopAnimationDriver: driver is not running"),
    // The offscreen platform has no window stacking: the return from picture in picture raises the main window
    QStringLiteral("This plugin does not support raise()"),
    // The offscreen platform cannot hand size hints on: the picture-in-picture window's minimum height follows the video's shape
    QStringLiteral("This plugin does not support propagateSizeHints()"),
    // The thumbnails of the offers on the online images page are provider URLs (the fixture's): a test has no provider to answer them, and the image reports the failure whatever it is (no network, or the real site's 404)
    QStringLiteral("QQuickImage: Error transferring https://"),
    // KIconTheme looks for the compiled breeze-icons resource the first time the desktop style draws an icon; inferred: the Fedora build image has no such resource file and the icons come from /usr/share/icons/breeze
    QStringLiteral("Icon theme \"breeze-internal\" not found"),
    // Qt's own: a list view whose model resets while a delegate is still being created asynchronously cancels that index against the new, empty count ("index out range 13 0"); seen in the message box, search and Favorites tests, harmless since the view drops the delegate either way
    QStringLiteral("DelegateModel::cancel: index out range"),
    // Qt's accounting of an incubation cancelled at teardown, reported after the assertions of the test: it does not reflect the behaviour of the app; deliberately not in tests/shell_smoke.py, which runs the real app
    QStringLiteral("items in the process of being created at engine destruction."),
    // KDE's text fields ask Sonnet for a spell checker; the offscreen test image has no speller backend, which is not the app's behaviour
    QStringLiteral("Sonnet: No speller backends available!"),
};

// True when the item cannot show markup: Qt Quick Text in plain format, or what the desktop style puts in a ComboBox instead (QStyle paints the text as it is, and the text field it keeps for editing never renders markup; neither has a text format)
inline bool showsPlainText(const QQuickItem *label)
{
    if (label->inherits("KQuickStyleItem") || label->inherits("QQuickTextInput"))
        return true;
    return label->inherits("QQuickText")
           && label->property("textFormat").toInt() == int(Qt::PlainText);
}

inline void collectWarnings(QtMsgType type, const QMessageLogContext &context,
                            const QString &message)
{
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) {
        bool noise = false;
        for (const QString &known : kKnownNoise)
            noise = noise || message.contains(known);
        if (!noise) {
            QMutexLocker locker(&gWarningsMutex);
            gWarnings.append(message);
        }
    }
    if (gPreviousHandler)
        gPreviousHandler(type, context, message);
}

// A translucent colour as it shows over an opaque one
inline QColor shownOver(const QColor &top, const QColor &bottom)
{
    const auto mix = [&top](double front, double back) {
        return front * top.alphaF() + back * (1 - top.alphaF());
    };
    return QColor::fromRgbF(mix(top.redF(), bottom.redF()), mix(top.greenF(), bottom.greenF()),
                            mix(top.blueF(), bottom.blueF()));
}

// The WCAG 2 contrast ratio of two opaque colours
inline double contrastRatio(const QColor &a, const QColor &b)
{
    const auto luminance = [](const QColor &colour) {
        const auto channel = [](double value) {
            return value <= 0.04045 ? value / 12.92 : std::pow((value + 0.055) / 1.055, 2.4);
        };
        return 0.2126 * channel(colour.redF()) + 0.7152 * channel(colour.greenF())
               + 0.0722 * channel(colour.blueF());
    };
    const double first = luminance(a);
    const double second = luminance(b);
    return (std::max(first, second) + 0.05) / (std::min(first, second) + 0.05);
}

inline QList<QQuickItem *> allItems(QQuickItem *root)
{
    QList<QQuickItem *> items;
    if (!root)
        return items;
    items.append(root);
    for (QQuickItem *child : root->childItems())
        items.append(allItems(child));
    return items;
}

inline QString address(const FakeJellyfin &server)
{
    return server.url(QStringLiteral("/jellyfin")).toString();
}

const QString kMovies = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd01");
const QString kSciFi = QStringLiteral("aa00000000000000000000000000ff01");
const QString kMovieId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
const QString kSeriesId = QStringLiteral("aa11bb22cc33dd44ee55ff6677889900");
const QString kSeasonId = QStringLiteral("11aa22bb33cc44dd55ee66ff778899aa");
const QString kEpisodeId = QStringLiteral("b1b2c3d4e5f64788990a1b2c3d4e5f60");
const QString kBoxSetId = QStringLiteral("bb11cc22dd33ee44ff5566778899aabb");
const QString kPlayedMovieId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e01");
const QString kShowCardId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e02");
const QString kOldMovieId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e03");
const QString kMovies2 = QStringLiteral("e2a1aa11a8d94b5c999a25cf59abcd02");
const QString kSeries = QStringLiteral("7f1b8f4b3e2148c5a8f2b7c9d0e1f2a3");
const QString kCollections = QStringLiteral("cc11dd22ee33ff4455667788990011aa");
const QString kMusic = QStringLiteral("dd11ee22ff33aa4455667788990011bb");
const QString kAliceId = QStringLiteral("a11ce000a11ce000a11ce000a11ce000");
const QString kBobId = QStringLiteral("b0b00000b0b00000b0b00000b0b00000");
const QString kHiddenId = QStringLiteral("c0ffee00c0ffee00c0ffee00c0ffee00");
const QString kHostileName = QStringLiteral("<b>x</b>");

inline QJsonObject fixtureObject(const QString &name)
{
    return QJsonDocument::fromJson(fixture(name))
        .object()
        .value(QStringLiteral("Items"))
        .toArray()
        .first()
        .toObject();
}

// The fixture movie under another id, with some of its fields and of its user data replaced
inline QJsonObject cardItem(const QString &id, const QJsonObject &fields = {},
                            const QJsonObject &userData = {})
{
    QJsonObject item = fixtureObject(QStringLiteral("movie_item"));
    item.insert(QStringLiteral("Id"), id);
    for (auto it = fields.begin(); it != fields.end(); ++it)
        item.insert(it.key(), it.value());
    QJsonObject data = item.value(QStringLiteral("UserData")).toObject();
    for (auto it = userData.begin(); it != userData.end(); ++it)
        data.insert(it.key(), it.value());
    item.insert(QStringLiteral("UserData"), data);
    return item;
}

inline QByteArray envelope(const QJsonArray &items)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("Items"), items},
                                     {QStringLiteral("TotalRecordCount"), items.size()}})
        .toJson(QJsonDocument::Compact);
}

// Everything a signed-in window needs: the fake server, the controller with its token store, the settings, the image fetcher and the engine with the real Main.qml (declared last, so it is destroyed first)
struct Ui {
    explicit Ui(const QString &root)
        : settings(root + QStringLiteral("/kinefin.conf")),
          controller(QStringLiteral("default"), QStringLiteral("ui-test-device"),
                     QStringLiteral("0.0.1"), &store),
          groupPlayer(controller.playbackClient(), *controller.queue(), settings, QString()),
          syncPlay(controller.playbackClient(), *controller.socket(), groupPlayer),
          themeMedia(controller.playbackClient(), settings, {QStringLiteral("ao=null")}),
          origin(std::make_shared<Kinefin::ImageOrigin>()),
          imageFactory(origin, root + QStringLiteral("/images"))
    {
        controller.setImageOrigin(origin);
    }

    // Lets the engine finish creating the items of a page pushed a moment ago before it is torn down (Qt warns otherwise); the fixed wait is for a window that is already gone, where settle() returns at once
    ~Ui()
    {
        QTest::qWait(300);
        settle();
    }

    // Waits until no item is being created for a few polls in a row: a page replaced or a window closed while it was still being built leaves Qt with a creation it never finishes, and it warns about it when the engine goes
    void settle()
    {
        const QQmlIncubationController *incubation = engine.incubationController();
        QElapsedTimer timer;
        timer.start();
        int quiet = 0;
        while (quiet < 5 && timer.elapsed() < scaled(10000)) {
            QTest::qWait(20);
            quiet = incubation && incubation->incubatingObjectCount() > 0 ? 0 : quiet + 1;
        }
    }

    // Loads Main.qml; true when a window came up
    bool load()
    {
        if (!server.listen())
            return false;
        // The Favorites row is off here so that the rows and the Items requests stay as the other tests count them; the tests of the row switch it on
        settings.setValue(QStringLiteral("library"), QStringLiteral("home.favorites"), false);
        engine.setNetworkAccessManagerFactory(&imageFactory);
        engine.addImageProvider(QStringLiteral("blurhash"), new Kinefin::BlurHashImageProvider);
        KLocalization::setupLocalizedContext(&engine);
        engine.setInitialProperties(
            {{QStringLiteral("connection"), QVariant::fromValue(&controller)},
             {QStringLiteral("settings"), QVariant::fromValue(&settings)},
             {QStringLiteral("syncPlay"), QVariant::fromValue(&syncPlay)},
             {QStringLiteral("themeMedia"), QVariant::fromValue(&themeMedia)},
             {QStringLiteral("startupWindowMode"), QStringLiteral("windowed")}});
        engine.loadFromModule(QStringLiteral("org.kde.kinefin"), QStringLiteral("Main"));
        if (engine.rootObjects().isEmpty())
            return false;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
        // The startup cover takes every click until the shell is ready: the tests click as a user would, once it is gone
        return window && QTest::qWaitForWindowExposed(window)
               && qWaitForScaled([this] { return !window->property("startupVisible").toBool(); },
                                 5000);
    }

    // The fixture movie everywhere: in the library grid, in Continue Watching and behind the details route; `movie_item_versions` is the same movie with two versions (the first source's id is the item's)
    void serveMovie(const QString &fixtureName = QStringLiteral("movie_item"))
    {
        const QJsonObject movie = QJsonDocument::fromJson(fixture(fixtureName))
                                      .object()
                                      .value(QStringLiteral("Items"))
                                      .toArray()
                                      .first()
                                      .toObject();
        server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{movie}));
        server.listingRawBody.insert(QStringLiteral("Resume"), envelope(QJsonArray{movie}));
    }

    // Search results by type, and the fixture movie behind the details route; the debounce is short
    void serveSearch()
    {
        serveMovie();
        server.itemsByType.insert(QStringLiteral("Movie"), QStringLiteral("items_page"));
        server.itemsByType.insert(QStringLiteral("Series"), QStringLiteral("search_series"));
        server.itemsByType.insert(QStringLiteral("Episode"), QStringLiteral("episodes_page"));
        server.itemsByType.insert(QStringLiteral("BoxSet"), QStringLiteral("boxset_children"));
        controller.search()->setDebounceInterval(30);
    }

    // The views of the server in place of the fixture's: the given (id, name, collection type) triples
    void serveViews(const QList<std::array<QString, 3>> &views)
    {
        QJsonArray items;
        for (const auto &view : views)
            items.append(QJsonObject{{QStringLiteral("Id"), view[0]},
                                     {QStringLiteral("Name"), view[1]},
                                     {QStringLiteral("CollectionType"), view[2]}});
        server.viewsRawBody = envelope(items);
    }

    // Two movies libraries (the second one named `second`) and the series one
    void serveTwoMovieLibraries(const QString &second = QStringLiteral("Films"))
    {
        serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                    {kMovies2, second, QStringLiteral("movies")},
                    {kSeries, QStringLiteral("Series"), QStringLiteral("tvshows")}});
    }

    // Types ASCII text into whatever has the focus, one key at a time
    void type(const QString &text)
    {
        for (const QChar c : text)
            QTest::keyClick(window, c.toLatin1());
    }

    // Ctrl+F from the signed-in window, then the search popup with its field in focus; null when it did not come up
    QQuickItem *openSearchPopup()
    {
        QTest::keyClick(window, Qt::Key_F, Qt::ControlModifier);
        QQuickItem *field = nullptr;
        if (!qWaitForScaled(
                [&] {
                    field = item(QStringLiteral("searchField"));
                    return searchPopupOpen() && field && field->hasActiveFocus();
                },
                5000))
            return nullptr;
        return field;
    }

    // The search popup: it is no item, so it is found among the QObject children of the window
    QObject *searchPopup() const { return popup(QStringLiteral("searchPopup")); }
    bool searchPopupOpen() const
    {
        const QObject *searchPopup = this->searchPopup();
        return searchPopup && searchPopup->property("opened").toBool();
    }
    // Closes the popup with Escape and waits for its exit transition: a popup still fading out blocks the shortcuts of the window
    bool closeSearchPopup()
    {
        QTest::keyClick(window, Qt::Key_Escape);
        return qWaitForScaled(
            [this] {
                const QObject *searchPopup = this->searchPopup();
                return searchPopup && !searchPopup->property("visible").toBool();
            },
            5000);
    }

    // A series with its season and episodes: the series, the season, the episodes of the fixture page and each episode behind the details route
    void serveShow()
    {
        for (const auto &[id, name] : {std::pair{kSeriesId, QStringLiteral("series_item")},
                                       std::pair{kSeasonId, QStringLiteral("season_item")},
                                       std::pair{kBoxSetId, QStringLiteral("boxset_item")}})
            server.itemsById.insert(
                id, QJsonDocument(fixtureObject(name)).toJson(QJsonDocument::Compact));
        QJsonObject episode = fixtureObject(QStringLiteral("episode_item"));
        server.itemsById.insert(episode.value(QStringLiteral("Id")).toString(),
                                QJsonDocument(episode).toJson(QJsonDocument::Compact));
        episode.insert(QStringLiteral("Id"), kEpisodeId);
        episode.insert(QStringLiteral("Name"), QStringLiteral("The Silent Sea"));
        server.itemsById.insert(kEpisodeId, QJsonDocument(episode).toJson(QJsonDocument::Compact));
        server.listingRawBody.insert(QStringLiteral("Items"),
                                     fixture(QStringLiteral("boxset_children")));
    }

    // Five played episodes of the fixture season, queued in order
    void fillQueue()
    {
        serveShow();
        server.generatedEpisodeTotal = 5;
        server.generatedEpisodesPlayed = 5;
        controller.queue()->add(kSeasonId, Kinefin::PlayQueue::Last);
    }

    // Scrolls the page so the item sits a little under the top of the view, then clicks it
    void revealAndClick(QQuickItem *page, QQuickItem *target)
    {
        // A click that worked may take the page away with the target: a later turn finds nothing to reveal
        const QPointer<QQuickItem> pageGuard(page);
        const QPointer<QQuickItem> targetGuard(target);
        auto *flickable = page->property("flickable").value<QQuickItem *>();
        // The Settings page scrolls its form in a plain scroll view and has no such property
        if (!flickable)
            flickable = enclosingFlickable(target);
        if (!flickable)
            return;
        const qreal itemTop = target->mapToScene(QPointF(0, 0)).y();
        const qreal viewTop = flickable->mapToScene(QPointF(0, 0)).y();
        flickable->setProperty("contentY",
                               flickable->property("contentY").toReal() + itemTop - viewTop - 100);
        QTest::qWait(100);
        // The click waits for the column to settle too, and the layout may move meanwhile: settle first, so the position checked is the one clicked
        if (!qWaitForScaled([this] { return columnSettled(); }, 1000) || !pageGuard || !targetGuard)
            return;
        // Under load the layout may still move after the reveal: a target outside the window gets no
        // click (Qt would log the dropped event), the caller tries again
        const QPointF center =
            target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
        if (center.x() < 0 || center.y() < 0 || center.x() >= window->width()
            || center.y() >= window->height())
            return;
        clickCenter(target);
    }

    // Reveals and clicks again until `done` holds: under load the layout may still move after the first reveal and the click lands beside its target. A click that worked may take the target away while the page still leaves: then only `done` is waited for
    bool revealAndClickUntil(QQuickItem *page, QQuickItem *target,
                             const std::function<bool()> &done, int timeoutMs = 8000)
    {
        const QPointer<QQuickItem> pageGuard(page);
        const QPointer<QQuickItem> targetGuard(target);
        QElapsedTimer timer;
        timer.start();
        while (!done()) {
            if (timer.elapsed() > scaled(timeoutMs))
                return false;
            if (pageGuard && targetGuard)
                revealAndClick(pageGuard, targetGuard);
            QTest::qWait(250);
        }
        return true;
    }

    // The details page in front: the last page of the stack
    QQuickItem *currentDetails() const
    {
        auto *stack = window->property("pageStack").value<QObject *>();
        return stack ? stack->property("currentItem").value<QQuickItem *>() : nullptr;
    }
    int stackDepth() const
    {
        auto *stack = window->property("pageStack").value<QObject *>();
        return stack ? stack->property("depth").toInt() : -1;
    }

    // A session that starts on the sign-in keeps that page until its libraries are listed: a test that holds the libraries back waits for Home as long as the deadline of that wait (8 s) plus a margin
    bool signIn(int homeTimeoutMs = 10000)
    {
        controller.connectTo(address(server));
        if (!qWaitForScaled(
                [this] { return controller.state() == ConnectionController::NeedsLogin; }, 10000))
            return false;
        controller.login(QStringLiteral("fixture-user"), QStringLiteral("fixture-password"));
        return qWaitForScaled(
                   [this] { return controller.state() == ConnectionController::Authenticated; },
                   10000)
               && qWaitForScaled([this] { return item(QStringLiteral("homePage")) != nullptr; },
                                 homeTimeoutMs)
               && pageMotionEnded();
    }

    // The page of a new state fades in with the window's tab motion, and the shell hands the keyboard to the page in front while it runs: a test acts once it has ended
    bool pageMotionEnded()
    {
        return qWaitForScaled([this] { return !window->property("tabSwitching").toBool(); }, 10000);
    }

    // The user table of the fake server: Alice with an avatar and a second user (Bob unless named otherwise, without an avatar unless given a tag)
    void serveUsers(const QString &secondName = QStringLiteral("Bob"),
                    const QString &secondTag = {})
    {
        server.users = {
            {kAliceId, "token-alice", QStringLiteral("Alice"), QStringLiteral("aa11bb22"), false},
            {kBobId, "token-bob", secondName, secondTag, false}};
    }

    // Waits for the state, then for the page of the state to show
    bool reach(ConnectionController::State state, const QString &page)
    {
        return qWaitForScaled([this, state] { return controller.state() == state; }, 10000)
               && qWaitForScaled([this, &page] { return item(page) != nullptr; }, 10000)
               && pageMotionEnded();
    }

    // Signs in as the user of the table, from the sign-in page
    bool signInAs(const QString &name)
    {
        controller.login(name, QStringLiteral("fixture-password"));
        return reach(ConnectionController::Authenticated, QStringLiteral("homePage"));
    }

    // Signs in as a user of the table (Alice has an avatar, Bob has none) through the sign-in page. The window must already be loaded
    bool signInAsUser(const QString &name)
    {
        serveUsers();
        controller.connectTo(address(server));
        return reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage"))
               && signInAs(name);
    }

    // Alice signs in, Bob is added through Add User, and Switch User opens the picker with both. The window must already be loaded
    bool openPickerWithTwoUsers(const QString &secondName = QStringLiteral("Bob"),
                                const QString &secondTag = {})
    {
        serveUsers(secondName, secondTag);
        controller.connectTo(address(server));
        if (!reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage"))
            || !signInAs(QStringLiteral("Alice")))
            return false;
        // The record of a user is written once the keyring has taken the token: Switch User opens the picker only for saved users
        if (!qWaitForScaled([this] { return savedUsers().size() == 1; }, 5000))
            return false;
        controller.switchUser();
        if (!reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage")))
            return false;
        controller.addUser();
        if (!reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage"))
            || !signInAs(secondName))
            return false;
        if (!qWaitForScaled([this] { return savedUsers().size() == 2; }, 5000))
            return false;
        controller.switchUser();
        return reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage"))
               && qWaitForScaled(
                   [this] {
                       const QQuickItem *grid = item(QStringLiteral("userPickerGrid"));
                       return grid && grid->property("count").toInt() == 2;
                   },
                   5000);
    }

    // The tile of a saved user or the Add User button of the picker
    QQuickItem *userTile(const QString &userId) const
    {
        return item(userId.isEmpty() ? QStringLiteral("userAddButton")
                                     : QStringLiteral("userTile_") + userId);
    }

    // The first tile of the users page that shows, whoever it is for
    QQuickItem *firstUserTile() const
    {
        for (QQuickItem *tile : itemsStartingWith(QStringLiteral("userTile_"))) {
            if (tile->isVisible())
                return tile;
        }
        return nullptr;
    }

    // Moves the current tile of the picker grid to the one of this user
    bool selectTile(const QString &userId)
    {
        QQuickItem *grid = item(QStringLiteral("userPickerGrid"));
        const QQuickItem *tile = userTile(userId);
        if (!grid || !tile)
            return false;
        grid->setProperty("currentIndex", tile->property("index"));
        return qWaitForScaled(
            [&] { return grid->property("currentItem").value<QObject *>() == tile; }, 3000);
    }

    QVariantList savedUsers() const { return controller.property("users").toList(); }

    QQuickItem *item(const QString &objectName) const
    {
        for (QQuickItem *candidate : allItems(window->contentItem())) {
            if (candidate->objectName() == objectName)
                return candidate;
        }
        return nullptr;
    }
    // An action of the footer of the queue dialog by its object name, null when it is not there
    QObject *queueAction(const QString &objectName) const
    {
        QQmlListReference actions(popup(QStringLiteral("queueDialog")), "customFooterActions");
        for (qsizetype i = 0; i < actions.count(); ++i) {
            if (actions.at(i)->objectName() == objectName)
                return actions.at(i);
        }
        return nullptr;
    }
    QObject *undoQueueAction() const { return queueAction(QStringLiteral("undoQueueAction")); }
    // The queue dialog, open: the header opens it as the rail's Queue entry does
    QObject *openQueueDialog()
    {
        QObject *dialog = popup(QStringLiteral("queueDialog"));
        if (!dialog || !QMetaObject::invokeMethod(shellHeader(), "openQueue"))
            return nullptr;
        return qWaitForScaled([dialog] { return dialog->property("opened").toBool(); }, 10000)
                   ? dialog
                   : nullptr;
    }
    // The item of the queue dialog that holds all of it, for a search inside
    QQuickItem *queueDialogItem() const
    {
        QObject *dialog = popup(QStringLiteral("queueDialog"));
        auto *content = dialog ? dialog->property("contentItem").value<QQuickItem *>() : nullptr;
        return content ? content->parentItem() : nullptr;
    }
    static QQuickItem *enclosingFlickable(QQuickItem *item)
    {
        for (QQuickItem *parent = item; parent; parent = parent->parentItem()) {
            if (parent->inherits("QQuickFlickable"))
                return parent;
        }
        return nullptr;
    }
    // A popup is no item: it is found among the QObject children of the window's root
    QObject *popup(const QString &objectName) const
    {
        return engine.rootObjects().constFirst()->findChild<QObject *>(objectName);
    }
    // The item below `root` with this object name: the Home page lists the same cards as a library page under it
    static QQuickItem *itemIn(QQuickItem *root, const QString &objectName)
    {
        for (QQuickItem *candidate : allItems(root)) {
            if (candidate->objectName() == objectName)
                return candidate;
        }
        return nullptr;
    }
    // True when the card has this overlay and shows it
    static bool cardShows(QQuickItem *card, const QString &overlay)
    {
        const QQuickItem *chip = card ? itemIn(card, overlay) : nullptr;
        return chip && chip->isVisible();
    }
    QList<QQuickItem *> itemsStartingWith(const QString &prefix) const
    {
        QList<QQuickItem *> found;
        for (QQuickItem *candidate : allItems(window->contentItem())) {
            if (candidate->objectName().startsWith(prefix))
                found.append(candidate);
        }
        return found;
    }
    // Every item below `root` with this object name
    static QList<QQuickItem *> allItemsNamed(QQuickItem *root, const QString &objectName)
    {
        QList<QQuickItem *> found;
        for (QQuickItem *candidate : allItems(root)) {
            if (candidate->objectName() == objectName)
                found.append(candidate);
        }
        return found;
    }
    // Every item that carries a `text` property equal to or containing `text`, visible or not
    QList<QQuickItem *> itemsWithText(const QString &text, bool exact = true) const
    {
        QList<QQuickItem *> found;
        for (QQuickItem *candidate : allItems(window->contentItem())) {
            const QVariant value = candidate->property("text");
            if (value.metaType().id() != QMetaType::QString)
                continue;
            if (exact ? value.toString() == text : value.toString().contains(text))
                found.append(candidate);
        }
        return found;
    }
    bool showsText(const QString &text, bool exact = true) const
    {
        for (QQuickItem *candidate : itemsWithText(text, exact)) {
            if (candidate->isVisible())
                return true;
        }
        return false;
    }
    // MessageBox and the Kirigami box it builds carry a text that a label inside them draws, and that label is a candidate of its own
    static bool isMessageBoxFrame(const QQuickItem *item)
    {
        for (const QMetaObject *type = item->metaObject(); type; type = type->superClass()) {
            const QByteArrayView name(type->className());
            if (name.startsWith("MessageBox_QMLTYPE") || name.startsWith("InlineMessage_QMLTYPE"))
                return true;
        }
        return false;
    }
    // The labels (anything with a `text` but a button or a message box frame) that show `needle` in a text format other than plain text, as descriptions; `found` counts the labels that show it at all
    QStringList notPlainText(const QString &needle, int *found = nullptr) const
    {
        QStringList problems;
        int count = 0;
        for (QQuickItem *candidate : itemsWithText(needle, false)) {
            if (candidate->inherits("QQuickAbstractButton") || isMessageBoxFrame(candidate))
                continue;
            ++count;
            if (!candidate->property("textFormat").isValid()
                || candidate->property("textFormat").toInt() != int(Qt::PlainText))
                problems << describe(candidate);
        }
        if (found)
            *found = count;
        return problems;
    }
    // Clicks the visible button with exactly this text; false when there is none
    // Waits for the button, then clicks it once: a message box shows its buttons a moment after its text, and the click must not sit in a QTRY_* (they evaluate the expression once more after the wait)
    bool clickButton(const QString &text)
    {
        QQuickItem *button = nullptr;
        if (!qWaitForScaled(
                [&] {
                    for (QQuickItem *candidate : itemsWithText(text)) {
                        if (candidate->isVisible() && candidate->isEnabled()
                            && candidate->width() > 0
                            && candidate->metaObject()->indexOfMethod("click()") >= 0)
                            button = candidate;
                    }
                    return button != nullptr;
                },
                5000))
            return false;
        return QMetaObject::invokeMethod(button, "click");
    }
    // A page that is still sliding in or out sits where it was when the click is
    // measured, and the press lands on the page below it: the row then makes that
    // page current and the page the test aimed at is taken for a leftover. So a
    // click waits for the row to stop moving first, and clicks anyway after a
    // second if it never does
    bool columnSettled() const
    {
        auto *stack = window->property("pageStack").value<QObject *>();
        QObject *column = stack ? stack->property("columnView").value<QObject *>() : nullptr;
        return !column || (!column->property("moving").toBool() && !tabSwitching());
    }
    // True from a tab switch until its fade and slide are over
    bool tabSwitching() const { return window->property("tabSwitching").toBool(); }
    void clickCenter(QQuickItem *target)
    {
        // The rail clips its entries to the painted edge while it glides and moves while it slides: the click waits for the motion to end
        qWaitForScaled([this] { return columnSettled() && !railChanging(); }, 1000);
        const QPointF center =
            target->mapToScene(QPointF(target->width() / 2, target->height() / 2));
        QTest::mouseClick(window, Qt::LeftButton, Qt::NoModifier, center.toPoint());
    }
    bool openLibraryTile(const QString &id)
    {
        const QString name = QStringLiteral("libraryCard_") + id;
        // The tiles shift while the rows around them load: a click on a tile that still moves lands on its neighbour
        QPointF before(-1, -1);
        if (!qWaitForScaled(
                [&] {
                    const QQuickItem *tile = item(name);
                    const QPointF now = tile ? tile->mapToScene(QPointF(0, 0)) : QPointF(-2, -2);
                    const bool still = tile && now == before;
                    before = now;
                    QTest::qWait(50);
                    return still;
                },
                3000))
            return false;
        clickCenter(item(name));
        return qWaitForScaled([this] { return item(QStringLiteral("libraryPage")) != nullptr; },
                              5000);
    }

    // The pages of the stack, first to last
    QList<QQuickItem *> stackPages() const
    {
        QList<QQuickItem *> pages;
        auto *stack = window->property("pageStack").value<QObject *>();
        if (!stack)
            return pages;
        const QQmlListReference items(stack, "items");
        for (qsizetype i = 0; items.isValid() && i < items.count(); ++i) {
            if (auto *page = qobject_cast<QQuickItem *>(items.at(i)))
                pages.append(page);
        }
        return pages;
    }

    // True for an item inside a page of the stack that is not the one in front
    bool inAnotherPage(const QQuickItem *item) const
    {
        const QList<QQuickItem *> pages = stackPages();
        for (const QQuickItem *parent = item; parent; parent = parent->parentItem()) {
            if (pages.contains(parent))
                return parent != currentDetails();
        }
        return false;
    }

    // Where an item may lie: inside the window, except along an axis a Flickable above it scrolls
    bool insideWindow(const QQuickItem *item) const
    {
        const QRectF bounds(0, 0, window->width(), window->height());
        const QRectF rect = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        bool freeX = false;
        bool freeY = false;
        for (const QQuickItem *parent = item->parentItem(); parent; parent = parent->parentItem()) {
            if (!parent->inherits("QQuickFlickable"))
                continue;
            freeX = freeX || parent->property("contentWidth").toReal() > parent->width() + 1;
            freeY = freeY || parent->property("contentHeight").toReal() > parent->height() + 1;
        }
        const bool xOk =
            freeX || (rect.left() >= bounds.left() - 1 && rect.right() <= bounds.right() + 1);
        const bool yOk =
            freeY || (rect.top() >= bounds.top() - 1 && rect.bottom() <= bounds.bottom() + 1);
        return xOk && yOk;
    }

    // True when a clipping ancestor leaves nothing of the item to see: the toolbars of the pages below sit there, outside the page row
    static bool clippedAway(const QQuickItem *item)
    {
        QRectF visible = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
        for (const QQuickItem *parent = item->parentItem(); parent; parent = parent->parentItem()) {
            if (!parent->clip())
                continue;
            visible = visible.intersected(
                parent->mapRectToScene(QRectF(0, 0, parent->width(), parent->height())));
            if (visible.width() <= 0 || visible.height() <= 0)
                return true;
        }
        return false;
    }

    static QString describe(const QQuickItem *item)
    {
        return QStringLiteral("%1 '%2' text='%3'")
            .arg(QString::fromLatin1(item->metaObject()->className()), item->objectName(),
                 item->property("text").toString());
    }

    // The window header: only an offline window with just Downloads shows it, and it takes no height otherwise (a Compact window has the button of the corner instead)
    QQuickItem *shellHeader() const { return window->property("header").value<QQuickItem *>(); }
    bool headerShows() const
    {
        const QQuickItem *header = shellHeader();
        return header && header->isVisible() && header->height() > 0;
    }
    // The room the pages leave at the top: the height of the bar while it shows
    qreal headerHeight() const { return headerShows() ? shellHeader()->height() : 0; }

    // The rail down the leading edge of the window; its width is what the page row leaves
    QQuickItem *sidebar() const { return item(QStringLiteral("shellSidebar")); }
    qreal sidebarWidth() const { return window->property("sidebarWidth").toReal(); }
    bool railShows() const { return sidebarWidth() > 0; }
    // True while the rail changes form: its painted edge glides or the whole rail slides, and a click on an entry may land beside it
    bool railChanging() const
    {
        const QObject *rail = window->findChild<QObject *>(QStringLiteral("shellSidebar"));
        if (!rail)
            rail = sidebar();
        return rail && rail->property("formChanging").toBool();
    }

    // The Kirigami.Action of the header with this object name: the menus trigger through it like a click does
    QObject *shellAction(const QString &objectName) const
    {
        return engine.rootObjects().constFirst()->findChild<QObject *>(objectName);
    }

    // The section entries of the rail, top to bottom, or the rows of the drawer while it is open and the rail is away
    QList<QQuickItem *> tabButtons() const
    {
        QList<QQuickItem *> found;
        const QString prefix =
            railShows() ? QStringLiteral("sidebarEntry_") : QStringLiteral("drawerEntry_");
        for (QQuickItem *candidate : itemsStartingWith(prefix)) {
            if (candidate->isVisible() && candidate->width() > 0)
                found.append(candidate);
        }
        std::sort(found.begin(), found.end(), [](const QQuickItem *a, const QQuickItem *b) {
            return a->mapToScene(QPointF(0, 0)).y() < b->mapToScene(QPointF(0, 0)).y();
        });
        return found;
    }

    // The labels of the visible entries, top to bottom
    QStringList tabNames() const
    {
        QStringList names;
        for (const QQuickItem *tab : tabButtons())
            names << tab->property("text").toString();
        return names;
    }

    // The entry of a section ("home", "movies", "tvshows", "favorites", "playlists", "downloads"), in the rail or in the open drawer
    QQuickItem *sectionEntry(const QString &section) const
    {
        return item((railShows() ? QStringLiteral("sidebarEntry_") : QStringLiteral("drawerEntry_"))
                    + section);
    }

    // The drawer of a Compact window: opened with the button floating in the top corner, closed on a choice
    // The offscreen platform's pointer rests at (10, 10), on the Search entry of the compact rail or the corner button, whose tooltip opens after its delay: it counts as an open popup for a remote Back and takes the press meant for the button. The pointer leaves the window, as a user's hand on a remote does
    bool pointerLeaves()
    {
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(window, &leave);
        // A tooltip still takes a press while it fades out
        return qWaitForScaled(
            [this] {
                QVariant open;
                return QMetaObject::invokeMethod(window, "popupOpen", Q_RETURN_ARG(QVariant, open))
                       && !open.toBool();
            },
            3000);
    }

    bool openNavigationDrawer()
    {
        QObject *drawer = popup(QStringLiteral("navigationDrawer"));
        if (!drawer)
            return false;
        if (!drawer->property("opened").toBool()) {
            // A resize reaches the bindings that show the button on the next pass of the event loop
            QQuickItem *button = nullptr;
            if (!qWaitForScaled(
                    [&] {
                        button = item(QStringLiteral("navigationButton"));
                        return button && button->isVisible() && button->width() > 0;
                    },
                    5000))
                return false;
            if (!pointerLeaves())
                return false;
            clickCenter(button);
        }
        return qWaitForScaled([drawer] { return drawer->property("opened").toBool(); }, 5000);
    }

    // Clicks the entry of the rail with this label; in a window without the rail it opens the drawer and clicks the row there
    bool clickTab(const QString &name)
    {
        const bool inDrawer = !railShows();
        if (inDrawer && !openNavigationDrawer())
            return false;
        // The entries slide while one appears or goes, and the rail glides or slides when it changes form: the click waits until the list holds still
        QList<qreal> before;
        const auto positions = [this] {
            QList<qreal> ys;
            for (const QQuickItem *tab : tabButtons())
                ys << tab->mapToScene(QPointF(0, 0)).y();
            return ys;
        };
        qWaitForScaled(
            [&] {
                const QList<qreal> now = positions();
                const bool still = now == before && !railChanging();
                before = now;
                QTest::qWait(60);
                return still;
            },
            3000);
        for (QQuickItem *tab : tabButtons()) {
            if (tab->property("text").toString() == name) {
                clickCenter(tab);
                if (inDrawer) {
                    QObject *drawer = popup(QStringLiteral("navigationDrawer"));
                    return qWaitForScaled(
                        [drawer] { return !drawer->property("visible").toBool(); }, 5000);
                }
                return true;
            }
        }
        return false;
    }

    // The tab the first page of the stack stands for
    QString rootTab() const { return window->property("rootTab").toString(); }

    // The items of a menu, in order: QQuickMenu::itemAt is invokable
    QList<QQuickItem *> menuItems(const QString &menuName) const
    {
        QList<QQuickItem *> found;
        QObject *menu = popup(menuName);
        if (!menu)
            return found;
        const int count = menu->property("count").toInt();
        for (int i = 0; i < count; ++i) {
            QQuickItem *entry = nullptr;
            if (QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, entry),
                                          Q_ARG(int, i))
                && entry)
                found.append(entry);
        }
        return found;
    }

    // The object names of the entries a menu shows, in order: separators and entries without a name are left out
    QStringList shownMenuNames(const QString &menuName) const
    {
        QStringList names;
        for (const QQuickItem *entry : menuItems(menuName)) {
            if (entry->isVisible() && !entry->objectName().isEmpty())
                names << entry->objectName();
        }
        return names;
    }

    // Opens the main menu with a click on its button and waits until it is open; a Compact window has no bar and no such button, so there the click is on the user row of the drawer
    QObject *openMainMenuByClick()
    {
        if (window->property("cornerNavigation").toBool()) {
            if (!openNavigationDrawer())
                return nullptr;
            clickCenter(item(QStringLiteral("drawerMenu")));
        } else {
            clickCenter(mainMenuOrigin());
        }
        QObject *menu = popup(QStringLiteral("mainMenu"));
        if (!menu || !qWaitForScaled([menu] { return menu->property("opened").toBool(); }, 5000)) {
            // Seen rarely under load and not reproduced: the state of the shell says which click was lost
            const QQuickItem *entry = item(QStringLiteral("drawerMenu"));
            const QObject *drawer = popup(QStringLiteral("navigationDrawer"));
            qWarning().noquote() << "the main menu did not open: corner navigation"
                                 << window->property("cornerNavigation").toBool() << "scene"
                                 << window->contentItem()->size() << "drawer opened"
                                 << (drawer && drawer->property("opened").toBool())
                                 << "drawer entry"
                                 << (entry ? entry->mapRectToScene(entry->boundingRect())
                                           : QRectF())
                                 << (entry && entry->isEnabled()) << "menu visible"
                                 << (menu && menu->property("visible").toBool());
            return nullptr;
        }
        return menu;
    }

    // What a click opens the main menu from outside a Compact window: the rail's Menu entry while the rail shows, else the button of the bar or of the signed-out corner
    QQuickItem *mainMenuOrigin() const
    {
        return item(railShows() ? QStringLiteral("sidebarMenuButton")
                                : QStringLiteral("mainMenuButton"));
    }

    // Opens the main menu through the header's own function, as a gamepad's Start does
    QObject *openMainMenuWithoutButton()
    {
        QObject *menu = popup(QStringLiteral("mainMenu"));
        if (!menu || !QMetaObject::invokeMethod(shellHeader(), "openMainMenu"))
            return nullptr;
        if (!qWaitForScaled([menu] { return menu->property("opened").toBool(); }, 5000))
            return nullptr;
        return menu;
    }

    // Closes a menu and waits for its exit transition: a menu still fading out blocks the next open
    static bool closeMenu(QObject *menu)
    {
        return QMetaObject::invokeMethod(menu, "close")
               && qWaitForScaled([menu] { return !menu->property("visible").toBool(); }, 5000);
    }

    // The shell against the mode this width should give: a wide window has the rail (with the user button and the queue in it) and no bar, a Compact one has no rail and no bar either, only the button that floats in the top corner and opens the drawer. Empty when all is well
    QStringList modeProblems(bool compact) const
    {
        QStringList problems;
        if (!shellHeader())
            return {QStringLiteral("the header is not there")};
        if (window->property("compactHeader").toBool() != compact)
            problems << QStringLiteral("compactHeader is %1, the mode wants %2")
                            .arg(window->property("compactHeader").toBool())
                            .arg(compact);
        if (railShows() == compact)
            problems << QStringLiteral("the rail is %1 but the mode is %2")
                            .arg(railShows() ? QStringLiteral("there") : QStringLiteral("away"),
                                 compact ? QStringLiteral("Compact") : QStringLiteral("wide"));
        if (headerShows())
            problems << QStringLiteral("the header is shown but the mode is %1 and has no bar")
                            .arg(compact ? QStringLiteral("Compact") : QStringLiteral("wide"));
        const struct {
            const char *name;
            bool visible;
        } cluster[] = {
            {"navigationButton", compact},
            {"sidebarSearch", !compact},
            {"queueButton", !compact},
            {"remoteSessionsButton", !compact},
            {"sidebarMenuButton", !compact},
            {"sidebarUserButton", !compact},
            // The bar's button belongs to an offline window and the signed-out corner only
            {"mainMenuButton", false},
        };
        for (const auto &entry : cluster) {
            QQuickItem *control = item(QLatin1String(entry.name));
            if (!control) {
                problems << QStringLiteral("%1 is not there").arg(QLatin1String(entry.name));
                continue;
            }
            if (control->isVisible() != entry.visible)
                problems << QStringLiteral("%1 should be %2 but is %3")
                                .arg(QLatin1String(entry.name),
                                     entry.visible ? QStringLiteral("visible")
                                                   : QStringLiteral("hidden"),
                                     control->isVisible() ? QStringLiteral("visible")
                                                          : QStringLiteral("hidden"));
        }
        if (!compact && tabButtons().isEmpty())
            problems << QStringLiteral("the entries are not there");
        return problems;
    }

    // What is wrong with the layout now: more than one page showing, the page in front not filling the window under the header, a control outside the window. Empty when all is well
    QStringList layoutProblems() const
    {
        QStringList problems;
        const QRectF bounds(0, 0, window->width(), window->height());
        const QQuickItem *current = currentDetails();
        if (!current)
            return {QStringLiteral("no page in front")};
        if (stackPages().size() != stackDepth())
            problems << QStringLiteral("the stack lists %1 pages for a depth of %2")
                            .arg(stackPages().size())
                            .arg(stackDepth());
        // The header takes no height while it is hidden; the rail takes the leading edge
        const qreal headerHeight = this->headerHeight();
        const qreal railWidth = sidebarWidth();
        const bool mirrored = QGuiApplication::layoutDirection() == Qt::RightToLeft;
        // The page's room beside the rail, which stands on the right right to left
        const qreal roomLeft = mirrored ? bounds.left() : bounds.left() + railWidth;
        const qreal roomRight = mirrored ? bounds.right() - railWidth : bounds.right();
        const QRectF front =
            current->mapRectToScene(QRectF(0, 0, current->width(), current->height()));
        if (front.top() < headerHeight - 1 || front.left() < roomLeft - 1
            || front.right() > roomRight + 1 || front.bottom() > bounds.bottom() + 1
            || front.width() < bounds.width() - railWidth - 1)
            problems << QStringLiteral("front page %1 does not fill the window under the header "
                                       "and beside the rail (%2 px high, %3 px wide): x=%4 y=%5 "
                                       "width=%6 window=%7")
                            .arg(describe(current))
                            .arg(headerHeight)
                            .arg(railWidth)
                            .arg(front.left())
                            .arg(front.top())
                            .arg(front.width())
                            .arg(bounds.width());
        // The rail is opaque and above the page row: a page below the one in front may lie under it
        const QRectF shown(roomLeft, 0, bounds.width() - railWidth, bounds.height());
        for (const QQuickItem *page : stackPages()) {
            if (page == current || !page->isVisible() || clippedAway(page))
                continue;
            const QRectF rect = page->mapRectToScene(QRectF(0, 0, page->width(), page->height()));
            if (rect.intersected(shown).width() > 1)
                problems << QStringLiteral("another page shows: %1").arg(describe(page));
        }
        for (QQuickItem *candidate : allItems(window->contentItem())) {
            const bool control = candidate->inherits("QQuickAbstractButton")
                                 || candidate->inherits("QQuickTextInput")
                                 || candidate->inherits("QQuickFlickable");
            if (!control || !candidate->isVisible() || candidate->width() <= 0
                || candidate->height() <= 0 || inAnotherPage(candidate) || clippedAway(candidate))
                continue;
            if (!insideWindow(candidate))
                problems << QStringLiteral("outside the window: %1").arg(describe(candidate));
        }
        return problems;
    }

    // Tab presses until the focus comes back to an item it already visited: the items that took it, in order
    QList<QQuickItem *> tabCycle(int limit = 120)
    {
        QList<QQuickItem *> visited;
        for (int i = 0; i < limit; ++i) {
            QTest::keyClick(window, Qt::Key_Tab);
            QQuickItem *focused = window->activeFocusItem();
            if (!focused || visited.contains(focused))
                break;
            visited.append(focused);
        }
        return visited;
    }

    // The window reports its new size before the scene takes it on the resize event: the wait is for the scene, and for a rail that changes form with it to stand still
    bool opensWindowOfWidth(int width, int height = 640)
    {
        window->resize(width, height);
        return qWaitForScaled(
            [this, width, height] {
                const QQuickItem *rail = sidebar();
                return window->width() == width && window->contentItem()->width() == width
                       && window->contentItem()->height() == height
                       && !(rail && rail->property("formChanging").toBool());
            },
            3000);
    }

    FakeJellyfin server;
    MemoryTokenStore store;
    Kinefin::ClientSettings settings;
    ConnectionController controller;
    // The group's own player, never shown (the shell's `player` is a stub where a test needs one): the controller only needs one to hand items to
    Kinefin::PlayerController groupPlayer;
    Kinefin::SyncPlayController syncPlay;
    // The theme songs play on an mpv handle of their own, with no audio output
    Kinefin::ThemeMediaController themeMedia;
    std::shared_ptr<Kinefin::ImageOrigin> origin;
    Kinefin::ImageNetworkFactory imageFactory;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
};

const QString kSignedInUserId = QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a");
const QString kMusicLibrary = QStringLiteral("2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7f");

// The configuration of the signed-in user the preferences tests start from: every field the page edits, two the page must carry untouched, and ids of a library the user cannot see
inline QJsonObject preferencesConfiguration()
{
    return QJsonObject{{QStringLiteral("AudioLanguagePreference"), QStringLiteral("ita")},
                       {QStringLiteral("SubtitleLanguagePreference"), QStringLiteral("eng")},
                       {QStringLiteral("SubtitleMode"), QStringLiteral("Smart")},
                       {QStringLiteral("PlayDefaultAudioTrack"), true},
                       {QStringLiteral("RememberAudioSelections"), true},
                       {QStringLiteral("RememberSubtitleSelections"), false},
                       {QStringLiteral("EnableNextEpisodeAutoPlay"), true},
                       {QStringLiteral("DisplayMissingEpisodes"), false},
                       {QStringLiteral("HidePlayedInLatest"), true},
                       {QStringLiteral("GroupedFolders"), QJsonArray{kMovies}},
                       {QStringLiteral("FutureField"), QJsonObject{{QStringLiteral("Flag"), true}}},
                       {QStringLiteral("OrderedViews"), QJsonArray{kHiddenId, kMovies, kSeries}},
                       {QStringLiteral("MyMediaExcludes"), QJsonArray{}},
                       {QStringLiteral("LatestItemsExcludes"), QJsonArray{kHiddenId}}};
}

inline QByteArray preferencesUser(const QJsonObject &configuration)
{
    return QJsonDocument(QJsonObject{{QStringLiteral("Id"), kSignedInUserId},
                                     {QStringLiteral("Name"), QStringLiteral("demo")},
                                     {QStringLiteral("Policy"),
                                      QJsonObject{{QStringLiteral("IsAdministrator"), false}}},
                                     {QStringLiteral("Configuration"), configuration}})
        .toJson(QJsonDocument::Compact);
}

// The server side of the preferences tests: GET /Users/Me serves `configuration`, every POST of it is kept and replaces it (unless `stores` is off), and a test changes it to play another device
struct RemotePreferences {
    explicit RemotePreferences(Ui &ui, const QJsonObject &initial = preferencesConfiguration())
        : ui(ui), configuration(initial)
    {
        ui.server.onUsersMe = [this] {
            this->ui.server.usersMeRawBody = preferencesUser(configuration);
        };
        ui.server.onUserConfigurationPost = [this](const QByteArray &body) {
            posts.append(QJsonDocument::fromJson(body).object());
            if (stores)
                configuration = posts.constLast();
        };
    }
    ~RemotePreferences()
    {
        ui.server.onUsersMe = nullptr;
        ui.server.onUserConfigurationPost = nullptr;
    }

    Ui &ui;
    QJsonObject configuration;
    QList<QJsonObject> posts;
    bool stores = true;
};

// Opens Settings from its menu action unless it is open; the page, or null when it did not come up
inline QQuickItem *openSettings(Ui &ui)
{
    if (!ui.item(QStringLiteral("settingsPage"))) {
        if (!QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger")
            || !qWaitForScaled([&] { return ui.item(QStringLiteral("settingsPage")) != nullptr; },
                               10000))
            return nullptr;
    }
    return ui.item(QStringLiteral("settingsPage"));
}

// Waits until the settings page is in place and enabled: Kirigami keeps a page that slides in disabled, so a control on it reads as disabled whatever its fields hold
inline bool settingsPageSettled(const Ui &ui, const QQuickItem *page)
{
    return qWaitForScaled([&] { return ui.columnSettled() && page->isEnabled(); });
}

// Opens Settings, selects the User entry and waits until the configuration is loaded; the form, or null when it did not come up
inline QQuickItem *openPreferences(Ui &ui)
{
    QQuickItem *page = openSettings(ui);
    if (!page
        || !QMetaObject::invokeMethod(page, "selectSection",
                                      Q_ARG(QVariant, QStringLiteral("user"))))
        return nullptr;
    if (!qWaitForScaled([&] { return ui.item(QStringLiteral("userPreferencesForm")) != nullptr; },
                        10000))
        return nullptr;
    // The form refreshes when it is created (a load when nothing is loaded yet); one the sign-in started for Home may still be under way, and the form then waits for that one
    return qWaitForScaled(
               [&] {
                   const auto *prefs = ui.controller.userConfiguration();
                   return prefs->state() == Kinefin::UserConfigurationModel::Ready
                          && prefs->loaded();
               },
               10000)
               ? ui.item(QStringLiteral("userPreferencesForm"))
               : nullptr;
}

// True for an instance of the app's one drop-down, ChoiceBox (its type is named by the QML file)
inline bool isChoiceBox(const QQuickItem *item)
{
    return item
           && QString::fromLatin1(item->metaObject()->className())
                  .contains(QLatin1String("ChoiceBox"));
}

inline QQuickItem *comboBoxIn(QQuickItem *root)
{
    for (QQuickItem *candidate : allItems(root)) {
        if (candidate->inherits("QQuickComboBox"))
            return candidate;
    }
    return nullptr;
}

// Clicks the button with this text inside a dialog: the Save bar has a Discard button of its own
inline bool clickInDialog(const Ui &ui, const QString &dialogName, const QString &text)
{
    QObject *dialog = ui.popup(dialogName);
    const auto *content = dialog ? dialog->property("contentItem").value<QQuickItem *>() : nullptr;
    for (QQuickItem *candidate : allItems(content ? content->parentItem() : nullptr)) {
        if (candidate->property("text").toString() == text && candidate->isVisible()
            && candidate->isEnabled() && candidate->metaObject()->indexOfMethod("click()") >= 0)
            return QMetaObject::invokeMethod(candidate, "click");
    }
    return false;
}

// The favorites each library answers with, by the parentId the scan asks for, and the libraries that fail with a status instead
struct FavoritesData {
    QHash<QString, QJsonArray> byLibrary;
    QHash<QString, int> failing;
};

inline QString favoriteId(int n)
{
    return QString::number(n).rightJustified(32, QLatin1Char('0'));
}

inline QJsonObject favoriteJson(int n, const QString &type, const QString &name, int year,
                                const QStringList &genres = {})
{
    QJsonObject item{{QStringLiteral("Id"), favoriteId(n)},
                     {QStringLiteral("Name"), name},
                     {QStringLiteral("Type"), type},
                     {QStringLiteral("ProductionYear"), year}};
    if (!genres.isEmpty())
        item.insert(QStringLiteral("Genres"), QJsonArray::fromStringList(genres));
    return item;
}

// What the Favorites filters match on besides the genres, added to a favorite of favoriteJson(): its tags, its parental rating (empty for none), whether it was played and where it was left (0 for nowhere)
inline QJsonObject withFilterData(QJsonObject item, const QStringList &tags, const QString &rating,
                                  bool played = false, qint64 positionTicks = 0)
{
    if (!tags.isEmpty())
        item.insert(QStringLiteral("Tags"), QJsonArray::fromStringList(tags));
    if (!rating.isEmpty())
        item.insert(QStringLiteral("OfficialRating"), rating);
    if (played || positionTicks > 0)
        item.insert(QStringLiteral("UserData"),
                    QJsonObject{{QStringLiteral("Played"), played},
                                {QStringLiteral("PlaybackPositionTicks"), double(positionTicks)}});
    return item;
}

// Answers the Items requests of the Favorites scan (filters=IsFavorite under a library of `data`) a page at a time; every other request goes to the usual fixtures. Without `data` the fixture favorites are served: three movies in the movies library, two series and an episode in the TV library. The data lives as long as the server
inline std::shared_ptr<FavoritesData> serveFavorites(Ui &ui,
                                                     std::shared_ptr<FavoritesData> data = nullptr)
{
    if (!data) {
        data = std::make_shared<FavoritesData>();
        data->byLibrary[kMovies] =
            QJsonArray{favoriteJson(1, QStringLiteral("Movie"), QStringLiteral("Alpha"), 2020,
                                    {QStringLiteral("Action")}),
                       favoriteJson(2, QStringLiteral("Movie"), QStringLiteral("Bravo"), 2019,
                                    {QStringLiteral("Drama")}),
                       favoriteJson(3, QStringLiteral("Movie"), QStringLiteral("Charlie"), 2019)};
        data->byLibrary[kSeries] =
            QJsonArray{favoriteJson(4, QStringLiteral("Series"), QStringLiteral("Delta"), 2015,
                                    {QStringLiteral("Drama")}),
                       favoriteJson(5, QStringLiteral("Series"), QStringLiteral("Echo"), 2012,
                                    {QStringLiteral("Comedy")}),
                       favoriteJson(6, QStringLiteral("Episode"), QStringLiteral("Foxtrot"), 2015,
                                    {QStringLiteral("Drama")})};
    }
    ui.server.itemsResponder = [data](const QByteArray &route) -> std::pair<int, QByteArray> {
        const QUrlQuery query = FakeJellyfin::capturedListingQuery(route);
        const QString parent = query.queryItemValue(QStringLiteral("parentId"));
        if (query.queryItemValue(QStringLiteral("filters")) != QLatin1String("IsFavorite")
            || (!data->byLibrary.contains(parent) && !data->failing.contains(parent)))
            return {};
        if (data->failing.contains(parent))
            return {data->failing.value(parent), {}};
        const QJsonArray all = data->byLibrary.value(parent);
        const int start = query.queryItemValue(QStringLiteral("startIndex")).toInt();
        const int limit = query.queryItemValue(QStringLiteral("limit")).toInt();
        QJsonArray page;
        for (int i = start; i < start + limit && i < all.size(); ++i)
            page.append(all.at(i));
        return {200,
                QJsonDocument(QJsonObject{{QStringLiteral("Items"), page},
                                          {QStringLiteral("StartIndex"), start},
                                          {QStringLiteral("TotalRecordCount"), int(all.size())}})
                    .toJson(QJsonDocument::Compact)};
    };
    return data;
}

// Opens the Favorites page the way its tab does and waits until the scan ended; null when the page did not come up. The libraries come first: the scan reads the ones the server listed
inline QQuickItem *openFavorites(Ui &ui)
{
    if (!qWaitForScaled([&] { return !ui.controller.libraries().isEmpty(); }, 10000))
        return nullptr;
    if (!QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openFavorites"))
        return nullptr;
    if (!qWaitForScaled([&] { return ui.item(QStringLiteral("favoritesPage")) != nullptr; }, 10000))
        return nullptr;
    return qWaitForScaled(
               [&] {
                   const auto status = ui.controller.favorites()->status();
                   return status != Kinefin::FavoritesModel::Loading
                          && status != Kinefin::FavoritesModel::Idle;
               },
               10000)
               ? ui.item(QStringLiteral("favoritesPage"))
               : nullptr;
}

// The list of cards of the Favorites row of an item type ("Movie", "Series", ...), null until the row has cards: its list is built then
inline QQuickItem *favoritesRowList(const Ui &ui, const QString &type)
{
    return ui.item(QStringLiteral("favoritesRowList_") + type);
}

// How many cards the Favorites row of an item type holds, 0 for a row that has no list
inline int favoritesRowCards(const Ui &ui, const QString &type)
{
    const QQuickItem *list = favoritesRowList(ui, type);
    return list ? list->property("count").toInt() : 0;
}

// Whether the Favorites row of an item type shows
inline bool favoritesRowShows(const Ui &ui, const QString &type)
{
    const QQuickItem *row = ui.item(QStringLiteral("favoritesRow_") + type);
    return row && row->isVisible();
}

// Whether the Show All button of the Favorites row of an item type shows
inline bool favoritesSeeAllShows(const Ui &ui, const QString &type)
{
    const QQuickItem *button = ui.item(QStringLiteral("favoritesSeeAll_") + type);
    return button && button->isVisible();
}

// `count` favorites of one type, numbered from `first` and named "<prefix> 001", "<prefix> 002" and so on: the snapshot lists them in that order
inline QJsonArray favoritesOfType(const QString &type, const QString &prefix, int first, int count)
{
    QJsonArray items;
    for (int n = first; n < first + count; ++n)
        items.append(favoriteJson(
            n, type,
            QStringLiteral("%1 %2").arg(prefix).arg(n - first + 1, 3, 10, QLatin1Char('0')), 2000));
    return items;
}

// Clicks Show All on the Favorites row of an item type and waits for its page with the grid built; null when the button is not there or the page did not come up
inline QQuickItem *openFavoritesSection(Ui &ui, const QString &type)
{
    QQuickItem *button = ui.item(QStringLiteral("favoritesSeeAll_") + type);
    if (!button || !button->isVisible() || !QMetaObject::invokeMethod(button, "click"))
        return nullptr;
    return qWaitForScaled(
               [&] {
                   const QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid"));
                   return ui.item(QStringLiteral("favoritesSectionPage")) != nullptr && grid
                          && grid->property("count").toInt() > 0;
               },
               10000)
               ? ui.item(QStringLiteral("favoritesSectionPage"))
               : nullptr;
}

// Thirty movies and three items of the TV library for the filter tests: all the movies are Drama but the last four (Action), so that a Drama filter keeps a Show All row, and the shows are a Drama series, a Comedy series and a Comedy episode, which a Drama or an Action filter empties row by row
inline std::shared_ptr<FavoritesData> serveFilterableFavorites(Ui &ui)
{
    auto data = std::make_shared<FavoritesData>();
    QJsonArray movies;
    for (int n = 1; n <= 30; ++n)
        movies.append(favoriteJson(
            n, QStringLiteral("Movie"), QStringLiteral("Movie %1").arg(n, 3, 10, QLatin1Char('0')),
            2000 + n % 3, {n <= 26 ? QStringLiteral("Drama") : QStringLiteral("Action")}));
    data->byLibrary[kMovies] = movies;
    data->byLibrary[kSeries] =
        QJsonArray{favoriteJson(101, QStringLiteral("Series"), QStringLiteral("Delta"), 2015,
                                {QStringLiteral("Drama")}),
                   favoriteJson(102, QStringLiteral("Series"), QStringLiteral("Echo"), 2012,
                                {QStringLiteral("Comedy")}),
                   favoriteJson(103, QStringLiteral("Episode"), QStringLiteral("Foxtrot"), 2015,
                                {QStringLiteral("Comedy")})};
    return serveFavorites(ui, data);
}

// One value of a filter dialog: the `facet` of its row (the filter it changes, such as genreIds) and the value
using FilterValue = std::pair<QString, QVariant>;

// Switches the values in the filter dialog `dialog`, which is open, and applies its draft: what a click on each row and on Apply do, for the dialog of any page (a page below may have one with the same names)
inline bool applyFilterValues(QObject *dialog, const QList<FilterValue> &values)
{
    if (!dialog)
        return false;
    for (const FilterValue &value : values) {
        QVariantMap entry;
        entry.insert(QStringLiteral("facet"), value.first);
        entry.insert(QStringLiteral("value"), value.second);
        if (!QMetaObject::invokeMethod(dialog, "toggle", Q_ARG(QVariant, entry)))
            return false;
    }
    return QMetaObject::invokeMethod(dialog, "apply");
}

// The button below `root` that a toolbar builds for an action: a visible one with a size, none while the action is folded into the overflow menu
inline QQuickItem *buttonOfAction(QQuickItem *root, const QObject *action)
{
    if (!root || !action)
        return nullptr;
    for (QQuickItem *candidate : allItems(root)) {
        if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible()
            && candidate->width() > 0 && candidate->height() > 0
            && candidate->property("action").value<QObject *>() == action)
            return candidate;
    }
    return nullptr;
}

// The button the library toolbar builds for the action with this object name: a visible one with a size, none while the action is off or folded into the overflow menu
inline QQuickItem *toolbarButton(const Ui &ui, const QString &actionName)
{
    const QObject *action = ui.popup(actionName);
    const QQuickItem *bar = ui.item(QStringLiteral("libraryToolbar"));
    if (!action || !bar)
        return nullptr;
    for (QQuickItem *candidate : allItems(const_cast<QQuickItem *>(bar))) {
        if (candidate->inherits("QQuickAbstractButton") && candidate->isVisible()
            && candidate->width() > 0 && candidate->height() > 0
            && candidate->property("action").value<QObject *>() == action)
            return candidate;
    }
    return nullptr;
}

// The toolbar button of a sub-tab ("favorites", "collections", ...): the main list has none
inline QQuickItem *subtabButton(const Ui &ui, const QString &id)
{
    return toolbarButton(ui, QStringLiteral("subtab_") + id);
}

// A row of cards has built its cards: the list is in the scene while it is still being built, its count set before them
inline bool listBuilt(const QQuickItem *list)
{
    return list && list->property("currentItem").value<QObject *>() != nullptr;
}

// The item exists and holds the keyboard: a row of cards builds its list asynchronously, so the list may not be there yet
inline bool itemHasFocus(const Ui &ui, const QString &name)
{
    const QQuickItem *item = ui.item(name);
    return item && item->hasActiveFocus();
}

// The library page's grid or list is built: it sits in the scene while it is still being built, cards last, and the content takes it once it is whole
inline bool libraryViewBuilt(const Ui &ui)
{
    const QQuickItem *content = ui.item(QStringLiteral("libraryContent"));
    return content && content->property("view").value<QObject *>() != nullptr;
}

// Brings the window to one of the screens the layout checks walk through; false when it could not
inline bool buildState(Ui &ui, const QString &state)
{
    auto *root = ui.engine.rootObjects().constFirst();
    const auto wait = [&](const QString &objectName) {
        return qWaitForScaled([&] { return ui.item(objectName) != nullptr; }, 10000);
    };
    if (state == QLatin1String("servers"))
        return wait(QStringLiteral("serversPage"));
    if (state == QLatin1String("login")) {
        ui.controller.connectTo(address(ui.server));
        return wait(QStringLiteral("loginPage"));
    }
    if (state == QLatin1String("settings") || state == QLatin1String("settingsSection")
        || state == QLatin1String("about")) {
        // The shell clears the stack once when it starts: the page goes in after that
        if (!wait(QStringLiteral("serversPage")))
            return false;
        if (state == QLatin1String("about")) {
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("aboutAction")), "trigger");
            QObject *dialog = ui.popup(QStringLiteral("aboutDialog"));
            return dialog
                   && qWaitForScaled([dialog] { return dialog->property("opened").toBool(); },
                                     5000);
        }
        const QString name = QStringLiteral("settingsPage");
        const QString file = QStringLiteral("SettingsPage.qml");
        QVariantMap properties;
        properties.insert(QStringLiteral("settings"), QVariant::fromValue(&ui.settings));
        properties.insert(QStringLiteral("connection"), QVariant::fromValue(&ui.controller));
        QMetaObject::invokeMethod(root, "openSection", Q_ARG(QVariant, name), Q_ARG(QVariant, file),
                                  Q_ARG(QVariant, properties));
        if (!wait(name))
            return false;
        if (state != QLatin1String("settingsSection"))
            return true;
        // A category with two cards: Audio
        QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
        return QMetaObject::invokeMethod(page, "selectSection",
                                         Q_ARG(QVariant, QStringLiteral("audio")))
               && qWaitForScaled(
                   [&] {
                       return page->property("activeSection").toString() == QLatin1String("audio");
                   },
                   5000);
    }
    if (state == QLatin1String("homeFailedRow"))
        ui.server.listingStatus.insert(QStringLiteral("Resume"), 500);
    if (state == QLatin1String("libraryFailed"))
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
    if (state == QLatin1String("resume"))
        ui.server.generatedResumeTotal = 30;
    if (state == QLatin1String("moviesTwoLibraries") && ui.server.viewsRawBody.isEmpty())
        ui.serveTwoMovieLibraries();
    if (state == QLatin1String("picker"))
        return ui.openPickerWithTwoUsers();
    if (state == QLatin1String("details") || state == QLatin1String("search"))
        state == QLatin1String("search") ? ui.serveSearch() : ui.serveMovie();
    if (state == QLatin1String("detailsMissing")) {
        ui.serveMovie();
        const QJsonObject episode = fixtureObject(QStringLiteral("episode_item"));
        ui.server.listingRawBody.insert(QStringLiteral("Items"), envelope(QJsonArray{episode}));
    }
    if (state == QLatin1String("rails")) {
        ui.server.generatedGenreTotal = 2;
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
    }
    if (state == QLatin1String("preferences"))
        ui.server.usersMeRawBody = preferencesUser(preferencesConfiguration());
    if (state == QLatin1String("favorites") || state == QLatin1String("favoritesSection"))
        serveFavorites(ui);
    if (!ui.signIn())
        return false;
    if (state == QLatin1String("preferences"))
        return openPreferences(ui) != nullptr;
    if (state == QLatin1String("favorites"))
        return openFavorites(ui) != nullptr && ui.controller.favorites()->count() == 6;
    if (state == QLatin1String("favoritesSection")) {
        // The page a Show All opens, reached without the 25 favorites its button needs
        QQuickItem *page = openFavorites(ui);
        if (!page
            || !QMetaObject::invokeMethod(root, "openFavoritesSection",
                                          Q_ARG(QVariant, QStringLiteral("Movie")),
                                          Q_ARG(QVariant, QStringLiteral("Movies")),
                                          Q_ARG(QVariant, QVariant::fromValue(page))))
            return false;
        return qWaitForScaled(
            [&] {
                const QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid"));
                return grid && grid->property("count").toInt() == 3;
            },
            10000);
    }
    if (state == QLatin1String("home") || state == QLatin1String("homeFailedRow"))
        return qWaitForScaled([&] { return ui.controller.homeRows()->rowCount() > 0; }, 10000);
    if (state == QLatin1String("search")) {
        if (!ui.openSearchPopup())
            return false;
        ui.type(QStringLiteral("abyss"));
        return qWaitForScaled(
            [&] { return ui.controller.search()->state() == Kinefin::SearchModel::Results; },
            10000);
    }
    if (state == QLatin1String("resume")) {
        if (!qWaitForScaled([&] { return ui.controller.homeRows()->rowCount() > 0; }, 10000))
            return false;
        QMetaObject::invokeMethod(root, "openResumeItems");
        return qWaitForScaled(
            [&] {
                const QQuickItem *grid = ui.item(QStringLiteral("resumeItemsGrid"));
                return grid && grid->property("count").toInt() > 0
                       && ui.controller.resumeItems()->status() == Kinefin::ResumeItemsModel::Ready;
            },
            10000);
    }
    if (state == QLatin1String("queue") || state == QLatin1String("queueEmpty")) {
        if (state == QLatin1String("queue")) {
            ui.fillQueue();
            if (!qWaitForScaled([&] { return ui.controller.queue()->count() == 5; }, 10000))
                return false;
        }
        return ui.openQueueDialog() != nullptr;
    }
    if (state == QLatin1String("tvTab")) {
        if (!qWaitForScaled(
                [&] { return ui.item(QStringLiteral("libraryCard_") + kSeries) != nullptr; }, 10000)
            || !ui.openLibraryTile(kSeries))
            return false;
        return qWaitForScaled(
            [&] {
                return ui.rootTab() == QLatin1String("tvshows")
                       && ui.controller.shows()->status() != Kinefin::LibraryItemsModel::Loading;
            },
            10000);
    }
    if (!qWaitForScaled(
            [&] { return ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr; }, 10000)
        || !ui.openLibraryTile(kMovies))
        return false;
    if (state == QLatin1String("moviesTwoLibraries"))
        return qWaitForScaled(
            [&] {
                return ui.controller.movies()->status() != Kinefin::LibraryItemsModel::Loading
                       && ui.item(QStringLiteral("librarySelector"))
                       && ui.item(QStringLiteral("librarySelector"))->isVisible();
            },
            10000);
    if (state == QLatin1String("browse")) {
        // The Favorites and Genres sub-tabs on, the list view, a status and a feature filter: every row of the page showing
        ui.settings.setValue(QStringLiteral("library"), QStringLiteral("tabs.movies.genres"), true);
        auto *movies = ui.controller.movies();
        movies->setViewMode(QStringLiteral("list"));
        movies->setFilterValues(
            QVariantMap{{QStringLiteral("played"), QStringLiteral("Unplayed")},
                        {QStringLiteral("features"), QStringList{QStringLiteral("Subtitles")}}});
        return qWaitForScaled(
            [&] {
                return movies->status() != Kinefin::LibraryItemsModel::Loading
                       && subtabButton(ui, QStringLiteral("genres")) != nullptr
                       && ui.item(QStringLiteral("filterChip_1")) != nullptr
                       && ui.item(QStringLiteral("libraryList")) != nullptr;
            },
            10000);
    }
    // The grid is built asynchronously after the first page, failed or not
    if (state == QLatin1String("library") || state == QLatin1String("libraryFailed"))
        return qWaitForScaled(
            [&] {
                return ui.controller.movies()->status() != Kinefin::LibraryItemsModel::Loading
                       && libraryViewBuilt(ui);
            },
            10000);
    if (state == QLatin1String("rails")) {
        if (!qWaitForScaled([&] { return ui.controller.movies()->genreOptions()->available(); },
                            10000))
            return false;
        QMetaObject::invokeMethod(
            root, "openGenres",
            Q_ARG(QVariant, QVariant::fromValue(ui.item(QStringLiteral("libraryPage")))));
        return qWaitForScaled(
            [&] { return ui.showsText(QStringLiteral("Could not load this genre"), false); },
            10000);
    }
    // details and detailsMissing: the first card of the grid
    QQuickItem *card = nullptr;
    const QString cardId = state == QLatin1String("details")
                               ? kMovieId
                               : QStringLiteral("c2c3d4e5f6a7b8c9d0e1f2a3b4c5d6e7");
    if (!qWaitForScaled(
            [&] {
                return (card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                          QStringLiteral("mediaCard_") + cardId))
                       != nullptr;
            },
            10000))
        return false;
    ui.clickCenter(card);
    return wait(QStringLiteral("itemDetailsPage"))
           && qWaitForScaled(
               [&] {
                   return ui.showsText(state == QLatin1String("details")
                                           ? QStringLiteral("Cast and Crew")
                                           : QStringLiteral("This item is not available"));
               },
               10000);
}

// The button with this label inside `root` (an entry of the saved servers, the add-server card)
inline QQuickItem *buttonLabelled(QQuickItem *root, const QString &label)
{
    for (QQuickItem *candidate : allItems(root)) {
        if (candidate->inherits("QQuickAbstractButton")
            && candidate->property("text").toString() == label)
            return candidate;
    }
    return nullptr;
}

// The active window as KWin draws it, title bar, shadow and rounded corners included, at the output's scale: a window cannot draw its own server-side decoration, so build/screenshots.sh runs the documentation shots inside a nested KWin
inline QImage kwinActiveWindowShot()
{
    int pipeEnds[2];
    if (pipe2(pipeEnds, O_CLOEXEC) != 0)
        return {};
    QDBusMessage answer;
    {
        // The message holds a duplicate of the write end: it has to be gone before the read can see the end of the pixels
        QDBusMessage call = QDBusMessage::createMethodCall(
            QStringLiteral("org.kde.KWin.ScreenShot2"), QStringLiteral("/org/kde/KWin/ScreenShot2"),
            QStringLiteral("org.kde.KWin.ScreenShot2"), QStringLiteral("CaptureActiveWindow"));
        call << QVariantMap{{QStringLiteral("include-decoration"), true},
                            {QStringLiteral("include-shadow"), true},
                            {QStringLiteral("native-resolution"), true}}
             << QVariant::fromValue(QDBusUnixFileDescriptor(pipeEnds[1]));
        // KWin answers with the size and format first and writes the pixels to the pipe afterwards, so the blocking call cannot fill the pipe
        answer = QDBusConnection::sessionBus().call(call, QDBus::Block, scaled(10000));
    }
    ::close(pipeEnds[1]);
    const QDBusReply<QVariantMap> reply(answer);
    QByteArray pixels;
    if (reply.isValid()) {
        char buffer[65536];
        pollfd readable{pipeEnds[0], POLLIN, 0};
        for (;;) {
            const int ready = ::poll(&readable, 1, scaled(10000));
            if (ready < 0 && errno == EINTR)
                continue;
            if (ready <= 0)
                break;
            const ssize_t n = ::read(pipeEnds[0], buffer, sizeof buffer);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                break;
            pixels.append(buffer, n);
        }
    } else {
        std::fprintf(stderr, "KWin screenshot: %s\n", qPrintable(reply.error().message()));
    }
    ::close(pipeEnds[0]);
    const QVariantMap meta = reply.value();
    const int width = meta.value(QStringLiteral("width")).toInt();
    const int height = meta.value(QStringLiteral("height")).toInt();
    const int stride = meta.value(QStringLiteral("stride")).toInt();
    // KWin sends one of the 32-bit formats (RGBA8888 premultiplied as of KWin 6.8); anything else is refused rather than read with a wrong layout
    const auto format = QImage::Format(meta.value(QStringLiteral("format")).toInt());
    const QList<QImage::Format> known{
        QImage::Format_RGBA8888_Premultiplied, QImage::Format_RGBA8888, QImage::Format_RGBX8888,
        QImage::Format_ARGB32_Premultiplied,   QImage::Format_ARGB32,   QImage::Format_RGB32};
    if (!known.contains(format) || width <= 0 || height <= 0 || stride < width * 4
        || pixels.size() < qsizetype(stride) * height) {
        std::fprintf(stderr,
                     "KWin screenshot: unexpected image %dx%d, stride %d, format %d, %lld bytes\n",
                     width, height, stride, int(format), static_cast<long long>(pixels.size()));
        return {};
    }
    return QImage(reinterpret_cast<const uchar *>(pixels.constData()), width, height, stride,
                  format)
        .copy();
}

// Saves the fixture server with a session (the list holds the servers of saved users), then switches back to the Servers page with it listed
inline bool saveServerAndShowServers(Ui &ui)
{
    if (!ui.signIn())
        return false;
    ui.controller.cancel();
    return ui.reach(ConnectionController::Idle, QStringLiteral("serversPage"))
           && qWaitForScaled([&] { return ui.item(QStringLiteral("savedServerEntry")) != nullptr; },
                             5000)
           // The first cover of the connection is gone before the test starts clicking
           && qWaitForScaled([&] { return !ui.window->property("startupVisible").toBool(); }, 5000);
}

// The port of a server that is not listening any more
inline quint16 closedPort()
{
    QTcpServer closed;
    if (!closed.listen(QHostAddress::LocalHost))
        return 0;
    const quint16 port = closed.serverPort();
    closed.close();
    return port;
}
} // namespace

namespace {
// The pixels of a grid unit, read from the shell: its wide limit is 36 whole grid units
// True when the first built tile of a grid starts at least a quarter of a grid unit (about the large spacing) inside the grid's left edge (the right one in a mirrored layout is not looked at)
inline bool firstTileClearOfTheLeftEdge(const QQuickItem *grid, qreal gridUnit)
{
    const qreal gridLeft = grid->mapToScene(QPointF(0, 0)).x();
    qreal tileLeft = -1;
    for (QQuickItem *child : allItems(const_cast<QQuickItem *>(grid))) {
        if (child->objectName().startsWith(QStringLiteral("mediaCard_")) && child->isVisible()) {
            // Where the grid places the tile: a card grown under the pointer draws a little past that
            const qreal left = child->parentItem()->mapToScene(child->position()).x();
            tileLeft = tileLeft < 0 ? left : qMin(tileLeft, left);
        }
    }
    return tileLeft >= 0 && tileLeft - gridLeft >= gridUnit / 4;
}

inline qreal gridUnitOf(const Ui &ui)
{
    return ui.window->property("wideLimit").toReal() / 36;
}

inline QRectF sceneRect(const QQuickItem *item)
{
    return item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
}

// The background item of a control: for a button of the bars, its box
inline QQuickItem *backgroundOf(const QQuickItem *control)
{
    return control->property("background").value<QQuickItem *>();
}

// Empty when `box` is drawn as a box of the bars (OsdBox): a rounded rectangle in the OSD's background colour a little see-through, outlined by one pixel at about a fifth of the opacity, with no gradient; else what is wrong with it
inline QString osdBoxProblem(QQuickItem *box)
{
    if (!box || !box->inherits("QQuickRectangle"))
        return QStringLiteral("it is no rectangle");
    if (box->property("radius").toReal() <= 0)
        return QStringLiteral("it is not rounded");
    // The colour under the pointer is tinted: the box says what it is at rest
    const QVariant base = box->property("base");
    const QColor fill =
        base.isValid() ? base.value<QColor>() : box->property("color").value<QColor>();
    if (qAbs(fill.alphaF() - 0.9) >= 0.02)
        return QStringLiteral("it is not about 0.9 opaque");
    if (QQmlProperty(box, QStringLiteral("border.width")).read().toInt() != 1)
        return QStringLiteral("its outline is not one pixel wide");
    const QColor outline = QQmlProperty(box, QStringLiteral("border.color")).read().value<QColor>();
    if (qAbs(outline.alphaF() - 0.2) >= 0.02)
        return QStringLiteral("its outline is not about 0.2 opaque");
    for (const QObject *child : box->children()) {
        if (child->inherits("QQuickGradient"))
            return QStringLiteral("it has a gradient");
    }
    return {};
}

// The FormCards showing under root (a FormHeader has a maximum width too, but no delegates); the item spans the space its parent gives it, the card surface is inside
inline QList<QQuickItem *> visibleFormCards(QQuickItem *root)
{
    QList<QQuickItem *> cards;
    for (QQuickItem *candidate : allItems(root)) {
        if (candidate->isVisible() && candidate->width() > 0
            && candidate->property("delegates").isValid()
            && candidate->property("cardWidthRestricted").isValid())
            cards << candidate;
    }
    return cards;
}

// The surface of a FormCard is its shadowed rectangle (the only child with a border width), centred in the item up to the card's maximum width
inline QRectF cardSurface(const QQuickItem *card)
{
    for (const QQuickItem *child : card->childItems()) {
        if (child->property("borderWidth").isValid())
            return sceneRect(child);
    }
    return {};
}

// What is wrong with the form cards under root: a surface wider than the card's maximum width, or not centred in what its parent gives it. Empty when all is well
inline QStringList formCardProblems(QQuickItem *root)
{
    QStringList problems;
    for (const QQuickItem *card : visibleFormCards(root)) {
        const QRectF surface = cardSurface(card);
        const QRectF space = sceneRect(card->parentItem());
        if (surface.isEmpty())
            problems << QStringLiteral("no surface in %1").arg(Ui::describe(card));
        else if (surface.width() > card->property("maximumWidth").toReal() + 2)
            problems << QStringLiteral("card %1 is %2 px wide, the maximum is %3")
                            .arg(Ui::describe(card))
                            .arg(surface.width())
                            .arg(card->property("maximumWidth").toReal());
        else if (qAbs((surface.left() - space.left()) - (space.right() - surface.right())) > 1)
            problems << QStringLiteral("card %1 is off-centre: gaps %2 and %3")
                            .arg(Ui::describe(card))
                            .arg(surface.left() - space.left())
                            .arg(space.right() - surface.right());
    }
    return problems;
}

// The Settings page at this window width: the list of entries sits at 13 grid units beside the content in a wide window, and shows alone below the wide limit until an entry opens in place of it; the heading and the cards sit on one centred column at the FormCard default width. Empty when all is well
inline QStringList settingsFormProblems(const Ui &ui, int width)
{
    QStringList problems;
    const bool wide = width >= ui.window->property("wideLimit").toInt();
    const auto shown = [&](const QString &name) {
        const QQuickItem *entry = ui.item(name);
        return entry && entry->isVisible();
    };
    const QQuickItem *page = ui.item(QStringLiteral("settingsPage"));
    const bool entryOpen = page && page->property("entryOpen").toBool();
    const bool listShown = shown(QStringLiteral("settingsCategory_main"));
    const bool paneShown = shown(QStringLiteral("settingsContentView"));
    if (listShown != (wide || !entryOpen))
        problems << QStringLiteral(
                        "the list of entries is %1 at %2 px (wide mode from %3, entry open: %4)")
                        .arg(listShown ? QStringLiteral("showing") : QStringLiteral("hidden"))
                        .arg(width)
                        .arg(ui.window->property("wideLimit").toInt())
                        .arg(entryOpen);
    if (paneShown != (wide || entryOpen))
        problems << QStringLiteral("the content is %1 at %2 px (entry open: %3)")
                        .arg(paneShown ? QStringLiteral("showing") : QStringLiteral("hidden"))
                        .arg(width)
                        .arg(entryOpen);
    const QQuickItem *list = ui.item(QStringLiteral("settingsEntryList"));
    if (wide && list && qAbs(sceneRect(list).width() - 13 * gridUnitOf(ui)) > 1)
        problems << QStringLiteral("the list is %1 px wide, the sidebar width is 13 grid units")
                        .arg(sceneRect(list).width());
    if (!paneShown)
        return problems;
    QQuickItem *view = ui.item(QStringLiteral("settingsContentView"));
    const QQuickItem *heading = ui.item(QStringLiteral("settingsContentHeading"));
    const QList<QQuickItem *> cards = visibleFormCards(view);
    if (!heading || cards.isEmpty())
        return problems << QStringLiteral("the form is not showing");
    for (const QQuickItem *card : cards) {
        if (card->property("maximumWidth").toReal() > 30 * gridUnitOf(ui) + 0.5)
            problems << QStringLiteral("a card maximum is %1 px, over the default of 30 grid units")
                            .arg(card->property("maximumWidth").toReal());
    }
    problems << formCardProblems(view);
    const QRectF surface = cardSurface(cards.constFirst());
    if (qAbs(sceneRect(heading).left() - surface.left()) > 1)
        problems << QStringLiteral("the heading starts at %1 px, the card at %2")
                        .arg(sceneRect(heading).left())
                        .arg(surface.left());
    return problems;
}

// The columns of a grid view: at least one, and the cells fill the grid's usable width (without the page margin and the scroll bar, where the grid reserves them) up to a pixel per column
inline QStringList gridProblems(const QQuickItem *grid, qreal tileWidth)
{
    QStringList problems;
    const int columns = grid->property("columns").toInt();
    const qreal cells = columns * grid->property("cellWidth").toReal();
    const QVariant reserved = grid->property("usableWidth");
    const qreal usable = reserved.isValid() ? reserved.toReal() : grid->width();
    if (columns < 1)
        problems << QStringLiteral("%1 has %2 columns").arg(Ui::describe(grid)).arg(columns);
    if (tileWidth > 0 && columns != qMax(1, qFloor(usable / tileWidth)))
        problems << QStringLiteral("%1 has %2 columns for %3 px")
                        .arg(Ui::describe(grid))
                        .arg(columns)
                        .arg(usable);
    if (cells > usable || cells <= usable - columns - 1)
        problems << QStringLiteral("the cells of %1 cover %2 px of %3")
                        .arg(Ui::describe(grid))
                        .arg(cells)
                        .arg(usable);
    if (usable > grid->width())
        problems << QStringLiteral("%1 has %2 usable px of %3")
                        .arg(Ui::describe(grid))
                        .arg(usable)
                        .arg(grid->width());
    return problems;
}

// A block of reading content: capped at the shell's reading width and centred in its container
inline QStringList readingProblems(const Ui &ui, const QQuickItem *block,
                                   const QQuickItem *container)
{
    QStringList problems;
    const qreal reading = ui.window->property("readingWidth").toReal();
    // A delegate that spans its container keeps its side margins as insets: the visible part is what counts
    const QRectF rect = sceneRect(block).adjusted(block->property("leftInset").toReal(), 0,
                                                  -block->property("rightInset").toReal(), 0);
    const QRectF space = sceneRect(container);
    if (rect.width() > reading + 1)
        problems << QStringLiteral("%1 is %2 px wide, the reading width is %3")
                        .arg(Ui::describe(block))
                        .arg(rect.width())
                        .arg(reading);
    if (qAbs((rect.left() - space.left()) - (space.right() - rect.right())) > 1)
        problems << QStringLiteral("%1 is off-centre: gaps %2 and %3")
                        .arg(Ui::describe(block))
                        .arg(rect.left() - space.left())
                        .arg(space.right() - rect.right());
    return problems;
}

// What is wrong with the width rules of the page `state` shows at this window width, besides the layout problems every page is checked for. Empty when all is well
inline QStringList pageWidthProblems(const Ui &ui, const QString &state, int width)
{
    QStringList problems = ui.layoutProblems();
    const qreal unit = gridUnitOf(ui);
    if (state == QLatin1String("settings")) {
        problems << settingsFormProblems(ui, width);
    } else if (state == QLatin1String("preferences")) {
        // The User entry of Settings: the form in the content pane, the list folded as for any entry
        QQuickItem *form = ui.item(QStringLiteral("userPreferencesForm"));
        if (!form || visibleFormCards(form).isEmpty()) {
            problems << QStringLiteral("no form card showing");
        } else
            problems << formCardProblems(form) << settingsFormProblems(ui, width);
    } else if (state == QLatin1String("details")) {
        const QQuickItem *header = ui.item(QStringLiteral("detailsHeaderContent"));
        if (header)
            problems << readingProblems(ui, header, header->parentItem());
        else
            problems << QStringLiteral("the item header is not there");
    } else if (state == QLatin1String("queue")) {
        const QQuickItem *list = ui.item(QStringLiteral("queueList"));
        for (int row = 0; list; ++row) {
            const QQuickItem *entry = ui.item(QStringLiteral("queueRow_%1").arg(row));
            if (!entry)
                break;
            problems << readingProblems(ui, entry, list);
        }
        if (!ui.item(QStringLiteral("queueRow_0")))
            problems << QStringLiteral("no queue row showing");
    } else if (state == QLatin1String("favorites")) {
        // A row for each type the fixture has, inside the page
        const QQuickItem *page = ui.item(QStringLiteral("favoritesPage"));
        for (const QString &type :
             {QStringLiteral("Movie"), QStringLiteral("Series"), QStringLiteral("Episode")}) {
            const QQuickItem *row = ui.item(QStringLiteral("favoritesRow_") + type);
            if (!page || !row || !row->isVisible())
                problems << QStringLiteral("the %1 row is not showing").arg(type);
            else if (sceneRect(row).left() < sceneRect(page).left() - 1
                     || sceneRect(row).right() > sceneRect(page).right() + 1)
                problems << QStringLiteral("the %1 row is %2 px wide in a page of %3 px")
                                .arg(type)
                                .arg(sceneRect(row).width())
                                .arg(sceneRect(page).width());
        }
    } else if (state == QLatin1String("favoritesSection")) {
        if (const QQuickItem *grid = ui.item(QStringLiteral("favoritesSectionGrid")))
            problems << gridProblems(grid, 10 * unit);
        else
            problems << QStringLiteral("the favorites section grid is not there");
    } else if (state == QLatin1String("library")) {
        if (const QQuickItem *grid = ui.item(QStringLiteral("libraryGrid")))
            problems << gridProblems(grid, 0);
        else
            problems << QStringLiteral("the library grid is not there");
    }
    return problems;
}

// The Kirigami action or menu entry of the library page with this object name, triggered the way a click does
inline bool triggerAction(const Ui &ui, const QString &name)
{
    QObject *action = ui.popup(name);
    return action && QMetaObject::invokeMethod(action, "trigger");
}

// One field of each facet of the filter dialog's list, in order
inline QStringList facetField(const Ui &ui, const QString &field)
{
    QStringList values;
    const QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    if (!dialog)
        return values;
    for (const QVariant &facet : dialog->property("facets").toList())
        values << facet.toMap().value(field).toString();
    return values;
}

// The titles of the facets
inline QStringList facetTitles(const Ui &ui)
{
    return facetField(ui, QStringLiteral("title"));
}

// The keys of the facets, which the object names and the dialog use
inline QStringList facetKeys(const Ui &ui)
{
    return facetField(ui, QStringLiteral("key"));
}

// The facet that the pane of the filter dialog shows
inline QString currentFacetOf(const Ui &ui)
{
    const QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    return dialog ? dialog->property("currentFacet").toString() : QString();
}

// Opens the filter dialog once it is fully open: its footer buttons only answer then. A dialog still closing from the last Apply finishes first, so that it opens again from what the model has
inline bool openFilterDialog(const Ui &ui)
{
    QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    if (!dialog
        || !qWaitForScaled([dialog] { return !dialog->property("visible").toBool(); }, 5000))
        return false;
    return QMetaObject::invokeMethod(dialog, "open")
           && qWaitForScaled([dialog] { return dialog->property("opened").toBool(); }, 5000);
}

// Flips one option of the open filter dialog (the options below the first rows of its list have no item until scrolled to)
inline bool toggleOption(const Ui &ui, const QString &facet, const QVariant &value)
{
    QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    QVariantMap entry;
    entry.insert(QStringLiteral("facet"), facet);
    entry.insert(QStringLiteral("value"), value);
    return dialog && QMetaObject::invokeMethod(dialog, "toggle", Q_ARG(QVariant, entry));
}

// The tags that leave no room in the query of `model` for another tag: long ones first, then ever shorter ones. The state fits (the filter editor would have taken it), a tag of any usual length does not
inline Kinefin::LibraryFilterState tagsFillingTheQuery(const Kinefin::LibraryItemsModel &model)
{
    Kinefin::LibraryFilterState state;
    const auto fits = [&](const Kinefin::LibraryFilterState &candidate) {
        return candidate.tags.size() <= Kinefin::MaxFilterValues
               && model.filtersFit(Kinefin::LibraryItemsModel::filtersToVariant(candidate));
    };
    int index = 0;
    for (const int length : {125, 100, 32, 4}) {
        while (true) {
            Kinefin::LibraryFilterState next = state;
            const QString padding(length,
                                  length == 125 ? QChar(0x00e9) : QChar(u'a' + length % 20));
            next.tags.append(padding
                             + QString::number(index++).rightJustified(3, QLatin1Char('0')));
            if (!fits(next))
                break;
            state = next;
        }
    }
    return state;
}

// The query of the most recent Items request the server saw
inline QUrlQuery lastItemsQuery(const Ui &ui)
{
    return FakeJellyfin::capturedListingQuery(
        ui.server.lastListingRoute.value(QStringLiteral("Items")));
}

// The visible item with this object name, once it has a size
inline QQuickItem *shownItem(const Ui &ui, const QString &name)
{
    QQuickItem *found = ui.item(name);
    return found && found->isVisible() && found->width() > 0 && found->height() > 0 ? found
                                                                                    : nullptr;
}

// Asks the open filter dialog to show a facet, as a click on its entry does; true once the pane has it. It does not wait, so a QTRY_* around it looks again
inline bool selectFacet(const Ui &ui, const QString &key)
{
    QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    return dialog && QMetaObject::invokeMethod(dialog, "showFacet", Q_ARG(QVariant, key))
           && dialog->property("currentFacet").toString() == key;
}

// Shows a facet in the pane of the open filter dialog and waits until it is there: the search field of a facet that has one shows with it
inline bool showFacet(const Ui &ui, const QString &key)
{
    return qWaitForScaled(
        [&] {
            if (!selectFacet(ui, key))
                return false;
            const QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
            return !dialog->property("searchable").toBool()
                   || shownItem(ui, QStringLiteral("filterSearch")) != nullptr;
        },
        5000);
}

// The facet of the filter dialog that lists the filter `field` (the `facet` of one of its rows: played, genreIds, ...)
inline QString facetOfField(const QString &field)
{
    static const QHash<QString, QString> facets{
        {QStringLiteral("played"), QStringLiteral("status")},
        {QStringLiteral("resumable"), QStringLiteral("status")},
        {QStringLiteral("favorites"), QStringLiteral("status")},
        {QStringLiteral("features"), QStringLiteral("features")},
        {QStringLiteral("quality"), QStringLiteral("quality")},
        {QStringLiteral("is4K"), QStringLiteral("quality")},
        {QStringLiteral("is3D"), QStringLiteral("quality")},
        {QStringLiteral("videoTypes"), QStringLiteral("videoType")},
        {QStringLiteral("seriesStatus"), QStringLiteral("seriesStatus")},
        {QStringLiteral("episodeKind"), QStringLiteral("episodes")},
        {QStringLiteral("genreIds"), QStringLiteral("genres")},
        {QStringLiteral("tags"), QStringLiteral("tags")},
        {QStringLiteral("officialRatings"), QStringLiteral("ratings")},
        {QStringLiteral("years"), QStringLiteral("years")}};
    return facets.value(field);
}

// The rows of the facet that the open filter dialog shows: `facet`, `value`, `label` and `key` of each
inline QVariantList optionRowsOf(const Ui &ui)
{
    const QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    return dialog ? dialog->property("rows").toList() : QVariantList{};
}

// Shows the facet of a filter in the open filter dialog and scrolls its list towards one value: a row has no item before it is near the view, so callers look again until the item is there
inline bool revealFilterEntry(const Ui &ui, const QString &field, const QVariant &value)
{
    QQuickItem *list = ui.item(QStringLiteral("filterOptionsList"));
    if (!list || !selectFacet(ui, facetOfField(field)))
        return false;
    const QVariantList rows = optionRowsOf(ui);
    for (qsizetype i = 0; i < rows.size(); ++i) {
        const QVariantMap row = rows.at(i).toMap();
        if (row.value(QStringLiteral("facet")).toString() != field
            || row.value(QStringLiteral("value")) != value)
            continue;
        constexpr int ListViewCenter = 1;
        QMetaObject::invokeMethod(list, "positionViewAtIndex", Q_ARG(int, int(i)),
                                  Q_ARG(int, ListViewCenter));
        return true;
    }
    return false;
}

// Scrolls the list of the Tags facet to this tag: a row has no item before it is near the view
inline bool revealTag(const Ui &ui, const QString &tag)
{
    return revealFilterEntry(ui, QStringLiteral("tags"), tag);
}

// The texts of the rows of the facet that shows, in the order of its list
inline QStringList tagRowValues(const Ui &ui)
{
    QStringList values;
    for (const QVariant &row : optionRowsOf(ui))
        values << row.toMap().value(QStringLiteral("value")).toString();
    return values;
}

// The sub-tab entries of the library toolbar: the ids of its buttons that show, in the order of the toolbar (the main list has none)
inline QStringList subtabIds(const Ui &ui)
{
    QStringList ids;
    for (const QString &id :
         {QStringLiteral("suggestions"), QStringLiteral("favorites"), QStringLiteral("collections"),
          QStringLiteral("upcoming"), QStringLiteral("genres"), QStringLiteral("networks"),
          QStringLiteral("episodes")}) {
        if (subtabButton(ui, id))
            ids << id;
    }
    return ids;
}

inline void setSubtabSetting(Ui &ui, const QString &id, bool on)
{
    ui.settings.setValue(QStringLiteral("library"), QStringLiteral("tabs.") + id, on);
}

// The toolbar of the library page builds its buttons a moment after its actions change, and a window or a page that goes meanwhile makes Kirigami warn about a delegate destroyed during incubation: waits until the items of the toolbar hold still
inline void settleToolbar(const Ui &ui)
{
    qsizetype last = -1;
    int still = 0;
    (void)qWaitForScaled(
        [&] {
            const QQuickItem *bar = ui.item(QStringLiteral("libraryToolbar"));
            const qsizetype now = bar ? allItems(const_cast<QQuickItem *>(bar)).size() : 0;
            still = now == last ? still + 1 : 0;
            last = now;
            QTest::qWait(60);
            return still >= 4;
        },
        5000);
}

// Clicks the toolbar button of a sub-tab (a checked one leads back to the main list). A button of a toolbar that was just created or shown is laid out a moment later, so a click at the spot it has at first could land beside it: the button is clicked by itself
inline bool selectSubtab(const Ui &ui, const QString &id)
{
    QQuickItem *button = nullptr;
    if (!qWaitForScaled([&] { return (button = subtabButton(ui, id)) != nullptr; }, 5000))
        return false;
    return QMetaObject::invokeMethod(button, "click");
}

// The items of the filter dialog's button row, which is the last row of its body: the dialog has no footer of its own
inline QList<QQuickItem *> filterFooterItems(const Ui &ui)
{
    const QObject *dialog = ui.popup(QStringLiteral("filterDialog"));
    return dialog ? allItems(dialog->property("contentItem").value<QQuickItem *>())
                  : QList<QQuickItem *>{};
}

// The button of the footer of a dialog that shows the Kirigami action `actionName` (one of its customFooterActions), null until the footer has it
inline QQuickItem *footerButtonOf(const Ui &ui, const QString &dialogName,
                                  const QString &actionName)
{
    const QObject *dialog = ui.popup(dialogName);
    const QObject *action = ui.popup(actionName);
    if (!dialog || !action)
        return nullptr;
    for (QQuickItem *item : allItems(dialog->property("footer").value<QQuickItem *>())) {
        if (item->inherits("QQuickAbstractButton")
            && item->property("action").value<QObject *>() == action)
            return item;
    }
    return nullptr;
}

// Click a visible, enabled button of the filter dialog's button row, not the action itself. Matching the label as well as the action handles Kirigami versions that do not forward actions to QQuickAbstractButton.action
inline bool clickActionButton(const Ui &ui, const QString &actionName)
{
    QObject *action = ui.popup(actionName);
    if (!action)
        return false;
    const QString label = action->property("text").toString();
    for (QQuickItem *button : filterFooterItems(ui)) {
        if (!button->inherits("QQuickAbstractButton") || !button->isVisible()
            || !button->isEnabled() || button->width() <= 0 || button->height() <= 0
            || Ui::clippedAway(button))
            continue;
        const QObject *bound = button->property("action").value<QObject *>();
        if (bound == action || (!label.isEmpty() && button->property("text").toString() == label))
            return QMetaObject::invokeMethod(button, "click");
    }
    return false;
}

// Waits until the button can be clicked, then clicks it once. Not for QTRY_VERIFY: that macro evaluates its expression a second time after it succeeded, which would click again on the page the first click closed
inline bool clickActionButtonWhenReady(const Ui &ui, const QString &actionName)
{
    return qWaitForScaled([&] { return clickActionButton(ui, actionName); }, 5000);
}

// Gives the focus to the first control of the rail (the button floating in the corner of a Compact window), away from the page
inline bool focusOutsideThePage(const Ui &ui)
{
    for (QQuickItem *item :
         allItems(ui.railShows() ? ui.sidebar() : ui.item(QStringLiteral("navigationButton")))) {
        if (item->activeFocusOnTab() && item->isVisible() && item->isEnabled()) {
            item->forceActiveFocus(Qt::OtherFocusReason);
            return item->hasActiveFocus();
        }
    }
    return false;
}

// Report the buttons in the actual footer, including buttons without a bound
// action, rather than unrelated toolbar buttons in the application window.
inline QString describeButtons(const Ui &ui)
{
    QStringList parts;
    for (QQuickItem *button : filterFooterItems(ui)) {
        if (!button->inherits("QQuickAbstractButton"))
            continue;
        const QObject *action = button->property("action").value<QObject *>();
        parts << QStringLiteral("%1 -> %2 visible=%3 enabled=%4 width=%5 text='%6'")
                     .arg(action ? action->objectName() : QStringLiteral("(no bound action)"),
                          Ui::describe(button))
                     .arg(button->isVisible())
                     .arg(button->isEnabled())
                     .arg(button->width())
                     .arg(button->property("text").toString());
    }
    return parts.isEmpty() ? QStringLiteral("no abstract button exists in the filter dialog footer")
                           : parts.join(QStringLiteral("; "));
}

// The first row of cards of the library grid, left to right (scene coordinates), with the grid, its scroll bar and its gutter
struct CardGridGeometry {
    QList<QRectF> firstRow;
    QRectF scrollBar;
    QRectF grid;
    qreal gutter = 0;
};

inline CardGridGeometry cardGridGeometry(Ui &ui)
{
    CardGridGeometry geometry;
    QQuickItem *grid = ui.item(QStringLiteral("libraryGrid"));
    QQuickItem *bar = ui.item(QStringLiteral("libraryGridScrollBar"));
    if (!grid || !bar)
        return geometry;
    geometry.gutter = grid->property("gutter").toReal();
    geometry.grid = QRectF(grid->mapToScene(QPointF(0, 0)), QSizeF(grid->width(), grid->height()));
    geometry.scrollBar =
        QRectF(bar->mapToScene(QPointF(0, 0)), QSizeF(bar->width(), bar->height()));
    QList<QRectF> cards;
    const QList<QQuickItem *> items = ui.itemsStartingWith(QStringLiteral("mediaCard_"));
    for (QQuickItem *card : items) {
        if (card->isVisible() && card->isEnabled())
            cards.append(
                QRectF(card->mapToScene(QPointF(0, 0)), QSizeF(card->width(), card->height())));
    }
    std::sort(cards.begin(), cards.end(), [](const QRectF &a, const QRectF &b) {
        return a.y() < b.y() || (qFuzzyCompare(a.y() + 1, b.y() + 1) && a.x() < b.x());
    });
    for (const QRectF &card : std::as_const(cards)) {
        if (!qFuzzyCompare(card.y() + 1, cards.constFirst().y() + 1))
            break;
        geometry.firstRow.append(card);
    }
    return geometry;
}
} // namespace

// A stand-in for the player of the window: it records what the shell asked it to play and refuses, so no player page opens
class QuickPlayStub : public QObject {
    Q_OBJECT
  public:
    struct Call {
        QString id;
        qint64 resumeTicks = 0;
    };
    Q_INVOKABLE bool playItem(const QString &id, qint64 resumeTicks)
    {
        calls.push_back({id, resumeTicks});
        return false;
    }
    struct StreamCall {
        QString id;
        qint64 resumeTicks = 0;
        int audio = 0;
        int subtitle = 0;
        QString sourceId;
    };
    Q_INVOKABLE bool playItemWithStreams(const QString &id, qint64 resumeTicks, int audio,
                                         int subtitle, const QString &sourceId = {})
    {
        streamCalls.push_back({id, resumeTicks, audio, subtitle, sourceId});
        return false;
    }
    Q_INVOKABLE bool playSequence(const QStringList &ids)
    {
        sequenceCalls.push_back(ids);
        return false;
    }
    QList<Call> calls;
    QList<StreamCall> streamCalls;
    QList<QStringList> sequenceCalls;
};

// What the player page reads and calls, without mpv (the video item takes only the real controller and stays empty): the calls are recorded by name and argument
// The SDL3 gamepads of the shell, as far as the shortcuts dialog and the commands read them
class GamepadStub : public QObject {
    Q_OBJECT
    Q_PROPERTY(int connectedCount MEMBER connectedCount NOTIFY changed)
    Q_PROPERTY(QStringList faceLabels MEMBER faceLabels NOTIFY changed)
  public:
    int connectedCount = 0;
    QStringList faceLabels = {QStringLiteral("Cross"), QStringLiteral("Circle"),
                              QStringLiteral("Square"), QStringLiteral("Triangle")};

  Q_SIGNALS:
    void changed();
};

class PlayerStub : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool active MEMBER active NOTIFY changed)
    Q_PROPERTY(bool loading MEMBER loading NOTIFY changed)
    Q_PROPERTY(bool paused MEMBER paused NOTIFY changed)
    Q_PROPERTY(QString title MEMBER title NOTIFY changed)
    Q_PROPERTY(QString subtitle MEMBER subtitle NOTIFY changed)
    Q_PROPERTY(QString errorText MEMBER errorText NOTIFY changed)
    Q_PROPERTY(bool canRetry MEMBER canRetry NOTIFY changed)
    Q_PROPERTY(qint64 positionTicks MEMBER positionTicks NOTIFY changed)
    Q_PROPERTY(qint64 durationTicks MEMBER durationTicks NOTIFY changed)
    Q_PROPERTY(bool canSeek MEMBER canSeek NOTIFY changed)
    Q_PROPERTY(double rate MEMBER rate NOTIFY changed)
    Q_PROPERTY(int volume MEMBER volume NOTIFY changed)
    Q_PROPERTY(int maxVolume MEMBER maxVolume NOTIFY changed)
    Q_PROPERTY(bool muted MEMBER muted NOTIFY changed)
    Q_PROPERTY(double audioDelay MEMBER audioDelay NOTIFY changed)
    Q_PROPERTY(double subtitleDelay MEMBER subtitleDelay NOTIFY changed)
    Q_PROPERTY(bool shuffle MEMBER shuffle NOTIFY changed)
    Q_PROPERTY(int repeatMode MEMBER repeatMode NOTIFY changed)
    Q_PROPERTY(int currentIndex MEMBER currentIndex NOTIFY changed)
    Q_PROPERTY(int queueCount MEMBER queueCount NOTIFY changed)
    Q_PROPERTY(bool hasNext MEMBER hasNext NOTIFY changed)
    Q_PROPERTY(bool hasPrevious MEMBER hasPrevious NOTIFY changed)
    Q_PROPERTY(int partNumber MEMBER partNumber NOTIFY changed)
    Q_PROPERTY(int partCount MEMBER partCount NOTIFY changed)
    Q_PROPERTY(int introNumber MEMBER introNumber NOTIFY changed)
    Q_PROPERTY(int introCount MEMBER introCount NOTIFY changed)
    Q_PROPERTY(QVariantList audioTracks MEMBER audioTracks NOTIFY changed)
    Q_PROPERTY(QVariantList subtitleTracks MEMBER subtitleTracks NOTIFY changed)
    Q_PROPERTY(QVariantList externalSubtitles MEMBER externalSubtitles NOTIFY changed)
    Q_PROPERTY(QString previewImage MEMBER previewImage NOTIFY changed)
    Q_PROPERTY(QString skipLabel MEMBER skipLabel NOTIFY changed)
    Q_PROPERTY(int sleepRemainingMinutes MEMBER sleepRemainingMinutes NOTIFY changed)
    Q_PROPERTY(bool sleepAtEndOfItem MEMBER sleepAtEndOfItem NOTIFY changed)
    Q_PROPERTY(bool sleepAtEndOfQueue MEMBER sleepAtEndOfQueue NOTIFY changed)
    Q_PROPERTY(bool casting MEMBER casting NOTIFY changed)
    Q_PROPERTY(QString castTargetName MEMBER castTargetName NOTIFY changed)
    Q_PROPERTY(bool castCanPause MEMBER castCanPause NOTIFY changed)
    Q_PROPERTY(QString castTargetId MEMBER castTargetId NOTIFY changed)
    Q_PROPERTY(bool castHasVolume MEMBER castHasVolume NOTIFY changed)
    Q_PROPERTY(bool canContinueHere MEMBER canContinueHere NOTIFY changed)
    Q_PROPERTY(bool localPlayback MEMBER localPlayback NOTIFY changed)
    Q_PROPERTY(QObject *cast MEMBER cast NOTIFY changed)
    Q_PROPERTY(QString aspectMode MEMBER aspectMode NOTIFY changed)
    Q_PROPERTY(double videoAspect MEMBER videoAspect NOTIFY changed)
    Q_PROPERTY(bool nightMode MEMBER nightMode NOTIFY changed)
    Q_PROPERTY(QString clipLine MEMBER clipLine NOTIFY changed)
    Q_PROPERTY(QString clipReason MEMBER clipReason NOTIFY changed)
    Q_PROPERTY(QString clipLengthReason MEMBER clipLengthReason NOTIFY changed)
    Q_PROPERTY(bool clipVideoEnabled MEMBER clipVideoEnabled NOTIFY changed)
    Q_PROPERTY(bool clipGifEnabled MEMBER clipGifEnabled NOTIFY changed)
    Q_PROPERTY(bool clipSaving MEMBER clipSaving NOTIFY changed)
    Q_PROPERTY(bool clipSavingGif MEMBER clipSavingGif NOTIFY changed)
    Q_PROPERTY(double clipProgress MEMBER clipProgress NOTIFY changed)
    Q_PROPERTY(qint64 clipStartTicks MEMBER clipStartTicks NOTIFY changed)
    Q_PROPERTY(qint64 clipEndTicks MEMBER clipEndTicks NOTIFY changed)
    Q_PROPERTY(QString itemId MEMBER itemId NOTIFY changed)
    Q_PROPERTY(bool deband MEMBER deband NOTIFY changed)
    Q_PROPERTY(QVariantList shaders MEMBER shaders NOTIFY changed)
    Q_PROPERTY(QStringList activeShaders MEMBER activeShaders NOTIFY changed)
    Q_PROPERTY(bool clipLooping MEMBER clipLooping NOTIFY changed)
    Q_PROPERTY(bool canLoopClip MEMBER canLoopClip NOTIFY changed)
    Q_PROPERTY(qint64 manualQualityCap MEMBER manualQualityCap NOTIFY changed)
    Q_PROPERTY(bool qualityAvailable MEMBER qualityAvailable NOTIFY changed)
    Q_PROPERTY(bool qualitySwitching MEMBER qualitySwitching NOTIFY changed)
    Q_PROPERTY(QVariantList qualitySteps MEMBER qualitySteps NOTIFY changed)
    Q_PROPERTY(QVariantList chapters MEMBER chapters NOTIFY chaptersChanged)
    Q_PROPERTY(QVariantList segmentBands MEMBER segmentBands NOTIFY changed)
    Q_PROPERTY(int currentChapter MEMBER currentChapter NOTIFY changed)
    Q_PROPERTY(bool upNextShown MEMBER upNextShown NOTIFY changed)
    Q_PROPERTY(QVariantMap upNext MEMBER upNext NOTIFY changed)
    Q_PROPERTY(int upNextSeconds MEMBER upNextSeconds NOTIFY changed)
    Q_PROPERTY(bool hasSeriesChoices MEMBER hasSeriesChoices NOTIFY changed)
    Q_PROPERTY(bool canManageSubtitles MEMBER canManageSubtitles NOTIFY changed)
    Q_PROPERTY(QVariantList remoteSubtitles MEMBER remoteSubtitles NOTIFY remoteSubtitlesChanged)
    Q_PROPERTY(
        bool remoteSubtitleSearching MEMBER remoteSubtitleSearching NOTIFY remoteSubtitlesChanged)
    Q_PROPERTY(QString remoteSubtitleError MEMBER remoteSubtitleError NOTIFY remoteSubtitlesChanged)
  public:
    bool canManageSubtitles = false;
    QVariantList remoteSubtitles;
    bool remoteSubtitleSearching = false;
    QString remoteSubtitleError;
    QStringList remoteSearches;
    QStringList remoteDownloads;
    Q_INVOKABLE bool searchRemoteSubtitles(const QString &language)
    {
        remoteSearches << language;
        return true;
    }
    Q_INVOKABLE bool downloadRemoteSubtitle(const QString &subtitleId)
    {
        remoteDownloads << subtitleId;
        return true;
    }
    Q_INVOKABLE bool playItem(const QString &id, qint64)
    {
        record(QStringLiteral("playItem"), id);
        if (playRefused)
            return false;
        active = true;
        Q_EMIT changed();
        return true;
    }
    // Recorded with the version when one is asked for
    Q_INVOKABLE bool playItemWithStreams(const QString &id, qint64, int, int,
                                         const QString &sourceId = {})
    {
        record(QStringLiteral("playItemWithStreams"),
               sourceId.isEmpty() ? id : id + QLatin1Char(' ') + sourceId);
        if (playRefused)
            return false;
        active = true;
        Q_EMIT changed();
        return true;
    }
    Q_INVOKABLE bool playSequence(const QStringList &ids)
    {
        record(QStringLiteral("playSequence"), ids.join(QLatin1Char(' ')));
        if (playRefused)
            return false;
        active = true;
        Q_EMIT changed();
        return true;
    }
    Q_INVOKABLE bool playQueue(int index, qint64 startTicks = 0, const QString &sourceId = {})
    {
        lastStartTicks = startTicks;
        lastQueueSourceId = sourceId;
        return record(QStringLiteral("playQueue"), index);
    }
    Q_INVOKABLE bool selectAudioStreamIndex(int index)
    {
        return record(QStringLiteral("selectAudioStreamIndex"), index);
    }
    Q_INVOKABLE bool selectSubtitleStreamIndex(int index)
    {
        return record(QStringLiteral("selectSubtitleStreamIndex"), index);
    }
    Q_INVOKABLE void togglePause()
    {
        record(QStringLiteral("togglePause"));
        if (pauseChangesNothing)
            return;
        paused = !paused;
        Q_EMIT changed();
    }
    Q_INVOKABLE void pause()
    {
        record(QStringLiteral("pause"));
        paused = true;
        Q_EMIT changed();
    }
    Q_INVOKABLE void resume()
    {
        record(QStringLiteral("resume"));
        paused = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE void toggleMute() { record(QStringLiteral("toggleMute")); }
    Q_INVOKABLE bool retryPlayback() { return record(QStringLiteral("retryPlayback")); }
    Q_INVOKABLE void stop()
    {
        record(QStringLiteral("stop"));
        active = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE bool next() { return record(QStringLiteral("next")); }
    Q_INVOKABLE bool previous() { return record(QStringLiteral("previous")); }
    Q_INVOKABLE void seek(qint64 ticks) { record(QStringLiteral("seek"), ticks); }
    Q_INVOKABLE void seekRelative(int seconds) { record(QStringLiteral("seekRelative"), seconds); }
    Q_INVOKABLE void setRate(double value) { record(QStringLiteral("setRate"), value); }
    Q_INVOKABLE void setVolume(int level)
    {
        record(QStringLiteral("setVolume"), level);
        volume = level;
        Q_EMIT changed();
    }
    Q_INVOKABLE void setShuffle(bool on) { record(QStringLiteral("setShuffle"), on); }
    Q_INVOKABLE void setRepeatMode(int mode) { record(QStringLiteral("setRepeatMode"), mode); }
    Q_INVOKABLE void setAspectMode(const QString &mode)
    {
        record(QStringLiteral("setAspectMode"), mode);
        aspectMode = mode;
        Q_EMIT changed();
    }
    Q_INVOKABLE void setNightMode(bool enabled)
    {
        record(QStringLiteral("setNightMode"), enabled);
        nightMode = enabled;
        Q_EMIT changed();
    }
    Q_INVOKABLE void markClipStart()
    {
        record(QStringLiteral("markClipStart"));
        clipStartTicks = positionTicks;
        Q_EMIT changed();
    }
    Q_INVOKABLE void markClipEnd()
    {
        record(QStringLiteral("markClipEnd"));
        clipEndTicks = positionTicks;
        Q_EMIT changed();
    }
    Q_INVOKABLE void clearClip()
    {
        record(QStringLiteral("clearClip"));
        clipStartTicks = -1;
        clipEndTicks = -1;
        Q_EMIT changed();
    }
    Q_INVOKABLE void cancelClip() { record(QStringLiteral("cancelClip")); }
    Q_INVOKABLE void setClipLooping(bool looping)
    {
        record(QStringLiteral("setClipLooping"), looping);
        clipLooping = looping;
        Q_EMIT changed();
    }
    Q_INVOKABLE bool addSubtitleFile(const QUrl &file)
    {
        return record(QStringLiteral("addSubtitleFile"), file.toString());
    }
    Q_INVOKABLE bool canUploadAddedSubtitles() const { return uploadable; }
    Q_INVOKABLE void refreshEnhancements() { record(QStringLiteral("refreshEnhancements")); }
    Q_INVOKABLE void setDeband(bool on)
    {
        record(QStringLiteral("setDeband"), on);
        deband = on;
        Q_EMIT changed();
    }
    Q_INVOKABLE void setShader(const QString &file, bool on)
    {
        record(
            QStringLiteral("setShader"),
            QString(file + QLatin1Char(' ') + (on ? QStringLiteral("on") : QStringLiteral("off"))));
        if (on && !activeShaders.contains(file))
            activeShaders.append(file);
        if (!on)
            activeShaders.removeAll(file);
        Q_EMIT changed();
    }
    Q_INVOKABLE void frameStep() { record(QStringLiteral("frameStep")); }
    Q_INVOKABLE void frameBackStep() { record(QStringLiteral("frameBackStep")); }
    Q_INVOKABLE void setQuality(qint64 cap)
    {
        record(QStringLiteral("setQuality"), cap);
        manualQualityCap = cap;
        Q_EMIT changed();
    }
    Q_INVOKABLE void setQualityBitrate(qint64 bitsPerSecond)
    {
        record(QStringLiteral("setQualityBitrate"), bitsPerSecond);
    }
    Q_INVOKABLE void saveClip(bool gif, const QUrl &destination)
    {
        record(QStringLiteral("saveClip"), gif ? QStringLiteral("gif") : QStringLiteral("video"));
        Q_UNUSED(destination);
    }
    Q_INVOKABLE QUrl suggestedClipUrl(bool gif) const
    {
        return QUrl::fromLocalFile(
            QStringLiteral("/tmp/")
            + (gif ? QStringLiteral("clip.gif") : QStringLiteral("clip.webm")));
    }
    Q_INVOKABLE QVariantMap playbackInfo() const { return info; }
    Q_INVOKABLE int chapterAt(qint64 ticks) const
    {
        int index = -1;
        for (int i = 0; i < chapters.size(); ++i) {
            if (chapters.at(i).toMap().value(QStringLiteral("startTicks")).toLongLong() <= ticks)
                index = i;
        }
        return index;
    }
    Q_INVOKABLE void jumpToChapter(int index) { record(QStringLiteral("jumpToChapter"), index); }
    Q_INVOKABLE void playUpNext() { record(QStringLiteral("playUpNext")); }
    Q_INVOKABLE void forgetSeriesChoices() { record(QStringLiteral("forgetSeriesChoices")); }
    Q_INVOKABLE void cancelUpNext()
    {
        record(QStringLiteral("cancelUpNext"));
        upNextShown = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE void stepChapter(int direction)
    {
        record(QStringLiteral("stepChapter"), direction);
    }
    Q_INVOKABLE void selectAudioTrack(int id) { record(QStringLiteral("selectAudioTrack"), id); }
    Q_INVOKABLE void selectSubtitleTrack(int id)
    {
        record(QStringLiteral("selectSubtitleTrack"), id);
    }
    Q_INVOKABLE void selectSecondarySubtitleTrack(int id)
    {
        record(QStringLiteral("selectSecondarySubtitleTrack"), id);
    }
    Q_INVOKABLE bool downloadSecondarySubtitle(int index)
    {
        return record(QStringLiteral("downloadSecondarySubtitle"), index);
    }
    Q_INVOKABLE void adjustAudioDelay(double s) { record(QStringLiteral("adjustAudioDelay"), s); }
    Q_INVOKABLE void adjustSubtitleDelay(double s)
    {
        record(QStringLiteral("adjustSubtitleDelay"), s);
    }
    Q_INVOKABLE void setSleepTimer(int minutes)
    {
        record(QStringLiteral("setSleepTimer"), minutes);
        if (minutes == 0) {
            sleepAtEndOfItem = false;
            sleepAtEndOfQueue = false;
        }
        Q_EMIT changed();
    }
    Q_INVOKABLE void setSleepAtEndOfItem(bool enabled)
    {
        record(QStringLiteral("setSleepAtEndOfItem"), enabled);
        sleepAtEndOfItem = enabled;
        if (enabled)
            sleepAtEndOfQueue = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE void setSleepAtEndOfQueue(bool enabled)
    {
        record(QStringLiteral("setSleepAtEndOfQueue"), enabled);
        sleepAtEndOfQueue = enabled;
        if (enabled)
            sleepAtEndOfItem = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE void stopCasting()
    {
        record(QStringLiteral("stopCasting"));
        casting = false;
        Q_EMIT changed();
    }
    Q_INVOKABLE bool castTo(const QString &udn)
    {
        record(QStringLiteral("castTo"), udn);
        return !castRefused;
    }
    Q_INVOKABLE bool playItemOn(const QString &udn, const QString &id, qint64 resumeTicks,
                                const QString &sourceId = {})
    {
        QString call =
            udn + QLatin1Char(' ') + id + QLatin1Char(' ') + QString::number(resumeTicks);
        if (!sourceId.isEmpty())
            call += QLatin1Char(' ') + sourceId;
        record(QStringLiteral("playItemOn"), call);
        return !castRefused;
    }
    Q_INVOKABLE bool screenshot() { return record(QStringLiteral("screenshot")); }
    Q_INVOKABLE QUrl suggestedScreenshotUrl() const
    {
        return QUrl::fromLocalFile(QStringLiteral("/tmp/screenshot.png"));
    }
    Q_INVOKABLE bool saveScreenshot(const QUrl &destination)
    {
        Q_UNUSED(destination);
        return record(QStringLiteral("saveScreenshot"));
    }
    Q_INVOKABLE void cancelScreenshot() { record(QStringLiteral("cancelScreenshot")); }
    Q_INVOKABLE void skipSegment() { record(QStringLiteral("skipSegment")); }
    Q_INVOKABLE bool downloadSubtitle(int index)
    {
        return record(QStringLiteral("downloadSubtitle"), index);
    }
    Q_INVOKABLE void previewAt(qint64 ticks) { record(QStringLiteral("previewAt"), ticks); }
    Q_INVOKABLE void clearPreview() {}
    // The seconds as a number, which the tests compare; the documentation screenshots ask for the controller's own spelling
    Q_INVOKABLE QString timeText(qint64 ticks) const
    {
        return spelledTimes ? Kinefin::playbackTimeText(ticks, durationTicks >= 3600 * 10'000'000LL)
                            : QString::number(ticks / 10000000);
    }
    bool spelledTimes = false;

    bool active = false;
    bool loading = false;
    bool paused = false;
    // playItem() refuses, as it does for an item the server no longer offers
    bool playRefused = false;
    // A toggle the player cannot honour, as before anything plays
    bool pauseChangesNothing = false;
    QString title = QStringLiteral("Abyss Station");
    QString subtitle = QStringLiteral("S2:E6 — Weightless");
    QString errorText;
    bool canRetry = false;
    qint64 positionTicks = 0;
    qint64 durationTicks = 72000000000;
    bool canSeek = true;
    double rate = 1;
    int volume = 100;
    // The highest level the slider and the keys reach: 100, or 200 with the volume boost
    int maxVolume = 100;
    bool muted = false;
    double audioDelay = 0;
    double subtitleDelay = 0;
    bool shuffle = false;
    int repeatMode = 0;
    int currentIndex = -1;
    int queueCount = 0;
    bool hasNext = false;
    bool hasPrevious = false;
    int partNumber = 0;
    int partCount = 0;
    int introNumber = 0;
    int introCount = 0;
    QVariantList audioTracks;
    QVariantList subtitleTracks;
    QVariantList externalSubtitles;
    QString previewImage;
    QString skipLabel;
    int sleepRemainingMinutes = 0;
    bool sleepAtEndOfItem = false;
    bool sleepAtEndOfQueue = false;
    bool casting = false;
    QString castTargetName;
    bool castCanPause = false;
    QString castTargetId;
    bool castHasVolume = false;
    bool canContinueHere = false;
    bool localPlayback = false;
    // castTo() and playItemOn() refuse, as they do while following a group or for an unknown device
    bool castRefused = false;
    QObject *cast = nullptr;
    QString aspectMode = QStringLiteral("normal");
    double videoAspect = 0;
    bool nightMode = false;
    QString clipLine;
    QString clipReason;
    QString clipLengthReason;
    bool clipVideoEnabled = false;
    bool clipGifEnabled = false;
    bool clipSaving = false;
    bool clipSavingGif = false;
    double clipProgress = 0;
    qint64 clipStartTicks = -1;
    QString itemId = QStringLiteral("f0e1d2c3b4a5968778695a4b3c2d1e0f");
    bool uploadable = false;
    bool deband = false;
    QVariantList shaders;
    QStringList activeShaders;
    bool clipLooping = false;
    bool canLoopClip = false;
    qint64 clipEndTicks = -1;
    qint64 manualQualityCap = 0;
    bool qualityAvailable = false;
    bool qualitySwitching = false;
    QVariantList qualitySteps;
    QVariantMap info;
    QVariantList chapters;
    QVariantList segmentBands;
    int currentChapter = -1;
    bool upNextShown = false;
    QVariantMap upNext;
    int upNextSeconds = 0;
    bool hasSeriesChoices = false;
    QStringList calls;
    // The start position of the last playQueue
    qint64 lastStartTicks = 0;
    // The version asked of the last playQueue
    QString lastQueueSourceId;

  Q_SIGNALS:
    void changed();
    void chaptersChanged();
    void remoteSubtitlesChanged();
    void remoteSubtitleDownloaded(const QString &subtitleId);
    void remoteSubtitleDownloadFailed(const QString &subtitleId, int httpStatus);
    void remoteSubtitleNotSaved(const QString &subtitleId);
    void qualityLowered(qint64 bitsPerSecond);
    // The clip notifications of Main.qml; the stub never emits them, but the shell's Connections must match
    void clipSaved(const QString &fileName, bool gif);
    void clipSaveFailed(bool noSpace);
    // An item that played here closed once watched: Main.qml hands it to the downloads
    void watchedHere(const QString &itemId, bool local);
    void qualityChangeFailed();
    void nextPartFailed();
    void clipMarkChanged(const QString &text);
    void subtitleExtracting();
    void subtitleFileAdded(const QString &title, const QUrl &copy);
    void subtitleFileRefused(const QString &reason);
    void subtitleBusy();
    void qualityUnavailable();
    // The device stopped on its own or another controller took it
    void castStoppedElsewhere(const QString &deviceName);
    void finished();

  private:
    bool record(const QString &name, const QVariant &argument = {})
    {
        calls.append(argument.isValid() ? name + QLatin1Char(' ') + argument.toString() : name);
        return true;
    }
};

// The devices of the cast dialog, with the roles of the real targets model (udn, name, detail, kind)
class CastTargetsStub : public QAbstractListModel {
    Q_OBJECT
  public:
    struct Target {
        QString udn;
        QString name;
        QString detail;
    };
    int rowCount(const QModelIndex &parent = {}) const override
    {
        return parent.isValid() ? 0 : int(targets.size());
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        if (!index.isValid() || index.row() >= targets.size())
            return {};
        const Target &target = targets.at(index.row());
        switch (role) {
        case Qt::UserRole + 1:
            return target.udn;
        case Qt::UserRole + 2:
            return target.name;
        case Qt::UserRole + 3:
            return target.detail;
        case Qt::UserRole + 4:
            return QStringLiteral("renderer");
        default:
            return {};
        }
    }
    QHash<int, QByteArray> roleNames() const override
    {
        return {{Qt::UserRole + 1, "udn"},
                {Qt::UserRole + 2, "name"},
                {Qt::UserRole + 3, "detail"},
                {Qt::UserRole + 4, "kind"}};
    }
    void setTargets(const QList<Target> &list)
    {
        beginResetModel();
        targets = list;
        endResetModel();
    }
    Q_INVOKABLE int indexOf(const QString &udn) const
    {
        for (int row = 0; row < targets.size(); ++row) {
            if (targets.at(row).udn == udn)
                return row;
        }
        return -1;
    }
    QList<Target> targets;
};

// The cast controller of the player as far as the dialog reads it: the devices, the search state and the error
class CastStub : public QObject {
    Q_OBJECT
    Q_PROPERTY(QAbstractItemModel *targets MEMBER targets CONSTANT)
    Q_PROPERTY(bool searching MEMBER searching NOTIFY changed)
    Q_PROPERTY(QString error MEMBER error NOTIFY changed)
  public:
    // A search runs until the test ends it, as the real one does for its window
    Q_INVOKABLE void search()
    {
        ++searches;
        searching = searchStarts;
        Q_EMIT changed();
    }
    Q_INVOKABLE void stopSearch()
    {
        ++stops;
        searching = false;
        Q_EMIT changed();
    }

    CastTargetsStub model;
    QAbstractItemModel *targets = &model;
    bool searching = false;
    // False: the search cannot start, as on a host without a usable interface
    bool searchStarts = true;
    QString error;
    int searches = 0;
    int stops = 0;

  Q_SIGNALS:
    void changed();
};

// The focus ring of a card or a row is the border of its background, drawn for the highlighted one and for a visually focused one
inline bool cardRingShown(QQuickItem *card)
{
    auto *background = card ? card->property("background").value<QQuickItem *>() : nullptr;
    return background && background->property("ring").toBool()
           && QQmlProperty(background, QStringLiteral("border.width")).read().toInt() == 2;
}

// A card grown under the pointer or the focus ring (MediaCard's raise), its growth finished
inline bool cardRaised(QQuickItem *card)
{
    return card && card->property("raised").toBool() && card->property("raiseScale").toReal() > 1.0
           && card->property("raiseScale").toReal() <= 1.06 + 1e-9 && card->z() > 1;
}

// A card back at its own size
inline bool cardAtRest(QQuickItem *card)
{
    return card && !card->property("raised").toBool()
           && qFuzzyCompare(card->property("raiseScale").toReal(), 1.0);
}

// Whether the card as drawn, grown or not, lies inside the nearest item that clips it (its row or grid)
inline bool cardInsideItsClip(QQuickItem *card)
{
    QQuickItem *frame = card ? card->parentItem() : nullptr;
    while (frame && !frame->clip())
        frame = frame->parentItem();
    if (!frame)
        return false;
    // mapRectToScene applies the card's Scale transform
    const QRectF drawn = card->mapRectToScene(QRectF(0, 0, card->width(), card->height()));
    const QRectF room = frame->mapRectToScene(QRectF(0, 0, frame->width(), frame->height()))
                            .adjusted(-0.5, -0.5, 0.5, 0.5);
    return room.contains(drawn);
}

// The rows of the cast dialog's device list: the delegates that carry a device's `udn`
inline QList<QQuickItem *> castDeviceRows(QQuickItem *list)
{
    QList<QQuickItem *> rows;
    for (QQuickItem *candidate : allItems(list)) {
        if (candidate->inherits("QQuickAbstractButton") && candidate->property("udn").isValid())
            rows.append(candidate);
    }
    return rows;
}

// The remote-control object the executable gives the shell
class RemoteStub : public QObject {
    Q_OBJECT
  Q_SIGNALS:
    void actionRequested(const QString &action);
};

// Every value a QML property takes, taken from its notify signal: a poll misses a motion that a stalled thread finishes in one tick, and the animators of the render thread write only their end value back
class PropertyRecorder : public QObject {
    Q_OBJECT
  public:
    PropertyRecorder(QObject *source, const char *name)
        : m_property(source, QString::fromLatin1(name))
    {
        m_property.connectNotifySignal(this, SLOT(record()));
    }
    QList<qreal> values;

  public Q_SLOTS:
    void record() { values.push_back(m_property.read().toReal()); }

  private:
    QQmlProperty m_property;
};

// Runs a callback each time a QML property notifies a change, for a state that must hold at that very moment
class NotifyHook : public QObject {
    Q_OBJECT
  public:
    NotifyHook(QObject *source, const char *name, std::function<void()> callback)
        : m_callback(std::move(callback))
    {
        QQmlProperty(source, QString::fromLatin1(name)).connectNotifySignal(this, SLOT(fire()));
    }

  public Q_SLOTS:
    void fire() { m_callback(); }

  private:
    std::function<void()> m_callback;
};

// The card of the fixture movie in a Home row (0: Continue Watching, 1: Next Up)
inline QQuickItem *homeRowMovieCard(const Ui &ui, int row)
{
    QQuickItem *list = ui.item(QStringLiteral("homeRowList_") + QString::number(row));
    return list ? Ui::itemIn(list, QStringLiteral("mediaCard_") + kMovieId) : nullptr;
}

// A point over the poster of a card, in window coordinates
inline QPoint cardPoint(const QQuickItem *card)
{
    return card->mapToScene(QPointF(card->width() / 2, card->height() / 4)).toPoint();
}

// Scrolls the page in front until the poster of the card is inside the window: the Home rows below the tiles start out of view
inline bool revealCard(const Ui &ui, QQuickItem *card)
{
    QQuickItem *page = ui.currentDetails();
    auto *flickable = page ? page->property("flickable").value<QQuickItem *>() : nullptr;
    if (!flickable)
        return false;
    QElapsedTimer timer;
    timer.start();
    while (timer.elapsed() < scaled(8000)) {
        // Inside the page's own view, not only the window: a card under the header gets no pointer events
        const QRectF view = flickable->mapRectToScene(flickable->boundingRect());
        if (view.contains(cardPoint(card))
            && view.contains(card->mapToScene(QPointF(card->width() / 2, card->height() / 2))))
            return true;
        const qreal itemTop = card->mapToScene(QPointF(0, 0)).y();
        const qreal viewTop = flickable->mapToScene(QPointF(0, 0)).y();
        flickable->setProperty("contentY",
                               flickable->property("contentY").toReal() + itemTop - viewTop - 50);
        QTest::qWait(100);
    }
    return false;
}

namespace {
// Plays the fixture movie through the shell on a stub player; the player page once it is in front, its focus is set and the header has faded out with the slide, or null. The stub must outlive the window, so it is declared before the Ui
inline QQuickItem *openPlayer(Ui &ui, PlayerStub &stub)
{
    QObject *root = ui.engine.rootObjects().constFirst();
    QVariant shown;
    if (!root->setProperty("player", QVariant::fromValue<QObject *>(&stub))
        || !QMetaObject::invokeMethod(root, "playItem", Q_RETURN_ARG(QVariant, shown),
                                      Q_ARG(QVariant, kMovieId), Q_ARG(QVariant, 0))
        || !shown.toBool())
        return nullptr;
    QQuickItem *page = nullptr;
    const bool ready = qWaitForScaled([&] {
        page = ui.currentDetails();
        return page && page->objectName() == QStringLiteral("playerPage")
               && page->property("isShowing").toBool() && ui.window->activeFocusItem() == page
               && ui.window->property("headerOpacity").toReal() == 0.0;
    });
    return ready ? page : nullptr;
}

// The HdrOutput that Main.qml declares, or null
inline Kinefin::HdrOutput *hdrOutputOf(const Ui &ui)
{
    const QVariant variant = ui.window->property("hdrOutput");
    QObject *object = variant.value<QObject *>();
    if (!object && variant.metaType() == QMetaType::fromType<QJSValue>())
        object = variant.value<QJSValue>().toQObject();
    return qobject_cast<Kinefin::HdrOutput *>(object);
}

// The rectangles under the player's video: the page's own background and the black behind the picture
inline QList<QPointer<QQuickItem>> playerBackdrops(QQuickItem *page, const QQuickItem *,
                                                   const QRectF &)
{
    QList<QPointer<QQuickItem>> found;
    for (QQuickItem *item : allItems(page)) {
        const QString name = item->objectName();
        if (name == QLatin1String("playerPageBackground")
            || name == QLatin1String("playerBackdrop"))
            found.append(item);
    }
    return found;
}

// What the HDR tests look at on the player page
struct HdrPlayer {
    QQuickItem *page = nullptr;
    QQuickItem *video = nullptr;
    QQuickItem *bottomBar = nullptr;
    Kinefin::HdrOutput *hdr = nullptr;
    QRectF window;
    QList<QPointer<QQuickItem>> backdrops;
};

// Plays the fixture movie on the stub and collects what the HDR tests look at, once the video fills the window and the bars are fully up; false when something is missing
inline bool openHdrPlayer(Ui &ui, PlayerStub &stub, HdrPlayer &player)
{
    player.page = openPlayer(ui, stub);
    if (!player.page)
        return false;
    // The bars stay up while the test looks
    if (QObject *timer = player.page->findChild<QObject *>(QStringLiteral("playerChromeTimer")))
        timer->setProperty("interval", 600000);
    player.video = ui.item(QStringLiteral("videoRenderer"));
    player.bottomBar = ui.item(QStringLiteral("playerBottomBar"));
    const QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
    player.hdr = hdrOutputOf(ui);
    if (!player.video || !player.bottomBar || !osd || !player.hdr)
        return false;
    player.window = QRectF(QPointF(0, 0), QSizeF(ui.window->size()));
    const auto settled = [&] {
        return sceneRect(player.video) == player.window && osd->opacity() == 1.0
               && player.bottomBar->isVisible();
    };
    if (!qWaitForScaled(settled))
        return false;
    player.backdrops = playerBackdrops(player.page, player.video, player.window);
    return true;
}

// Empty when the player draws as `hole` says: the window, the page and the black behind the video all clear, the video item out of the way and the bottom bar still solid, or all of it opaque; else the first thing that differs. With the hole there is no painted rectangle in the page row above the page either
inline QString playerHoleProblem(const Ui &ui, const HdrPlayer &player, bool hole)
{
    const QString flag = hole ? QStringLiteral("false") : QStringLiteral("true");
    if (ui.window->property("hdrActive").toBool() != hole)
        return QStringLiteral("the window's hdrActive is %1").arg(flag);
    if (player.page->property("hdrActive").toBool() != hole)
        return QStringLiteral("the page's hdrActive is %1").arg(flag);
    const int windowAlpha = ui.window->color().alpha();
    if (windowAlpha != (hole ? 0 : 255))
        return QStringLiteral("the window colour has alpha %1").arg(windowAlpha);
    for (const QPointer<QQuickItem> &backdrop : player.backdrops) {
        if (!backdrop)
            return QStringLiteral("a rectangle behind the video is gone");
        const qreal alpha = backdrop->property("color").value<QColor>().alphaF();
        if (qAbs(alpha - (hole ? 0.0 : 1.0)) > 0.01)
            return QStringLiteral("a rectangle behind the video has alpha %1").arg(alpha);
    }
    if (player.video->opacity() != (hole ? 0.0 : 1.0))
        return QStringLiteral("the video item has opacity %1").arg(player.video->opacity());
    // The bars are not part of the hole
    if (!player.bottomBar->isVisible()
        || qAbs(player.bottomBar->property("color").value<QColor>().alphaF() - 0.9) > 0.02)
        return QStringLiteral("the bottom bar is not solid");
    if (!hole)
        return {};
    for (const QQuickItem *parent = player.page->parentItem(); parent;
         parent = parent->parentItem()) {
        if (parent->inherits("QQuickRectangle") && parent->isVisible() && parent->opacity() > 0
            && parent->property("color").value<QColor>().alpha() > 0)
            return QStringLiteral("an item of the page row paints a colour behind the page: %1")
                .arg(QString::fromUtf8(parent->metaObject()->className()));
    }
    const auto *background = ui.window->property("background").value<QQuickItem *>();
    if (background && background->isVisible() && background->opacity() > 0
        && background->property("color").value<QColor>().alpha() > 0)
        return QStringLiteral("the window's background item paints a colour");
    return {};
}

// Two points of the video area that no bar, overlay or control reaches: beside the middle of the picture
inline QList<QPointF> videoAreaPoints(const HdrPlayer &player)
{
    return {QPointF(player.window.width() / 5, player.window.height() / 2),
            QPointF(player.window.width() * 4 / 5, player.window.height() / 2)};
}

// The alpha of the pixel of a window grab at a point in the window's own coordinates
inline int grabbedAlphaAt(const QImage &shot, const Ui &ui, const QPointF &point)
{
    const qreal ratio = ui.window->devicePixelRatio();
    return shot.pixelColor(qRound(point.x() * ratio), qRound(point.y() * ratio)).alpha();
}

const QString kSyncPlayGroup = QStringLiteral("5f1e2d3c4b5a69788796a5b4c3d2e1f0");

// A SyncPlay group update of the fixture group, as the server's socket sends it
inline QString syncPlayUpdate(const QString &type, const QJsonValue &payload,
                              const QString &group = kSyncPlayGroup)
{
    return QString::fromUtf8(
        QJsonDocument(
            QJsonObject{{QStringLiteral("MessageType"), QStringLiteral("SyncPlayGroupUpdate")},
                        {QStringLiteral("Data"), QJsonObject{{QStringLiteral("GroupId"), group},
                                                             {QStringLiteral("Type"), type},
                                                             {QStringLiteral("Data"), payload}}}})
            .toJson(QJsonDocument::Compact));
}

// The shell's session in the fixture group: the request, then the server's GroupJoined on the socket
inline bool syncPlayJoined(Ui &ui)
{
    if (!qWaitForScaled([&] { return ui.syncPlay.available() && ui.server.lastConnection(); }, 5000)
        || !ui.syncPlay.joinGroup(kSyncPlayGroup))
        return false;
    ui.server.lastConnection()->sendText(
        QString::fromUtf8(fixture(QStringLiteral("ws_syncplay_group_joined"))));
    return qWaitForScaled(
        [&] { return ui.syncPlay.status() == Kinefin::SyncPlayController::Status::Joined; });
}

// The SyncPlay dialog through its menu entry, once the socket is up; null when it does not open
inline QObject *openSyncPlayDialog(const Ui &ui)
{
    QObject *action = ui.shellAction(QStringLiteral("syncPlayAction"));
    if (!action || !qWaitForScaled([&] { return action->property("visible").toBool(); }, 5000)
        || !QMetaObject::invokeMethod(action, "trigger"))
        return nullptr;
    QObject *dialog = ui.popup(QStringLiteral("syncPlayDialog"));
    if (!dialog || !qWaitForScaled([&] { return dialog->property("opened").toBool(); }))
        return nullptr;
    return dialog;
}

// The body of the last request of `route` the fake saw (a clock Ping may come after it)
inline QJsonObject lastSyncPlayBody(const Ui &ui, const QString &route)
{
    for (qsizetype i = ui.server.syncPlayRequests.size() - 1; i >= 0; --i) {
        if (ui.server.syncPlayRequests.at(i).route == route)
            return ui.server.syncPlayRequests.at(i).body;
    }
    return {};
}

inline int syncPlayRequests(const Ui &ui, const QString &route)
{
    return int(std::count_if(ui.server.syncPlayRequests.cbegin(), ui.server.syncPlayRequests.cend(),
                             [&route](const auto &request) { return request.route == route; }));
}

// A chapter as the player lists it
inline QVariantMap playerChapter(const QString &name, qint64 seconds, const QString &time)
{
    return {{QStringLiteral("name"), name},
            {QStringLiteral("startTicks"), seconds * 10'000'000},
            {QStringLiteral("time"), time}};
}

// The rectangle a popup covers in window coordinates: its popup item, the parent of its content item
inline QRectF popupRect(QObject *popup)
{
    const auto *content = popup->property("contentItem").value<QQuickItem *>();
    const QQuickItem *item = content ? content->parentItem() : nullptr;
    return item ? sceneRect(item) : QRectF();
}

// True when the two rectangles share more than their edge (half a pixel of layout rounding is not an overlap)
inline bool overlaps(const QRectF &a, const QRectF &b)
{
    return a.adjusted(0.5, 0.5, -0.5, -0.5).intersects(b);
}

// What the page in front draws as text or offers as a control under the button that floats in the corner of a Compact window: its bar or the strip it leaves holds none of them. Empty when the corner is free
inline QStringList underTheCornerButton(const Ui &ui)
{
    const QQuickItem *button = ui.item(QStringLiteral("navigationButton"));
    QQuickItem *page = ui.currentDetails();
    if (!button || !button->isVisible() || !page)
        return {QStringLiteral("no button or no page in front")};
    const QRectF corner = sceneRect(button);
    // An item under a transparent ancestor is not seen, whatever its own opacity
    const auto seen = [](const QQuickItem *item) {
        for (; item; item = item->parentItem()) {
            if (item->opacity() < 0.01)
                return false;
        }
        return true;
    };
    QStringList found;
    for (QQuickItem *candidate : allItems(page)) {
        const bool text =
            candidate->inherits("QQuickText") && !candidate->property("text").toString().isEmpty();
        if ((!text && !candidate->activeFocusOnTab()) || !candidate->isVisible() || !seen(candidate)
            || candidate->width() < 1 || candidate->height() < 1 || Ui::clippedAway(candidate))
            continue;
        if (overlaps(sceneRect(candidate), corner))
            found << Ui::describe(candidate);
    }
    return found;
}

// Empty when a popup that `button` opened is inside the window and not over the button, else what is wrong with it; `preferAbove` is for the bottom bar's buttons, whose popups go above when they fit there, and `beside` for the buttons of the rail, whose popups stand at their side
inline QString popupProblem(QObject *popup, const QQuickItem *button, const QQuickWindow *window,
                            bool preferAbove = false, bool beside = false)
{
    const QRectF rect = popupRect(popup);
    const QRectF anchor = sceneRect(button);
    const QString where = QStringLiteral(": popup %1,%2 %3x%4, button %5,%6 %7x%8, window %9x%10")
                              .arg(rect.x())
                              .arg(rect.y())
                              .arg(rect.width())
                              .arg(rect.height())
                              .arg(anchor.x())
                              .arg(anchor.y())
                              .arg(anchor.width())
                              .arg(anchor.height())
                              .arg(window->width())
                              .arg(window->height());
    if (rect.isEmpty())
        return QStringLiteral("the popup has no rectangle") + where;
    if (overlaps(rect, anchor))
        return QStringLiteral("the popup covers its button") + where;
    if (rect.left() < -1 || rect.top() < -1 || rect.right() > window->width() + 1
        || rect.bottom() > window->height() + 1)
        return QStringLiteral("the popup leaves the window") + where;
    if (beside) {
        if (rect.left() < anchor.right() - 1 && rect.right() > anchor.left() + 1)
            return QStringLiteral("the popup is not at the side of its button") + where;
        return {};
    }
    // It opens on the side that has the room for it, below the button when both have (above for the bottom bar)
    const bool fitsBelow = window->height() - anchor.bottom() >= rect.height() - 1;
    const bool fitsAbove = anchor.top() >= rect.height() - 1;
    const bool isBelow = rect.top() >= anchor.bottom() - 1;
    const bool isAbove = rect.bottom() <= anchor.top() + 1;
    if (fitsBelow && fitsAbove && (preferAbove ? !isAbove : !isBelow))
        return QStringLiteral("the popup is not on the side it prefers, both have room") + where;
    if (fitsBelow != fitsAbove && (fitsBelow ? !isBelow : !isAbove))
        return QStringLiteral("the popup is not on the only side with room") + where;
    return {};
}

// A mouse click whose events carry `timestamp` (ms): QTest moves the time on after every click so that two clicks never make a double one, and a slow double click needs its own times
inline void timedClick(QWindow *window, const QPoint &pos, quint64 timestamp)
{
    for (const QEvent::Type type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
        QMouseEvent event(type, pos, window->mapToGlobal(pos), Qt::LeftButton,
                          type == QEvent::MouseButtonPress ? Qt::LeftButton : Qt::NoButton,
                          Qt::NoModifier);
        event.setTimestamp(timestamp);
        QCoreApplication::sendEvent(window, &event);
    }
}

// The mini player once it shows, or null
inline QQuickItem *shownMiniPlayer(const Ui &ui)
{
    QQuickItem *mini = ui.item(QStringLiteral("miniPlayer"));
    return mini && mini->isVisible() ? mini : nullptr;
}

// Puts the pointer over the middle of the mini player: two moves, as in restPointerOnVideo
inline void hoverMiniPlayer(const Ui &ui, const QQuickItem *mini)
{
    const QPoint middle =
        mini->mapToScene(QPointF(mini->width() / 2, mini->height() / 2)).toPoint();
    QTest::mouseMove(ui.window, middle + QPoint(1, 1));
    QTest::mouseMove(ui.window, middle);
}

// Takes the pointer off the mini player, which stands in a bottom corner, to the upper middle of the window: two moves, as in hoverMiniPlayer
inline void leaveMiniPlayer(const Ui &ui)
{
    const QPoint away(ui.window->width() / 2, ui.window->height() / 4);
    QTest::mouseMove(ui.window, away + QPoint(1, 1));
    QTest::mouseMove(ui.window, away);
}

// Gives the mini player a title that is about `extra` pixels wider than the area its panel leaves the title (two fifths of the row), measured in the bold font of the label, and waits until the area has settled at that width; false when it did not
inline bool giveMiniPlayerOverflowingTitle(PlayerStub &stub, QQuickItem *mini, qreal extra,
                                           bool rightToLeftText = false)
{
    const QQuickItem *panel = Ui::itemIn(mini, QStringLiteral("miniPlayerBottomPanel"));
    const QQuickItem *label = Ui::itemIn(mini, QStringLiteral("miniPlayerTitle"));
    const QQuickItem *box = Ui::itemIn(mini, QStringLiteral("miniPlayerTitleBox"));
    if (!panel || !label || !box)
        return false;
    const qreal area =
        std::round((sceneRect(panel).width() - 2 * mini->property("panelPadding").toReal()) * 0.4);
    const QFontMetricsF metrics(label->property("font").value<QFont>());
    // A Hebrew title for a text that runs right to left
    const QString words =
        rightToLeftText
            ? QStringLiteral("הדרך הארוכה לתח"
                             "נת התהום ובחזרה "
                             "הביתה חלק שני של "
                             "העונה השנייה שו"
                             "ב ושוב ושוב ושוב")
            : QStringLiteral(
                  "The Long Way Down to Abyss Station and Home, Part Two of the Second Season "
                  "of the Anthology, Again and Again and Again and Again");
    QString title;
    for (const QChar letter : words) {
        title += letter;
        if (letter != QLatin1Char(' ') && metrics.horizontalAdvance(title) >= area + extra)
            break;
    }
    stub.title = title;
    Q_EMIT stub.changed();
    return qWaitForScaled([&] {
        return label->property("text").toString() == title && qAbs(box->width() - area) <= 1
               && box->property("overflow").toReal() > 1;
    });
}

// Leaves the full player for the mini player through the first entry of More Actions, as a user does; false when the menu or the entry is missing
inline bool chooseShowMiniPlayer(Ui &ui)
{
    // The page in front only: a player page of an earlier visit may still be on its way out
    QQuickItem *page = ui.currentDetails();
    if (!page || page->objectName() != QLatin1String("playerPage"))
        return false;
    QObject *menu = page->findChild<QObject *>(QStringLiteral("playerMoreMenu"));
    QQuickItem *more = Ui::itemIn(page, QStringLiteral("playerMoreButton"));
    if (!menu || !more)
        return false;
    ui.clickCenter(more);
    QQuickItem *entry = nullptr;
    if (!qWaitForScaled([&] {
            entry = menu->findChild<QQuickItem *>(QStringLiteral("playerMoreMiniItem"));
            return menu->property("opened").toBool() && entry && entry->isVisible()
                   && entry->width() > 0;
        }))
        return false;
    ui.clickCenter(entry);
    return true;
}

// Plays the fixture movie, leaves the player by the Show Mini Player entry of More Actions and waits for the mini player; it, or null
inline QQuickItem *openMiniPlayer(Ui &ui, PlayerStub &stub)
{
    const int depth = ui.stackDepth();
    const QQuickItem *page = openPlayer(ui, stub);
    if (!page || !chooseShowMiniPlayer(ui))
        return nullptr;
    QQuickItem *mini = nullptr;
    // Shown and at rest: it fades in rising a little, and its buttons are where a click lands only then; the header back at full opacity means the slide ended, and the stack back at its depth that the player page left it once the row settled
    const bool shown = qWaitForScaled([&] {
        return (mini = shownMiniPlayer(ui)) != nullptr && mini->opacity() == 1.0
               && ui.window->property("headerOpacity").toReal() == 1.0 && ui.stackDepth() == depth;
    });
    return shown ? mini : nullptr;
}

// The picture-in-picture window while the shell has one, or null
inline QQuickWindow *pictureInPictureWindow(const Ui &ui)
{
    return qobject_cast<QQuickWindow *>(
        ui.window->property("pictureInPictureWindow").value<QObject *>());
}

// An item of the picture-in-picture window, or null
inline QQuickItem *pictureInPictureItem(QQuickWindow *pip, const QString &objectName)
{
    for (QQuickItem *candidate : allItems(pip->contentItem())) {
        if (candidate->objectName() == objectName)
            return candidate;
    }
    return nullptr;
}

// Puts the pointer over the picture-in-picture window and clicks the centre of one of its controls
inline bool clickPictureInPictureControl(QQuickWindow *pip, const QString &objectName)
{
    QTest::mouseMove(pip, QPoint(pip->width() / 2 + 1, pip->height() / 4 + 1));
    QTest::mouseMove(pip, QPoint(pip->width() / 2, pip->height() / 4));
    QQuickItem *button = nullptr;
    if (!qWaitForScaled([&] {
            button = pictureInPictureItem(pip, objectName);
            return button && button->isVisible() && button->isEnabled();
        }))
        return false;
    const QQuickItem *osd = pictureInPictureItem(pip, QStringLiteral("pictureInPictureOsd"));
    if (!osd || !qWaitForScaled([&] { return osd->opacity() == 1.0; }))
        return false;
    QTest::mouseClick(
        pip, Qt::LeftButton, Qt::NoModifier,
        button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint());
    return true;
}

// Plays the fixture movie, enters picture in picture by the full player's button and waits for the window; it, or null
inline QQuickWindow *openPictureInPicture(Ui &ui, PlayerStub &stub)
{
    QQuickItem *page = openPlayer(ui, stub);
    QQuickItem *button =
        page ? Ui::itemIn(page, QStringLiteral("playerPictureInPictureButton")) : nullptr;
    if (!button)
        return nullptr;
    ui.clickCenter(button);
    QQuickWindow *pip = nullptr;
    const bool shown = qWaitForScaled([&] {
        pip = pictureInPictureWindow(ui);
        return pip && pip->isVisible()
               && ui.window->property("playbackMode").toString() == QStringLiteral("pip");
    });
    return shown ? pip : nullptr;
}

// The item with the keyboard focus once it has stopped changing for a few polls
inline QQuickItem *focusAtRest(const Ui &ui)
{
    QQuickItem *last = nullptr;
    int quiet = 0;
    QElapsedTimer timer;
    timer.start();
    while (quiet < 5 && timer.elapsed() < scaled(5000)) {
        QTest::qWait(20);
        QQuickItem *now = ui.window->activeFocusItem();
        quiet = now == last ? quiet + 1 : 0;
        last = now;
    }
    return last;
}

// Puts the pointer at rest in the middle of the window, on the video: two moves, because Qt drops a move to the position it already has for the cursor, and an earlier test may have left it there
inline void restPointerOnVideo(const Ui &ui)
{
    const QPoint middle(ui.window->width() / 2, ui.window->height() / 2);
    QTest::mouseMove(ui.window, middle + QPoint(1, 1));
    QTest::mouseMove(ui.window, middle);
}

// Opens the details of an item through the shell; the page in front once it holds the item, or null
inline QQuickItem *openDetails(Ui &ui, const QString &id)
{
    if (!QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(), "openItem",
                                   Q_ARG(QVariant, id), Q_ARG(QVariant, QVariant())))
        return nullptr;
    QQuickItem *page = nullptr;
    const bool ready = qWaitForScaled(
        [&] {
            page = ui.currentDetails();
            return page && page->objectName() == QStringLiteral("itemDetailsPage")
                   && page->property("itemId").toString() == id
                   && page->property("showContent").toBool();
        },
        10000);
    return ready ? page : nullptr;
}

// True when the item is, or sits inside, a popup (a dialog, a menu)
inline bool inPopupItem(const QQuickItem *item)
{
    for (const QQuickItem *parent = item; parent; parent = parent->parentItem()) {
        if (parent->inherits("QQuickPopupItem"))
            return true;
    }
    return false;
}

// The names of the items, the class name for one without
inline QStringList namesOf(const QList<QQuickItem *> &items)
{
    QStringList names;
    for (const QQuickItem *item : items)
        names << (item->objectName().isEmpty()
                      ? QString::fromLatin1(item->metaObject()->className())
                      : item->objectName());
    return names;
}

// The focus as a pad sees it: a row of a list or grid stands for its view, whose delegates come and go as it scrolls (a header or footer control is itself)
inline QQuickItem *padFocus(QQuickWindow *window)
{
    QQuickItem *focus = window->activeFocusItem();
    for (QQuickItem *item = focus; item; item = item->parentItem()) {
        if (item == focus || !item->inherits("QQuickItemView"))
            continue;
        const auto *header = item->property("headerItem").value<QQuickItem *>();
        const auto *footer = item->property("footerItem").value<QQuickItem *>();
        if ((header && header->isAncestorOf(focus)) || (footer && footer->isAncestorOf(focus)))
            return focus;
        return item;
    }
    return focus;
}

// What a pad reaches from the focus by the four directions alone: every newly reached target is tried in turn and the focus goes back to it each time. A list is tried with its current row at the start and at the end, and its row is put back after; a spin box is left out of Left and Right, which step it. Targets are guarded: a page can drop an item the walk reached
inline QList<QQuickItem *> padReach(Ui &ui, Kinefin::RemoteInputServer &input, int limit = 60)
{
    QList<QPointer<QQuickItem>> reached;
    const QPointer<QQuickItem> start = padFocus(ui.window);
    if (!start)
        return {};
    reached << start;
    const auto known = [&reached](const QQuickItem *item) {
        return std::any_of(reached.cbegin(), reached.cend(),
                           [item](const QPointer<QQuickItem> &entry) { return entry == item; });
    };
    for (qsizetype next = 0; next < reached.size() && reached.size() < limit; ++next) {
        const QPointer<QQuickItem> item = reached.at(next);
        if (!item)
            continue;
        const bool view = item->inherits("QQuickItemView");
        const int count = view ? item->property("count").toInt() : 0;
        const int original = view ? item->property("currentIndex").toInt() : -1;
        QList<int> rows{original};
        if (view && count > 1)
            rows << count - 1;
        for (const int row : std::as_const(rows)) {
            for (const char *keycode : {"up", "down", "left", "right"}) {
                if (!item)
                    break;
                const bool sideways =
                    qstrcmp(keycode, "left") == 0 || qstrcmp(keycode, "right") == 0;
                if (sideways && item->inherits("QQuickSpinBox"))
                    continue;
                if (view && row != original) {
                    QMetaObject::invokeMethod(item, "positionViewAtEnd");
                    item->setProperty("currentIndex", row);
                }
                // A view takes the focus on its current row, as the pad gives it
                auto *current =
                    view ? item->property("currentItem").value<QQuickItem *>() : nullptr;
                (current ? current : item.data())->forceActiveFocus(Qt::TabFocusReason);
                input.dispatchKeycode(QString::fromLatin1(keycode));
                QCoreApplication::processEvents();
                if (QQuickItem *now = padFocus(ui.window); now && !known(now))
                    reached << now;
            }
        }
        if (view && item) {
            item->setProperty("currentIndex", original);
            QMetaObject::invokeMethod(item, "positionViewAtBeginning");
        }
    }
    QList<QQuickItem *> alive;
    for (const QPointer<QQuickItem> &entry : std::as_const(reached)) {
        if (entry)
            alive << entry;
    }
    return alive;
}

// Triggers the page's Media Info action and returns the dialog once it is open, or null
inline QObject *openMediaInfo(Ui &ui, QQuickItem *page)
{
    QObject *action = page->findChild<QObject *>(QStringLiteral("mediaInfoAction"));
    if (!action || !QMetaObject::invokeMethod(action, "trigger"))
        return nullptr;
    QObject *dialog = nullptr;
    const bool opened = qWaitForScaled(
        [&] {
            dialog = ui.popup(QStringLiteral("mediaInfoDialog"));
            return dialog && dialog->property("opened").toBool();
        },
        5000);
    return opened ? dialog : nullptr;
}

// The `text` of every visible item the dialog shows: its items are visual children of its popup item, not QObject children of the dialog (a Repeater's rows are not)
inline QStringList dialogTexts(const QObject *dialog)
{
    QStringList texts;
    auto *root = dialog->property("contentItem").value<QQuickItem *>();
    while (root && root->parentItem() && !root->parentItem()->inherits("QQuickOverlay"))
        root = root->parentItem();
    for (const QQuickItem *item : root ? allItems(root) : QList<QQuickItem *>{}) {
        if (item->isVisible() && item->property("text").isValid())
            texts.append(item->property("text").toString());
    }
    return texts;
}

// The page's end time for the given clock, as the page words it
inline QString endsAtText(QQuickItem *page, const QDateTime &now)
{
    QVariant text;
    const QVariant clock(now);
    QMetaObject::invokeMethod(page, "endsAtText", Q_RETURN_ARG(QVariant, text),
                              Q_ARG(QVariant, clock));
    return text.toString();
}

// The name an item gives assistive technology: `Accessible.name` is an attached property, not one of the item's own
inline QString accessibleNameOf(QObject *object)
{
    return QQmlProperty(object, QStringLiteral("Accessible.name"), qmlContext(object))
        .read()
        .toString();
}

// Hands the shell its remote-control object (the window's `remoteInput`); the object must outlive the window
inline bool attach(Ui &ui, const char *property, QObject *object)
{
    return ui.engine.rootObjects().constFirst()->setProperty(
        property, QVariant::fromValue<QObject *>(object));
}

// True while the middle-click autoscroll shows its overlay
inline bool autoScrolling(const Ui &ui)
{
    const QQuickItem *overlay = ui.item(QStringLiteral("autoScrollOverlay"));
    return overlay && overlay->isVisible();
}

// The window point at the centre of the card of a library grid nearest to the middle of the grid, null when no card shows
inline QPoint cardNearTheMiddle(QQuickItem *grid)
{
    const QPointF middle = grid->mapToScene(QPointF(grid->width() / 2, grid->height() / 2));
    const QRectF view = grid->mapRectToScene(QRectF(0, 0, grid->width(), grid->height()));
    QPointF best;
    qreal bestDistance = -1;
    for (QQuickItem *candidate : allItems(grid)) {
        if (!candidate->isVisible()
            || !candidate->objectName().startsWith(QStringLiteral("mediaCard_")))
            continue;
        const QPointF center =
            candidate->mapToScene(QPointF(candidate->width() / 2, candidate->height() / 2));
        const qreal distance = (center - middle).manhattanLength();
        if (view.contains(center) && (bestDistance < 0 || distance < bestDistance)) {
            best = center;
            bestDistance = distance;
        }
    }
    return bestDistance < 0 ? QPoint() : best.toPoint();
}

// Middle-clicks a card of the grid and waits for the autoscroll overlay; the point of the click goes to `at`
inline bool startAutoscroll(Ui &ui, QQuickItem *grid, QPoint *at)
{
    QPoint point;
    if (!qWaitForScaled([&] { return !(point = cardNearTheMiddle(grid)).isNull(); }))
        return false;
    QTest::mouseMove(ui.window, point);
    QTest::mouseClick(ui.window, Qt::MiddleButton, Qt::NoModifier, point);
    *at = point;
    return qWaitForScaled([&ui] { return autoScrolling(ui); });
}

// A library page above Home with enough items to scroll (the collections tile opens one): its grid, null when it does not come
inline QQuickItem *openScrollingLibrary(Ui &ui)
{
    ui.server.generatedItemTotal = 60;
    ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                   {kCollections, QStringLiteral("Collections"), QStringLiteral("boxsets")}});
    if (!ui.load() || !ui.signIn() || !qWaitForScaled([&ui] {
            return ui.item(QStringLiteral("libraryCard_") + kCollections) != nullptr;
        })
        || !ui.openLibraryTile(kCollections))
        return nullptr;
    QQuickItem *grid = nullptr;
    const bool ready = qWaitForScaled([&] {
        grid = ui.item(QStringLiteral("libraryGrid"));
        // The asynchronous loader of the grid fades it in from transparent once it is loaded (status 1, Loader.Ready), which on a slow machine comes after the first cards: a middle click passes over a view under a transparent ancestor
        const QQuickItem *loader = grid ? grid->parentItem() : nullptr;
        if (!loader || loader->property("status").toInt() != 1)
            return false;
        for (const QQuickItem *item = grid; item; item = item->parentItem()) {
            if (!qFuzzyCompare(item->opacity(), 1.0))
                return false;
        }
        return ui.stackDepth() == 2 && grid->property("count").toInt() > 20
               && grid->property("contentHeight").toReal() > grid->height() * 2;
    });
    return ready ? grid : nullptr;
}

// Moves the pointer to a point in two steps: the first move over an overlay that has just appeared can be taken for the pointer entering it
inline void movePointer(Ui &ui, const QPoint &to)
{
    QTest::mouseMove(ui.window, to + QPoint(1, 0));
    QTest::mouseMove(ui.window, to);
}

// The Edit Images page of the fixture movie, opened from its details page; null when a step did not come up. With `waitForList` the page is returned once its last card shows
inline QQuickItem *openEditImagesPage(Ui &ui, bool waitForList = true)
{
    QQuickItem *details = openDetails(ui, kMovieId);
    if (!details)
        return nullptr;
    QObject *edit = details->findChild<QObject *>(QStringLiteral("editImagesAction"));
    if (!edit || !qWaitForScaled([&] { return edit->property("visible").toBool(); })
        || !QMetaObject::invokeMethod(edit, "trigger"))
        return nullptr;
    QQuickItem *page = nullptr;
    qWaitForScaled([&] {
        page = ui.item(QStringLiteral("editImagesPage"));
        return page != nullptr
               && (!waitForList || ui.item(QStringLiteral("editImageCard_Box")) != nullptr);
    });
    return page;
}

// The strings a `var` property holds, whether it comes back as a JS array or as a list value
inline QStringList stringsOf(const QVariant &value)
{
    if (value.metaType() == QMetaType::fromType<QJSValue>())
        return value.value<QJSValue>().toVariant().toStringList();
    return value.toStringList();
}

// The Edit Images page of a person, opened from the person page over the details page of the fixture movie, as an administrator does; null when a step did not come up. With `waitForList` the page is returned once the card of the Primary image shows
inline QQuickItem *openPersonEditImagesPage(Ui &ui, bool waitForList = true)
{
    QQuickItem *details = openDetails(ui, kMovieId);
    if (!details
        || !QMetaObject::invokeMethod(
            ui.window, "openPerson",
            Q_ARG(QVariant, QStringLiteral("a1b2c3d4e5f60718293a4b5c6d7e8f01")),
            Q_ARG(QVariant, QStringLiteral("Mira Vale")),
            Q_ARG(QVariant, QVariant::fromValue(details))))
        return nullptr;
    QObject *edit = nullptr;
    if (!qWaitForScaled([&] {
            QQuickItem *personPage = ui.item(QStringLiteral("personPage"));
            edit = personPage
                       ? personPage->findChild<QObject *>(QStringLiteral("editPersonImagesAction"))
                       : nullptr;
            return edit && edit->property("visible").toBool();
        })
        || !QMetaObject::invokeMethod(edit, "trigger"))
        return nullptr;
    QQuickItem *page = nullptr;
    // Kirigami's column keeps a page disabled until it has slid into view: the page counts as open once it is enabled
    qWaitForScaled([&] {
        page = ui.item(QStringLiteral("editImagesPage"));
        return page != nullptr && page->isEnabled() && ui.columnSettled()
               && (!waitForList || ui.item(QStringLiteral("editImageCard_Primary")) != nullptr);
    });
    return page;
}

// Steps the card of a type with several images to the image at `place` with its Previous and Next buttons: the buttons that move or delete an image are in sight only while the card shows it
inline bool showImageAt(Ui &ui, const QString &type, int place)
{
    QQuickItem *group = ui.item(QStringLiteral("editImagesGroup_") + type);
    if (!group)
        return false;
    for (int step = 0; step < 16; ++step) {
        const int shown = group->property("shown").toInt();
        if (shown == place)
            return true;
        QQuickItem *button = ui.item((place > shown ? QStringLiteral("editImageNext_")
                                                    : QStringLiteral("editImagePrevious_"))
                                     + type);
        if (!button || !button->isEnabled() || !QMetaObject::invokeMethod(button, "click"))
            return false;
        qWaitForScaled([&] { return group->property("shown").toInt() != shown; });
    }
    return false;
}

// True once a control that takes the focus stands above `view` in the page, clear of the rail: the bar of a page builds its buttons a little after the page shows, and a slow runner can press Up before that
inline bool controlAbove(Ui &ui, QQuickItem *view)
{
    const qreal top = view->mapToScene(QPointF(0, 0)).y();
    const qreal railEdge = ui.sidebarWidth();
    for (QQuickItem *item : allItems(ui.window->contentItem())) {
        if (item == view || !item->isVisible() || !item->isEnabled() || !item->activeFocusOnTab())
            continue;
        const QRectF rect = item->mapRectToScene(item->boundingRect());
        if (rect.bottom() <= top && rect.left() >= railEdge - 0.5)
            return true;
    }
    return false;
}

// The question that asks before an image takes the place of one the item has, answered with Replace; the server has been asked for `downloadsBefore` downloads so far, none for this choice
inline bool confirmReplacing(Ui &ui, qsizetype downloadsBefore = 0)
{
    QObject *dialog = nullptr;
    QObject *confirm = nullptr;
    qWaitForScaled([&] {
        dialog = ui.popup(QStringLiteral("replaceImageDialog"));
        confirm = ui.popup(QStringLiteral("confirmReplaceImage"));
        return dialog && confirm && dialog->property("opened").toBool();
    });
    return confirm && ui.server.remoteImageDownloads.size() == downloadsBefore
           && QMetaObject::invokeMethod(confirm, "trigger");
}

// The served item as the record of a download that the fake's Download route answers in full: that route sends 64 KiB
inline void serveDownloadable(Ui &ui, const QString &id)
{
    QJsonObject item = QJsonDocument::fromJson(ui.server.itemsById.value(id)).object();
    QJsonArray sources = item.value(QStringLiteral("MediaSources")).toArray();
    QJsonObject source = sources.first().toObject();
    source.insert(QStringLiteral("Size"), 64 * 1024);
    source.insert(QStringLiteral("ETag"), QStringLiteral("etag-1"));
    sources.replace(0, source);
    item.insert(QStringLiteral("MediaSources"), sources);
    ui.server.itemsById.insert(id, QJsonDocument(item).toJson(QJsonDocument::Compact));
}

// What is wrong with a row of the Downloads page: a button outside the row's content, two buttons or a button and the status line on top of each other, or a status line with no room left. Empty when all is well
inline QString downloadRowProblem(const Ui &ui, const QString &id)
{
    const QQuickItem *row = ui.item(QStringLiteral("downloadRow_") + id);
    const QQuickItem *status = ui.item(QStringLiteral("downloadStatus_") + id);
    if (!row || !status || !status->isVisible())
        return QStringLiteral("the row or its status line is not there");
    const qreal content = sceneRect(row).right() - row->property("rightPadding").toReal();
    QList<QRectF> buttons;
    for (const char *name :
         {"downloadPlay_", "downloadExport_", "downloadCancel_", "downloadDelete_"}) {
        const QQuickItem *button = ui.item(QString::fromLatin1(name) + id);
        if (button && button->isVisible())
            buttons << sceneRect(button);
    }
    if (buttons.isEmpty())
        return QStringLiteral("the row has no button");
    std::sort(buttons.begin(), buttons.end(),
              [](const QRectF &a, const QRectF &b) { return a.left() < b.left(); });
    if (buttons.last().right() > content + 0.5)
        return QStringLiteral("a button ends at %1, the content of the row at %2")
            .arg(buttons.last().right())
            .arg(content);
    for (qsizetype i = 1; i < buttons.size(); ++i) {
        if (buttons.at(i).left() < buttons.at(i - 1).right() - 0.5)
            return QStringLiteral("two buttons overlap");
    }
    const QRectF line = sceneRect(status);
    if (line.right() > buttons.first().left() + 0.5)
        return QStringLiteral("the status line ends at %1, under the first button at %2")
            .arg(line.right())
            .arg(buttons.first().left());
    if (line.width() < 8 * gridUnitOf(ui))
        return QStringLiteral("the status line is %1 px wide").arg(line.width());
    return {};
}

// Puts the fixture movie in the queue of the signed-in user in `state` (fetching unless said otherwise, with the reason token `error` for a failed one), with `bytesWritten` of `size` bytes written (-1 is a size the server did not give), and has the page list it. The engine holds no transfer for it, so its speed reads zero and the fake server is not asked for anything; a second call changes the same card in place
inline bool putDownload(Ui &ui, qint64 size, qint64 bytesWritten,
                        const QString &state = QStringLiteral("fetching"),
                        const QString &error = {})
{
    Kinefin::DownloadsController *downloads = ui.controller.downloads();
    Kinefin::DownloadRecord record;
    record.serverId = downloads->ownerServerId();
    record.userId = downloads->ownerUserId();
    record.itemId = kMovieId;
    record.name = QStringLiteral("Arcturus (2012)");
    record.type = QStringLiteral("Movie");
    record.container = QStringLiteral("mkv");
    record.state = state;
    record.error = error;
    record.size = size;
    record.bytesWritten = bytesWritten;
    record.addedAt = QDateTime::currentMSecsSinceEpoch();
    record.updatedAt = record.addedAt;
    if (!downloads->store()->upsert(record, false))
        return false;
    downloads->model()->refresh();
    return true;
}

// One look at the rail and what follows it while it changes form; every field is read from items found beforehand, so that a look takes no search by name and many can be taken in a second
struct RailSample {
    qint64 nanos = 0;
    QSize size;
    bool compact = false;
    bool compactHeader = false;
    bool changing = false;
    bool leaving = false;
    // The painted width of the rail minus the width of its form
    qreal lag = 0;
    // The fade of the corner button as the rail holds it, 1 at rest
    qreal cornerFade = 1;
    // The page row, the rail's own item, the room the window says it leaves the page row, the width the form asks for and the width the panel paints
    qreal pageWidth = 0;
    qreal railWidth = 0;
    qreal sidebarWidth = 0;
    qreal formWidth = 0;
    qreal panelWidth = 0;
    // How far the painted rail stands past the leading edge of the window: 0 at rest, the width of the rail once it is out
    qreal lead = 0;
    bool railVisible = false;
    bool railEnabled = false;
    bool railIgnored = false;
    bool cornerVisible = false;
    qreal cornerOpacity = 0;
    QList<QRectF> entries;
};

// The items a change of form is watched through: the rail, the panel it paints, the page row, the corner button and the entries of the rail, all found once
struct RailWatch {
    RailWatch(const Ui &ui, bool rightToLeft)
        : window(ui.window), mirrored(rightToLeft), rail(ui.sidebar()),
          panel(ui.item(QStringLiteral("shellSidebarPanel"))),
          pages(qobject_cast<QQuickItem *>(ui.window->property("pageStack").value<QObject *>())),
          corner(ui.item(QStringLiteral("navigationButton")))
    {
        if (rail)
            ignored = QQmlProperty(rail, QStringLiteral("Accessible.ignored"), qmlContext(rail));
        for (QQuickItem *entry : ui.itemsStartingWith(QStringLiteral("sidebarEntry_"))) {
            if (entry->isVisible() && entry->width() > 0)
                entries.append(entry);
        }
        for (const char *name : {"sidebarSearch", "queueButton", "remoteSessionsButton",
                                 "syncPlayButton", "sidebarMenuButton", "sidebarUserButton"}) {
            if (QQuickItem *entry = ui.item(QLatin1String(name)))
                entries.append(entry);
        }
        clock.start();
    }

    bool ready() const
    {
        return rail && panel && pages && corner && ignored.isValid() && !entries.isEmpty();
    }

    // True when the window has this size and the rail has the form that goes with it: `compactForm` for the height, `cornerForm` for the width
    static bool arrived(const RailSample &taken, const QSize &size, bool compactForm,
                        bool cornerForm)
    {
        return taken.size == size && taken.compact == compactForm
               && taken.compactHeader == cornerForm;
    }

    RailSample sample() const
    {
        RailSample s;
        s.nanos = clock.nsecsElapsed();
        s.size = window->size();
        s.compact = rail->property("compact").toBool();
        s.compactHeader = window->property("compactHeader").toBool();
        s.changing = rail->property("formChanging").toBool();
        s.leaving = rail->property("leaving").toBool();
        s.lag = rail->property("widthLag").toReal();
        s.cornerFade = rail->property("cornerOpacity").toReal();
        s.pageWidth = pages->width();
        s.railWidth = rail->width();
        s.sidebarWidth = window->property("sidebarWidth").toReal();
        s.formWidth = rail->property("railWidth").toReal();
        s.panelWidth = panel->width();
        const QRectF painted = sceneRect(panel);
        s.lead = mirrored ? painted.right() - window->width() : -painted.left();
        s.railVisible = rail->isVisible();
        s.railEnabled = rail->isEnabled();
        s.railIgnored = ignored.read().toBool();
        s.cornerVisible = corner->isVisible();
        s.cornerOpacity = corner->opacity();
        for (const QPointer<QQuickItem> &entry : entries)
            s.entries << (entry ? sceneRect(entry) : QRectF());
        return s;
    }

    const QQuickWindow *window;
    bool mirrored;
    QQuickItem *rail;
    QQuickItem *panel;
    QQuickItem *pages;
    QQuickItem *corner;
    QQmlProperty ignored;
    QList<QPointer<QQuickItem>> entries;
    QElapsedTimer clock;
};

// Takes a look at the rail every few milliseconds into `samples` until `done` says that the series is complete; false when that took more than five seconds
template <typename Done>
bool sampleRailUntil(const RailWatch &watch, QList<RailSample> &samples, Done &&done)
{
    QElapsedTimer limit;
    limit.start();
    while (limit.elapsed() < scaled(5000)) {
        samples.append(watch.sample());
        if (done(samples.constLast()))
            return true;
        QTest::qWait(5);
    }
    return false;
}

// Resizes the window and waits until it has that size and the rail has been at rest for a while; false when that took more than five seconds
inline bool settleRailAt(const Ui &ui, const QSize &size)
{
    ui.window->resize(size);
    int quiet = 0;
    return qWaitForScaled(
        [&] {
            quiet = ui.window->size() == size && !ui.railChanging() ? quiet + 1 : 0;
            QTest::qWait(10);
            return quiet >= 5;
        },
        5000);
}

// The rail holds all its entries: the six sections, and the SyncPlay entry that the server offers a moment after the sign-in
inline bool railHoldsEveryEntry(const Ui &ui)
{
    const QQuickItem *syncPlay = ui.item(QStringLiteral("syncPlayButton"));
    return ui.tabButtons().size() == 6 && syncPlay && syncPlay->isVisible();
}

// The longest animation duration of the shell's style, in milliseconds: the one the motions of the rail take
inline int longDurationOf(Ui &ui)
{
    QQmlComponent component(&ui.engine);
    component.setData("import QtQuick\nimport org.kde.kirigami as Kirigami\n"
                      "QtObject { property int value: Kirigami.Units.longDuration }",
                      QUrl());
    QObject *object = component.create(ui.engine.rootContext());
    if (!object)
        return 0;
    const int value = object->property("value").toInt();
    delete object;
    return value;
}

// The distinct values among `values`, two within a hundredth of a pixel counting as one
inline QList<qreal> distinctValues(const QList<qreal> &values)
{
    QList<qreal> found;
    for (const qreal value : values) {
        const bool known = std::any_of(found.cbegin(), found.cend(),
                                       [value](qreal other) { return qAbs(other - value) < 0.01; });
        if (!known)
            found << value;
    }
    return found;
}

// True when the values never step against `direction` (1 rising, -1 falling) by more than a tenth of a pixel
inline bool movesOneWay(const QList<qreal> &values, int direction)
{
    for (qsizetype i = 1; i < values.size(); ++i) {
        if ((values.at(i) - values.at(i - 1)) * direction < -0.1)
            return false;
    }
    return true;
}

// What is wrong with the widths in the samples: the rail's own item is as wide as the room the window says it leaves the page row in every one, and the page row takes between two and `most` widths (a change of the window's width comes with its own step), never the many of an animation
inline QStringList railWidthProblems(const QList<RailSample> &samples, int most)
{
    QStringList problems;
    QList<qreal> pageWidths;
    for (const RailSample &s : samples) {
        pageWidths << s.pageWidth;
        if (problems.isEmpty() && qAbs(s.railWidth - s.sidebarWidth) > 0.01)
            problems << QStringLiteral(
                            "the rail is %1 wide but the window leaves %2 to the page row")
                            .arg(s.railWidth)
                            .arg(s.sidebarWidth);
    }
    const QList<qreal> widths = distinctValues(pageWidths);
    if (widths.size() < 2 || widths.size() > most) {
        QStringList shown;
        for (const qreal width : widths)
            shown << QString::number(width);
        problems << QStringLiteral("the page row took %1 widths, not 2 to %2: %3")
                        .arg(widths.size())
                        .arg(most)
                        .arg(shown.join(QLatin1Char(' ')));
    }
    return problems;
}

} // namespace

// The base of every UI test class: an area class defines none of these four slots (they are not virtual, its own would hide them), and its file is the only one of its executable to include this header and ends with moc_UiHarness.cpp and its own .moc
class UiTestCase : public QObject {
    Q_OBJECT

  private Q_SLOTS:
    void initTestCase() { gPreviousHandler = qInstallMessageHandler(collectWarnings); }
    void cleanupTestCase() { qInstallMessageHandler(gPreviousHandler); }

    void init()
    {
        {
            QMutexLocker locker(&gWarningsMutex);
            gWarnings.clear();
        }
        m_home = std::make_unique<QTemporaryDir>();
        QVERIFY(m_home->isValid());
        qputenv("XDG_DATA_HOME", m_home->filePath(QStringLiteral("data")).toUtf8());
        qputenv("XDG_CACHE_HOME", m_home->filePath(QStringLiteral("cache")).toUtf8());
        qputenv("XDG_CONFIG_HOME", m_home->filePath(QStringLiteral("config")).toUtf8());
    }

    void cleanup()
    {
        // Every test ends with a clean log: a QML warning is a bug
        QMutexLocker locker(&gWarningsMutex);
        QVERIFY2(gWarnings.isEmpty(), qPrintable(gWarnings.join(QLatin1Char('\n'))));
        m_home.reset();
    }

  protected:
    std::unique_ptr<QTemporaryDir> m_home;
};

// Same application class and Quick Controls style as src/main.cpp, so the tests run on the style the app ships
template <typename Test> int runUiTests(int argc, char *argv[])
{
    QCoreApplication::setAttribute(Qt::AA_Use96Dpi, true);
    QApplication app(argc, argv);
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        QQuickStyle::setStyle(QStringLiteral("org.kde.desktop"));
        // Inferred: name() only echoes the request, so the module is looked for in the import paths
        const QStringList paths = QQmlEngine().importPathList();
        const bool installed = std::any_of(paths.cbegin(), paths.cend(), [](const QString &path) {
            return QFile::exists(path + QStringLiteral("/org/kde/desktop/qmldir"));
        });
        if (QQuickStyle::name() != QLatin1String("org.kde.desktop") || !installed) {
            qCritical("The Quick Controls style org.kde.desktop is not installed (searched: %s)",
                      qPrintable(paths.join(QLatin1Char(' '))));
            return 1;
        }
    }
    Test test;
    return QTest::qExec(&test, argc, argv);
}
