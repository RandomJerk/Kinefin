// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// Documentation screenshots and the visual tour of the UI, taken only when KINEFIN_DOC_SHOTS or KINEFIN_SHOTS is set
#include "DocScene.h"
#include "UiHarness.h"

#include <QScopeGuard>

class TestUiScreenshots : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // KINEFIN_DOC_SHOTS=<directory inside the checkout>: renders the pages the documentation and the software centres show against a library of the open films of Blender (DocScene.h, artwork in tests/assets/doc) and saves one PNG per page; unset, it skips. build/screenshots.sh runs it on the Wayland platform inside a nested KWin, which draws the window decoration and shadow the shots take from it; on any other platform the shot is the window's own content
    void documentationScreenshotsWhenRequested()
    {
        const QString shots = qEnvironmentVariable("KINEFIN_DOC_SHOTS");
        if (shots.isEmpty())
            QSKIP("KINEFIN_DOC_SHOTS is not set");
        QDir directory(shots);
        QVERIFY(QDir().mkpath(directory.absolutePath()));
        using namespace DocScene;
        const bool fromKWin = QGuiApplication::platformName() == QLatin1String("wayland");
        // The app id of a Wayland window is the desktop file name, from which KWin takes the icon of the title bar
        QGuiApplication::setDesktopFileName(QStringLiteral("io.github.the_beper.Kinefin"));
        // Flathub asks for a window of at most 1000 by 700: a software centre shrinks the picture, and a smaller window keeps its text readable
        const int shotWidth = 1000;
        const int shotHeight = 625;
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        FakeJellyfin &server = ui.server;
        const auto envelopeOf = [](const QJsonArray &items) { return envelope(items); };
        // Tears of Steel is the film whose page opens, and the show's first season is the fixture season: they take the ids of the fixtures behind those routes
        const int tearsOfSteel = 3;
        const auto movieId = [&](int n) { return n == tearsOfSteel ? kMovieId : id(1, n); };
        const QList<int> order{tearsOfSteel, 1, 2, 0, 4, 5, 6, 7, 8};
        QJsonArray movieCards;
        for (const int n : order) {
            QJsonObject entry = movieCard(n);
            entry.insert(QStringLiteral("Id"), movieId(n));
            movieCards.append(entry);
            server.imageBodies.insert(movieId(n) + QStringLiteral("/Primary"),
                                      poster(films().at(n)));
            server.imageBodies.insert(movieId(n) + QStringLiteral("/Thumb"),
                                      landscape(films().at(n)));
        }
        server.imageBodies.insert(kMovieId + QStringLiteral("/Backdrop"),
                                  fileBytes(QStringLiteral("frame-tears-of-steel-backdrop.jpg")));
        // The libraries on Home and the grid of the movies
        const auto library = [](const QString &libraryId, const QString &name, const QString &type,
                                int count) {
            return QJsonObject{{QStringLiteral("Name"), name},
                               {QStringLiteral("Id"), libraryId},
                               {QStringLiteral("CollectionType"), type},
                               {QStringLiteral("ImageTags"),
                                QJsonObject{{QStringLiteral("Primary"), QStringLiteral("p")}}},
                               {QStringLiteral("PrimaryImageAspectRatio"), 1.7777},
                               {QStringLiteral("ChildCount"), count}};
        };
        server.viewsRawBody = envelope(
            QJsonArray{library(kMovies, QStringLiteral("Movies"), QStringLiteral("movies"), 9),
                       library(kSeries, QStringLiteral("Shows"), QStringLiteral("tvshows"), 1)});
        server.imageBodies.insert(kMovies,
                                  fileBytes(QStringLiteral("frame-tears-of-steel-bridge.jpg")));
        server.imageBodies.insert(kSeries,
                                  fileBytes(QStringLiteral("frame-tears-of-steel-backdrop.jpg")));
        server.listingRawBody.insert(QStringLiteral("Items"), envelopeOf(movieCards));
        server.listingRawBody.insert(QStringLiteral("Similar"),
                                     envelopeOf(QJsonArray{movieCards.at(1), movieCards.at(2),
                                                           movieCards.at(3), movieCards.at(4)}));
        // Continue Watching, Next Up and Recently Added
        QJsonObject resumeFirst = movieCard(2, 0.4);
        resumeFirst.insert(QStringLiteral("Id"), movieId(2));
        QJsonObject resumeSecond = movieCard(0, 0.7);
        resumeSecond.insert(QStringLiteral("Id"), movieId(0));
        server.listingRawBody.insert(
            QStringLiteral("Resume"),
            envelopeOf(QJsonArray{resumeFirst, episode(5, kSeasonId, 0.25), resumeSecond}));
        server.listingRawBody.insert(QStringLiteral("NextUp"),
                                     envelopeOf(QJsonArray{episode(1, kSeasonId)}));
        server.listingRawBody.insert(
            QStringLiteral("Latest"),
            QJsonDocument(QJsonArray{movieCards.at(8), movieCards.at(7), movieCards.at(6),
                                     movieCards.at(5), movieCards.at(4)})
                .toJson(QJsonDocument::Compact));
        // The movie page: the fixture movie under the film's name, its cast from the poster
        QJsonObject movie = fixtureObject(QStringLiteral("movie_item"));
        const Film &tears = films().at(tearsOfSteel);
        movie.insert(QStringLiteral("Name"), QString::fromLatin1(tears.name));
        movie.insert(QStringLiteral("ProductionYear"), tears.year);
        movie.insert(QStringLiteral("Overview"), QString::fromLatin1(tears.overview));
        movie.insert(QStringLiteral("Taglines"), QJsonArray{});
        movie.insert(QStringLiteral("Genres"), QJsonArray{QString::fromLatin1(tears.genre)});
        movie.insert(QStringLiteral("GenreItems"), QJsonArray{});
        movie.insert(
            QStringLiteral("Studios"),
            QJsonArray{QJsonObject{{QStringLiteral("Name"), QStringLiteral("Blender Foundation")},
                                   {QStringLiteral("Id"), id(6, 1)}}});
        movie.remove(QStringLiteral("CommunityRating"));
        movie.remove(QStringLiteral("CriticRating"));
        movie.remove(QStringLiteral("OfficialRating"));
        movie.insert(QStringLiteral("Chapters"), QJsonArray{});
        movie.insert(QStringLiteral("RunTimeTicks"), qint64(tears.minutes) * 60 * 10'000'000);
        movie.insert(QStringLiteral("UserData"),
                     QJsonObject{{QStringLiteral("Played"), false},
                                 {QStringLiteral("PlaybackPositionTicks"), 0}});
        QJsonObject movieTags = movie.value(QStringLiteral("ImageTags")).toObject();
        movieTags.remove(QStringLiteral("Logo"));
        movieTags.insert(QStringLiteral("Primary"), QStringLiteral("p"));
        movie.insert(QStringLiteral("ImageTags"), movieTags);
        // The cast and the director are those of the poster; their portraits are not part of the film's material, so each is drawn as initials
        QJsonArray people;
        const QList<std::pair<QString, QString>> crew{
            {QStringLiteral("Derek de Lint"), QStringLiteral("Actor")},
            {QStringLiteral("Sergio Hasselbaink"), QStringLiteral("Actor")},
            {QStringLiteral("Vanja Rukavina"), QStringLiteral("Actor")},
            {QStringLiteral("Denise Rebergen"), QStringLiteral("Actor")},
            {QStringLiteral("Ian Hubert"), QStringLiteral("Director")}};
        for (int n = 0; n < crew.size(); ++n) {
            const QString personId = id(5, n);
            people.append(QJsonObject{{QStringLiteral("Name"), crew.at(n).first},
                                      {QStringLiteral("Id"), personId},
                                      {QStringLiteral("Type"), crew.at(n).second},
                                      {QStringLiteral("PrimaryImageTag"), QStringLiteral("p")}});
            server.imageBodies.insert(personId, avatar(crew.at(n).first, 190 + n * 55));
        }
        movie.insert(QStringLiteral("People"), people);
        server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        // The show: the open films as the episodes of its one season
        QJsonObject series = fixtureObject(QStringLiteral("series_item"));
        series.insert(QStringLiteral("Name"), QStringLiteral("Blender Open Movies"));
        series.insert(QStringLiteral("ProductionYear"), films().first().year);
        series.insert(QStringLiteral("Overview"),
                      QStringLiteral("The short films of the open movie projects of the Blender "
                                     "Foundation and Blender Studio, one episode each."));
        series.insert(QStringLiteral("Genres"), QJsonArray{QStringLiteral("Animation")});
        series.insert(QStringLiteral("Studios"), QJsonArray{});
        series.insert(QStringLiteral("People"), QJsonArray{});
        series.remove(QStringLiteral("CommunityRating"));
        series.remove(QStringLiteral("OfficialRating"));
        QJsonObject seriesTags = series.value(QStringLiteral("ImageTags")).toObject();
        seriesTags.insert(QStringLiteral("Primary"), QStringLiteral("p"));
        series.insert(QStringLiteral("ImageTags"), seriesTags);
        series.insert(QStringLiteral("BackdropImageTags"), QJsonArray{QStringLiteral("b")});
        server.itemsById.insert(kSeriesId, QJsonDocument(series).toJson(QJsonDocument::Compact));
        server.imageBodies.insert(kSeriesId + QStringLiteral("/Primary"), poster(films().at(1)));
        server.imageBodies.insert(kSeriesId + QStringLiteral("/Thumb"), landscape(films().at(1)));
        server.imageBodies.insert(kSeriesId + QStringLiteral("/Backdrop"),
                                  fileBytes(QStringLiteral("frame-tears-of-steel-bridge.jpg")));
        QJsonObject showEntry = movieCard(1);
        showEntry.insert(QStringLiteral("Id"), kSeriesId);
        showEntry.insert(QStringLiteral("Type"), QStringLiteral("Series"));
        showEntry.insert(QStringLiteral("Name"), QStringLiteral("Blender Open Movies"));
        showEntry.insert(QStringLiteral("ProductionYear"), films().first().year);
        const QJsonArray showCards{showEntry};
        QJsonObject seasonOne = fixtureObject(QStringLiteral("season_item"));
        seasonOne.insert(QStringLiteral("Name"), QStringLiteral("Season 1"));
        seasonOne.insert(QStringLiteral("IndexNumber"), 1);
        seasonOne.insert(QStringLiteral("SeriesName"), QStringLiteral("Blender Open Movies"));
        seasonOne.insert(QStringLiteral("SeriesPrimaryImageTag"), QStringLiteral("p"));
        seasonOne.insert(QStringLiteral("ParentBackdropImageTags"),
                         QJsonArray{QStringLiteral("b")});
        seasonOne.insert(QStringLiteral("ImageTags"),
                         QJsonObject{{QStringLiteral("Primary"), QStringLiteral("p")}});
        seasonOne.insert(QStringLiteral("UserData"),
                         QJsonObject{{QStringLiteral("Played"), false},
                                     {QStringLiteral("UnplayedItemCount"), int(films().size())}});
        server.itemsById.insert(kSeasonId, QJsonDocument(seasonOne).toJson(QJsonDocument::Compact));
        server.imageBodies.insert(kSeasonId, poster(films().at(2)));
        server.listingRawBody.insert(
            QStringLiteral("Seasons"),
            envelopeOf(QJsonArray{
                QJsonObject{{QStringLiteral("Id"), kSeasonId},
                            {QStringLiteral("Name"), QStringLiteral("Season 1")},
                            {QStringLiteral("Type"), QStringLiteral("Season")},
                            {QStringLiteral("IndexNumber"), 1},
                            {QStringLiteral("SeriesId"), kSeriesId},
                            {QStringLiteral("ImageTags"),
                             QJsonObject{{QStringLiteral("Primary"), QStringLiteral("p")}}},
                            {QStringLiteral("UserData"),
                             QJsonObject{{QStringLiteral("UnplayedItemCount"), int(films().size())},
                                         {QStringLiteral("Played"), false}}}}}));
        QJsonArray episodes;
        for (int n = 0; n < films().size(); ++n) {
            const QJsonObject entry = episode(n, kSeasonId, n == 1 ? 0.5 : 0);
            episodes.append(entry);
            server.imageBodies.insert(entry.value(QStringLiteral("Id")).toString(),
                                      landscape(films().at(n)));
        }
        server.listingRawBody.insert(QStringLiteral("Episodes"), envelopeOf(episodes));
        // The signed-in user, drawn as initials
        server.imageBodies.insert(QStringLiteral("user"),
                                  avatar(QStringLiteral("Alex Rivera"), 210));

        QVERIFY(ui.load());
        // The buttons that play need a player behind them; none plays here
        PlayerStub stub;
        QVERIFY(ui.engine.rootObjects().constFirst()->setProperty(
            "player", QVariant::fromValue<QObject *>(&stub)));
        ui.window->resize(shotWidth, shotHeight);
        QVERIFY(qWaitForScaled(
            [&] { return ui.window->width() == shotWidth && ui.window->height() == shotHeight; },
            3000));
        QVERIFY(ui.signIn());
        // An item of no size that takes the keyboard focus, so that no row of a list shows as current
        auto *focusSink = new QQuickItem(ui.window->contentItem());
        // Null: the pointer leaves the window, so a page shows nothing hovered; the player keeps it at the top, where it shows the controls and touches none
        QPoint pointer;
        // `settled`, when given, holds for a page that is where its shot wants it: it is asked again after the wait, as the page can still move meanwhile
        const auto shot = [&](const QString &name, const std::function<bool()> &settled = {}) {
            // No pointer over a card and no focused row: a page as it is when nothing is touched
            if (pointer.isNull()) {
                QEvent leave(QEvent::Leave);
                QCoreApplication::sendEvent(ui.window, &leave);
            } else {
                QTest::mouseMove(ui.window, pointer);
            }
            focusSink->forceActiveFocus(Qt::OtherFocusReason);
            QTest::qWait(1200);
            // A grab during the glide or the slide of the rail would show a half-drawn edge
            QTRY_VERIFY(!ui.railChanging());
            if (settled)
                QTRY_VERIFY2(settled(), qPrintable(name + QStringLiteral(" is not settled")));
            const QImage image = fromKWin ? kwinActiveWindowShot() : ui.window->grabWindow();
            QVERIFY2(!image.isNull(), qPrintable(name));
            QVERIFY2(image.save(directory.filePath(name + QStringLiteral(".png")), "PNG", 0),
                     qPrintable(name));
        };
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        // The pictures show the rail with its labels: a shorter window would have the compact one
        QQuickItem *sidebar = ui.sidebar();
        QVERIFY(sidebar);
        QVERIFY2(!sidebar->property("compact").toBool(),
                 qPrintable(QStringLiteral("labelledHeight %1 at a window of %2")
                                .arg(sidebar->property("labelledHeight").toReal())
                                .arg(ui.window->height())));
        shot(QStringLiteral("home"));
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        shot(QStringLiteral("library"));
        QTRY_COMPARE(ui.controller.movies()->filterOptions()->legacyStatus(),
                     Kinefin::FilterOptionsModel::Ready);
        QVERIFY(openFilterDialog(ui));
        shot(QStringLiteral("filters"));
        QObject *filterDialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(QMetaObject::invokeMethod(filterDialog, "close"));
        QTRY_VERIFY(!filterDialog->property("visible").toBool());
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        shot(QStringLiteral("details"));
        // The shows: the grid asks for the same listing, now of the series
        QVERIFY(ui.clickTab(QStringLiteral("Home")));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kSeries) != nullptr);
        server.listingRawBody.insert(QStringLiteral("Items"), envelopeOf(showCards));
        QVERIFY(ui.openLibraryTile(kSeries));
        QQuickItem *showCard = nullptr;
        QTRY_VERIFY((showCard = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                           QStringLiteral("mediaCard_") + kSeriesId))
                    != nullptr);
        ui.clickCenter(showCard);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Seasons")));
        shot(QStringLiteral("series"));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openItem", Q_ARG(QVariant, kSeasonId),
                                          Q_ARG(QVariant, QVariant())));
        QTRY_VERIFY(
            Ui::itemIn(ui.currentDetails(),
                       QStringLiteral("episodeRow_")
                           + episodes.at(0).toObject().value(QStringLiteral("Id")).toString())
            != nullptr);
        // The list comes with its first rows and the page is still settling: the shot waits until the page stands at its top, header first, and nothing moves
        const auto seasonAtItsTop = [&] {
            const QQuickItem *list =
                Ui::itemIn(ui.currentDetails(), QStringLiteral("episodesList"));
            return list && ui.columnSettled() && list->property("atYBeginning").toBool()
                   && !list->property("moving").toBool() && !list->property("flicking").toBool();
        };
        QTRY_VERIFY(seasonAtItsTop());
        shot(QStringLiteral("season"), seasonAtItsTop);
        // The player: the controls are the page's own and the stub gives them their values; the video slot holds a frame of the open film Tears of Steel (CC BY 3.0, Blender Foundation) where mpv draws one
        stub.itemId = kMovieId;
        stub.title = QStringLiteral("Tears of Steel");
        stub.subtitle = QStringLiteral("2012");
        stub.active = true;
        stub.paused = false;
        stub.spelledTimes = true;
        stub.durationTicks = qint64(12 * 60 + 14) * 10'000'000;
        stub.positionTicks = qint64(5 * 60 + 10) * 10'000'000;
        stub.volume = 70;
        const auto track = [](int trackId, const QString &name, bool selected) {
            return QVariantMap{{QStringLiteral("id"), trackId},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("selected"), selected}};
        };
        stub.audioTracks = {track(1, QStringLiteral("English"), true),
                            track(2, QStringLiteral("Italian"), false)};
        stub.subtitleTracks = {track(3, QStringLiteral("English"), true),
                               track(4, QStringLiteral("Italian"), false),
                               track(5, QStringLiteral("English (forced)"), false)};
        stub.chapters = {};
        stub.segmentBands = {};
        pointer = QPoint(shotWidth / 2, 21);
        QQuickItem *player = openPlayer(ui, stub);
        QVERIFY(player);
        player->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        const QString framePath =
            QStringLiteral(KINEFIN_SOURCE_DIR "/tests/assets/doc/frame-tears-of-steel-player.jpg");
        QVERIFY(QFile::exists(framePath));
        QQmlComponent stillComponent(&ui.engine);
        stillComponent.setData(
            "import QtQuick\nImage { anchors.fill: parent; fillMode: Image.PreserveAspectCrop }",
            QUrl());
        QObject *stillItem = stillComponent.create(ui.engine.rootContext());
        QVERIFY2(stillItem, qPrintable(stillComponent.errorString()));
        auto *slot = player->findChild<QQuickItem *>(QStringLiteral("playerVideoSlot"));
        QVERIFY(slot);
        qobject_cast<QQuickItem *>(stillItem)->setParentItem(slot);
        stillItem->setProperty("source", QUrl::fromLocalFile(framePath));
        shot(QStringLiteral("player"));
        QObject *subtitles = ui.popup(QStringLiteral("playerSubtitlesMenu"));
        QVERIFY(subtitles);
        QVERIFY(QMetaObject::invokeMethod(subtitles, "open"));
        QTRY_VERIFY(subtitles->property("opened").toBool());
        shot(QStringLiteral("player-subtitles"));
        QVERIFY(QMetaObject::invokeMethod(subtitles, "close"));
    }

    // KINEFIN_SHOTS=<directory inside the checkout>: walks Home, the library, the details page and its dialogs and saves a PNG at every step, for the HIG/UX reviews; unset, it skips
    void visualTourWhenRequested()
    {
        const QString shots = qEnvironmentVariable("KINEFIN_SHOTS");
        if (shots.isEmpty())
            QSKIP("KINEFIN_SHOTS is not set");
        QDir directory(shots);
        QVERIFY(QDir().mkpath(directory.absolutePath()));
        Ui ui(m_home->path());
        ui.serveMovie();
        // The hard case of the details hero: a white logo, as servers mostly have, over a near-white backdrop
        {
            QImage backdrop(QSize(1280, 720), QImage::Format_RGB32);
            QPainter paint(&backdrop);
            QLinearGradient light(0, 0, 0, 720);
            light.setColorAt(0, QColor(0xe8, 0xdc, 0xd0));
            light.setColorAt(1, QColor(0xfa, 0xf6, 0xf2));
            paint.fillRect(backdrop.rect(), light);
            paint.end();
            QImage logo(QSize(800, 200), QImage::Format_ARGB32_Premultiplied);
            logo.fill(Qt::transparent);
            paint.begin(&logo);
            QFont font = paint.font();
            font.setPixelSize(120);
            font.setBold(true);
            paint.setFont(font);
            paint.setPen(Qt::white);
            paint.drawText(logo.rect(), Qt::AlignCenter, QStringLiteral("ARCTURUS"));
            paint.end();
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            logo.save(&buffer, "PNG");
            ui.server.imageBodies.insert(kMovieId + QStringLiteral("/Backdrop"),
                                         DocScene::encoded(backdrop));
            ui.server.imageBodies.insert(kMovieId + QStringLiteral("/Logo"), png);
        }
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1400));
        QVERIFY(ui.signIn());
        int number = 0;
        const auto shot = [&](const QString &name) {
            QTest::qWait(400);
            QTRY_VERIFY(!ui.railChanging());
            const QImage image = ui.window->grabWindow();
            QVERIFY2(!image.isNull(), qPrintable(name));
            QVERIFY2(
                image.save(directory.filePath(
                    QStringLiteral("%1-%2.png").arg(++number, 2, 10, QLatin1Char('0')).arg(name))),
                qPrintable(name));
        };
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        // Quick Connect, from the main menu in front of a page of the session
        QVERIFY(ui.openMainMenuByClick());
        QQuickItem *quickConnectEntry = nullptr;
        QTRY_VERIFY((quickConnectEntry = ui.item(QStringLiteral("menuQuickConnectItem"))) != nullptr
                    && quickConnectEntry->isVisible());
        QVERIFY(QMetaObject::invokeMethod(quickConnectEntry, "click"));
        QObject *quickConnect = ui.popup(QStringLiteral("quickConnectDialog"));
        QVERIFY(quickConnect);
        QTRY_VERIFY(quickConnect->property("opened").toBool());
        shot(QStringLiteral("quick-connect"));
        QVERIFY(QMetaObject::invokeMethod(quickConnect, "close"));
        QTRY_VERIFY(!quickConnect->property("visible").toBool());
        shot(QStringLiteral("home"));
        // The main menu beside the rail's Menu entry, the users page its avatar opens, and the rows of a Compact window's drawer
        QObject *mainMenu = ui.openMainMenuByClick();
        QVERIFY(mainMenu);
        shot(QStringLiteral("main-menu"));
        QVERIFY(Ui::closeMenu(mainMenu));
        QTRY_VERIFY(!mainMenu->property("visible").toBool());
        ui.clickCenter(ui.item(QStringLiteral("sidebarUserButton")));
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) != nullptr);
        shot(QStringLiteral("users"));
        QQuickItem *userTile = ui.firstUserTile();
        QObject *userMenu = ui.popup(QStringLiteral("userMenu"));
        QVERIFY(userTile && userMenu);
        ui.clickCenter(Ui::itemIn(userTile, QStringLiteral("userMenuButton")));
        QTRY_VERIFY(userMenu->property("opened").toBool());
        shot(QStringLiteral("user-menu"));
        QVERIFY(Ui::closeMenu(userMenu));
        // The signed-in tile's picture and password dialogs
        QQuickItem *pencil = Ui::itemIn(userTile, QStringLiteral("userEditPictureButton"));
        QVERIFY(pencil);
        QTRY_VERIFY(pencil->isVisible());
        ui.clickCenter(pencil);
        QObject *pictureDialog = ui.popup(QStringLiteral("profilePictureDialog"));
        QVERIFY(pictureDialog);
        QTRY_VERIFY(pictureDialog->property("opened").toBool());
        shot(QStringLiteral("change-picture"));
        QVERIFY(QMetaObject::invokeMethod(pictureDialog, "close"));
        QTRY_VERIFY(!pictureDialog->property("visible").toBool());
        ui.clickCenter(Ui::itemIn(userTile, QStringLiteral("userMenuButton")));
        QTRY_VERIFY(userMenu->property("opened").toBool());
        QQuickItem *passwordEntry = ui.item(QStringLiteral("userMenuChangePassword"));
        QVERIFY(passwordEntry);
        QVERIFY(QMetaObject::invokeMethod(passwordEntry, "click"));
        QObject *passwordDialog = ui.popup(QStringLiteral("changePasswordDialog"));
        QVERIFY(passwordDialog);
        QTRY_VERIFY(passwordDialog->property("opened").toBool());
        shot(QStringLiteral("change-password"));
        QVERIFY(QMetaObject::invokeMethod(passwordDialog, "close"));
        QTRY_VERIFY(!passwordDialog->property("visible").toBool());
        QTRY_VERIFY(!userMenu->property("visible").toBool());
        // The picker has no rail and no drawer: the signed-in user's tile goes back to Home, where the drawer's rows are
        ui.clickCenter(userTile);
        QTRY_VERIFY(ui.item(QStringLiteral("userPickerPage")) == nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QTRY_VERIFY(ui.railShows());
        QVERIFY(ui.opensWindowOfWidth(500));
        QVERIFY(ui.openNavigationDrawer());
        shot(QStringLiteral("drawer"));
        ui.clickCenter(ui.item(QStringLiteral("drawerMenu")));
        QTRY_VERIFY(mainMenu->property("opened").toBool());
        shot(QStringLiteral("drawer-menu"));
        QVERIFY(Ui::closeMenu(mainMenu));
        QTRY_VERIFY(!mainMenu->property("visible").toBool());
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(drawer && QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        QVERIFY(ui.opensWindowOfWidth(1400));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "goHome"));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        QVERIFY(ui.openLibraryTile(kMovies));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(ui.item(QStringLiteral("libraryPage")),
                                       QStringLiteral("mediaCard_") + kMovieId))
                    != nullptr);
        shot(QStringLiteral("library"));
        // The filter dialog: its facet list and value pane, a second facet, then the narrow layout
        QObject *filterDialog = ui.popup(QStringLiteral("filterDialog"));
        QVERIFY(filterDialog);
        const auto closeFilters = [&] {
            QVERIFY(QMetaObject::invokeMethod(filterDialog, "close"));
            QTRY_VERIFY(!filterDialog->property("visible").toBool());
        };
        QTRY_COMPARE(ui.controller.movies()->filterOptions()->legacyStatus(),
                     Kinefin::FilterOptionsModel::Ready);
        QVERIFY(openFilterDialog(ui));
        shot(QStringLiteral("filters"));
        if (showFacet(ui, QStringLiteral("genres")))
            shot(QStringLiteral("filters-genres"));
        closeFilters();
        QVERIFY(ui.opensWindowOfWidth(500));
        QVERIFY(openFilterDialog(ui));
        shot(QStringLiteral("filters-narrow"));
        closeFilters();
        QVERIFY(ui.opensWindowOfWidth(1400));
        ui.clickCenter(card);
        QTRY_VERIFY(ui.item(QStringLiteral("itemDetailsPage")) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Cast and Crew")));
        QQuickItem *page = ui.item(QStringLiteral("itemDetailsPage"));
        QVERIFY(page);
        shot(QStringLiteral("details-wide"));
        // A window wider than the reading column, as a full screen is: the column and what stands behind its text move together
        QVERIFY(ui.opensWindowOfWidth(2560));
        shot(QStringLiteral("details-full-screen"));
        QVERIFY(ui.opensWindowOfWidth(500));
        shot(QStringLiteral("details-narrow"));
        QVERIFY(ui.opensWindowOfWidth(1400));
        // The same hero on Breeze Dark, where the logo has no shadow
        {
            Kinefin::followColorScheme(ui.settings);
            const auto restore = qScopeGuard([&ui] {
                ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                     QStringLiteral("auto"));
            });
            QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("colorScheme"),
                                         QStringLiteral("dark")));
            QTRY_VERIFY(ui.window->color().lightness() < 128);
            shot(QStringLiteral("details-dark"));
        }
        QTRY_VERIFY(ui.window->color().lightness() > 128);
        // The track list of the first source, open, as the styles draw it
        QQuickItem *audio = Ui::itemIn(page, QStringLiteral("audioSelector"));
        QVERIFY(audio);
        QObject *popup = audio->property("popup").value<QObject *>();
        QVERIFY(popup);
        QVERIFY(QMetaObject::invokeMethod(popup, "open"));
        QTRY_VERIFY(ui.item(QStringLiteral("audioChoice_1")) != nullptr);
        shot(QStringLiteral("tracks"));
        QVERIFY(QMetaObject::invokeMethod(popup, "close"));
        // The ⋮ menu of the page toolbar, open, then its Edit submenu
        QQuickItem *toolbar = ui.item(QStringLiteral("detailsToolbar"));
        QVERIFY(toolbar);
        QQuickItem *more = nullptr;
        for (QQuickItem *candidate : allItems(toolbar)) {
            if (candidate->inherits("QQuickAbstractButton")
                && QQmlProperty(candidate, QStringLiteral("icon.name")).read().toString()
                       == QLatin1String("overflow-menu")) {
                more = candidate;
                break;
            }
        }
        QVERIFY(more);
        ui.clickCenter(more);
        QTest::qWait(300);
        shot(QStringLiteral("overflow-menu"));
        for (QQuickItem *entry : ui.itemsWithText(QStringLiteral("Edit"))) {
            if (entry->isVisible() && entry->width() > 0) {
                ui.clickCenter(entry);
                break;
            }
        }
        QTest::qWait(300);
        shot(QStringLiteral("overflow-submenu"));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::qWait(300);
        // The edit and collection dialogs
        const struct {
            const char *action;
            const char *dialog;
            const char *name;
        } dialogs[] = {
            {"editMetadataAction", "editMetadataDialog", "edit-metadata"},
            {"identifyAction", "identifyDialog", "identify"},
            {"editSubtitlesAction", "editSubtitlesDialog", "edit-subtitles"},
            {"addToCollectionAction", "addToCollectionDialog", "add-to-collection"},
        };
        for (const auto &entry : dialogs) {
            QObject *action = page->findChild<QObject *>(QString::fromLatin1(entry.action));
            QVERIFY2(action, entry.action);
            QTRY_VERIFY2(action->property("visible").toBool(), entry.action);
            QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
            QObject *dialog = ui.popup(QString::fromLatin1(entry.dialog));
            QVERIFY2(dialog, entry.dialog);
            QTRY_VERIFY2(dialog->property("opened").toBool(), entry.dialog);
            shot(QString::fromLatin1(entry.name));
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTest::qWait(150);
        }
        // Edit Images are two pages above the details page: what the item has, then what the providers offer
        QObject *editImages = page->findChild<QObject *>(QStringLiteral("editImagesAction"));
        QVERIFY(editImages);
        QVERIFY(QMetaObject::invokeMethod(editImages, "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("editImageCard_Primary")) != nullptr);
        shot(QStringLiteral("edit-images"));
        QQuickItem *searchOnline = ui.item(QStringLiteral("editImageSearch_Primary"));
        QVERIFY(searchOnline);
        QVERIFY(QMetaObject::invokeMethod(searchOnline, "click"));
        QTRY_VERIFY(ui.item(QStringLiteral("remoteImage_0")) != nullptr);
        shot(QStringLiteral("edit-images-online"));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTest::qWait(300);
        // The Downloads page: one download running, one on this device, at a height that shows the labelled rail
        ui.serveShow();
        serveDownloadable(ui, kMovieId);
        serveDownloadable(ui, kEpisodeId);
        QVERIFY(ui.controller.downloads()->downloadItem(kEpisodeId));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kEpisodeId),
                                  QStringLiteral("completed"), scaled(10000));
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        ui.window->resize(1400, 800);
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("downloadRow_") + kMovieId) != nullptr
                    && ui.item(QStringLiteral("downloadRow_") + kEpisodeId) != nullptr);
        shot(QStringLiteral("downloads"));
        QVERIFY(ui.opensWindowOfWidth(900));
        shot(QStringLiteral("downloads-narrow"));
        ui.server.holdDownload = false;
        ui.server.releaseDownloads();
        // The queue, a dialog over the page in front
        QVERIFY(ui.opensWindowOfWidth(1400));
        ui.fillQueue();
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.queue()->count(), 5, scaled(10000));
        QVERIFY(ui.openQueueDialog());
        shot(QStringLiteral("queue"));
        // The Audio settings with the volume limit raised, then the sign-in page of a saved account, its name fixed
        QTest::keyClick(ui.window, Qt::Key_Escape);
        ui.settings.setValue(QStringLiteral("audio"), QStringLiteral("volume_boost"), true);
        QQuickItem *settingsPage = openSettings(ui);
        QVERIFY(settingsPage);
        ui.clickCenter(ui.item(QStringLiteral("settingsCategory_audio")));
        QTRY_COMPARE(settingsPage->property("activeSection").toString(), QStringLiteral("audio"));
        QTRY_VERIFY(ui.item(QStringLiteral("volumeBoostWarning"))->isVisible());
        shot(QStringLiteral("settings-audio-boost"));
        const QString userId = ui.controller.currentUserId();
        ui.controller.setUserAskPassword(userId, true);
        ui.controller.switchUser();
        QVERIFY(ui.reach(ConnectionController::ChoosingUser, QStringLiteral("userPickerPage")));
        ui.controller.chooseUser(userId);
        QVERIFY(ui.reach(ConnectionController::NeedsLogin, QStringLiteral("loginPage")));
        shot(QStringLiteral("sign-in-fixed-name"));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiScreenshots>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_screenshots.moc"
