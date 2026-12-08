// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the full player: the OSD, the pointer, full screen, keys, menus, the timeline, volume and playback info
#include "UiHarness.h"

class TestUiPlayer : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // The buttons the page shows over the video are Tab-only: the context menu, which Menu and a pad's West button open, lists them while they show
    void playerContextMenuListsTheButtonsOverTheVideo()
    {
        PlayerStub stub;
        stub.skipLabel = QStringLiteral("Skip Intro");
        stub.clipSaving = true;
        stub.errorText = QStringLiteral("The video could not be opened");
        stub.canRetry = true;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QVERIFY(menu);
        Kinefin::RemoteInputServer input(QString(), QStringLiteral("test"));
        input.setWindow(ui.window);
        QVERIFY(input.dispatchKeycode(QStringLiteral("menu")));
        QTRY_VERIFY(menu->property("opened").toBool());
        const auto entry = [menu](const char *name) {
            return menu->findChild<QQuickItem *>(QString::fromLatin1(name));
        };
        for (const char *name : {"playerContextSkipItem", "playerContextRetryItem",
                                 "playerContextCloseItem", "playerContextCancelClipItem"}) {
            QVERIFY2(entry(name), name);
            QVERIFY2(entry(name)->isVisible(), name);
        }
        // Not in a SyncPlay group: no entry for it
        QVERIFY(entry("playerContextSyncPlayItem"));
        QVERIFY(!entry("playerContextSyncPlayItem")->isVisible());
        QCOMPARE(entry("playerContextSkipItem")->property("text").toString(),
                 QStringLiteral("Skip Intro"));
        QCOMPARE(entry("playerContextRetryItem")->property("text").toString(),
                 QStringLiteral("Try Again"));
        QCOMPARE(entry("playerContextCloseItem")->property("text").toString(),
                 QStringLiteral("Close Player"));
        QCOMPARE(entry("playerContextCancelClipItem")->property("text").toString(),
                 QStringLiteral("Cancel Saving the Clip"));
        stub.clipSavingGif = true;
        Q_EMIT stub.changed();
        QTRY_COMPARE(entry("playerContextCancelClipItem")->property("text").toString(),
                     QStringLiteral("Cancel Saving the GIF"));
        // Each does what its button does
        for (const auto &[name, call] : {std::pair{"playerContextSkipItem", "skipSegment"},
                                         std::pair{"playerContextRetryItem", "retryPlayback"},
                                         std::pair{"playerContextCancelClipItem", "cancelClip"}}) {
            QVERIFY(QMetaObject::invokeMethod(menu, "open"));
            QTRY_VERIFY(menu->property("opened").toBool());
            QVERIFY(QMetaObject::invokeMethod(entry(name), "click"));
            QTRY_VERIFY2(stub.calls.contains(QString::fromLatin1(call)), call);
            QTRY_VERIFY(!menu->property("visible").toBool());
        }
        // Nothing to show, no entry
        stub.skipLabel.clear();
        stub.errorText.clear();
        stub.clipSaving = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!entry("playerContextSkipItem")->isVisible());
        QTRY_VERIFY(!entry("playerContextRetryItem")->isVisible());
        QTRY_VERIFY(!entry("playerContextCloseItem")->isVisible());
        QTRY_VERIFY(!entry("playerContextCancelClipItem")->isVisible());
    }

    void playerVideoFillsTheWindowUnderFloatingBars()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        // No toolbar strip and no shell header: the video takes the whole window, the bars lie on it at the top and the bottom
        QQuickItem *video = ui.item(QStringLiteral("videoRenderer"));
        QVERIFY(video);
        const QRectF window(QPointF(0, 0), QSizeF(ui.window->size()));
        QTRY_COMPARE(video->mapRectToScene(video->boundingRect()), window);
        QQuickItem *topBar = ui.item(QStringLiteral("playerTopBar"));
        QQuickItem *bottomBar = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(topBar && topBar->isVisible());
        QVERIFY(bottomBar && bottomBar->isVisible());
        QCOMPARE(topBar->mapRectToScene(topBar->boundingRect()).top(), 0.0);
        // The bottom bar is a panel that floats, with the video showing in its margin
        QTRY_VERIFY(bottomBar->mapRectToScene(bottomBar->boundingRect()).bottom()
                    < window.bottom());
        // The title once, in the top bar, with the numbered episode under it, both plain text
        QQuickItem *title = Ui::itemIn(topBar, QStringLiteral("playerTitle"));
        QQuickItem *subtitle = Ui::itemIn(topBar, QStringLiteral("playerSubtitle"));
        QVERIFY(title && subtitle);
        QCOMPARE(title->property("text").toString(), stub.title);
        QCOMPARE(subtitle->property("text").toString(), stub.subtitle);
        QVERIFY(showsPlainText(title) && showsPlainText(subtitle));
        int titles = 0;
        for (const QQuickItem *item : allItems(page))
            titles += item->isVisible() && item->property("text").toString() == stub.title;
        QCOMPARE(titles, 1);
    }

    // The full player keeps its keys for playback: "/" opens no search there
    void slashOpensNoSearchFromTheFullPlayer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
        QTest::qWait(300);
        QVERIFY(!ui.searchPopupOpen());
        QCOMPARE(ui.currentDetails(), page);
    }

    // Without the HDR path nothing of the player is see-through: the window, the page and the black behind the video are opaque, the video item draws, and a grab of the window has no clear pixel in the video area
    void playerOpaqueWithoutHdr()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        HdrPlayer player;
        QVERIFY(openHdrPlayer(ui, stub, player));
        QVERIFY(!player.hdr->active());
        // The background of the page and the black behind the picture, at least
        QVERIFY(player.backdrops.size() >= 2);
        QVERIFY(player.backdrops.contains(backgroundOf(player.page)));
        QTRY_VERIFY2(playerHoleProblem(ui, player, false).isEmpty(),
                     qPrintable(playerHoleProblem(ui, player, false)));
        const QImage shot = ui.window->grabWindow();
        QVERIFY(!shot.isNull());
        for (const QPointF &point : videoAreaPoints(player))
            QCOMPARE(grabbedAlphaAt(shot, ui, point), 255);
    }

    // While the HDR video is drawn below the window the video area is a hole: the window, the page and the black behind the video turn clear and the video item draws nothing, while the bars stay solid; when the path leaves, everything is opaque again. `active` is set by the test hook, as the first HDR frame would, since offscreen there is no HDR surface
    void playerHoleWhenHdrActive()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        HdrPlayer player;
        QVERIFY(openHdrPlayer(ui, stub, player));
        QVERIFY(player.backdrops.size() >= 2);
        QVERIFY(player.backdrops.contains(backgroundOf(player.page)));
        QVERIFY2(playerHoleProblem(ui, player, false).isEmpty(),
                 qPrintable(playerHoleProblem(ui, player, false)));

        player.hdr->setActiveForTesting(true);
        QTRY_VERIFY2(playerHoleProblem(ui, player, true).isEmpty(),
                     qPrintable(playerHoleProblem(ui, player, true)));
        // A grab that has no alpha channel cannot tell: the properties above stand for the hole then
        QImage shot = ui.window->grabWindow();
        QVERIFY(!shot.isNull());
        if (shot.hasAlphaChannel()) {
            for (const QPointF &point : videoAreaPoints(player))
                QCOMPARE(grabbedAlphaAt(shot, ui, point), 0);
            // The bottom bar is solid in the hole
            QVERIFY(grabbedAlphaAt(shot, ui, sceneRect(player.bottomBar).center()) > 200);
        }

        player.hdr->setActiveForTesting(false);
        QTRY_VERIFY2(playerHoleProblem(ui, player, false).isEmpty(),
                     qPrintable(playerHoleProblem(ui, player, false)));
        shot = ui.window->grabWindow();
        QVERIFY(!shot.isNull());
        for (const QPointF &point : videoAreaPoints(player))
            QCOMPARE(grabbedAlphaAt(shot, ui, point), 255);
    }

    // The HDR path is for the full player alone: a cast, a device the cast is being set up on and the mini player each take it away, and it comes back with the full player on this computer
    void hdrPathOnlyForTheFullPlayerWithoutACast()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        Kinefin::HdrOutput *hdr = hdrOutputOf(ui);
        QVERIFY(hdr);
        QTRY_VERIFY(hdr->mainView());
        stub.casting = true;
        stub.castTargetName = QStringLiteral("Living room");
        Q_EMIT stub.changed();
        QTRY_VERIFY(!hdr->mainView());
        stub.casting = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(hdr->mainView());
        // The device is chosen and opening the stream, before it plays
        stub.castTargetId = QStringLiteral("uuid:tv");
        Q_EMIT stub.changed();
        QTRY_VERIFY(!hdr->mainView());
        stub.castTargetId.clear();
        Q_EMIT stub.changed();
        QTRY_VERIFY(hdr->mainView());

        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        auto *entry = menu->findChild<QQuickItem *>(QStringLiteral("playerMoreMiniItem"));
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(shownMiniPlayer(ui));
        QCOMPARE(ui.window->property("playbackMode").toString(), QStringLiteral("mini"));
        QTRY_VERIFY(!hdr->mainView());
    }

    // The top line floats over the picture: Back is a square box, the title is plain text beside it with no panel and the actions are buttons that stand alone; the timeline and the controls are on one solid rounded panel at the bottom; no gradient anywhere
    void playerOsdIsFloatingSolidPanelsWithoutAGradient()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QQuickItem *topBar = ui.item(QStringLiteral("playerTopBar"));
        QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QQuickItem *title = ui.item(QStringLiteral("playerTitle"));
        QQuickItem *subtitle = ui.item(QStringLiteral("playerSubtitle"));
        QQuickItem *cast = ui.item(QStringLiteral("playerCastButton"));
        QQuickItem *pip = ui.item(QStringLiteral("playerPictureInPictureButton"));
        QQuickItem *bottom = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(osd && topBar && back && title && subtitle && cast && pip && bottom);
        QTRY_VERIFY(sceneRect(back).width() > 0 && sceneRect(cast).width() > 0
                    && sceneRect(pip).width() > 0 && bottom->width() > 0);
        const QRectF window(QPointF(0, 0), QSizeF(ui.window->size()));
        // The bar of the top line draws nothing
        QVERIFY(!topBar->inherits("QQuickRectangle"));
        for (const QQuickItem *item : {back, title, subtitle, cast, pip})
            QVERIFY2(topBar->isAncestorOf(item), qPrintable(item->objectName()));
        // Back is a square box of two grid units, standing off the corner of the window, and it is the button itself that is drawn as the box
        const qreal side = 2 * gridUnitOf(ui);
        QCOMPARE(topBar->property("boxSize").toReal(), side);
        const QRectF backRect = sceneRect(back);
        QVERIFY(qAbs(backRect.width() - side) <= 0.5 && qAbs(backRect.height() - side) <= 0.5);
        QVERIFY(backRect.left() > 0 && backRect.top() > 0);
        QQuickItem *box = backgroundOf(back);
        QVERIFY(box && back->isAncestorOf(box));
        QVERIFY2(osdBoxProblem(box).isEmpty(), qPrintable(osdBoxProblem(box)));
        QVERIFY(qAbs(sceneRect(box).width() - backRect.width()) <= 0.5
                && qAbs(sceneRect(box).height() - backRect.height()) <= 0.5);
        // The title is text on the picture: nothing of its own behind it, between it and the bar
        for (const QQuickItem *text : {title, subtitle}) {
            const QByteArray name = text->objectName().toUtf8();
            QVERIFY2(!backgroundOf(text), name.constData());
            for (const QQuickItem *parent = text->parentItem(); parent && parent != topBar;
                 parent = parent->parentItem())
                QVERIFY2(!parent->inherits("QQuickRectangle"), name.constData());
            for (const QQuickItem *child : text->childItems())
                QVERIFY2(!child->inherits("QQuickRectangle"), name.constData());
        }
        // The actions stand alone, in no panel, as high as the box of Back
        for (const QQuickItem *action : {cast, pip}) {
            const QByteArray name = action->objectName().toUtf8();
            for (const QQuickItem *parent = action->parentItem(); parent && parent != osd;
                 parent = parent->parentItem())
                QVERIFY2(!parent->inherits("QQuickRectangle"), name.constData());
            QVERIFY2(qAbs(sceneRect(action).height() - backRect.height()) <= 0.5, name.constData());
            QVERIFY2(sceneRect(action).right() < window.right(), name.constData());
        }
        // The bottom panel is solid and rounded, standing off the edges of the window so the video shows around it
        const QRectF base = sceneRect(bottom);
        QVERIFY(base.left() > 0 && base.right() < window.right()
                && base.bottom() < window.bottom());
        QVERIFY2(bottom->inherits("QQuickRectangle"), "playerBottomBar");
        QVERIFY2(bottom->property("radius").toReal() > 0, "playerBottomBar");
        QVERIFY2(qAbs(bottom->property("color").value<QColor>().alphaF() - 0.9) < 0.02,
                 "playerBottomBar");
        // The timeline and the control row are on the bottom panel
        for (const QString &row :
             {QStringLiteral("playerTimelineRow"), QStringLiteral("playerControlRow")}) {
            const QQuickItem *item = Ui::itemIn(bottom, row);
            QVERIFY2(item, qPrintable(row));
            QVERIFY2(base.adjusted(-0.5, -0.5, 0.5, 0.5).contains(sceneRect(item)),
                     qPrintable(row));
        }
        // No gradient in the bars: none among the objects of an item that is no control (a control draws itself with the style)
        const auto insideControl = [osd](const QQuickItem *item) {
            for (; item && item != osd; item = item->parentItem()) {
                if (item->inherits("QQuickControl"))
                    return true;
            }
            return false;
        };
        for (const QQuickItem *item : allItems(osd)) {
            if (insideControl(item))
                continue;
            for (const QObject *object : item->findChildren<QObject *>(Qt::FindDirectChildrenOnly))
                QVERIFY2(!object->inherits("QQuickGradient"), qPrintable(item->objectName()));
        }
    }

    // The title gives way, the line never gets crowded: elided between Back and the actions at the narrowest window, whole again when there is room
    void playerTitleGivesWayToTheTopLineAtTheNarrowestWindow()
    {
        PlayerStub stub;
        stub.title = QStringLiteral("The Long Way Down to Abyss Station and Home");
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        const QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QQuickItem *title = ui.item(QStringLiteral("playerTitle"));
        const QQuickItem *cast = ui.item(QStringLiteral("playerCastButton"));
        const QQuickItem *pip = ui.item(QStringLiteral("playerPictureInPictureButton"));
        QVERIFY(back && title && cast && pip);
        QTRY_VERIFY(title->width() > 0);
        QTRY_VERIFY(!title->property("truncated").toBool());
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        // In the order of the line, Back, the title, Cast and Picture-in-Picture: each clear of the next and all inside the window
        const auto apart = [&] {
            const QList<QRectF> line{sceneRect(back), sceneRect(title), sceneRect(cast),
                                     sceneRect(pip)};
            for (const QRectF &rect : line) {
                if (rect.width() <= 0 || rect.left() < 0 || rect.right() > ui.window->width())
                    return false;
            }
            for (qsizetype i = 1; i < line.size(); ++i) {
                if (line.at(i - 1).right() >= line.at(i).left())
                    return false;
            }
            return true;
        };
        QTRY_VERIFY(apart());
        QTRY_VERIFY(title->property("truncated").toBool());
        // The buttons keep their height while the title gives way
        QVERIFY(qAbs(sceneRect(cast).height() - sceneRect(back).height()) <= 0.5);
        QVERIFY(qAbs(sceneRect(pip).height() - sceneRect(back).height()) <= 0.5);
        QVERIFY(ui.opensWindowOfWidth(1000));
        QTRY_VERIFY(!title->property("truncated").toBool());
        QTRY_VERIFY(apart());
    }

    void playerTopLineHasBackTheTitleAndTheActionsOnOneLine_data()
    {
        QTest::addColumn<bool>("withSubtitle");
        QTest::newRow("title and subtitle") << true;
        QTest::newRow("title only") << false;
    }

    // Back, the title and the actions share one line: their centres are at the same height, the title block centred on it with a subtitle or without, and the actions are as high as the box of Back
    void playerTopLineHasBackTheTitleAndTheActionsOnOneLine()
    {
        QFETCH(bool, withSubtitle);
        PlayerStub stub;
        stub.title = QStringLiteral("Snowpiercer");
        if (!withSubtitle)
            stub.subtitle.clear();
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        const QQuickItem *topBar = ui.item(QStringLiteral("playerTopBar"));
        const QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QQuickItem *title = ui.item(QStringLiteral("playerTitle"));
        QQuickItem *subtitle = ui.item(QStringLiteral("playerSubtitle"));
        const QQuickItem *cast = ui.item(QStringLiteral("playerCastButton"));
        const QQuickItem *pip = ui.item(QStringLiteral("playerPictureInPictureButton"));
        QVERIFY(topBar && back && title && subtitle && cast && pip);
        QTRY_VERIFY(sceneRect(back).width() > 0 && title->width() > 0
                    && sceneRect(pip).width() > 0);
        QTRY_VERIFY(!title->property("truncated").toBool());
        QCOMPARE(!subtitle->property("text").toString().isEmpty(), withSubtitle);
        // The title block is the title with the subtitle under it, when there is one
        QRectF block = sceneRect(title);
        if (withSubtitle)
            block = block.united(sceneRect(subtitle));
        const QRectF backRect = sceneRect(back);
        const QRectF castRect = sceneRect(cast);
        const QRectF pipRect = sceneRect(pip);
        // Side by side in the order of the line, and the box of Back is square
        QVERIFY(backRect.right() <= block.left() && block.right() <= castRect.left()
                && castRect.right() <= pipRect.left());
        QVERIFY(qAbs(backRect.width() - backRect.height()) <= 0.5);
        // The centres of all four, and of the bar they stand in, are one height
        const QList<QRectF> line{backRect, block, castRect, pipRect, sceneRect(topBar)};
        for (const QRectF &rect : line) {
            QVERIFY2(qAbs(rect.center().y() - backRect.center().y()) <= 1.5,
                     qPrintable(QStringLiteral("centre %1 against %2")
                                    .arg(rect.center().y())
                                    .arg(backRect.center().y())));
        }
        QVERIFY(qAbs(castRect.height() - backRect.height()) <= 0.5);
        QVERIFY(qAbs(pipRect.height() - backRect.height()) <= 0.5);
    }

    // The pointer on the top line, on Back, the title or an action, keeps the bars as one on the bottom panel does; over the picture, also just under the line, it does not
    void playerBarsStayUnderThePointerOnTheTopLineButNotOnThePicture()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        const QQuickItem *topBar = ui.item(QStringLiteral("playerTopBar"));
        QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QQuickItem *title = ui.item(QStringLiteral("playerTitle"));
        QQuickItem *cast = ui.item(QStringLiteral("playerCastButton"));
        QVERIFY(timer && osd && topBar && back && title && cast);
        timer->setProperty("interval", 300);
        QTRY_VERIFY(sceneRect(back).width() > 0 && title->width() > 0
                    && sceneRect(cast).width() > 0);
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        // Under the line, further than the margin the page counts around it
        const QPoint underTheLine(int(sceneRect(title).center().x()),
                                  int(sceneRect(topBar).bottom() + gridUnitOf(ui)));
        int nudge = 0;
        const auto wake = [&] {
            QTest::mouseMove(ui.window, onVideo + QPoint(++nudge % 2 ? 3 : -3, 0));
        };
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        for (const QQuickItem *part : {back, title, cast}) {
            wake();
            QTRY_VERIFY(osd->isVisible());
            QTest::mouseMove(ui.window, sceneRect(part).center().toPoint());
            QTest::qWait(900);
            QVERIFY2(osd->isVisible(), qPrintable(part->objectName()));
        }
        for (const QPoint &onThePicture : {underTheLine, onVideo}) {
            wake();
            QTRY_VERIFY(osd->isVisible());
            QTest::mouseMove(ui.window, onThePicture);
            QTRY_VERIFY(!osd->isVisible());
        }
    }

    void playerBackLeavesItsFullScreenFirst_data()
    {
        QTest::addColumn<QString>("way");
        QTest::newRow("escape") << QStringLiteral("escape");
        QTest::newRow("alt-left") << QStringLiteral("alt-left");
        QTest::newRow("mouse back") << QStringLiteral("mouse back");
    }

    void playerBackLeavesItsFullScreenFirst()
    {
        QFETCH(QString, way);
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        const auto back = [&] {
            if (way == QLatin1String("escape"))
                QTest::keyClick(ui.window, Qt::Key_Escape);
            else if (way == QLatin1String("alt-left"))
                QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
            else
                QTest::mouseClick(ui.window, Qt::BackButton, Qt::NoModifier,
                                  QPoint(ui.window->width() / 2, ui.window->height() / 2));
        };
        back();
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QTest::qWait(100);
        QCOMPARE(ui.currentDetails(), page);
        back();
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
    }

    void playerBackButtonLeavesAndGivesTheWindowBack()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QVERIFY(back && back->isVisible());
        // AbstractButton.IconOnly
        QCOMPARE(back->property("display").toInt(), 0);
        QCOMPARE(back->property("text").toString(), QStringLiteral("Back"));
        QTest::mouseClick(
            ui.window, Qt::LeftButton, Qt::NoModifier,
            back->mapToScene(QPointF(back->width() / 2, back->height() / 2)).toPoint());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        // Back never stops: the playback goes on in the mini player
        QVERIFY(!stub.calls.contains(QStringLiteral("stop")));
        QTRY_VERIFY(shownMiniPlayer(ui));
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
    }

    void playerLeavesAFullScreenItDidNotEnterAlone()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Full screen from the setting, the command line or the window manager: Esc leaves the player and the window stays full screen
        ui.window->setVisibility(QWindow::FullScreen);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.window->visibility(), QWindow::FullScreen);
        // F in the player leaves it for a window, and leaving the player gives the full screen back
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
    }

    // Full Screen When Playing: the full player opens in full screen and every way out gives the window back as it was
    void playerOpensFullScreenWhenTheSettingIsOn()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreenOnPlayback"),
                                     true));
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        // Back goes to the mini player and the window is a window again
        QQuickItem *back = ui.item(QStringLiteral("playerBackButton"));
        QVERIFY(back && back->isVisible());
        QTest::mouseClick(
            ui.window, Qt::LeftButton, Qt::NoModifier,
            back->mapToScene(QPointF(back->width() / 2, back->height() / 2)).toPoint());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_VERIFY(shownMiniPlayer(ui));
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        // Expanding the mini player enters full screen again
        QVERIFY(QMetaObject::invokeMethod(ui.window, "expandPlayer"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playerPage"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QVERIFY(!stub.calls.contains(QStringLiteral("stop")));
    }

    void playerStaysWindowedWhenTheSettingIsOff()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QTest::qWait(200);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        // Switching it on while the player is open acts at the next full player, not live
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreenOnPlayback"),
                                     true));
        QTest::qWait(200);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.window->property("playbackMode").toString(), QStringLiteral("mini"));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "expandPlayer"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
    }

    void fKeyLeavesTheFullScreenOfPlaybackUntilThePlayerCloses()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreenOnPlayback"),
                                     true));
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        // The page stays windowed: only a new push of the player page enters full screen again
        QTest::qWait(200);
        QCOMPARE(ui.currentDetails(), page);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
    }

    void aWindowAlreadyFullScreenStaysSoWhenThePlayerLeaves()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        // Full screen through the Full Screen setting, as a user would have it
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreen"), true));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreenOnPlayback"),
                                     true));
        QVERIFY(openPlayer(ui, stub));
        QCOMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);
        QCOMPARE(ui.window->visibility(), QWindow::FullScreen);
    }

    void aCastKeepsTheWindowAsItIsWhenThePlayerOpens_data()
    {
        QTest::addColumn<QString>("state");
        // The target is set before the page opens, while the stream is negotiated
        QTest::newRow("cast target chosen") << QStringLiteral("castTargetId");
        QTest::newRow("casting") << QStringLiteral("casting");
        QTest::newRow("failed cast") << QStringLiteral("canContinueHere");
    }

    void aCastKeepsTheWindowAsItIsWhenThePlayerOpens()
    {
        QFETCH(QString, state);
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreenOnPlayback"),
                                     true));
        if (state == QLatin1String("castTargetId"))
            stub.castTargetId = QStringLiteral("uuid:tv");
        else if (state == QLatin1String("casting"))
            stub.casting = true;
        else
            stub.canContinueHere = true;
        QVERIFY(openPlayer(ui, stub));
        QTest::qWait(200);
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
    }

    void playerFullScreenGivesBackAMaximizedWindow()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->showMaximized();
        QTRY_COMPARE(ui.window->visibility(), QWindow::Maximized);
        QVERIFY(openPlayer(ui, stub));
        // The full screen lies over the maximized state and comes off it: KWin gives back a maximized window only so, where one set to Maximized from FullScreen comes back at its normal size
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QCOMPARE(ui.window->windowStates(), Qt::WindowMaximized | Qt::WindowFullScreen);
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Maximized);
        QCOMPARE(ui.window->windowStates(), Qt::WindowStates(Qt::WindowMaximized));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Maximized);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QCOMPARE(ui.window->visibility(), QWindow::Maximized);
    }

    // The Full Screen setting lies over a maximized window and comes off it the same way
    void theFullScreenSettingGivesBackAMaximizedWindow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->showMaximized();
        QTRY_COMPARE(ui.window->visibility(), QWindow::Maximized);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreen"), true));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QCOMPARE(ui.window->windowStates(), Qt::WindowMaximized | Qt::WindowFullScreen);
        QVERIFY(ui.settings.setValue(QStringLiteral("main"), QStringLiteral("fullscreen"), false));
        QTRY_COMPARE(ui.window->visibility(), QWindow::Maximized);
        QCOMPARE(ui.window->windowStates(), Qt::WindowStates(Qt::WindowMaximized));
    }

    // A window of its own size goes full screen and comes back at that size
    void playerFullScreenGivesBackTheWindowSize()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->resize(800, 600);
        QTRY_COMPARE(ui.window->size(), QSize(800, 600));
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QCOMPARE(ui.window->windowStates(), Qt::WindowStates(Qt::WindowFullScreen));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QTRY_COMPARE(ui.window->size(), QSize(800, 600));
    }

    void closingInThePlayersFullScreenKeepsTheWindowSize()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        ui.window->resize(700, 500);
        QTRY_COMPARE(ui.window->size(), QSize(700, 500));
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_F);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QGuiApplication::setQuitOnLastWindowClosed(false);
        const auto quitAgain =
            qScopeGuard([] { QGuiApplication::setQuitOnLastWindowClosed(true); });
        ui.window->close();
        QTRY_VERIFY(!ui.window->isVisible());
        QCOMPARE(ui.settings.windowGeometry().size(), QSize(700, 500));
    }

    void playerKeysWorkAfterAClickAndWithTheBarsHidden()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(osd && osd->isVisible());
        // The bars stay up while paused: the click below must not pause the stub
        stub.pauseChangesNothing = true;
        // A click on a control of the bars leaves the keyboard with the page
        QQuickItem *pause = ui.item(QStringLiteral("playerPauseButton"));
        QVERIFY(pause);
        QTest::mouseClick(
            ui.window, Qt::LeftButton, Qt::NoModifier,
            pause->mapToScene(QPointF(pause->width() / 2, pause->height() / 2)).toPoint());
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        QCOMPARE(ui.window->activeFocusItem(), page);
        // A pointer at rest on the video, off the bars, lets them go (sooner than the three seconds of the app; the change restarts the timer)
        restPointerOnVideo(ui);
        timer->setProperty("interval", 1000);
        QTRY_VERIFY(!osd->isVisible());
        QTest::qWait(500);
        QVERIFY(!osd->isVisible());
        stub.calls.clear();
        for (const Qt::Key key : {Qt::Key_Space, Qt::Key_M, Qt::Key_Left, Qt::Key_Right, Qt::Key_Up,
                                  Qt::Key_Down, Qt::Key_Minus, Qt::Key_Plus})
            QTest::keyClick(ui.window, key);
        // The stub starts at full volume: minus takes five off, plus puts them back
        QCOMPARE(stub.calls,
                 QStringList({QStringLiteral("togglePause"), QStringLiteral("toggleMute"),
                              QStringLiteral("seekRelative -10"), QStringLiteral("seekRelative 10"),
                              QStringLiteral("seekRelative 60"), QStringLiteral("seekRelative -60"),
                              QStringLiteral("setVolume 95"), QStringLiteral("setVolume 100")}));
        // A key shows the bars again (Space does not: it pauses, and the pause shows them), and so does a move of the pointer once they are gone
        QTRY_VERIFY(osd->isVisible());
        QTRY_VERIFY(!osd->isVisible());
        QTest::mouseMove(ui.window, QPoint(ui.window->width() / 3, ui.window->height() / 3));
        QTRY_VERIFY(osd->isVisible());
        // A combination belongs to the window: Ctrl+M does not mute
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_M, Qt::ControlModifier);
        QTest::qWait(100);
        QVERIFY(stub.calls.isEmpty());
        // Tab with the bars gone shows them and goes into them; once they hide again the page takes the keys back
        QTRY_VERIFY(!osd->isVisible());
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(osd->isVisible());
        QQuickItem *focused = ui.window->activeFocusItem();
        QVERIFY(focused && osd->isAncestorOf(focused));
        QTRY_VERIFY(!osd->isVisible());
        QCOMPARE(ui.window->activeFocusItem(), page);
        // A key shows the bars again with the keys still on the page: M mutes and Space pauses, neither presses the control Tab had reached
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_M);
        QTRY_VERIFY(osd->isVisible());
        QCOMPARE(ui.window->activeFocusItem(), page);
        QTest::keyClick(ui.window, Qt::Key_Space);
        QCOMPARE(stub.calls,
                 QStringList({QStringLiteral("toggleMute"), QStringLiteral("togglePause")}));
    }

    void thePlayerPageReachesOverTheRailOnlyWhileItIsInFront()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *opened = openPlayer(ui, stub);
        QVERIFY(opened);
        const QPointer<QQuickItem> page = opened;
        // In front it spans the window, under the rail that fades away
        const qreal rail = ui.window->property("sidebarWidth").toReal();
        QVERIFY(rail > 0);
        QCOMPARE(page->property("leftPadding").toReal(), -rail);
        // Leaving for the mini player, it stops reaching out at once: the reach would show as a strip of black at the window's edge while the page slides away
        QVERIFY(chooseShowMiniPlayer(ui));
        QVERIFY(page.isNull() || page->property("leftPadding").toReal() == 0.0);
    }

    void dialogsOfTheHeaderOpenUsableOverThePlayer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        // The header and the rail are disabled under the player; the dialogs the header holds open from the player all the same
        QVERIFY(!ui.shellHeader()->isEnabled());
        QVERIFY(!ui.sidebar()->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openSyncPlay"));
        QObject *dialog = ui.popup(QStringLiteral("syncPlayDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(dialog->property("enabled").toBool());
        auto *content = dialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        QVERIFY(content->isEnabled());
    }

    // The stream kept starving: the notification names the bit rate it plays at now, in every mode; a refusal says playback goes on
    void aLoweredQualityIsAnnounced()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        Q_EMIT stub.qualityLowered(10'000'000);
        QTRY_VERIFY(ui.showsText(
            QStringLiteral("Slow connection: playing at a lower quality (10 Mbps)"), false));
        QVERIFY(chooseShowMiniPlayer(ui));
        QTRY_VERIFY(shownMiniPlayer(ui));
        Q_EMIT stub.qualityLowered(1'500'000);
        QTRY_VERIFY(ui.showsText(
            QStringLiteral("Slow connection: playing at a lower quality (1.5 Mbps)"), false));
        Q_EMIT stub.qualityUnavailable();
        QTRY_VERIFY(ui.showsText(
            QStringLiteral("No lower quality available. Playback continues at the current quality"),
            false));
    }

    // A movie in parts says which one plays in place of the second line, and a part that could not be listed is announced
    void playerSubtitleLineNamesThePartOfAMovie()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *subtitle = ui.item(QStringLiteral("playerSubtitle"));
        QVERIFY(subtitle);
        QCOMPARE(subtitle->property("text").toString(), stub.subtitle);
        stub.partNumber = 2;
        stub.partCount = 2;
        Q_EMIT stub.changed();
        QTRY_COMPARE(subtitle->property("text").toString(), QStringLiteral("Part 2 of 2"));
        Q_EMIT stub.nextPartFailed();
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("The next part of this movie could not be loaded"), false));
    }

    // While an intro plays the second line says so, with its place when there are several
    void playerSubtitleLineNamesTheIntro()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *subtitle = ui.item(QStringLiteral("playerSubtitle"));
        QVERIFY(subtitle);
        stub.introNumber = 1;
        stub.introCount = 1;
        Q_EMIT stub.changed();
        QTRY_COMPARE(subtitle->property("text").toString(), QStringLiteral("Intro"));
        stub.introNumber = 2;
        stub.introCount = 3;
        Q_EMIT stub.changed();
        QTRY_COMPARE(subtitle->property("text").toString(), QStringLiteral("Intro 2 of 3"));
        // The feature after them shows its own line again
        stub.introNumber = 0;
        Q_EMIT stub.changed();
        QTRY_COMPARE(subtitle->property("text").toString(), stub.subtitle);
    }

    // A lowered stream that did not open offers Try Again beside Close Player; another error offers Close Player alone
    void theErrorOverlayOffersTryAgainForAFailedFallback()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        stub.active = false;
        stub.errorText = QStringLiteral(
            "The lower quality stream could not be opened. Try again at the previous quality.");
        stub.canRetry = true;
        Q_EMIT stub.changed();
        QQuickItem *retry = Ui::itemIn(page, QStringLiteral("playerRetryButton"));
        QQuickItem *close = Ui::itemIn(page, QStringLiteral("playerCloseAfterErrorButton"));
        QVERIFY(retry && close);
        QTRY_VERIFY(retry->isVisible() && close->isVisible() && retry->width() > 0);
        QCOMPARE(retry->property("text").toString(), QStringLiteral("Try Again"));
        stub.calls.clear();
        // The row lays the two buttons out a frame after they show
        QTRY_VERIFY(!sceneRect(retry).intersects(sceneRect(close)));
        ui.clickCenter(retry);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("retryPlayback")));
        QVERIFY(!stub.calls.contains(QStringLiteral("stop")));
        stub.canRetry = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!retry->isVisible());
        QVERIFY(close->isVisible());
    }

    // Cast and Picture-in-Picture sit in the top bar with their labels (icon only when narrow), Full Screen stays below; the mini player is the first entry of More Actions
    void playerModeButtonsFitTheNarrowRow()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QVERIFY(ui.item(QStringLiteral("playerMiniButton")) == nullptr);
        const QQuickItem *fullScreen = ui.item(QStringLiteral("playerFullScreenButton"));
        QQuickItem *pictureInPicture = ui.item(QStringLiteral("playerPictureInPictureButton"));
        QVERIFY(fullScreen && pictureInPicture);
        QCOMPARE(pictureInPicture->property("text").toString(),
                 QStringLiteral("Picture-in-Picture"));
        QQuickItem *cast = ui.item(QStringLiteral("playerCastButton"));
        QQuickItem *topBar = ui.item(QStringLiteral("playerTopBar"));
        QVERIFY(cast && topBar);
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        QQuickItem *first = nullptr;
        QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, first), Q_ARG(int, 0));
        QVERIFY(first);
        QCOMPARE(first->objectName(), QStringLiteral("playerMoreMiniItem"));
        QCOMPARE(first->property("text").toString(), QStringLiteral("Show Mini Player"));
        QQuickItem *page = ui.currentDetails();
        for (const int width : {1000, 440}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            // The page lays its row out for the new width a turn after the resize: the checks wait for that layout
            QTRY_COMPARE(page->property("narrow").toBool(),
                         width < ui.window->property("wideLimit").toInt());
            // In the top bar, Cast before Picture-in-Picture, with their labels when wide (TextBesideIcon) and icon only when narrow, inside the window
            QTRY_VERIFY(pictureInPicture->isVisible() && pictureInPicture->width() > 0);
            const int display = width < ui.window->property("wideLimit").toInt() ? 0 : 2;
            QTRY_COMPARE(pictureInPicture->property("display").toInt(), display);
            QCOMPARE(cast->property("display").toInt(), display);
            const auto fits = [&] {
                const QRectF rect = sceneRect(pictureInPicture);
                return topBar->isAncestorOf(pictureInPicture) && topBar->isAncestorOf(cast)
                       && sceneRect(cast).right() <= rect.left() + 1 && rect.left() >= 0
                       && rect.right() <= ui.window->width()
                       && rect.bottom() <= sceneRect(fullScreen).top();
            };
            QTRY_VERIFY(fits());
        }
    }

    void playerPreviousAndNextShowOnlyWithSomewhereToGo()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *previous = ui.item(QStringLiteral("playerPreviousButton"));
        QQuickItem *next = ui.item(QStringLiteral("playerNextButton"));
        QVERIFY(previous && next);
        QVERIFY(!previous->isVisible() && !next->isVisible());
        stub.hasNext = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(next->isVisible());
        QVERIFY(!previous->isVisible());
        ui.clickCenter(next);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("next")));
        stub.hasPrevious = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(previous->isVisible());
        // No Stop in the row: Back stops
        for (const QQuickItem *item : allItems(ui.item(QStringLiteral("playerControlRow"))))
            QVERIFY(item->property("text").toString() != QLatin1String("Stop"));
    }

    void playerMoreMenuHoldsShuffleRepeatAndSpeed()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        // The bars stay while a menu is open
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        timer->setProperty("interval", 300);
        QTest::qWait(800);
        QVERIFY(ui.item(QStringLiteral("playerOsd"))->isVisible());
        // Shuffle only for a queue: a series started from an episode plays in order
        QObject *shuffle = menu->findChild<QObject *>(QStringLiteral("playerShuffleItem"));
        QVERIFY(shuffle);
        QVERIFY(!shuffle->property("enabled").toBool());
        // Repeat stays on for an item played alone: it can repeat itself
        QObject *repeat = menu->findChild<QObject *>(QStringLiteral("playerRepeatMenu"));
        QVERIFY(repeat);
        const auto repeatEntry = [menu, repeat]() -> QQuickItem * {
            for (int i = 0; i < menu->property("count").toInt(); ++i) {
                QQuickItem *entry = nullptr;
                QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, entry),
                                          Q_ARG(int, i));
                if (entry && entry->property("subMenu").value<QObject *>() == repeat)
                    return entry;
            }
            return nullptr;
        };
        QVERIFY(repeatEntry());
        QVERIFY(repeatEntry()->isEnabled());
        stub.queueCount = 3;
        Q_EMIT stub.changed();
        QTRY_VERIFY(shuffle->property("enabled").toBool());
        QVERIFY(repeatEntry()->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(shuffle, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setShuffle true")));
        QObject *repeatAll = menu->findChild<QObject *>(QStringLiteral("playerRepeatAll"));
        QVERIFY(repeatAll);
        QVERIFY(QMetaObject::invokeMethod(repeatAll, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setRepeatMode 1")));
        QObject *speed = menu->findChild<QObject *>(QStringLiteral("playerSpeedMenu"));
        QVERIFY(speed);
        QTRY_COMPARE(speed->property("count").toInt(), 8);
        // The current speed is selected, 1× by default
        const auto checkedSpeed = [speed]() -> QString {
            for (int i = 0; i < speed->property("count").toInt(); ++i) {
                QQuickItem *item = nullptr;
                QMetaObject::invokeMethod(speed, "itemAt", Q_RETURN_ARG(QQuickItem *, item),
                                          Q_ARG(int, i));
                if (item && item->property("checked").toBool())
                    return item->property("text").toString();
            }
            return {};
        };
        QCOMPARE(checkedSpeed(), QStringLiteral("1×"));
        stub.rate = 2.0;
        Q_EMIT stub.changed();
        QTRY_COMPARE(checkedSpeed(), QStringLiteral("2×"));
        // A near-one round-trip from mpv is still the 1× step
        stub.rate = 1.0000001;
        Q_EMIT stub.changed();
        QTRY_COMPARE(checkedSpeed(), QStringLiteral("1×"));
        stub.rate = 1.5;
        Q_EMIT stub.changed();
        QTRY_COMPARE(checkedSpeed(), QStringLiteral("1.5×"));
        // A speed that is no step (the default speed setting takes any value) is an entry of its own, checked, between its neighbours; the extra entry goes once the speed is a step again
        stub.rate = 1.1;
        Q_EMIT stub.changed();
        QTRY_COMPARE(speed->property("count").toInt(), 9);
        QTRY_COMPARE(checkedSpeed(), QStringLiteral("1.1×"));
        stub.rate = 1.0;
        Q_EMIT stub.changed();
        QTRY_COMPARE(speed->property("count").toInt(), 8);
        QTRY_COMPARE(checkedSpeed(), QStringLiteral("1×"));
        // Closing the menu lets the bars go again, once the pointer leaves them for the video
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        restPointerOnVideo(ui);
        QTRY_VERIFY(!ui.item(QStringLiteral("playerOsd"))->isVisible());
    }

    void playerSleepMenuOffersTheEndModes()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *sleep = page->findChild<QObject *>(QStringLiteral("playerSleepMenu"));
        QVERIFY(sleep);
        const auto entry = [sleep](const QString &text) -> QQuickItem * {
            for (int i = 0; i < sleep->property("count").toInt(); ++i) {
                QQuickItem *item = nullptr;
                QMetaObject::invokeMethod(sleep, "itemAt", Q_RETURN_ARG(QQuickItem *, item),
                                          Q_ARG(int, i));
                if (item && item->property("text").toString() == text)
                    return item;
            }
            return nullptr;
        };
        QQuickItem *endOfItem = entry(QStringLiteral("End of Current Item"));
        QQuickItem *endOfQueue = entry(QStringLiteral("End of Queue"));
        QQuickItem *off = entry(QStringLiteral("Off"));
        QVERIFY(endOfItem && endOfQueue && off);
        QVERIFY(endOfItem->property("checkable").toBool());
        QVERIFY(endOfQueue->property("checkable").toBool());

        QVERIFY(QMetaObject::invokeMethod(endOfItem, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setSleepAtEndOfItem true")));
        QVERIFY(stub.sleepAtEndOfItem);
        QVERIFY(!stub.sleepAtEndOfQueue);
        QTRY_COMPARE(sleep->property("title").toString(),
                     QStringLiteral("Sleep: End of Current Item"));

        QVERIFY(QMetaObject::invokeMethod(endOfQueue, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setSleepAtEndOfQueue true")));
        QVERIFY(stub.sleepAtEndOfQueue);
        QVERIFY(!stub.sleepAtEndOfItem);
        QTRY_COMPARE(sleep->property("title").toString(), QStringLiteral("Sleep: End of Queue"));

        QVERIFY(QMetaObject::invokeMethod(off, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setSleepTimer 0")));
        QVERIFY(!stub.sleepAtEndOfQueue);
        QTRY_COMPARE(sleep->property("title").toString(), QStringLiteral("Sleep Timer"));
    }

    void playerTimelineRowHoldsTheElapsedTimeTheSliderAndTheTotalOrRemainingTime()
    {
        PlayerStub stub;
        stub.positionTicks = 21500000000;
        stub.durationTicks = 72000000000;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *row = ui.item(QStringLiteral("playerTimelineRow"));
        QQuickItem *elapsed = ui.item(QStringLiteral("playerElapsedLabel"));
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QQuickItem *time = ui.item(QStringLiteral("playerTimeButton"));
        QVERIFY(row && elapsed && timeline && time);
        // The elapsed time at the start of the row, then the slider, then the button; the control row has no time button any more
        QCOMPARE(elapsed->parentItem(), row);
        QCOMPARE(timeline->parentItem(), row);
        QCOMPARE(time->parentItem(), row);
        QTRY_VERIFY(elapsed->x() + elapsed->width() <= timeline->x());
        QVERIFY(timeline->x() + timeline->width() <= time->x());
        // The two times take the same room, so the timeline sits in the middle of the row
        QTRY_COMPARE(elapsed->width(), time->width());
        QCOMPARE(qRound(timeline->x()), qRound(row->width() - (timeline->x() + timeline->width())));
        QVERIFY(!Ui::itemIn(ui.item(QStringLiteral("playerControlRow")),
                            QStringLiteral("playerTimeButton")));
        // The left time is a label, not a control; the right one is a button
        QVERIFY(!elapsed->inherits("QQuickAbstractButton"));
        QVERIFY(time->inherits("QQuickAbstractButton"));
        // The stub writes the seconds: 2150 elapsed of 7200
        QCOMPARE(elapsed->property("text").toString(), QStringLiteral("2150"));
        QCOMPARE(time->property("text").toString(), QStringLiteral("7200"));
        // The button names what it shows, without the minus sign of the remaining time
        QCOMPARE(accessibleNameOf(time), QStringLiteral("Total time 7200"));
        // Clicking the elapsed time does nothing; the button switches to the remaining time and back, and neither frame moves while the numbers change, here to fewer digits
        QVERIFY(elapsed->width() >= elapsed->implicitWidth());
        QVERIFY(time->width() >= time->implicitWidth());
        const qreal elapsedWidth = elapsed->width();
        const qreal timeWidth = time->width();
        const qreal sliderX = timeline->x();
        ui.clickCenter(elapsed);
        QTest::qWait(100);
        QCOMPARE(time->property("text").toString(), QStringLiteral("7200"));
        ui.clickCenter(time);
        QTRY_COMPARE(time->property("text").toString(), QStringLiteral("\u22125050"));
        QCOMPARE(accessibleNameOf(time), QStringLiteral("Remaining time 5050"));
        QCOMPARE(elapsed->property("text").toString(), QStringLiteral("2150"));
        QCOMPARE(time->width(), timeWidth);
        QVERIFY(time->width() >= time->implicitWidth());
        stub.positionTicks = 50000000;
        Q_EMIT stub.changed();
        QTRY_COMPARE(elapsed->property("text").toString(), QStringLiteral("5"));
        QTRY_COMPARE(time->property("text").toString(), QStringLiteral("\u22127195"));
        // The layout pass that holds the width runs before the next frame is drawn, not at the text change
        QTRY_COMPARE(elapsed->width(), elapsedWidth);
        QCOMPARE(time->width(), timeWidth);
        QCOMPARE(timeline->x(), sliderX);
        ui.clickCenter(time);
        QTRY_COMPARE(time->property("text").toString(), QStringLiteral("7200"));
        // A narrow row keeps both: the elapsed time never turns into the remaining one
        stub.positionTicks = 21500000000;
        Q_EMIT stub.changed();
        QVERIFY(ui.opensWindowOfWidth(440));
        QTRY_COMPARE(elapsed->property("text").toString(), QStringLiteral("2150"));
        QCOMPARE(time->property("text").toString(), QStringLiteral("7200"));
        // The row is laid out again for the narrow window before the button is clicked where it now is
        QTRY_VERIFY(time->mapToScene(QPointF(time->width(), 0)).x() <= ui.window->width());
        ui.clickCenter(time);
        QTRY_COMPARE(time->property("text").toString(), QStringLiteral("\u22125050"));
        QCOMPARE(elapsed->property("text").toString(), QStringLiteral("2150"));
        // An unknown length has no total to show
        stub.durationTicks = 0;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!time->isVisible());
        QVERIFY(elapsed->isVisible());
    }

    void playerEndsAtFollowsThePositionTheRateAndTheClock()
    {
        PlayerStub stub;
        stub.positionTicks = 0;
        stub.durationTicks = 72000000000;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *ends = ui.item(QStringLiteral("playerEndsAtLabel"));
        QQuickItem *audio = ui.item(QStringLiteral("playerAudioButton"));
        QVERIFY(ends && audio);
        // The clock is fixed at 20:00:40, a Sunday evening, so the minute of the answer does not depend on when the test runs; the end time rounds to the nearest minute
        QVERIFY(page->setProperty("fixedNow", QDateTime(QDate(2026, 11, 15), QTime(20, 0, 40))));
        const auto clockTime = [](int hour, int minute) {
            return QLocale().toString(QTime(hour, minute), QLocale::ShortFormat);
        };
        // Two hours left at normal speed: 22:00:40 shows as 22:01
        QTRY_COMPARE(ends->property("text").toString(),
                     QStringLiteral("Ends at %1").arg(clockTime(22, 1)));
        QVERIFY(ends->isVisible());
        QVERIFY(showsPlainText(ends));
        // At the right of the row, before the Audio button, which keeps its place at the end
        QVERIFY(ends->x() < audio->x());
        QVERIFY(ends->parentItem() == audio->parentItem());
        // A seek to the middle and then twice the speed each move it
        stub.positionTicks = 36000000000;
        Q_EMIT stub.changed();
        QTRY_COMPARE(ends->property("text").toString(),
                     QStringLiteral("Ends at %1").arg(clockTime(21, 1)));
        stub.rate = 2;
        Q_EMIT stub.changed();
        QTRY_COMPARE(ends->property("text").toString(),
                     QStringLiteral("Ends at %1").arg(clockTime(20, 31)));
        // Under half a minute past the minute rounds down
        QVERIFY(page->setProperty("fixedNow", QDateTime(QDate(2026, 11, 15), QTime(20, 0, 10))));
        QTRY_COMPARE(ends->property("text").toString(),
                     QStringLiteral("Ends at %1").arg(clockTime(20, 30)));
        // Nothing left, or no known length: no label
        stub.positionTicks = stub.durationTicks;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!ends->isVisible());
        QCOMPARE(ends->property("text").toString(), QString());
        stub.positionTicks = 0;
        stub.durationTicks = 0;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!ends->isVisible());
        QCOMPARE(ends->property("text").toString(), QString());
        // The clock moves on at least every minute while nothing else changes, as in a pause
        QObject *clock = page->findChild<QObject *>(QStringLiteral("playerClockTimer"));
        QVERIFY(clock);
        QVERIFY(clock->property("running").toBool());
        QVERIFY(clock->property("repeat").toBool());
        QVERIFY(clock->property("interval").toInt() <= 60000);
    }

    void playerAspectRatioMenuFollowsAndSetsTheMode()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QObject *aspect = menu->findChild<QObject *>(QStringLiteral("playerAspectMenu"));
        QVERIFY(aspect);
        QCOMPARE(aspect->property("title").toString(), QStringLiteral("Aspect Ratio"));
        QCOMPARE(aspect->property("count").toInt(), 7);
        const QList<std::pair<QString, QString>> entries = {
            {QStringLiteral("normal"), QStringLiteral("Auto")},
            {QStringLiteral("zoom"), QStringLiteral("Zoom")},
            {QStringLiteral("stretch"), QStringLiteral("Stretch")},
            {QStringLiteral("force_4_3"), QStringLiteral("4:3")},
            {QStringLiteral("force_16_9"), QStringLiteral("16:9")},
            {QStringLiteral("force_16_9_if_4_3"), QStringLiteral("Widescreen for 4:3 Video")},
            {QStringLiteral("noscaling"), QStringLiteral("Original Size")}};
        const auto entry = [aspect](const QString &mode) {
            return aspect->findChild<QObject *>(QStringLiteral("playerAspect_") + mode);
        };
        // The entries in the order of the menu; the player's mode is the checked one
        for (int i = 0; i < entries.size(); ++i) {
            QObject *item = entry(entries.at(i).first);
            QVERIFY2(item, qPrintable(entries.at(i).first));
            QCOMPARE(item->property("text").toString(), entries.at(i).second);
            QVERIFY(item->property("checkable").toBool());
            QCOMPARE(item->property("checked").toBool(), i == 0);
            QQuickItem *at = nullptr;
            QVERIFY(QMetaObject::invokeMethod(aspect, "itemAt", Q_RETURN_ARG(QQuickItem *, at),
                                              Q_ARG(int, i)));
            QCOMPARE(static_cast<QObject *>(at), item);
        }
        // Choosing one sets the mode on the player and the check follows it
        QVERIFY(QMetaObject::invokeMethod(entry(QStringLiteral("zoom")), "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setAspectMode zoom")));
        QTRY_VERIFY(entry(QStringLiteral("zoom"))->property("checked").toBool());
        QVERIFY(!entry(QStringLiteral("normal"))->property("checked").toBool());
        // A mode the player changed by itself shows too
        stub.aspectMode = QStringLiteral("force_16_9_if_4_3");
        Q_EMIT stub.changed();
        QTRY_VERIFY(entry(QStringLiteral("force_16_9_if_4_3"))->property("checked").toBool());
        QVERIFY(!entry(QStringLiteral("zoom"))->property("checked").toBool());
        QCOMPARE(stub.calls.count(QStringLiteral("setAspectMode zoom")), 1);
    }

    void playerChaptersMarkTheTimelineAndFillTheirMenu()
    {
        PlayerStub stub;
        // Of the stub's two hours, chapters at the start, a quarter, a half and three quarters
        stub.chapters = {playerChapter(QStringLiteral("Opening"), 0, QStringLiteral("00:00:00")),
                         playerChapter(QStringLiteral("Heist"), 1800, QStringLiteral("00:30:00")),
                         playerChapter(QStringLiteral("Chase"), 3600, QStringLiteral("01:00:00")),
                         playerChapter(QStringLiteral("Ending"), 5400, QStringLiteral("01:30:00"))};
        stub.currentChapter = 0;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        // The bars stay up for the whole test
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QVERIFY(timeline);
        const auto shownMarks = [timeline] {
            QList<QQuickItem *> shown;
            for (QQuickItem *mark : allItems(timeline)) {
                if (mark->objectName() == QLatin1String("playerChapterMark") && mark->isVisible())
                    shown.append(mark);
            }
            std::sort(shown.begin(), shown.end(),
                      [](const QQuickItem *a, const QQuickItem *b) { return a->x() < b->x(); });
            return shown;
        };
        // No mark for the chapter that starts with the video; the others sit where the handle's middle would be at their start, across the groove, thin and out of the accessibility tree
        QTRY_COMPARE(shownMarks().size(), 3);
        const auto *handle = timeline->property("handle").value<QQuickItem *>();
        QVERIFY(handle && handle->width() > 0);
        const qreal start = timeline->property("leftPadding").toReal() + handle->width() / 2;
        const qreal span = timeline->property("availableWidth").toReal() - handle->width();
        const qreal middle = timeline->property("topPadding").toReal()
                             + timeline->property("availableHeight").toReal() / 2;
        for (int i = 0; i < 3; ++i) {
            const QQuickItem *mark = shownMarks().at(i);
            QVERIFY2(qAbs(mark->x() - (start + span * (i + 1) / 4)) <= 1,
                     qPrintable(QString::number(i)));
            QVERIFY(qAbs(mark->y() + mark->height() / 2 - middle) <= 1);
            QCOMPARE(mark->width(), 1.0);
        }
        QQuickItem *marks = shownMarks().constFirst()->parentItem();
        QVERIFY(QQmlProperty(marks, QStringLiteral("Accessible.ignored"), qmlContext(marks))
                    .read()
                    .toBool());
        // The mark under the handle hides while the handle covers it
        stub.positionTicks = 1800 * 10'000'000LL;
        stub.currentChapter = 1;
        Q_EMIT stub.changed();
        QTRY_COMPARE(shownMarks().size(), 2);

        // The preview of a drag names the chapter it is in
        QQuickItem *previewChapter = ui.item(QStringLiteral("playerPreviewChapter"));
        QVERIFY(previewChapter);
        QCOMPARE(previewChapter->property("textFormat").toInt(), int(Qt::PlainText));
        timeline->setProperty("dragSeconds", 3700);
        QTRY_COMPARE(previewChapter->property("text").toString(), QStringLiteral("Chase"));
        timeline->setProperty("dragSeconds", 10);
        QTRY_COMPARE(previewChapter->property("text").toString(), QStringLiteral("Opening"));

        // Chapters follows Aspect Ratio in More Actions: "time — name" entries, the current one checked
        QObject *more = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(more);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(more->property("opened").toBool());
        QObject *menu = more->findChild<QObject *>(QStringLiteral("playerChaptersMenu"));
        QVERIFY(menu);
        QCOMPARE(menu->property("title").toString(), QStringLiteral("Chapters"));
        const auto entryAt = [](QObject *owner, int index) {
            QQuickItem *item = nullptr;
            QMetaObject::invokeMethod(owner, "itemAt", Q_RETURN_ARG(QQuickItem *, item),
                                      Q_ARG(int, index));
            return item;
        };
        const auto submenuEntry = [&](QObject *submenu) {
            for (int i = 0; i < more->property("count").toInt(); ++i) {
                QQuickItem *item = entryAt(more, i);
                if (item && item->property("subMenu").value<QObject *>() == submenu)
                    return i;
            }
            return -1;
        };
        const int chaptersRow = submenuEntry(menu);
        QVERIFY(chaptersRow > 0);
        QVERIFY(chaptersRow
                > submenuEntry(more->findChild<QObject *>(QStringLiteral("playerAspectMenu"))));
        QVERIFY(entryAt(more, chaptersRow)->isEnabled());
        QTRY_COMPARE(menu->property("count").toInt(), 4);
        const QStringList texts{
            QStringLiteral("00:00:00 — Opening"), QStringLiteral("00:30:00 — Heist"),
            QStringLiteral("01:00:00 — Chase"), QStringLiteral("01:30:00 — Ending")};
        for (int i = 0; i < 4; ++i) {
            QQuickItem *entry = entryAt(menu, i);
            QVERIFY(entry);
            QCOMPARE(entry->property("plainText").toString(), texts.at(i));
            QCOMPARE(QQmlProperty(entry, QStringLiteral("Accessible.name"), qmlContext(entry))
                         .read()
                         .toString(),
                     texts.at(i));
            QVERIFY(entry->property("checkable").toBool());
            QCOMPARE(entry->property("checked").toBool(), i == 1);
        }
        QVERIFY(QMetaObject::invokeMethod(entryAt(menu, 2), "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("jumpToChapter 2")));
        QVERIFY(QMetaObject::invokeMethod(more, "close"));
        QTRY_VERIFY(!more->property("visible").toBool());

        // Page Up and Page Down step through the chapters, from the page and from the timeline
        QTRY_COMPARE(ui.window->activeFocusItem(), page);
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_PageUp);
        QTest::keyClick(ui.window, Qt::Key_PageDown);
        timeline->forceActiveFocus();
        QTest::keyClick(ui.window, Qt::Key_PageUp);
        QCOMPARE(stub.calls,
                 QStringList({QStringLiteral("stepChapter 1"), QStringLiteral("stepChapter -1"),
                              QStringLiteral("stepChapter 1")}));

        // Without chapters the entry stays, disabled, and the timeline has no marks
        stub.chapters.clear();
        Q_EMIT stub.chaptersChanged();
        QTRY_COMPARE(shownMarks().size(), 0);
        QVERIFY(!menu->property("enabled").toBool());
        QCOMPARE(menu->property("count").toInt(), 0);
        QVERIFY(!entryAt(more, chaptersRow)->isEnabled());
    }

    void playerSegmentsAreBandsOnTheTimelineAndNamedInTheBubble_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    void playerSegmentsAreBandsOnTheTimelineAndNamedInTheBubble()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        PlayerStub stub;
        // Of the stub's two hours (7200 s): a recap from minute 10 to 15, an intro from minute 30 to 40, an outro from minute 90 to 100
        const auto band = [](const QString &type, qint64 from, qint64 to) {
            return QVariantMap{{QStringLiteral("type"), type},
                               {QStringLiteral("startTicks"), from * 10'000'000},
                               {QStringLiteral("endTicks"), to * 10'000'000}};
        };
        stub.segmentBands = {band(QStringLiteral("Recap"), 600, 900),
                             band(QStringLiteral("Intro"), 1800, 2400),
                             band(QStringLiteral("Outro"), 5400, 6000)};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QVERIFY(timeline);
        const auto shownBands = [timeline] {
            QList<QQuickItem *> shown;
            for (QQuickItem *item : allItems(timeline)) {
                if (item->objectName() == QLatin1String("playerSegmentBand") && item->isVisible())
                    shown.append(item);
            }
            std::sort(shown.begin(), shown.end(),
                      [](const QQuickItem *a, const QQuickItem *b) { return a->x() < b->x(); });
            return shown;
        };
        QTRY_COMPARE(shownBands().size(), 3);
        // The row has its width once the window has laid it out
        QTRY_VERIFY(timeline->width() > 600);
        const auto *handle = timeline->property("handle").value<QQuickItem *>();
        QVERIFY(handle && handle->width() > 0);
        const qreal grooveStart = timeline->property("leftPadding").toReal() + handle->width() / 2;
        const qreal span = timeline->property("availableWidth").toReal() - handle->width();
        const bool mirrored = timeline->property("mirrored").toBool();
        QCOMPARE(mirrored, rightToLeft);
        // Each band covers its seconds of the groove, from its start edge, and the groove's height; the bands are out of the accessibility tree
        const QList<std::pair<qreal, qreal>> seconds{{600, 900}, {1800, 2400}, {5400, 6000}};
        const QList<QQuickItem *> bands = shownBands();
        for (int i = 0; i < 3; ++i) {
            // The bands are sorted by x: mirrored, the last one in time comes first
            const auto [from, to] = seconds.at(mirrored ? 2 - i : i);
            const QQuickItem *item = bands.at(i);
            const qreal left = mirrored ? 1 - to / 7200 : from / 7200;
            QVERIFY2(qAbs(item->x() - (grooveStart + span * left)) <= 1,
                     qPrintable(QString::number(i)));
            QVERIFY2(qAbs(item->width() - span * (to - from) / 7200) <= 1,
                     qPrintable(QString::number(i)));
            QVERIFY(item->height() > 0
                    && item->height() <= timeline->property("availableHeight").toReal());
            QVERIFY2(qAbs(item->y() + item->height() / 2
                          - (timeline->property("topPadding").toReal()
                             + timeline->property("availableHeight").toReal() / 2))
                         <= 1,
                     qPrintable(QString::number(i)));
        }
        QQuickItem *container = bands.constFirst()->parentItem();
        QVERIFY(QQmlProperty(container, QStringLiteral("Accessible.ignored"), qmlContext(container))
                    .read()
                    .toBool());

        // The bubble names the segment under the pointer, as plain text, and has no line where there is none
        QQuickItem *label = ui.item(QStringLiteral("playerSeekBubbleSegment"));
        QVERIFY(label);
        QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        const auto hoverAtSecond = [&](qreal second) {
            const qreal along = second / 7200;
            const QPoint at =
                timeline
                    ->mapToScene(QPointF(grooveStart + span * (mirrored ? 1 - along : along),
                                         timeline->height() / 2))
                    .toPoint();
            QTest::mouseMove(ui.window, at + QPoint(1, 1));
            QTest::mouseMove(ui.window, at);
        };
        hoverAtSecond(750);
        QTRY_COMPARE(label->property("text").toString(), QStringLiteral("Recap"));
        QVERIFY(label->isVisible());
        hoverAtSecond(2100);
        QTRY_COMPARE(label->property("text").toString(), QStringLiteral("Intro"));
        hoverAtSecond(3000);
        QTRY_COMPARE(label->property("text").toString(), QString());
        QVERIFY(!label->isVisible());
        hoverAtSecond(5700);
        QTRY_COMPARE(label->property("text").toString(), QStringLiteral("Outro"));

        // A new item has none, and the bars hold nothing
        stub.segmentBands.clear();
        Q_EMIT stub.changed();
        QTRY_COMPARE(shownBands().size(), 0);
        hoverAtSecond(2100);
        QTRY_COMPARE(label->property("text").toString(), QString());
    }

    void playerSeekBubble_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    void playerSeekBubble()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        PlayerStub stub;
        // Of the stub's two hours (7200 s), chapters at a quarter, a half and three quarters: none covers the start
        stub.chapters = {playerChapter(QStringLiteral("Heist"), 1800, QStringLiteral("00:30:00")),
                         playerChapter(QStringLiteral("Chase"), 3600, QStringLiteral("01:00:00")),
                         playerChapter(QStringLiteral("Ending"), 5400, QStringLiteral("01:30:00"))};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QQuickItem *bubble = ui.item(QStringLiteral("playerSeekBubble"));
        QQuickItem *chapter = ui.item(QStringLiteral("playerSeekBubbleChapter"));
        QQuickItem *time = ui.item(QStringLiteral("playerSeekBubbleTime"));
        QQuickItem *ghost = ui.item(QStringLiteral("playerSeekGhost"));
        QVERIFY(timeline && bubble && chapter && time && ghost);
        // With the pointer on the video there is no bubble and no ghost of the handle, and they are out of the accessibility tree
        restPointerOnVideo(ui);
        QVERIFY(!bubble->isVisible());
        QVERIFY(!ghost->isVisible());
        QVERIFY(QQmlProperty(bubble, QStringLiteral("Accessible.ignored"), qmlContext(bubble))
                    .read()
                    .toBool());
        QCOMPARE(chapter->property("textFormat").toInt(), int(Qt::PlainText));
        const auto *handle = timeline->property("handle").value<QQuickItem *>();
        QVERIFY(handle && handle->width() > 0);
        const qreal grooveStart = timeline->property("leftPadding").toReal() + handle->width() / 2;
        const qreal span = timeline->property("availableWidth").toReal() - handle->width();
        const bool mirrored = timeline->property("mirrored").toBool();
        // The pointer a fraction of the groove from its left edge, in window coordinates
        const auto pointAt = [&](qreal fraction) {
            return timeline
                ->mapToScene(QPointF(grooveStart + span * fraction, timeline->height() / 2))
                .toPoint();
        };
        const auto hover = [&](const QPoint &at) {
            QTest::mouseMove(ui.window, at + QPoint(1, 1));
            QTest::mouseMove(ui.window, at);
        };
        // The time in seconds under the pointer: 0 at the left end of the groove, at the right end when the layout is mirrored
        const auto secondsAt = [&](const QPoint &at) {
            const qreal x = at.x() - timeline->mapToScene(QPointF(0, 0)).x();
            const qreal along = qBound(0.0, (x - grooveStart) / span, 1.0);
            return 7200 * (mirrored ? 1 - along : along);
        };
        const auto chapterAt = [](qreal seconds) {
            return seconds >= 5400   ? QStringLiteral("Ending")
                   : seconds >= 3600 ? QStringLiteral("Chase")
                   : seconds >= 1800 ? QStringLiteral("Heist")
                                     : QString();
        };

        // A move over the bar wakes the bars
        page->setProperty("showChrome", false);
        hover(pointAt(0.1));
        QTRY_VERIFY(page->property("showChrome").toBool());

        // The time under the pointer, with the chapter there when there is one (none before the first), above the bar and over none of its controls
        const QRectF barRect = sceneRect(timeline);
        for (const qreal fraction : {0.02, 0.3, 0.45, 0.8}) {
            const QPoint at = pointAt(fraction);
            hover(at);
            QTRY_VERIFY(bubble->isVisible());
            const qreal seconds = secondsAt(at);
            QTRY_VERIFY2(qAbs(time->property("text").toInt() - seconds) <= 1,
                         qPrintable(QStringLiteral("%1 s expected, %2 shown")
                                        .arg(seconds)
                                        .arg(time->property("text").toString())));
            const QString name = chapterAt(seconds);
            QCOMPARE(chapter->property("text").toString(), name);
            QCOMPARE(chapter->isVisible(), !name.isEmpty());
            const QRectF rect = sceneRect(bubble);
            QVERIFY2(rect.bottom() <= barRect.top() + 1, qPrintable(QString::number(fraction)));
            QVERIFY(rect.left() >= barRect.left() - 1 && rect.right() <= barRect.right() + 1);
            // The middle at the pointer, where the bar's edges allow
            if (at.x() - rect.width() / 2 >= barRect.left()
                && at.x() + rect.width() / 2 <= barRect.right())
                QVERIFY2(qAbs(rect.center().x() - at.x()) <= 1.5,
                         qPrintable(QString::number(fraction)));
            for (const QQuickItem *item : allItems(page)) {
                if (item->inherits("QQuickAbstractButton") && item->isVisible()
                    && item->width() > 0)
                    QVERIFY2(!overlaps(rect, sceneRect(item)), qPrintable(item->objectName()));
            }
            QVERIFY(!overlaps(rect, barRect));
            // The ghost of the handle, as large as the handle, at the pointer; none near the real handle, which the style paints under it
            const bool nearHandle = qAbs(at.x() - sceneRect(handle).center().x()) < handle->width();
            QCOMPARE(ghost->isVisible(), !nearHandle);
            QCOMPARE(ghost->width(), handle->width());
            if (!nearHandle) {
                QVERIFY2(qAbs(sceneRect(ghost).center().x() - at.x()) <= 1,
                         qPrintable(QString::number(fraction)));
                QVERIFY(qAbs(sceneRect(ghost).center().y() - sceneRect(handle).center().y()) <= 1);
            }
        }

        // The bubble stops at the bar's edges, with the time of the groove's end under the pointer
        hover(QPoint(int(barRect.left()) + 1, pointAt(0.5).y()));
        QTRY_VERIFY(qAbs(sceneRect(bubble).left() - barRect.left()) <= 1);
        QTRY_VERIFY(qAbs(time->property("text").toInt() - (mirrored ? 7200 : 0)) <= 1);
        // and the ghost at the groove's end, where a click would seek, unless the handle is there
        if (qAbs(pointAt(0).x() - sceneRect(handle).center().x()) >= handle->width())
            QVERIFY(qAbs(sceneRect(ghost).center().x() - pointAt(0).x()) <= 1);
        hover(QPoint(int(barRect.right()) - 2, pointAt(0.5).y()));
        QTRY_VERIFY2(qAbs(sceneRect(bubble).right() - barRect.right()) <= 1,
                     qPrintable(QStringLiteral("bubble %1..%2, bar %3..%4")
                                    .arg(sceneRect(bubble).left())
                                    .arg(sceneRect(bubble).right())
                                    .arg(barRect.left())
                                    .arg(barRect.right())));
        QTRY_VERIFY(qAbs(time->property("text").toInt() - (mirrored ? 0 : 7200)) <= 1);

        // Without chapters the time is alone
        stub.chapters.clear();
        Q_EMIT stub.chaptersChanged();
        hover(pointAt(0.45));
        QTRY_VERIFY(chapter->property("text").toString().isEmpty());
        QVERIFY(!chapter->isVisible());
        QVERIFY(bubble->isVisible());

        // It goes with the pointer, the ghost too
        restPointerOnVideo(ui);
        QTRY_VERIFY(!bubble->isVisible());
        QVERIFY(!ghost->isVisible());

        // While the handle is dragged it stays, with the time of the drag, even when the pointer leaves the bar
        const QPoint from = pointAt(0.3);
        const QPoint to = pointAt(0.6);
        hover(from);
        QTest::mousePress(ui.window, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(ui.window, to);
        QTRY_VERIFY(timeline->property("pressed").toBool());
        QTRY_VERIFY(bubble->isVisible());
        // The handle itself moves: no ghost while it is dragged
        QVERIFY(!ghost->isVisible());
        QTRY_COMPARE(time->property("text").toInt(),
                     qFloor(timeline->property("dragSeconds").toReal()));
        QTest::mouseMove(ui.window, QPoint(to.x(), to.y() - 150));
        QVERIFY(bubble->isVisible());
        QVERIFY(sceneRect(bubble).left() >= barRect.left() - 1
                && sceneRect(bubble).right() <= barRect.right() + 1);
        QTest::mouseRelease(ui.window, Qt::LeftButton, Qt::NoModifier,
                            QPoint(to.x(), to.y() - 150));
        QTRY_VERIFY(!timeline->property("pressed").toBool());
    }

    void playerBarPopupsNeverCoverTheirButton_data()
    {
        QTest::addColumn<int>("height");
        QTest::addColumn<int>("subtitles");
        QTest::newRow("tall") << 800 << 2;
        // 0: the window's least height, where thirty subtitle tracks make a menu taller than the window in any font; the More menu fits there neither above nor below its button in Noto Sans, but does above it in the shorter lines of DejaVu Sans
        QTest::newRow("least height") << 0 << 30;
    }

    void playerBarPopupsNeverCoverTheirButton()
    {
        QFETCH(int, height);
        QFETCH(int, subtitles);
        PlayerStub stub;
        const auto track = [](int id, const QString &name, bool selected) {
            return QVariantMap{{QStringLiteral("id"), id},
                               {QStringLiteral("name"), name},
                               {QStringLiteral("selected"), selected}};
        };
        stub.audioTracks = {track(1, QStringLiteral("English"), true),
                            track(2, QStringLiteral("Italian"), false)};
        stub.subtitleTracks = {track(3, QStringLiteral("English"), false),
                               track(4, QStringLiteral("Italian"), false)};
        for (int id = 5; stub.subtitleTracks.size() < subtitles; ++id)
            stub.subtitleTracks.append(track(id, QStringLiteral("Track %1").arg(id), false));
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        const int windowHeight = height > 0 ? height : ui.window->minimumHeight();
        ui.window->resize(1000, windowHeight);
        QTRY_COMPARE(ui.window->height(), windowHeight);
        QVERIFY(openPlayer(ui, stub));
        // The three menus of the bottom bar: above their button when they fit there, cut to the room above when they fit nowhere, and over no button
        for (const auto &[menuName, buttonName] :
             {std::pair{QStringLiteral("playerAudioMenu"), QStringLiteral("playerAudioButton")},
              std::pair{QStringLiteral("playerSubtitlesMenu"),
                        QStringLiteral("playerSubtitlesButton")},
              std::pair{QStringLiteral("playerMoreMenu"), QStringLiteral("playerMoreButton")}}) {
            QObject *menu = ui.popup(menuName);
            QQuickItem *button = ui.item(buttonName);
            QVERIFY2(menu && button, qPrintable(menuName));
            ui.clickCenter(button);
            QTRY_VERIFY2(menu->property("opened").toBool(), qPrintable(menuName));
            QTRY_VERIFY2(popupProblem(menu, button, ui.window, true).isEmpty(),
                         qPrintable(menuName + popupProblem(menu, button, ui.window, true)));
            // A menu that is taller than the room it has scrolls in it
            const qreal full = menu->property("contentHeight").toReal()
                               + menu->property("topPadding").toReal()
                               + menu->property("bottomPadding").toReal();
            const auto *content = menu->property("contentItem").value<QQuickItem *>();
            QVERIFY2(content, qPrintable(menuName));
            if (full > popupRect(menu).height() + 1)
                QVERIFY2(content->property("interactive").toBool(), qPrintable(menuName));
            if (height == 0 && menuName == QLatin1String("playerSubtitlesMenu"))
                QVERIFY2(full > popupRect(menu).height() + 1, qPrintable(menuName));
            QVERIFY2(Ui::closeMenu(menu), qPrintable(menuName));
        }

        // The queue panel that More Actions opens sits above the bars' rows: it covers none of their buttons
        QObject *moreMenu = ui.popup(QStringLiteral("playerMoreMenu"));
        QQuickItem *more = ui.item(QStringLiteral("playerMoreButton"));
        QVERIFY(moreMenu && more);
        ui.clickCenter(more);
        QTRY_VERIFY(moreMenu->property("opened").toBool());
        QObject *queueEntry = moreMenu->findChild<QObject *>(QStringLiteral("playerQueueItem"));
        QVERIFY(queueEntry);
        QVERIFY(QMetaObject::invokeMethod(queueEntry, "click"));
        QObject *panel = ui.popup(QStringLiteral("nowPlayingPanel"));
        QVERIFY(panel);
        QTRY_VERIFY(panel->property("opened").toBool());
        QTRY_VERIFY(popupRect(panel).height() > 0);
        QTRY_VERIFY2(popupProblem(panel, more, ui.window, true).isEmpty(),
                     qPrintable(popupProblem(panel, more, ui.window, true)));
        // The page reaches out over the rail: the panel stands at the window's edge, not a rail's width short of it
        QVERIFY2(qAbs(popupRect(panel).right() - ui.window->width()) <= 2,
                 qPrintable(QString::number(popupRect(panel).right())));
        for (const QString &row :
             {QStringLiteral("playerTimelineRow"), QStringLiteral("playerControlRow")})
            QVERIFY2(!overlaps(popupRect(panel), sceneRect(ui.item(row))), qPrintable(row));
        QVERIFY(Ui::closeMenu(panel));

        // The volume slider stands beside the speaker button and leaves the elapsed time free
        QObject *volume = ui.popup(QStringLiteral("playerVolumePopup"));
        const QQuickItem *mute = ui.item(QStringLiteral("playerMuteButton"));
        QVERIFY(volume && mute);
        QVERIFY(QMetaObject::invokeMethod(volume, "open"));
        QTRY_VERIFY(volume->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(volume, mute, ui.window, false, true).isEmpty(),
                     qPrintable(popupProblem(volume, mute, ui.window, false, true)));
        QVERIFY(
            !overlaps(popupRect(volume), sceneRect(ui.item(QStringLiteral("playerElapsedLabel")))));
        QVERIFY(Ui::closeMenu(volume));
    }

    void playerMenusShowNamesFromTheServerAndTheFileAsPlainText()
    {
        PlayerStub stub;
        const QString hostile =
            QStringLiteral("<b>Dub</b> & <img src=\"http://evil.invalid/x.png\">");
        stub.audioTracks = {QVariantMap{{QStringLiteral("id"), 1},
                                        {QStringLiteral("name"), hostile},
                                        {QStringLiteral("selected"), true}}};
        stub.subtitleTracks = {QVariantMap{{QStringLiteral("id"), 2},
                                           {QStringLiteral("name"), hostile},
                                           {QStringLiteral("selected"), false}}};
        stub.externalSubtitles = {
            QVariantMap{{QStringLiteral("index"), 3}, {QStringLiteral("name"), hostile}}};
        // The drag preview, hidden, names the chapter at the start: the other one carries the markup
        stub.chapters = {playerChapter(QStringLiteral("One"), 0, QStringLiteral("00:00:00")),
                         playerChapter(hostile, 600, QStringLiteral("00:10:00"))};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        // The name is never an entry's own text, which the style's label reads as markup and mnemonics: a label shows it in plain text, and screen readers get it as the entry's accessible name
        for (const auto &[name, labels] : {std::pair{QStringLiteral("playerAudioMenu"), 1},
                                           std::pair{QStringLiteral("playerSubtitlesMenu"), 2},
                                           std::pair{QStringLiteral("playerChaptersMenu"), 1}}) {
            QObject *menu = ui.popup(name);
            QVERIFY2(menu, qPrintable(name));
            // Chapters opens from its entry in More Actions
            QObject *more = ui.popup(QStringLiteral("playerMoreMenu"));
            if (name == QLatin1String("playerChaptersMenu")) {
                QVERIFY(QMetaObject::invokeMethod(more, "open"));
                QTRY_VERIFY(more->property("opened").toBool());
                for (int i = 0; i < more->property("count").toInt(); ++i) {
                    QQuickItem *entry = nullptr;
                    QMetaObject::invokeMethod(more, "itemAt", Q_RETURN_ARG(QQuickItem *, entry),
                                              Q_ARG(int, i));
                    if (entry && entry->property("subMenu").value<QObject *>() == menu)
                        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
                }
            } else {
                QVERIFY(QMetaObject::invokeMethod(menu, "open"));
            }
            QTRY_VERIFY2(menu->property("opened").toBool(), qPrintable(name));
            int found = 0;
            const QStringList problems = ui.notPlainText(hostile, &found);
            QVERIFY2(problems.isEmpty(),
                     qPrintable(name + QLatin1String(": ") + problems.join(QLatin1String(", "))));
            QCOMPARE(found, labels);
            for (QQuickItem *holder : ui.itemsWithText(hostile, false))
                QVERIFY2(holder->inherits("QQuickText"), holder->metaObject()->className());
            QVERIFY(QMetaObject::invokeMethod(menu, "close"));
            QVERIFY(QMetaObject::invokeMethod(more, "close"));
            QTRY_VERIFY(!menu->property("visible").toBool() && !more->property("visible").toBool());
        }
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void nightModeIsOneSwitchInBothAudioMenus()
    {
        PlayerStub stub;
        stub.audioTracks = {QVariantMap{{QStringLiteral("id"), 1},
                                        {QStringLiteral("name"), QStringLiteral("English")},
                                        {QStringLiteral("selected"), true}}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *barMenu = ui.popup(QStringLiteral("playerAudioMenu"));
        QObject *contextMenu = ui.popup(QStringLiteral("playerContextAudioMenu"));
        QVERIFY(barMenu && contextMenu);
        // The bottom bar's menu: the tracks, then Night Mode after a separator
        QVERIFY(QMetaObject::invokeMethod(barMenu, "open"));
        QTRY_VERIFY(barMenu->property("opened").toBool());
        QObject *entry = barMenu->findChild<QObject *>(QStringLiteral("playerNightMode"));
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Night Mode"));
        QVERIFY(entry->property("checkable").toBool());
        QVERIFY(!entry->property("checked").toBool());
        // The check follows the setting, from whichever side changes it
        stub.nightMode = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(entry->property("checked").toBool());
        stub.nightMode = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!entry->property("checked").toBool());
        // The entry writes the setting through the player with its checked state
        entry->setProperty("checked", true);
        QVERIFY(QMetaObject::invokeMethod(entry, "triggered"));
        QVERIFY(stub.calls.contains(QStringLiteral("setNightMode true")));
        QVERIFY(stub.nightMode);
        entry->setProperty("checked", false);
        QVERIFY(QMetaObject::invokeMethod(entry, "triggered"));
        QVERIFY(stub.calls.contains(QStringLiteral("setNightMode false")));
        QVERIFY(!stub.nightMode);
        QVERIFY(Ui::closeMenu(barMenu));
        // The context menu's Audio submenu carries the same entry under its own name
        QObject *contextEntry =
            contextMenu->findChild<QObject *>(QStringLiteral("playerContextNightMode"));
        QVERIFY(contextEntry);
        QCOMPARE(contextEntry->property("text").toString(), QStringLiteral("Night Mode"));
        QVERIFY(contextEntry->property("checkable").toBool());
    }

    void secondarySubtitlesOfferTheTextTracksButThePrimary()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        const QList<std::pair<QString, QString>> menus{
            {QStringLiteral("playerSubtitlesMenu"), QStringLiteral("player")},
            {QStringLiteral("playerContextSubtitlesMenu"), QStringLiteral("playerContext")}};
        // Without a text track other than the primary the submenu is disabled
        for (const auto &[menuName, prefix] : menus) {
            QObject *menu = ui.popup(menuName);
            QVERIFY2(menu, qPrintable(menuName));
            QObject *submenu =
                menu->findChild<QObject *>(prefix + QStringLiteral("SecondarySubtitlesMenu"));
            QVERIFY2(submenu, qPrintable(prefix));
            QVERIFY(!submenu->property("enabled").toBool());
        }
        stub.subtitleTracks = {QVariantMap{{QStringLiteral("id"), 1},
                                           {QStringLiteral("name"), QStringLiteral("English")},
                                           {QStringLiteral("selected"), true},
                                           {QStringLiteral("secondary"), false},
                                           {QStringLiteral("text"), true}},
                               QVariantMap{{QStringLiteral("id"), 2},
                                           {QStringLiteral("name"), QStringLiteral("Italian")},
                                           {QStringLiteral("selected"), false},
                                           {QStringLiteral("secondary"), false},
                                           {QStringLiteral("text"), true}},
                               QVariantMap{{QStringLiteral("id"), 3},
                                           {QStringLiteral("name"), QStringLiteral("Bitmap")},
                                           {QStringLiteral("selected"), false},
                                           {QStringLiteral("secondary"), false},
                                           {QStringLiteral("text"), false}}};
        Q_EMIT stub.changed();
        for (const auto &[menuName, prefix] : menus) {
            QObject *menu = ui.popup(menuName);
            QVERIFY(menu);
            QObject *submenu =
                menu->findChild<QObject *>(prefix + QStringLiteral("SecondarySubtitlesMenu"));
            QVERIFY(submenu);
            QTRY_VERIFY(submenu->property("enabled").toBool());
        }
        // The bar's menu opens the submenu: Off and the text track the primary does not use, in plain text (a bitmap track never takes the slot)
        QObject *menu = ui.popup(QStringLiteral("playerSubtitlesMenu"));
        QObject *submenu =
            menu->findChild<QObject *>(QStringLiteral("playerSecondarySubtitlesMenu"));
        QVERIFY(submenu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSubtitlesMenu"))) {
            if (item->property("subMenu").value<QObject *>() == submenu) {
                entry = item;
                break;
            }
        }
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(submenu->property("opened").toBool());
        QStringList names;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSecondarySubtitlesMenu"))) {
            if (!item->isVisible())
                continue;
            names << (item->objectName().isEmpty() ? item->property("plainText").toString()
                                                   : item->property("text").toString());
        }
        QCOMPARE(names, (QStringList{QStringLiteral("Off"), QStringLiteral("Italian")}));
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSecondarySubtitlesMenu"))) {
            if (item->isVisible()
                && item->property("plainText").toString() == QLatin1String("Italian"))
                QVERIFY(QMetaObject::invokeMethod(item, "triggered"));
        }
        QVERIFY(stub.calls.contains(QStringLiteral("selectSecondarySubtitleTrack 2")));
        QVERIFY(Ui::closeMenu(menu));
        QTest::qWait(100);
    }

    void clipMenuStatesTheRangeAndSaves()
    {
        PlayerStub stub;
        stub.clipLine = QStringLiteral("00:10 to 00:20 (10 s)");
        stub.clipVideoEnabled = true;
        stub.clipGifEnabled = true;
        stub.clipStartTicks = 100'000'000;
        stub.clipEndTicks = 200'000'000;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *more = ui.popup(QStringLiteral("playerMoreMenu"));
        QObject *clip = ui.popup(QStringLiteral("playerClipMenu"));
        QVERIFY(more && clip);
        QVERIFY(QMetaObject::invokeMethod(more, "open"));
        QTRY_VERIFY(more->property("opened").toBool());
        QQuickItem *entry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerMoreMenu"))) {
            if (item->property("subMenu").value<QObject *>() == clip) {
                entry = item;
                break;
            }
        }
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(clip->property("opened").toBool());
        QQuickItem *line = clip->findChild<QQuickItem *>(QStringLiteral("playerClipLine"));
        QQuickItem *saveVideo =
            clip->findChild<QQuickItem *>(QStringLiteral("playerClipSaveVideo"));
        QQuickItem *saveGif = clip->findChild<QQuickItem *>(QStringLiteral("playerClipSaveGif"));
        QQuickItem *clear = clip->findChild<QQuickItem *>(QStringLiteral("playerClipClear"));
        QVERIFY(line && saveVideo && saveGif && clear);
        // The marked part loops from here when both marks are set and nothing forbids it
        QQuickItem *loop = clip->findChild<QQuickItem *>(QStringLiteral("playerClipLoop"));
        QVERIFY(loop);
        QVERIFY(loop->property("checkable").toBool());
        QVERIFY(!loop->isEnabled());
        stub.canLoopClip = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(loop->isEnabled());
        QVERIFY(!loop->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(loop, "click"));
        QVERIFY(stub.calls.contains(QStringLiteral("setClipLooping true")));
        QTRY_VERIFY(loop->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(loop, "click"));
        QVERIFY(stub.calls.contains(QStringLiteral("setClipLooping false")));
        QTRY_VERIFY(!loop->property("checked").toBool());
        // The range in words, both Save entries offered
        QCOMPARE(line->property("text").toString(), QStringLiteral("00:10 to 00:20 (10 s)"));
        QVERIFY(!line->isEnabled());
        QVERIFY(saveVideo->isEnabled());
        QVERIFY(saveGif->isEnabled());
        QVERIFY(clear->isEnabled());
        // A GIF too long leaves its entry disabled and the line states the video limit
        stub.clipGifEnabled = false;
        stub.clipLine = QStringLiteral("A video clip lasts at most 60 seconds");
        Q_EMIT stub.changed();
        QTRY_COMPARE(line->property("text").toString(),
                     QStringLiteral("A video clip lasts at most 60 seconds"));
        QVERIFY(!saveGif->isEnabled());
        QVERIFY(saveVideo->isEnabled());
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerClipMenu"))) {
            if (item->objectName() == QLatin1String("playerClipStart"))
                QVERIFY(QMetaObject::invokeMethod(item, "triggered"));
        }
        QVERIFY(stub.calls.contains(QStringLiteral("markClipStart")));
        QVERIFY(Ui::closeMenu(more));
        // The marked range shows on the timeline
        QQuickItem *band = ui.item(QStringLiteral("playerClipBand"));
        QVERIFY(band);
        QTRY_VERIFY(band->isVisible());
        // The export card shows the progress and Cancel stops it
        stub.clipSaving = true;
        stub.clipSavingGif = true;
        stub.clipProgress = 0.5;
        Q_EMIT stub.changed();
        QQuickItem *card = ui.item(QStringLiteral("playerClipCard"));
        QVERIFY(card);
        QTRY_VERIFY(card->isVisible());
        QQuickItem *label =
            card->findChild<QQuickItem *>(QStringLiteral("playerClipProgressLabel"));
        QVERIFY(label);
        QCOMPARE(label->property("text").toString(), QStringLiteral("Saving the GIF: 50%"));
        QQuickItem *cancel = card->findChild<QQuickItem *>(QStringLiteral("playerClipCancel"));
        QVERIFY(cancel);
        QTRY_VERIFY(QMetaObject::invokeMethod(cancel, "clicked"));
        QVERIFY(stub.calls.contains(QStringLiteral("cancelClip")));
    }

    void gameControllerGroupsShowOnlyWithAPad()
    {
        PlayerStub stub;
        GamepadStub gamepad;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        root->setProperty("gamepad", QVariant::fromValue<QObject *>(&gamepad));
        QObject *dialog = ui.popup(QStringLiteral("shortcutsDialog"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(dialog, "open"));
        QTRY_VERIFY(dialog->property("visible").toBool());
        const auto texts = [dialog](bool visibleOnly) {
            QStringList found;
            for (QQuickItem *item : dialog->findChildren<QQuickItem *>()) {
                const QString text = item->property("text").toString();
                if ((!visibleOnly || item->isVisible()) && !text.isEmpty())
                    found.append(text);
            }
            return found;
        };
        QVERIFY(!texts(true).contains(QStringLiteral("Game Controller")));
        gamepad.connectedCount = 1;
        Q_EMIT gamepad.changed();
        QTRY_VERIFY(texts(true).contains(QStringLiteral("Game Controller")));
        QVERIFY(texts(true).contains(QStringLiteral("Game Controller in the Player")));
        // The pad's own printed labels reach the dialog; the mapping itself is tested with the virtual pad
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
    }

    void gamepadCommandsReachThePlayer()
    {
        PlayerStub stub;
        stub.hasNext = true;
        stub.hasPrevious = true;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *root = ui.engine.rootObjects().constFirst();
        // The shoulders step the player's items while the full player is in front
        QVERIFY(QMetaObject::invokeMethod(root, "remoteAction",
                                          Q_ARG(QVariant, QStringLiteral("nexttab"))));
        QVERIFY(stub.calls.contains(QStringLiteral("next")));
        QVERIFY(QMetaObject::invokeMethod(root, "remoteAction",
                                          Q_ARG(QVariant, QStringLiteral("previoustab"))));
        QVERIFY(stub.calls.contains(QStringLiteral("previous")));
        // The triggers step chapters in every playback mode
        QVERIFY(QMetaObject::invokeMethod(root, "remoteAction",
                                          Q_ARG(QVariant, QStringLiteral("nextchapter"))));
        QVERIFY(stub.calls.contains(QStringLiteral("stepChapter 1")));
        QVERIFY(QMetaObject::invokeMethod(root, "remoteAction",
                                          Q_ARG(QVariant, QStringLiteral("previouschapter"))));
        QVERIFY(stub.calls.contains(QStringLiteral("stepChapter -1")));
    }

    void qualityMenuListsTheSteps()
    {
        PlayerStub stub;
        stub.qualityAvailable = true;
        stub.qualitySteps = {QVariantMap{{QStringLiteral("cap"), 0},
                                         {QStringLiteral("text"), QStringLiteral("Automatic")},
                                         {QStringLiteral("checked"), true}},
                             QVariantMap{{QStringLiteral("cap"), 8'000'000},
                                         {QStringLiteral("text"), QStringLiteral("8 Mbps")},
                                         {QStringLiteral("checked"), false}}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *more = ui.popup(QStringLiteral("playerMoreMenu"));
        QObject *quality = ui.popup(QStringLiteral("playerQualityMenu"));
        QVERIFY(more && quality);
        QVERIFY(QMetaObject::invokeMethod(more, "open"));
        QTRY_VERIFY(more->property("opened").toBool());
        QQuickItem *entry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerMoreMenu"))) {
            if (item->property("subMenu").value<QObject *>() == quality) {
                entry = item;
                break;
            }
        }
        QVERIFY(entry);
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(quality->property("opened").toBool());
        QStringList names;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerQualityMenu"))) {
            if (item->isVisible())
                names << item->property("plainText").toString();
        }
        QCOMPARE(names, (QStringList{QStringLiteral("Automatic"), QStringLiteral("8 Mbps")}));
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerQualityMenu"))) {
            if (item->isVisible()
                && item->property("plainText").toString() == QLatin1String("8 Mbps"))
                QVERIFY(QMetaObject::invokeMethod(item, "triggered"));
        }
        QVERIFY(stub.calls.contains(QStringLiteral("setQuality 8000000")));
        QVERIFY(Ui::closeMenu(more));
        QTest::qWait(100);
    }

    void playRequestedItemPlaysOrOpensTheDetails()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QObject *root = ui.engine.rootObjects().constFirst();
        // Signed out the request waits for the sign-in, as a link does
        QVERIFY(QMetaObject::invokeMethod(root, "playRequestedItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, 0)));
        QCOMPARE(root->property("requestedItemId").toString(), kMovieId);
        root->setProperty("requestedItemId", QString());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        // Signed in, a KRunner Play starts the player
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(root, "playRequestedItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, 0)));
        QVERIFY(stub.calls.contains(QStringLiteral("playItem ") + kMovieId));
        // A play the player refuses opens the item's details page instead
        stub.playRefused = true;
        QVERIFY(QMetaObject::invokeMethod(root, "playRequestedItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, 0)));
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->objectName() == QStringLiteral("itemDetailsPage"));
    }

    void playerOnlineSubtitleSearchIsPolicyGatedAndDownloads()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));

        QObject *menu = ui.popup(QStringLiteral("playerSubtitlesMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        const auto searchEntry = [&]() -> QQuickItem * {
            for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSubtitlesMenu"))) {
                if (item->objectName() == QLatin1String("playerSearchOnline"))
                    return item;
            }
            return nullptr;
        };
        // Hidden, not disabled, without the server policy
        QVERIFY(searchEntry());
        QVERIFY(!searchEntry()->isVisible());
        stub.canManageSubtitles = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(searchEntry()->isVisible());
        QVERIFY(QMetaObject::invokeMethod(searchEntry(), "click"));

        QObject *dialog = ui.popup(QStringLiteral("subtitleSearchDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(stub.remoteSearches, QStringList{QStringLiteral("eng")});

        // The language list opens beside its box, inside the window
        QQuickItem *languageBox =
            dialog->findChild<QQuickItem *>(QStringLiteral("subtitleLanguageBox"));
        QVERIFY(languageBox);
        QVERIFY(isChoiceBox(languageBox));
        QObject *languages = languageBox->property("popup").value<QObject *>();
        QVERIFY(languages);
        QVERIFY(QMetaObject::invokeMethod(languages, "open"));
        QTRY_VERIFY(languages->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(languages, languageBox, ui.window).isEmpty(),
                     qPrintable(popupProblem(languages, languageBox, ui.window)));
        QVERIFY(Ui::closeMenu(languages));

        // The no-provider answer is explained, and an empty answer is not mistaken for a pending one
        auto label = [dialog](const char *name) {
            return dialog->findChild<QQuickItem *>(QString::fromLatin1(name));
        };
        stub.remoteSubtitleSearching = false;
        stub.remoteSubtitleError = QStringLiteral("noprovider");
        Q_EMIT stub.remoteSubtitlesChanged();
        QTRY_VERIFY(label("subtitleSearchError")->isVisible());
        QCOMPARE(label("subtitleSearchError")->property("text").toString(),
                 QStringLiteral("No online subtitle provider is installed on the server. Ask the "
                                "server administrator to install one"));
        QVERIFY(!label("subtitleSearchEmpty")->isVisible());
        stub.remoteSubtitleError.clear();
        Q_EMIT stub.remoteSubtitlesChanged();
        QTRY_VERIFY(label("subtitleSearchEmpty")->isVisible());
        QCOMPARE(label("subtitleSearchEmpty")->property("text").toString(),
                 QStringLiteral("No subtitles found"));

        // A result: Download hands the id over and closes the dialog
        stub.remoteSubtitles = {
            QVariantMap{{QStringLiteral("id"), QStringLiteral("42")},
                        {QStringLiteral("name"), QStringLiteral("English (SDH)")},
                        {QStringLiteral("provider"), QStringLiteral("OpenSubtitles")},
                        {QStringLiteral("format"), QStringLiteral("srt")},
                        {QStringLiteral("downloads"), 12}}};
        Q_EMIT stub.remoteSubtitlesChanged();
        QObject *results = dialog->findChild<QObject *>(QStringLiteral("subtitleResults"));
        QVERIFY(results);
        QTRY_COMPARE(results->property("count").toInt(), 1);
        QQuickItem *row = nullptr;
        QTRY_VERIFY(QMetaObject::invokeMethod(results, "itemAtIndex",
                                              Q_RETURN_ARG(QQuickItem *, row), Q_ARG(int, 0))
                    && row);
        QQuickItem *download = nullptr;
        for (QQuickItem *candidate : allItems(row)) {
            if (candidate->objectName() == QLatin1String("subtitleResultDownloadButton"))
                download = candidate;
        }
        QVERIFY(download);
        QVERIFY(QMetaObject::invokeMethod(download, "click"));
        QCOMPARE(stub.remoteDownloads, QStringList{QStringLiteral("42")});
        QTRY_VERIFY(!dialog->property("opened").toBool());
    }

    void playerUpNextCardPlaysOnReturnAndCancelsOnEscape()
    {
        PlayerStub stub;
        const QString hostile =
            QStringLiteral("<b>Abyss</b> & <img src=\"http://evil.invalid/x.png\">");
        stub.skipLabel = QStringLiteral("Skip Outro");
        stub.upNext = {{QStringLiteral("title"), hostile},
                       {QStringLiteral("subtitle"), QString(QStringLiteral("S2:E7 — ") + hostile)},
                       {QStringLiteral("imageUrl"), QUrl()}};
        stub.upNextSeconds = 12;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *card = ui.item(QStringLiteral("playerUpNextCard"));
        QQuickItem *skip = ui.item(QStringLiteral("skipSegmentButton"));
        QVERIFY(card && skip);
        QVERIFY(!card->isVisible());
        QVERIFY(skip->isVisible());
        // Up: the next item's names in plain text, the seconds left, and Skip Outro out of its way
        stub.upNextShown = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(card->isVisible());
        // Skip fades out
        QTRY_VERIFY(!skip->isVisible());
        int found = 0;
        const QStringList problems = ui.notPlainText(hostile, &found);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1String(", "))));
        QCOMPARE(found, 2);
        QCOMPARE(ui.item(QStringLiteral("playerUpNextCountdown"))->property("text").toString(),
                 QStringLiteral("Starts in 12 seconds"));
        QVERIFY(!ui.item(QStringLiteral("playerUpNextImage"))->isVisible());
        // The keyboard stays with the page: Return is Play Now
        QCOMPARE(ui.window->activeFocusItem(), page);
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QCOMPARE(stub.calls, QStringList({QStringLiteral("playUpNext")}));
        // A click on Play Now leaves the keyboard with the page too
        ui.clickCenter(ui.item(QStringLiteral("playerUpNextPlay")));
        QTRY_COMPARE(stub.calls.count(QStringLiteral("playUpNext")), 2);
        QCOMPARE(ui.window->activeFocusItem(), page);
        // Esc cancels the card before anything else it would do; Skip Outro comes back
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("cancelUpNext")));
        QTRY_VERIFY(!card->isVisible());
        QVERIFY(skip->isVisible());
        QCOMPARE(ui.currentDetails(), page);
        // Without the card Return does nothing
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTest::qWait(100);
        QVERIFY(stub.calls.isEmpty());
        // A button reached with Tab takes Return itself: on Cancel it cancels
        stub.upNextShown = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(card->isVisible());
        QQuickItem *cancel = ui.item(QStringLiteral("playerUpNextCancel"));
        QVERIFY(cancel);
        cancel->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(cancel->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_COMPARE(stub.calls, QStringList({QStringLiteral("cancelUpNext")}));
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void playerForgetsSeriesChoicesOnlyWhenThereAreSome()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QObject *forget = menu->findChild<QObject *>(QStringLiteral("playerForgetSeriesItem"));
        QVERIFY(forget);
        QCOMPARE(forget->property("text").toString(), QStringLiteral("Forget Series Choices"));
        // Disabled, not hidden, while the series has nothing remembered
        QVERIFY(!forget->property("enabled").toBool());
        QVERIFY(forget->property("visible").toBool());
        stub.hasSeriesChoices = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(forget->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(forget, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("forgetSeriesChoices")));
    }

    void playerRepeatIsAlwaysOnAndAllNeedsSomewhereToGo()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        const QObject *repeat = menu->findChild<QObject *>(QStringLiteral("playerRepeatMenu"));
        QObject *all = menu->findChild<QObject *>(QStringLiteral("playerRepeatAll"));
        QObject *one = menu->findChild<QObject *>(QStringLiteral("playerRepeatOne"));
        QObject *off = menu->findChild<QObject *>(QStringLiteral("playerRepeatOff"));
        QVERIFY(repeat && all && one && off);
        QQuickItem *entry = nullptr;
        for (int i = 0; i < menu->property("count").toInt() && !entry; ++i) {
            QQuickItem *candidate = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, candidate),
                                      Q_ARG(int, i));
            if (candidate && candidate->property("subMenu").value<QObject *>() == repeat)
                entry = candidate;
        }
        QVERIFY(entry);
        // A lone item: the menu is on, Current Item is there, All has nothing to advance to
        QVERIFY(entry->isEnabled());
        QVERIFY(one->property("enabled").toBool());
        QVERIFY(off->property("enabled").toBool());
        QVERIFY(!all->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(one, "click"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setRepeatMode 2")));
        // Somewhere to go, whichever way, turns All on
        for (const auto &setUp : {std::function<void()>([&] { stub.queueCount = 2; }),
                                  std::function<void()>([&] { stub.hasNext = true; }),
                                  std::function<void()>([&] { stub.hasPrevious = true; })}) {
            stub.queueCount = 0;
            stub.hasNext = false;
            stub.hasPrevious = false;
            Q_EMIT stub.changed();
            QTRY_VERIFY(!all->property("enabled").toBool());
            setUp();
            Q_EMIT stub.changed();
            QTRY_VERIFY(all->property("enabled").toBool());
        }
        // A repeat of all that is on can be turned off whatever the queue became
        stub.queueCount = 0;
        stub.hasNext = false;
        stub.hasPrevious = false;
        stub.repeatMode = 1;
        Q_EMIT stub.changed();
        QTRY_VERIFY(all->property("checked").toBool());
        QVERIFY(all->property("enabled").toBool());
        QVERIFY(entry->isEnabled());
    }

    void playerTimelineSeeksWhereADragEndsAndShowsNoTicks()
    {
        PlayerStub stub;
        stub.durationTicks = 72000000000;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QVERIFY(timeline);
        // The style draws a tick mark at every step of a slider unless told otherwise
        auto *background = timeline->property("background").value<QQuickItem *>();
        QVERIFY(background);
        QCOMPARE(background->property("activeControl").toString(), QString());
        // A drag seeks once, where it ends
        const QPoint from =
            timeline->mapToScene(QPointF(timeline->width() * 0.2, timeline->height() / 2))
                .toPoint();
        const QPoint to =
            timeline->mapToScene(QPointF(timeline->width() * 0.37, timeline->height() / 2))
                .toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, Qt::NoModifier, from);
        QTest::mouseMove(ui.window, to);
        QTRY_VERIFY(timeline->property("pressed").toBool());
        QTRY_VERIFY(timeline->property("dragSeconds").toDouble() > 0);
        const double dragged = timeline->property("dragSeconds").toDouble();
        // A drag lands where the pointer is, not on ten-second steps
        QVERIFY2(std::fmod(dragged, 10.0) != 0.0, qPrintable(QString::number(dragged)));
        stub.calls.clear();
        QTest::mouseRelease(ui.window, Qt::LeftButton, Qt::NoModifier, to);
        QTRY_VERIFY(!timeline->property("pressed").toBool());
        // The last seek is where the drag ended: the release adds none of its own
        const QString wanted = QStringLiteral("seek %1").arg(qRound64(dragged * 10000000));
        QTRY_VERIFY(stub.calls.contains(wanted));
        QTest::qWait(200);
        QStringList seeks;
        for (const QString &call : std::as_const(stub.calls)) {
            if (call.startsWith(QLatin1String("seek ")))
                seeks << call;
        }
        QCOMPARE(seeks.constLast(), wanted);
        // With the focus on the timeline the arrow keys seek as the page's do, once each
        timeline->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(timeline->hasActiveFocus());
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("seekRelative 10")), 1);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("seekRelative -60")), 1);
        QCOMPARE(stub.calls.count(QStringLiteral("seekRelative -10")), 0);
    }

    // A click on the timeline shows the clicked point from the press on and keeps it until the player reaches it: the handle never goes back to the old position while the seek is on its way
    void playerTimelineKeepsAClickedPointUntilThePlayerReachesIt()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QVERIFY(timeline);
        const double start = 600.0;
        stub.positionTicks = qRound64(start * 10'000'000);
        Q_EMIT stub.changed();
        const auto shown = [timeline] { return timeline->property("value").toDouble(); };
        const auto atStart = [&] { return qAbs(shown() - start) < 100.0; };
        QTRY_VERIFY(atStart());
        stub.calls.clear();

        // The press jumps the handle to the clicked point, which is far from the start
        const QPoint at =
            timeline->mapToScene(QPointF(timeline->width() * 0.75, timeline->height() / 2))
                .toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, Qt::NoModifier, at);
        QTRY_VERIFY(timeline->property("pressed").toBool());
        QVERIFY2(!atStart(), qPrintable(QString::number(shown())));
        const double target = shown();

        // The release seeks there, and the player is still at the old position: the handle stays at the clicked point
        QTest::mouseRelease(ui.window, Qt::LeftButton, Qt::NoModifier, at);
        QTRY_VERIFY(!timeline->property("pressed").toBool());
        QVERIFY2(!atStart(), qPrintable(QString::number(shown())));
        QVERIFY(qAbs(shown() - target) < 0.001);
        const QString wanted = QStringLiteral("seek %1").arg(qRound64(target * 10'000'000));
        QTRY_VERIFY(stub.calls.contains(wanted));
        QVERIFY(!atStart());

        // The playback goes on from the old position meanwhile, and the handle does not follow it
        stub.positionTicks += 3 * 10'000'000LL;
        Q_EMIT stub.changed();
        QVERIFY(!atStart());
        QVERIFY(qAbs(shown() - target) < 0.001);

        // The player reaches the point: the handle follows its position again
        stub.positionTicks = qRound64(target * 10'000'000) + 4'000'000;
        Q_EMIT stub.changed();
        QTRY_VERIFY(qAbs(shown() - (target + 0.4)) < 0.001);
        stub.positionTicks += 5 * 10'000'000LL;
        Q_EMIT stub.changed();
        QTRY_VERIFY(qAbs(shown() - (target + 5.4)) < 0.001);
    }

    void playerControlRowTurnsToIconsWhenNarrow()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *row = ui.item(QStringLiteral("playerControlRow"));
        QQuickItem *subtitles = ui.item(QStringLiteral("playerSubtitlesButton"));
        QVERIFY(row && subtitles);
        // AbstractButton.TextBesideIcon, then IconOnly
        QCOMPARE(subtitles->property("display").toInt(), 2);
        QVERIFY(ui.opensWindowOfWidth(440));
        QTRY_COMPARE(subtitles->property("display").toInt(), 0);
        QVERIFY(ui.item(QStringLiteral("playerMuteButton"))->isVisible());
        // Every button keeps its text for the tooltip and the screen reader, and the row stays inside the window
        int buttons = 0;
        for (const QQuickItem *item : allItems(row)) {
            if (!item->isVisible() || !item->inherits("QQuickToolButton"))
                continue;
            ++buttons;
            QVERIFY(!item->property("text").toString().isEmpty());
            const QRectF rect = item->mapRectToScene(QRectF(0, 0, item->width(), item->height()));
            QVERIFY2(rect.right() <= ui.window->width() && rect.left() >= 0,
                     qPrintable(item->property("text").toString()));
        }
        QVERIFY(buttons >= 6);
    }

    void playerFullScreenButtonFollowsTheWindow()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *button = ui.item(QStringLiteral("playerFullScreenButton"));
        QVERIFY(button);
        QCOMPARE(button->property("text").toString(), QStringLiteral("Full Screen Mode"));
        ui.clickCenter(button);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTRY_COMPARE(button->property("text").toString(), QStringLiteral("Exit Full Screen Mode"));
        ui.clickCenter(button);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QTRY_COMPARE(button->property("text").toString(), QStringLiteral("Full Screen Mode"));
    }

    void playerVolumePopsUpBesideTheSpeakerAndFollowsTheWheel()
    {
        PlayerStub stub;
        stub.volume = 50;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QObject *popup = ui.popup(QStringLiteral("playerVolumePopup"));
        QVERIFY(speaker && popup);
        QVERIFY(!popup->property("opened").toBool());
        const QPoint onSpeaker =
            speaker->mapToScene(QPointF(speaker->width() / 2, speaker->height() / 2)).toPoint();
        // The pointer over the speaker shows a horizontal slider with the volume, beside the speaker, with the level at its far end
        QTest::mouseMove(ui.window, onSpeaker);
        QTRY_VERIFY(popup->property("opened").toBool());
        QQuickItem *slider = ui.item(QStringLiteral("playerVolumeSlider"));
        const QQuickItem *level = ui.item(QStringLiteral("playerVolumeLevel"));
        QVERIFY(slider && level);
        QCOMPARE(slider->property("orientation").toInt(), int(Qt::Horizontal));
        QTRY_VERIFY(popupRect(popup).left() >= sceneRect(speaker).right());
        QVERIFY(sceneRect(level).left() >= sceneRect(slider).right());
        QVERIFY(qAbs(sceneRect(slider).center().y() - sceneRect(speaker).center().y()) <= 1);
        QCOMPARE(slider->property("value").toReal(), 50.0);
        auto *background = slider->property("background").value<QQuickItem *>();
        QVERIFY(background);
        QCOMPARE(background->property("activeControl").toString(), QString());
        // The popup keeps its width whatever the number of digits of the level
        const qreal width = popup->property("width").toReal();
        stub.setVolume(100);
        QTRY_COMPARE(slider->property("value").toReal(), 100.0);
        QCOMPARE(popup->property("width").toReal(), width);
        stub.setVolume(5);
        QTRY_COMPARE(slider->property("value").toReal(), 5.0);
        QCOMPARE(popup->property("width").toReal(), width);
        stub.setVolume(50);
        QTRY_COMPARE(slider->property("value").toReal(), 50.0);
        // One notch of the wheel is five, a touchpad's half notches add up
        const auto wheel = [&ui](const QPoint &at, int delta) {
            QWheelEvent event(at, ui.window->mapToGlobal(at), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(ui.window, &event);
        };
        wheel(onSpeaker, 120);
        QTRY_COMPARE(stub.volume, 55);
        wheel(onSpeaker, -60);
        QTest::qWait(50);
        QCOMPARE(stub.volume, 55);
        wheel(onSpeaker, -60);
        QTRY_COMPARE(stub.volume, 50);
        // The wheel over the slider works the same, and the slider follows the volume
        const QPoint onSlider =
            slider->mapToScene(QPointF(slider->width() / 2, slider->height() / 2)).toPoint();
        QTest::mouseMove(ui.window, onSlider);
        wheel(onSlider, -120);
        QTRY_COMPARE(stub.volume, 45);
        QTRY_COMPARE(slider->property("value").toReal(), 45.0);
        QVERIFY(popup->property("opened").toBool());
        // A click on the speaker mutes and keeps the slider
        QTest::mouseMove(ui.window, onSpeaker);
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onSpeaker);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("toggleMute")));
        QTest::qWait(100);
        QVERIFY(popup->property("opened").toBool());
        // Turning it up while muted unmutes
        stub.muted = true;
        Q_EMIT stub.changed();
        stub.calls.clear();
        wheel(onSpeaker, 120);
        QTRY_COMPARE(stub.volume, 50);
        QVERIFY(stub.calls.contains(QStringLiteral("toggleMute")));
        // The pointer leaving both lets the slider go
        QTest::mouseMove(ui.window, QPoint(ui.window->width() / 2, ui.window->height() / 2));
        QTRY_VERIFY(!popup->property("opened").toBool());
    }

    void playerVolumePopupLeavesTheNextControlsFree_data()
    {
        QTest::addColumn<bool>("rightToLeft");
        QTest::newRow("left to right") << false;
        QTest::newRow("right to left") << true;
    }

    // The volume popup stands beside the speaker on the side of the reading direction and keeps to the room there: with Previous and Next shown it covers none of the controls after it, down to the least width of the window; the two times take the same room, so the timeline stays centred either way
    void playerVolumePopupLeavesTheNextControlsFree()
    {
        QFETCH(bool, rightToLeft);
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(rightToLeft ? Qt::RightToLeft : Qt::LeftToRight);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        PlayerStub stub;
        stub.hasPrevious = true;
        stub.hasNext = true;
        stub.durationTicks = 72000000000;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *popup = ui.popup(QStringLiteral("playerVolumePopup"));
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QQuickItem *row = ui.item(QStringLiteral("playerControlRow"));
        QQuickItem *elapsed = ui.item(QStringLiteral("playerElapsedLabel"));
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QQuickItem *time = ui.item(QStringLiteral("playerTimeButton"));
        QVERIFY(popup && speaker && row && elapsed && timeline && time);
        QTRY_COMPARE(elapsed->width(), time->width());
        const QQuickItem *timelineRow = timeline->parentItem();
        QCOMPARE(qRound(timeline->x()),
                 qRound(timelineRow->width() - (timeline->x() + timeline->width())));
        // The controls that come after the speaker in the reading direction
        const auto after = [&](const QQuickItem *control) {
            return rightToLeft ? sceneRect(control).right() <= sceneRect(speaker).left()
                               : sceneRect(control).left() >= sceneRect(speaker).right();
        };
        for (const int width : {1000, 700, ui.window->minimumWidth()}) {
            QVERIFY(ui.opensWindowOfWidth(width));
            QVERIFY(QMetaObject::invokeMethod(popup, "open"));
            QTRY_VERIFY(popup->property("opened").toBool());
            QTRY_VERIFY(sceneRect(row).right() <= ui.window->width() + 1);
            const QRectF shown = popupRect(popup);
            QVERIFY(rightToLeft ? shown.right() <= sceneRect(speaker).left() + 1
                                : shown.left() >= sceneRect(speaker).right() - 1);
            for (QQuickItem *control : row->childItems()) {
                if (!control->isVisible() || control->width() <= 0 || control == speaker
                    || !after(control) || control->objectName().isEmpty())
                    continue;
                QVERIFY2(!overlaps(shown, sceneRect(control)),
                         qPrintable(QStringLiteral("at %1 the popup covers %2")
                                        .arg(width)
                                        .arg(control->objectName())));
            }
            QVERIFY(Ui::closeMenu(popup));
        }
    }

    // The wheel anywhere over the player steps the volume: over the video, a touchpad's half notches adding up, and over the timeline, whose style would seek a tenth of the film per notch
    void theWheelAnywhereInThePlayerStepsTheVolume()
    {
        PlayerStub stub;
        stub.volume = 50;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        const auto wheel = [&ui](const QPoint &at, int delta) {
            QWheelEvent event(at, ui.window->mapToGlobal(at), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(ui.window, &event);
        };
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        wheel(onVideo, 120);
        QTRY_COMPARE(stub.volume, 55);
        // The percentage shows for a while, also with the slider out of sight
        QQuickItem *notice = ui.item(QStringLiteral("playerVolumeNotice"));
        QVERIFY(notice);
        QTRY_VERIFY(notice->isVisible());
        QTRY_COMPARE(notice->property("text").toString(), QStringLiteral("Volume 55%"));
        wheel(onVideo, -60);
        QTest::qWait(50);
        QCOMPARE(stub.volume, 55);
        wheel(onVideo, -60);
        QTRY_COMPARE(stub.volume, 50);
        QQuickItem *timeline = ui.item(QStringLiteral("playbackTimeline"));
        QVERIFY(timeline);
        QTRY_VERIFY(timeline->isVisible() && timeline->isEnabled());
        const QPoint onTimeline =
            timeline->mapToScene(QPointF(timeline->width() / 2, timeline->height() / 2)).toPoint();
        stub.calls.clear();
        wheel(onTimeline, -120);
        QTRY_COMPARE(stub.volume, 45);
        QTest::qWait(50);
        QVERIFY(!stub.calls.contains(QStringLiteral("seek")));
        // The notice lets go soon after; with the slider open it never shows, the slider says the level
        QTRY_VERIFY(!notice->isVisible());
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QVERIFY(speaker);
        const QPoint onSpeaker =
            speaker->mapToScene(QPointF(speaker->width() / 2, speaker->height() / 2)).toPoint();
        QTest::mouseMove(ui.window, onSpeaker);
        QObject *volumePopup = ui.popup(QStringLiteral("playerVolumePopup"));
        QVERIFY(volumePopup);
        QTRY_VERIFY(volumePopup->property("opened").toBool());
        wheel(onSpeaker, 120);
        QTRY_COMPARE(stub.volume, 50);
        QTest::qWait(100);
        QVERIFY(!notice->isVisible());
    }

    void playerVolumeKeysWorkOnTheSpeakerButton()
    {
        PlayerStub stub;
        stub.volume = 50;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QObject *popup = ui.popup(QStringLiteral("playerVolumePopup"));
        QVERIFY(speaker && popup);
        // Keyboard focus on the speaker shows the slider; Up and Down change the volume and do not seek
        speaker->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_COMPARE(stub.volume, 55);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(stub.volume, 45);
        QVERIFY(stub.calls.filter(QStringLiteral("seekRelative")).isEmpty());
        // Esc closes the slider and stays in the player
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("opened").toBool());
        QTest::qWait(100);
        QCOMPARE(ui.currentDetails(), page);
        // The keyboard resting on the speaker does not keep the bars: they go with the slider, and the page takes the keys back
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        ui.item(QStringLiteral("playerTimeButton"))->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(!speaker->property("visualFocus").toBool());
        speaker->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(popup->property("opened").toBool());
        // The pointer rests on the video, off the bars, so only the keyboard is left on the speaker
        restPointerOnVideo(ui);
        timer->setProperty("interval", 1000);
        QTRY_VERIFY(!osd->isVisible());
        QVERIFY(!popup->property("opened").toBool());
        QCOMPARE(ui.window->activeFocusItem(), page);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("seekRelative -60")));
        // The bars coming back do not hand the speaker its focus back unseen: the keys stay with the page
        QTRY_VERIFY(osd->isVisible());
        QCOMPARE(ui.window->activeFocusItem(), page);
        // Back on the speaker, Tab moving on lets the slider go, and Up seeks again
        timer->setProperty("interval", 5000);
        speaker->forceActiveFocus(Qt::TabFocusReason);
        QTRY_VERIFY(popup->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(!speaker->property("visualFocus").toBool());
        QTRY_VERIFY(!popup->property("opened").toBool());
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("seekRelative 60")));
    }

    // With the volume boost the player's limit is 200: the slider reaches it and the level label and the popup's width follow it
    void playerVolumeSliderReachesTheBoostedLimit()
    {
        PlayerStub stub;
        stub.volume = 50;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QObject *popup = ui.popup(QStringLiteral("playerVolumePopup"));
        QVERIFY(speaker && popup);
        const QPoint onSpeaker =
            speaker->mapToScene(QPointF(speaker->width() / 2, speaker->height() / 2)).toPoint();
        QTest::mouseMove(ui.window, onSpeaker);
        QTRY_VERIFY(popup->property("opened").toBool());
        QQuickItem *slider = ui.item(QStringLiteral("playerVolumeSlider"));
        const QQuickItem *level = ui.item(QStringLiteral("playerVolumeLevel"));
        QVERIFY(slider && level);
        // Without the boost the slider ends at 100
        QCOMPARE(slider->property("to").toReal(), 100.0);
        stub.maxVolume = 200;
        Q_EMIT stub.changed();
        QTRY_COMPARE(slider->property("to").toReal(), 200.0);
        stub.setVolume(200);
        QTRY_COMPARE(slider->property("value").toReal(), 200.0);
        QCOMPARE(level->property("text").toString(), QStringLiteral("200%"));
        // The popup keeps its width whatever the level, once the widest label is laid out
        QTest::qWait(100);
        const qreal width = popup->property("width").toReal();
        stub.setVolume(150);
        QTRY_COMPARE(slider->property("value").toReal(), 150.0);
        QCOMPARE(level->property("text").toString(), QStringLiteral("150%"));
        stub.setVolume(5);
        QTRY_COMPARE(slider->property("value").toReal(), 5.0);
        QCOMPARE(popup->property("width").toReal(), width);
        // The boost turned off brings the slider back to 100
        stub.volume = 100;
        stub.maxVolume = 100;
        Q_EMIT stub.changed();
        QTRY_COMPARE(slider->property("to").toReal(), 100.0);
        QTRY_COMPARE(slider->property("value").toReal(), 100.0);
    }

    // The local controls (keys, the wheel, the remote-control socket's volume commands) step by five past 100 up to the player's limit, and a step up at the limit changes nothing
    void theLocalVolumeControlsGoPastOneHundredWithTheBoost()
    {
        PlayerStub stub;
        stub.volume = 100;
        stub.maxVolume = 200;
        RemoteStub remote;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(attach(ui, "remoteInput", &remote));
        QVERIFY(openPlayer(ui, stub));
        QTest::keyClick(ui.window, Qt::Key_Plus);
        QTRY_COMPARE(stub.volume, 105);
        QTest::keyClick(ui.window, Qt::Key_Minus);
        QTRY_COMPARE(stub.volume, 100);
        QTest::keyClick(ui.window, Qt::Key_Plus);
        QTRY_COMPARE(stub.volume, 105);
        // The wheel over the video and the commands of the remote-control socket
        const auto wheel = [&ui](const QPoint &at, int delta) {
            QWheelEvent event(at, ui.window->mapToGlobal(at), QPoint(), QPoint(0, delta),
                              Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(ui.window, &event);
        };
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        wheel(onVideo, 120);
        QTRY_COMPARE(stub.volume, 110);
        Q_EMIT remote.actionRequested(QStringLiteral("volumeup"));
        QCOMPARE(stub.volume, 115);
        Q_EMIT remote.actionRequested(QStringLiteral("volumedown"));
        QCOMPARE(stub.volume, 110);
        // The last step reaches the limit, and one more up leaves the level there
        stub.volume = 195;
        Q_EMIT stub.changed();
        QTest::keyClick(ui.window, Qt::Key_Plus);
        QTRY_COMPARE(stub.volume, 200);
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Plus);
        QTRY_VERIFY(!stub.calls.isEmpty());
        QCOMPARE(stub.calls, QStringList{QStringLiteral("setVolume 200")});
        QCOMPARE(stub.volume, 200);
        QTest::keyClick(ui.window, Qt::Key_Minus);
        QTRY_COMPARE(stub.volume, 195);
        // Without the boost the same key ends at 100
        stub.maxVolume = 100;
        stub.volume = 100;
        Q_EMIT stub.changed();
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Plus);
        QTRY_VERIFY(!stub.calls.isEmpty());
        QCOMPARE(stub.calls, QStringList{QStringLiteral("setVolume 100")});
        QCOMPARE(stub.volume, 100);
    }

    // The volume keys of another Jellyfin session stay within its own 0 to 100 whatever the player's limit: a step up reaches 100 and no more and never lowers a level the boost gave, a step down lowers
    void aRemoteVolumeStepStopsAtOneHundredWhateverThePlayersLimitIs()
    {
        PlayerStub stub;
        stub.volume = 95;
        stub.maxVolume = 200;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        Kinefin::RemoteCommands *commands = ui.controller.remoteCommands();
        QVERIFY(commands);
        commands->handleGeneralCommand(QStringLiteral("VolumeUp"), {});
        QCOMPARE(stub.volume, 100);
        commands->handleGeneralCommand(QStringLiteral("VolumeUp"), {});
        QCOMPARE(stub.volume, 100);
        commands->handleGeneralCommand(QStringLiteral("VolumeDown"), {});
        QCOMPARE(stub.volume, 95);
        commands->handleGeneralCommand(QStringLiteral("VolumeDown"), {});
        QCOMPARE(stub.volume, 90);
        // A level above 100 is not lowered by a step up
        stub.volume = 150;
        Q_EMIT stub.changed();
        commands->handleGeneralCommand(QStringLiteral("VolumeUp"), {});
        QCOMPARE(stub.volume, 150);
        // Turning it up is meant to be heard
        stub.volume = 50;
        stub.muted = true;
        Q_EMIT stub.changed();
        stub.calls.clear();
        commands->handleGeneralCommand(QStringLiteral("VolumeUp"), {});
        QVERIFY(stub.calls.contains(QStringLiteral("toggleMute")));
        QCOMPARE(stub.volume, 55);
        // The other session's absolute level is its own scale: 100 at most
        commands->handleGeneralCommand(QStringLiteral("SetVolume"),
                                       {{QStringLiteral("Volume"), QStringLiteral("101")}});
        QCOMPARE(stub.volume, 55);
        commands->handleGeneralCommand(QStringLiteral("SetVolume"),
                                       {{QStringLiteral("Volume"), QStringLiteral("100")}});
        QCOMPARE(stub.volume, 100);
    }

    void playerVolumeOpensOnALongPressWithoutMuting()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QQuickItem *speaker = ui.item(QStringLiteral("playerMuteButton"));
        QObject *popup = ui.popup(QStringLiteral("playerVolumePopup"));
        QVERIFY(speaker && popup);
        // Touch has no hover: a long press is the way to the slider, and it does not mute
        const QPoint onSpeaker =
            speaker->mapToScene(QPointF(speaker->width() / 2, speaker->height() / 2)).toPoint();
        QPointingDevice *touch = QTest::createTouchDevice();
        QTest::touchEvent(ui.window, touch).press(0, onSpeaker);
        QTest::qWait(QGuiApplication::styleHints()->mousePressAndHoldInterval() + 300);
        QVERIFY(popup->property("opened").toBool());
        QTest::touchEvent(ui.window, touch).release(0, onSpeaker);
        QTest::qWait(100);
        QVERIFY(!stub.calls.contains(QStringLiteral("toggleMute")));
        QVERIFY(popup->property("opened").toBool());
    }

    void playerBarsStayWhileLockedPausedOrUnderThePointer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        const QObject *pointer = page->findChild<QObject *>(QStringLiteral("playerPointer"));
        QObject *release = page->findChild<QObject *>(QStringLiteral("playerChromeReleaseTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QQuickItem *bottomBar = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(timer && release && pointer && osd && bottomBar);
        timer->setProperty("interval", 300);
        release->setProperty("interval", 200);
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        // The padding above the controls is part of the panel, with no control under the pointer
        const QPoint onBar = bottomBar->mapToScene(QPointF(bottomBar->width() / 2, 4)).toPoint();
        int nudge = 0;
        const auto wake = [&] {
            QTest::mouseMove(ui.window, onVideo + QPoint(++nudge % 2 ? 3 : -3, 0));
        };
        // At rest on the video the bars go, and the pointer with them
        // The window's cursor is what counts: a shape set on an item that another covers never reaches it
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        QTRY_COMPARE(ui.window->cursor().shape(), Qt::BlankCursor);
        // The lock keeps them
        wake();
        QTRY_VERIFY(osd->isVisible());
        QTRY_COMPARE(ui.window->cursor().shape(), Qt::ArrowCursor);
        // The lock is the last entry of More Actions, no button of the bars
        QVERIFY(ui.item(QStringLiteral("playerLockButton")) == nullptr);
        QObject *moreMenu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(moreMenu);
        auto *lock = moreMenu->findChild<QQuickItem *>(QStringLiteral("playerLockItem"));
        QVERIFY(lock);
        QCOMPARE(lock->property("text").toString(), QStringLiteral("Keep Controls Visible"));
        QVERIFY(QMetaObject::invokeMethod(lock, "click"));
        QTRY_VERIFY(page->property("osdLocked").toBool());
        QVERIFY(lock->property("checked").toBool());
        QTest::mouseMove(ui.window, onVideo);
        QTest::qWait(900);
        QVERIFY(osd->isVisible());
        QVERIFY(QMetaObject::invokeMethod(lock, "click"));
        QTRY_VERIFY(!page->property("osdLocked").toBool());
        wake();
        QTRY_VERIFY(!osd->isVisible());
        // A pause keeps them, and once it ends they go after a short wait
        stub.paused = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(900);
        QVERIFY(osd->isVisible());
        stub.paused = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!osd->isVisible());
        // The pointer resting on a panel keeps them, on its padding as on one of its controls
        QQuickItem *pause = ui.item(QStringLiteral("playerPauseButton"));
        QVERIFY(pause);
        for (const QPoint &on :
             {onBar,
              pause->mapToScene(QPointF(pause->width() / 2, pause->height() / 2)).toPoint()}) {
            wake();
            QTRY_VERIFY(osd->isVisible());
            QTest::mouseMove(ui.window, on);
            QTest::qWait(900);
            QVERIFY(osd->isVisible());
        }
        QTest::mouseMove(ui.window, onVideo);
        QTRY_VERIFY(!osd->isVisible());
        // The pointer leaving the window from a bar does not keep them
        wake();
        QTRY_VERIFY(osd->isVisible());
        QTest::mouseMove(ui.window, onBar);
        QEvent leave(QEvent::Leave);
        QCoreApplication::sendEvent(ui.window, &leave);
        QTRY_VERIFY(!osd->isVisible());
        // Leaving the player with the pointer hidden and at rest brings it back over the page that takes its place
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        QTRY_COMPARE(ui.window->cursor().shape(), Qt::BlankCursor);
        // The shell deletes the page once the stack settles
        const QPointer<QQuickItem> leaving(page);
        QVERIFY(QMetaObject::invokeMethod(page, "leavePlayer"));
        QTRY_VERIFY(!leaving || !leaving->property("isShowing").toBool());
        QTRY_VERIFY(ui.window->cursor().shape() != Qt::BlankCursor);
    }

    // Commands from outside the window, another Jellyfin client's included, move the playback and leave the bars as they are
    void playerBarsStayHiddenForRemoteCommandsAndRemoteSeeks()
    {
        PlayerStub stub;
        // A pause would show the bars on its own: the commands below change nothing in the pause state
        stub.pauseChangesNothing = true;
        RemoteStub remote;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QVERIFY(attach(ui, "remoteInput", &remote));
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && osd);
        timer->setProperty("interval", 300);
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        QVERIFY(!page->property("showChrome").toBool());
        stub.calls.clear();
        for (const char *command : {"playpause", "fastforward", "rewind", "next", "previous",
                                    "volumeup", "volumedown", "togglemute"})
            Q_EMIT remote.actionRequested(QString::fromLatin1(command));
        QCOMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        QVERIFY(stub.calls.contains(QStringLiteral("seekRelative 10")));
        QVERIFY(stub.calls.contains(QStringLiteral("next")));
        // Another session's seek goes through the connection's remote commands
        ui.controller.remoteCommands()->handlePlaystate(QStringLiteral("Seek"), 600);
        QVERIFY(stub.calls.contains(QStringLiteral("seek 600")));
        QTest::qWait(300);
        QVERIFY(!page->property("showChrome").toBool());
        QVERIFY(!osd->isVisible());
        QVERIFY(!timer->property("running").toBool());
    }

    // A pause from outside shows the bars and keeps them; the resume hands them to the short wait, unless the pointer moved shortly before, whose full time then decides
    void playerPauseFromOutsideShowsTheBarsAndAResumeLetsThemGoAfterAShortWait()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QObject *release = page->findChild<QObject *>(QStringLiteral("playerChromeReleaseTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && release && osd);
        timer->setProperty("interval", 300);
        release->setProperty("interval", 200);
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        // From here only the short wait can hide them
        timer->setProperty("interval", 20000);
        stub.paused = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(600);
        QVERIFY(osd->isVisible());
        stub.paused = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!osd->isVisible());
        QVERIFY(!page->property("showChrome").toBool());
        // A move of the pointer before the pause and the resume: its full time runs, the short wait does not cut it
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        QTest::mouseMove(ui.window, onVideo + QPoint(5, 0));
        QTRY_VERIFY(osd->isVisible());
        stub.paused = true;
        Q_EMIT stub.changed();
        stub.paused = false;
        Q_EMIT stub.changed();
        QTest::qWait(600);
        QVERIFY(osd->isVisible());
        QVERIFY(page->property("showChrome").toBool());
        timer->setProperty("interval", 300);
        QTRY_VERIFY(!osd->isVisible());
    }

    // A pointer that has not moved since the bars went does not hold them when a pause brings them up; one that moved onto a panel does
    void playerPointerThatDidNotMoveSinceTheBarsWentDoesNotHoldThem()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QObject *release = page->findChild<QObject *>(QStringLiteral("playerChromeReleaseTimer"));
        QObject *pointer = page->findChild<QObject *>(QStringLiteral("playerPointer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QQuickItem *bottomBar = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(timer && release && pointer && osd && bottomBar);
        timer->setProperty("interval", 300);
        release->setProperty("interval", 200);
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        // The padding above the controls is part of the panel, with no control under the pointer
        const QPoint onBar = bottomBar->mapToScene(QPointF(bottomBar->width() / 2, 4)).toPoint();
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        // The pointer comes onto the panel and stays; the test clears `moved` by hand, as the hide of the bars does, to stand for a pointer parked there since before the bars went
        QTest::mouseMove(ui.window, onBar);
        QTRY_VERIFY(osd->isVisible());
        QVERIFY(pointer->property("moved").toBool());
        QVERIFY(pointer->setProperty("moved", false));
        QTRY_VERIFY(!osd->isVisible());
        // A pause brings the bars up, the pointer is still on their place, and the resume lets them go
        stub.paused = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(600);
        QVERIFY(osd->isVisible());
        stub.paused = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!osd->isVisible());
        QVERIFY(!pointer->property("moved").toBool());
        // The pointer moving onto the panel holds them as long as it stays
        QTest::mouseMove(ui.window, onVideo);
        QTest::mouseMove(ui.window, onBar);
        QTRY_VERIFY(osd->isVisible());
        stub.paused = true;
        Q_EMIT stub.changed();
        stub.paused = false;
        Q_EMIT stub.changed();
        QTest::qWait(900);
        QVERIFY(osd->isVisible());
        QTest::mouseMove(ui.window, onVideo);
        QTRY_VERIFY(!osd->isVisible());
    }

    // A pointer parked on the place of the bottom panel before the player opens, as a mouse left there during a remote play, does not hold the bars
    void playerPointerParkedBeforeThePageOpensDoesNotHoldTheBars()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *first = openPlayer(ui, stub);
        QVERIFY(first);
        QQuickItem *firstBar = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(firstBar);
        const QPoint onBar = firstBar->mapToScene(QPointF(firstBar->width() / 2, 4)).toPoint();
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.window->property("playbackMode").toString(), QStringLiteral("mini"));
        QTest::mouseMove(ui.window, onBar);
        QVERIFY(QMetaObject::invokeMethod(ui.window, "expandPlayer"));
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.currentDetails()) && page != first
                    && page->objectName() == QStringLiteral("playerPage")
                    && page->property("isShowing").toBool());
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QObject *pointer = page->findChild<QObject *>(QStringLiteral("playerPointer"));
        QQuickItem *osd = page->findChild<QQuickItem *>(QStringLiteral("playerOsd"));
        QVERIFY(timer && pointer && osd);
        QVERIFY(osd->isVisible());
        timer->setProperty("interval", 300);
        QTRY_VERIFY(!osd->isVisible());
        QVERIFY(!pointer->property("moved").toBool());
        // The pointer hides with them, from the place of a panel as from the video
        QTRY_COMPARE(ui.window->cursor().shape(), Qt::BlankCursor);
        // A real move onto the panel holds them again
        QTest::mouseMove(ui.window, onBar + QPoint(1, 0));
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(700);
        QVERIFY(osd->isVisible());
    }

    // A dialog of the player keeps the pointer, over it and over the shade around it, while the bars go behind it
    void playerPointerStaysOverADialogOfThePlayer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && osd);
        timer->setProperty("interval", 300);
        QObject *menu = ui.popup(QStringLiteral("playerSubtitlesMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *searchEntry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSubtitlesMenu"))) {
            if (item->objectName() == QLatin1String("playerSearchOnline"))
                searchEntry = item;
        }
        QVERIFY(searchEntry);
        stub.canManageSubtitles = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(searchEntry->isVisible());
        QVERIFY(QMetaObject::invokeMethod(searchEntry, "click"));
        QObject *dialog = ui.popup(QStringLiteral("subtitleSearchDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        // The second place is on the shade, beside the dialog
        QVERIFY(dialog->property("x").toReal() > 4);
        for (const QPoint at : {QPoint(ui.window->width() / 2, ui.window->height() / 2),
                                QPoint(4, ui.window->height() / 2)}) {
            QTest::mouseMove(ui.window, at + QPoint(1, 1));
            QTest::mouseMove(ui.window, at);
            QTRY_VERIFY(!osd->isVisible());
            QTest::qWait(100);
            QVERIFY(ui.window->cursor().shape() != Qt::BlankCursor);
        }
    }

    // Space is no activity: the pause shows the bars, and after the resume only the short wait is left
    void playerSpaceDoesNotWakeTheBarsButItsPauseShowsThem()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QObject *release = page->findChild<QObject *>(QStringLiteral("playerChromeReleaseTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && release && osd);
        timer->setProperty("interval", 300);
        release->setProperty("interval", 200);
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
        // The full time of the bars is long: only the short wait can hide them after the resume
        timer->setProperty("interval", 20000);
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Space);
        QCOMPARE(stub.calls, QStringList({QStringLiteral("togglePause")}));
        QVERIFY(stub.paused);
        QVERIFY(!timer->property("running").toBool());
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(600);
        QVERIFY(osd->isVisible());
        QTest::keyClick(ui.window, Qt::Key_Space);
        QVERIFY(!stub.paused);
        QVERIFY(!timer->property("running").toBool());
        QTRY_VERIFY(!osd->isVisible());
        // Another key does wake them
        QTest::keyClick(ui.window, Qt::Key_M);
        QTRY_VERIFY(osd->isVisible());
        QVERIFY(timer->property("running").toBool());
    }

    // The time of the bars at the start does not pass while the item loads (the server's answer, then mpv opening the file): a timer that fired then runs again once the video plays
    void playerBarsHideAfterASlowLoadOnceTheVideoPlays()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && osd);
        QVERIFY(stub.active);
        stub.loading = true;
        Q_EMIT stub.changed();
        timer->setProperty("interval", 300);
        restPointerOnVideo(ui);
        QTest::qWait(700);
        QVERIFY(page->property("showChrome").toBool());
        QVERIFY(osd->isVisible());
        stub.loading = false;
        Q_EMIT stub.changed();
        QVERIFY(timer->property("running").toBool());
        QTRY_VERIFY(!page->property("showChrome").toBool());
        QTRY_VERIFY(!osd->isVisible());
    }

    // Between two items of a cast, casting is false while the server negotiates the stream for the device: the chosen device keeps the bars up through it, and they go once the cast ends
    void playerBarsStayThroughTheGapBetweenTwoItemsOfACast()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QObject *release = page->findChild<QObject *>(QStringLiteral("playerChromeReleaseTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && release && osd);
        timer->setProperty("interval", 300);
        release->setProperty("interval", 200);
        restPointerOnVideo(ui);
        stub.castTargetId = QStringLiteral("uuid:tv");
        stub.castTargetName = QStringLiteral("Living room");
        stub.casting = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(osd->isVisible());
        QTest::qWait(700);
        QVERIFY(osd->isVisible());
        // The next item: the device is still chosen while the server negotiates its stream; the controller also reports a load then, left out here so the chosen device alone holds the bars
        stub.casting = false;
        Q_EMIT stub.changed();
        QVERIFY(page->property("barsHeld").toBool());
        QTest::qWait(700);
        QVERIFY(osd->isVisible());
        stub.casting = true;
        Q_EMIT stub.changed();
        QTest::qWait(700);
        QVERIFY(osd->isVisible());
        // The cast ends here: nothing holds the bars any more
        stub.casting = false;
        stub.castTargetId.clear();
        Q_EMIT stub.changed();
        QTRY_VERIFY(!osd->isVisible());
    }

    void playerClickPausesSoonAndDoubleClickTogglesFullScreenWithoutAPause()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *wait = page->findChild<QObject *>(QStringLiteral("playerClickPauseTimer"));
        QVERIFY(wait);
        QVERIFY(wait->property("interval").toInt()
                < QGuiApplication::styleHints()->mouseDoubleClickInterval());
        // Each run of clicks lands somewhere else, so it never joins the run before it
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        const QPoint elsewhere = onVideo + QPoint(80, 0);
        const QPoint thirdPlace = onVideo - QPoint(80, 0);
        // One click pauses after the short wait, and only once
        restPointerOnVideo(ui);
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo);
        QCOMPARE(stub.calls.count(QStringLiteral("togglePause")), 0);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        QVERIFY(stub.paused);
        // A double click toggles full screen and never touches the pause
        stub.calls.clear();
        QTest::mouseDClick(ui.window, Qt::LeftButton, Qt::NoModifier, elsewhere);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTest::qWait(400);
        QCOMPARE(stub.calls.count(QStringLiteral("togglePause")), 0);
        QVERIFY(stub.paused);
        // A slower double click, its first click paused already: the pause is put back with the full screen
        const int interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
        timedClick(ui.window, thirdPlace, 1'000'000);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        QVERIFY(!stub.paused);
        timedClick(ui.window, thirdPlace, 1'000'000 + interval - 50);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QCOMPARE(stub.calls.count(QStringLiteral("togglePause")), 2);
        QVERIFY(stub.paused);
        stub.calls.clear();
        // A click on a bar beside its controls is not a click on the video, once the bars are laid out for the window again
        QQuickItem *bottomBar = ui.item(QStringLiteral("playerBottomBar"));
        QVERIFY(bottomBar);
        QTRY_VERIFY(bottomBar->mapToScene(QPointF(0, bottomBar->height())).y()
                    <= ui.window->height());
        const QPoint onBar = bottomBar->mapToScene(QPointF(bottomBar->width() / 2, 4)).toPoint();
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onBar);
        QTest::mouseDClick(ui.window, Qt::LeftButton, Qt::NoModifier, onBar);
        QTest::qWait(400);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        // A click that closes a menu is spent on the menu
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(400);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        // Nothing to pause while the item opens
        stub.loading = true;
        Q_EMIT stub.changed();
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo + QPoint(20, 0));
        QTest::qWait(400);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        stub.loading = false;
        Q_EMIT stub.changed();
        // The bars stay up while paused: playing again lets them hide
        stub.paused = false;
        Q_EMIT stub.changed();
        // A tap on a touch screen only shows the bars
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(timer && osd);
        restPointerOnVideo(ui);
        timer->setProperty("interval", 300);
        QTRY_VERIFY(!osd->isVisible());
        QPointingDevice *touch = QTest::createTouchDevice();
        QTest::touchEvent(ui.window, touch).press(0, onVideo);
        QTest::touchEvent(ui.window, touch).release(0, onVideo);
        QTRY_VERIFY(osd->isVisible());
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
    }

    // Click Video to Play/Pause off: a click only shows the bars, and a double click still toggles full screen; on again, a click pauses at once
    void playerClickPausesNothingWhenTheSettingIsOff()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        ui.settings.setValue(QStringLiteral("main"), QStringLiteral("clickToPlayPause"), false);
        QTRY_VERIFY(!ui.window->property("clickToPlayPause").toBool());
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        restPointerOnVideo(ui);
        stub.calls.clear();
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo);
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 100);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        QTest::mouseDClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo + QPoint(80, 0));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QTest::qWait(400);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        ui.settings.setValue(QStringLiteral("main"), QStringLiteral("clickToPlayPause"), true);
        QTRY_VERIFY(ui.window->property("clickToPlayPause").toBool());
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, onVideo - QPoint(80, 0));
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
    }

    void playerRightClickOpensTheContextMenuAtThePointerAndPausesNothing()
    {
        PlayerStub stub;
        stub.hasPrevious = true;
        stub.hasNext = true;
        stub.audioTracks = {QVariantMap{{QStringLiteral("id"), 1},
                                        {QStringLiteral("name"), QStringLiteral("English")},
                                        {QStringLiteral("selected"), true}},
                            QVariantMap{{QStringLiteral("id"), 2},
                                        {QStringLiteral("name"), QStringLiteral("Italian")},
                                        {QStringLiteral("selected"), false}}};
        stub.subtitleTracks = {QVariantMap{{QStringLiteral("id"), 3},
                                           {QStringLiteral("name"), QStringLiteral("English")},
                                           {QStringLiteral("selected"), false}}};
        stub.externalSubtitles = {QVariantMap{{QStringLiteral("index"), 4},
                                              {QStringLiteral("name"), QStringLiteral("French")}}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QVERIFY(menu);
        restPointerOnVideo(ui);
        const QPoint at(ui.window->width() / 3, ui.window->height() / 3);
        QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, at);
        QTRY_VERIFY(menu->property("opened").toBool());
        // At the pointer, in the coordinates of the item the menu belongs to (the page's content, which reaches up under the header)
        const auto *frame = menu->property("parent").value<QQuickItem *>();
        QVERIFY(frame);
        const QPointF origin = frame->mapFromScene(QPointF(at));
        QVERIFY(qAbs(menu->property("x").toReal() - origin.x()) <= 1);
        // At the pointer, moved up only as far as a menu taller than the room below it must go to stay in the window
        const qreal top = menu->property("y").toReal();
        QVERIFY2(qAbs(top - origin.y()) <= 1
                     || (top < origin.y()
                         && top + menu->property("height").toReal() <= frame->height() + 1),
                 qPrintable(QStringLiteral("menu at %1, pointer at %2").arg(top).arg(origin.y())));
        // The right click neither pauses nor arms the single click's wait
        QTest::qWait(400);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);
        // The entries, separators aside: the bars' controls, the two track menus, the window, the mini player, then every entry of More Actions, the lock included
        QStringList entries;
        for (int i = 0; i < menu->property("count").toInt(); ++i) {
            QQuickItem *entry = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem *, entry),
                                      Q_ARG(int, i));
            if (entry && entry->isVisible() && !entry->inherits("QQuickMenuSeparator"))
                entries << entry->property("text").toString();
        }
        QCOMPARE(entries,
                 QStringList({QStringLiteral("Pause"), QStringLiteral("Previous"),
                              QStringLiteral("Next"), QStringLiteral("Audio"),
                              QStringLiteral("Subtitles"), QStringLiteral("Full Screen Mode"),
                              QStringLiteral("Show Mini Player"), QStringLiteral("More Actions")}));
        QObject *contextMore = ui.popup(QStringLiteral("playerContextMoreMenu"));
        QVERIFY(contextMore);
        QVERIFY(contextMore->findChild<QQuickItem *>(QStringLiteral("playerContextMoreLockItem")));
        // The track submenus list what the bars' menus list
        for (const auto &[bar, context] :
             {std::pair{QStringLiteral("playerAudioMenu"),
                        QStringLiteral("playerContextAudioMenu")},
              std::pair{QStringLiteral("playerSubtitlesMenu"),
                        QStringLiteral("playerContextSubtitlesMenu")}}) {
            QObject *barMenu = ui.popup(bar);
            QObject *contextSub = ui.popup(context);
            QVERIFY2(barMenu && contextSub, qPrintable(bar));
            QTRY_COMPARE(contextSub->property("count").toInt(), barMenu->property("count").toInt());
            QVERIFY(contextSub->property("count").toInt() >= 2);
        }
        QVERIFY(Ui::closeMenu(menu));
        // A left click still pauses, once the one that closed the menu is over
        QTest::qWait(QGuiApplication::styleHints()->mouseDoubleClickInterval() + 50);
        QTest::mouseClick(ui.window, Qt::LeftButton, Qt::NoModifier, at);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
    }

    void playerContextMenuEntriesDoWhatTheBarsDo()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QQuickItem *overlay = ui.item(QStringLiteral("playbackInfoOverlay"));
        QVERIFY(menu && overlay);
        const auto choose = [&](const char *name) {
            QVERIFY(QMetaObject::invokeMethod(menu, "open"));
            QTRY_VERIFY(menu->property("opened").toBool());
            QObject *entry = menu->findChild<QObject *>(QString::fromLatin1(name));
            if (!entry)
                entry = page->findChild<QObject *>(QString::fromLatin1(name));
            QVERIFY2(entry, name);
            QVERIFY(QMetaObject::invokeMethod(entry, "click"));
            QTRY_VERIFY(!menu->property("visible").toBool());
        };
        choose("playerContextPauseItem");
        if (QTest::currentTestFailed())
            return;
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        choose("playerContextMorePlaybackInfoItem");
        if (QTest::currentTestFailed())
            return;
        QTRY_VERIFY(overlay->isVisible());
        choose("playerContextFullScreenItem");
        if (QTest::currentTestFailed())
            return;
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
    }

    void playerMenuKeyAndShiftF10OpenTheContextMenuAtTheCentre()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QVERIFY(menu);
        const std::pair<Qt::Key, Qt::KeyboardModifiers> keys[] = {{Qt::Key_Menu, Qt::NoModifier},
                                                                  {Qt::Key_F10, Qt::ShiftModifier}};
        // The centre of the item the menu belongs to: the page's content, which spans the window
        const auto *frame = menu->property("parent").value<QQuickItem *>();
        QVERIFY(frame);
        for (const auto &[key, modifiers] : keys) {
            QTest::keyClick(ui.window, key, modifiers);
            QTRY_VERIFY(menu->property("opened").toBool());
            QVERIFY(qAbs(menu->property("x").toReal() - frame->width() / 2) <= 1);
            // At the centre, moved up only as far as a menu taller than the room below it must go to stay in the window
            const qreal top = menu->property("y").toReal();
            QVERIFY2(qAbs(top - frame->height() / 2) <= 1
                         || (top < frame->height() / 2
                             && top + menu->property("height").toReal() <= frame->height() + 1),
                     qPrintable(QString::number(top)));
            QVERIFY(Ui::closeMenu(menu));
        }
        // F10 alone is no menu key
        QTest::keyClick(ui.window, Qt::Key_F10);
        QTest::qWait(200);
        QVERIFY(!menu->property("visible").toBool());
    }

    void playerContextMenuKeepsTheBarsUpWhileOpenAndLetsThemGoAfterIt()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QObject *menu = ui.popup(QStringLiteral("playerContextMenu"));
        QVERIFY(timer && osd && menu);
        timer->setProperty("interval", 300);
        restPointerOnVideo(ui);
        QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier,
                          QPoint(ui.window->width() / 3, ui.window->height() / 3));
        QTRY_VERIFY(menu->property("opened").toBool());
        QTest::qWait(800);
        QVERIFY(osd->isVisible());
        QVERIFY(Ui::closeMenu(menu));
        restPointerOnVideo(ui);
        QTRY_VERIFY(!osd->isVisible());
    }

    void playerDoubleClickDoesNotTogglePauseWhenTheFirstClickChangedNothing()
    {
        PlayerStub stub;
        stub.pauseChangesNothing = true;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        const QPoint onVideo(ui.window->width() / 2, ui.window->height() / 2);
        restPointerOnVideo(ui);
        // A slow double click whose first click asked for a pause that did not happen: nothing to put back
        const int interval = QGuiApplication::styleHints()->mouseDoubleClickInterval();
        timedClick(ui.window, onVideo, 1'000'000);
        QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        timedClick(ui.window, onVideo, 1'000'000 + interval - 50);
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        QCOMPARE(stub.calls.count(QStringLiteral("togglePause")), 1);
        QVERIFY(!stub.paused);
    }

    void playerPlaybackInfoOverlayOpensFromTheMenuAndShowsTheInfo()
    {
        PlayerStub stub;
        stub.info = {{QStringLiteral("playMethod"), QStringLiteral("Transcode")},
                     {QStringLiteral("streamType"), QStringLiteral("HLS")},
                     {QStringLiteral("protocol"), QStringLiteral("https")},
                     {QStringLiteral("videoWidth"), 1920},
                     {QStringLiteral("videoHeight"), 1080},
                     {QStringLiteral("droppedFrames"), 3},
                     {QStringLiteral("decoderDroppedFrames"), 0},
                     {QStringLiteral("hwdec"), QStringLiteral("vaapi")},
                     {QStringLiteral("targetVideoCodec"), QStringLiteral("h264")},
                     {QStringLiteral("targetAudioCodec"), QStringLiteral("aac")},
                     {QStringLiteral("transcodeReasons"),
                      QStringList{QStringLiteral("VideoCodecNotSupported"),
                                  QStringLiteral("NoSuchReasonYet"),
                                  QStringLiteral("AudioChannelsNotSupported")}},
                     // Remote text is shown as it is, never as markup
                     {QStringLiteral("container"), QStringLiteral("<b>mkv</b> &amp; <img src=x>")},
                     {QStringLiteral("sizeBytes"), qint64(3) * 1024 * 1024 * 1024},
                     {QStringLiteral("bitrate"), 8500000},
                     {QStringLiteral("videoCodec"), QStringLiteral("hevc")},
                     {QStringLiteral("videoProfile"), QStringLiteral("Main 10")},
                     {QStringLiteral("videoLevel"), 120},
                     {QStringLiteral("videoBitrate"), 7000000},
                     {QStringLiteral("videoFps"), 23.976},
                     {QStringLiteral("videoBitDepth"), 10},
                     {QStringLiteral("videoPixelFormat"), QStringLiteral("yuv420p10le")},
                     {QStringLiteral("videoRange"), QStringLiteral("HDR10")},
                     {QStringLiteral("colorSpace"), QStringLiteral("bt2020nc")},
                     {QStringLiteral("colorPrimaries"), QStringLiteral("bt2020")},
                     {QStringLiteral("colorTransfer"), QStringLiteral("smpte2084")},
                     {QStringLiteral("audioCodec"), QStringLiteral("eac3")},
                     {QStringLiteral("audioChannels"), 6},
                     {QStringLiteral("audioBitrate"), 640000},
                     {QStringLiteral("audioSampleRate"), 48000}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        // The bars stay up while the menu is worked, whatever the speed of the machine
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        timer->setProperty("interval", 60000);
        QQuickItem *overlay = ui.item(QStringLiteral("playbackInfoOverlay"));
        QVERIFY(overlay);
        QVERIFY(!overlay->isVisible());
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        QObject *entry = menu->findChild<QObject *>(QStringLiteral("playerPlaybackInfoItem"));
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Playback Info"));
        QVERIFY(entry->property("checkable").toBool());
        QVERIFY(!entry->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(overlay->isVisible());
        QTRY_VERIFY(entry->property("checked").toBool());
        QTRY_VERIFY(!menu->property("visible").toBool());

        const auto value = [&ui](const QString &key) -> QString {
            const QQuickItem *label = ui.item(QStringLiteral("playbackInfoValue_") + key);
            return label ? label->property("text").toString() : QStringLiteral("<no row>");
        };
        // The sections and rows of the stub's answer, each as plain text
        QTRY_COMPARE(value(QStringLiteral("player")), QStringLiteral("mpv (Transcoding)"));
        QCOMPARE(value(QStringLiteral("streamType")), QStringLiteral("HLS (https)"));
        const QQuickItem *video = ui.item(QStringLiteral("videoRenderer"));
        QVERIFY(video);
        QCOMPARE(value(QStringLiteral("sizes")),
                 QStringLiteral("%1\u00d7%2 / 1920\u00d71080")
                     .arg(qRound(video->width() * ui.window->devicePixelRatio()))
                     .arg(qRound(video->height() * ui.window->devicePixelRatio())));
        QCOMPARE(value(QStringLiteral("hwdec")), QStringLiteral("vaapi"));
        // Offscreen the desktop offers no HDR output: the row says Off and why
        QVERIFY2(value(QStringLiteral("hdrOutput")).startsWith(QStringLiteral("Off")),
                 qPrintable(value(QStringLiteral("hdrOutput"))));
        QCOMPARE(ui.item(QStringLiteral("playbackInfoValue_hdrOutput"))
                     ->parentItem()
                     ->childItems()
                     .constFirst()
                     ->property("text")
                     .toString(),
                 QStringLiteral("HDR output"));
        QCOMPARE(value(QStringLiteral("dropped")), QStringLiteral("3"));
        QCOMPARE(value(QStringLiteral("decoderDropped")), QStringLiteral("0"));
        QCOMPARE(ui.item(QStringLiteral("playbackInfoValue_decoderDropped"))
                     ->parentItem()
                     ->childItems()
                     .constFirst()
                     ->property("text")
                     .toString(),
                 QStringLiteral("Frames dropped by the decoder"));
        QVERIFY(ui.item(QStringLiteral("playbackInfoSection_transcoding")));
        QCOMPARE(ui.item(QStringLiteral("playbackInfoSectionTitle_playback"))
                     ->property("text")
                     .toString(),
                 QStringLiteral("Playback Info"));
        QCOMPARE(ui.item(QStringLiteral("playbackInfoSectionTitle_transcoding"))
                     ->property("text")
                     .toString(),
                 QStringLiteral("Transcoding Info"));
        QCOMPARE(
            ui.item(QStringLiteral("playbackInfoSectionTitle_media"))->property("text").toString(),
            QStringLiteral("Original Media Info"));
        QCOMPARE(value(QStringLiteral("targetCodecs")), QStringLiteral("h264, aac"));
        // A known reason is a sentence, an unknown name is left out
        QCOMPARE(value(QStringLiteral("reasons")),
                 QStringLiteral("The video codec is not supported\n"
                                "The number of audio channels is not supported"));
        const QString container = value(QStringLiteral("container"));
        QVERIFY2(container.startsWith(QStringLiteral("<b>mkv</b> &amp; <img src=x>")),
                 qPrintable(container));
        QVERIFY2(container.contains(QStringLiteral("GiB")), qPrintable(container));
        QVERIFY2(container.contains(QStringLiteral("Mbps")), qPrintable(container));
        QCOMPARE(value(QStringLiteral("videoCodec")), QStringLiteral("hevc"));
        const QString videoAttributes = value(QStringLiteral("videoAttributes"));
        QVERIFY2(videoAttributes.startsWith(QStringLiteral("Main 10 \u00b7 Lv 120")),
                 qPrintable(videoAttributes));
        QVERIFY2(videoAttributes.contains(QStringLiteral("fps")), qPrintable(videoAttributes));
        QVERIFY(value(QStringLiteral("videoBitDepth")).contains(QStringLiteral("yuv420p10le")));
        QVERIFY(value(QStringLiteral("videoBitDepth")).contains(QStringLiteral("HDR10")));
        QVERIFY(value(QStringLiteral("videoColors")).contains(QStringLiteral("smpte2084")));
        QCOMPARE(value(QStringLiteral("audioCodec")), QStringLiteral("eac3"));
        const QString audioAttributes = value(QStringLiteral("audioAttributes"));
        QVERIFY2(audioAttributes.contains(QStringLiteral("6 Ch"))
                     && audioAttributes.contains(QStringLiteral("640 kbps"))
                     && audioAttributes.contains(QStringLiteral("Hz")),
                 qPrintable(audioAttributes));
        // Every text of the panel is plain text
        int labels = 0;
        const auto inButton = [overlay](const QQuickItem *item) {
            for (; item && item != overlay; item = item->parentItem()) {
                if (item->inherits("QQuickAbstractButton"))
                    return true;
            }
            return false;
        };
        for (const QQuickItem *item : allItems(overlay)) {
            if (!item->isVisible() || !item->inherits("QQuickText") || inButton(item))
                continue;
            ++labels;
            QVERIFY2(showsPlainText(item), qPrintable(item->property("text").toString()));
        }
        QVERIFY(labels > 10);
        // The panel sits at the top left, inside the window and clear of the bottom bar
        const QRectF area = overlay->mapRectToScene(overlay->boundingRect());
        QVERIFY(area.left() >= 0 && area.right() <= ui.window->width());
        QVERIFY(area.bottom() <= ui.item(QStringLiteral("playerBottomBar"))
                                     ->mapRectToScene(QRectF(0, 0, 1, 1))
                                     .top());

        // It reads the player again every second while it shows
        stub.info.insert(QStringLiteral("droppedFrames"), 7);
        QTRY_COMPARE(value(QStringLiteral("dropped")), QStringLiteral("7"));
        // Without a transcode there is no transcoding section, and the method says so
        stub.info.insert(QStringLiteral("playMethod"), QStringLiteral("DirectPlay"));
        QTRY_COMPARE(value(QStringLiteral("player")), QStringLiteral("mpv (Direct Play)"));
        QTRY_VERIFY(!ui.item(QStringLiteral("playbackInfoSection_transcoding")));
        // Hardware decoding off and rows without a value are left out, the unknown hardware decoder among them
        stub.info.insert(QStringLiteral("hwdec"), QStringLiteral("no"));
        stub.info.remove(QStringLiteral("audioCodec"));
        QTRY_COMPARE(value(QStringLiteral("hwdec")), QStringLiteral("Off"));
        QTRY_VERIFY(!ui.item(QStringLiteral("playbackInfoValue_audioCodec")));
        stub.info.remove(QStringLiteral("hwdec"));
        QTRY_VERIFY(!ui.item(QStringLiteral("playbackInfoValue_hwdec")));

        // A resize changes the sizes row alone: the rows are not built again
        const QPointer<QQuickItem> playerRow = ui.item(QStringLiteral("playbackInfoValue_player"));
        QVERIFY(playerRow);
        const QString sizes = value(QStringLiteral("sizes"));
        QVERIFY(ui.opensWindowOfWidth(1100));
        QTRY_VERIFY(value(QStringLiteral("sizes")) != sizes);
        QCOMPARE(ui.item(QStringLiteral("playbackInfoValue_player")), playerRow.data());
        // The panel scrolls with a bar of its own and is a pane with a name
        bool scrollBar = false;
        for (const QQuickItem *item : allItems(overlay))
            scrollBar = scrollBar || item->inherits("QQuickScrollBar");
        QVERIFY(scrollBar);
        QCOMPARE(accessibleNameOf(overlay), QStringLiteral("Playback Info"));

        // A click on the panel is not a click on the video
        stub.calls.clear();
        QTest::mouseClick(
            ui.window, Qt::LeftButton, Qt::NoModifier,
            overlay->mapToScene(QPointF(overlay->width() / 2, overlay->height() - 2)).toPoint());
        QTest::qWait(100);
        QVERIFY(!stub.calls.contains(QStringLiteral("togglePause")));

        // It stays when the bars go
        QQuickItem *osd = ui.item(QStringLiteral("playerOsd"));
        QVERIFY(osd);
        restPointerOnVideo(ui);
        timer->setProperty("interval", 300);
        QTRY_VERIFY(!osd->isVisible());
        QTest::qWait(300);
        QVERIFY(overlay->isVisible());

        // The close button has an accessible name and closes it, and the player stays
        QQuickItem *close = ui.item(QStringLiteral("playbackInfoCloseButton"));
        QVERIFY(close && close->isVisible());
        QCOMPARE(close->property("text").toString(), QStringLiteral("Close Playback Info"));
        QCOMPARE(close->property("display").toInt(), 0);
        ui.clickCenter(close);
        QTRY_VERIFY(!overlay->isVisible());
        QCOMPARE(ui.currentDetails(), page);
        QObject *infoTimer = overlay->findChild<QObject *>(QStringLiteral("playbackInfoTimer"));
        QVERIFY(infoTimer);
        QVERIFY(!infoTimer->property("running").toBool());
    }

    // The panel has a scrolling area of its own that takes Tab, and its keys move it only when the rows overflow: otherwise they go on to the player
    void playerPlaybackInfoScrollsWithTheKeysOnlyWhenTheRowsOverflow()
    {
        PlayerStub stub;
        stub.info = {{QStringLiteral("playMethod"), QStringLiteral("Transcode")},
                     {QStringLiteral("streamType"), QStringLiteral("HLS")},
                     {QStringLiteral("protocol"), QStringLiteral("https")},
                     {QStringLiteral("hwdec"), QStringLiteral("vaapi")},
                     {QStringLiteral("targetVideoCodec"), QStringLiteral("h264")},
                     {QStringLiteral("targetAudioCodec"), QStringLiteral("aac")},
                     {QStringLiteral("transcodeReasons"),
                      QStringList{QStringLiteral("VideoCodecNotSupported"),
                                  QStringLiteral("AudioChannelsNotSupported")}},
                     {QStringLiteral("container"), QStringLiteral("mkv")},
                     {QStringLiteral("videoCodec"), QStringLiteral("hevc")},
                     {QStringLiteral("videoProfile"), QStringLiteral("Main 10")},
                     {QStringLiteral("videoRange"), QStringLiteral("HDR10")},
                     {QStringLiteral("audioCodec"), QStringLiteral("eac3")},
                     {QStringLiteral("audioChannels"), 6}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        timer->setProperty("interval", 60000);
        QQuickItem *overlay = ui.item(QStringLiteral("playbackInfoOverlay"));
        QVERIFY(overlay);
        QVERIFY(page->setProperty("playbackInfoShown", true));
        QTRY_VERIFY(overlay->isVisible());
        QTRY_VERIFY(ui.item(QStringLiteral("playbackInfoSection_media")));
        QQuickItem *flick = nullptr;
        for (QQuickItem *item : allItems(overlay)) {
            if (item->inherits("QQuickFlickable"))
                flick = item;
        }
        QVERIFY(flick);

        // A window that is short for the rows: the area scrolls and takes Tab
        ui.window->resize(1000, 320);
        QTRY_VERIFY(flick->property("scrollable").toBool());
        QVERIFY(flick->property("activeFocusOnTab").toBool());
        QVERIFY(QMetaObject::invokeMethod(flick, "forceActiveFocus"));
        QTRY_VERIFY(flick->hasActiveFocus());
        stub.calls.clear();
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QVERIFY(flick->property("contentY").toReal() > 0);
        const qreal line = flick->property("contentY").toReal();
        QTest::keyClick(ui.window, Qt::Key_Down);
        QVERIFY(flick->property("contentY").toReal() > line);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QCOMPARE(flick->property("contentY").toReal(), line);
        QTest::keyClick(ui.window, Qt::Key_PageDown);
        QVERIFY(flick->property("contentY").toReal() > line);
        QTest::keyClick(ui.window, Qt::Key_PageUp);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        // The panel took every one of them: the player did not seek or change the chapter
        QVERIFY2(stub.calls.isEmpty(), qPrintable(stub.calls.join(QLatin1Char(','))));

        // A window tall enough for all of it while the area has the focus: its keys are the player's, and it stops taking Tab once the focus has left
        ui.window->resize(1000, 1600);
        QTRY_VERIFY(!flick->property("scrollable").toBool());
        QVERIFY(flick->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("seekRelative -60")));
        QCOMPARE(flick->property("contentY").toReal(), 0.0);
        QTest::keyClick(ui.window, Qt::Key_Tab);
        QTRY_VERIFY(!flick->hasActiveFocus());
        QTRY_VERIFY(!flick->property("activeFocusOnTab").toBool());
    }

    // The Video Enhancement submenu: Deband, then one entry per shader file with its name as plain text, read again each time it opens; none says so
    void playerEnhancementMenuListsTheShadersAndSwitchesThem()
    {
        PlayerStub stub;
        const QString hostile = QStringLiteral("<b>Grain</b> &Sharpen");
        stub.shaders = {QVariantMap{{QStringLiteral("file"), QStringLiteral("a.glsl")},
                                    {QStringLiteral("name"), hostile}},
                        QVariantMap{{QStringLiteral("file"), QStringLiteral("b.hook")},
                                    {QStringLiteral("name"), QStringLiteral("Upscale")}}};
        stub.activeShaders = {QStringLiteral("a.glsl")};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        QObject *more = ui.popup(QStringLiteral("playerMoreMenu"));
        QObject *menu = ui.popup(QStringLiteral("playerEnhancementMenu"));
        QVERIFY(more && menu);
        QVERIFY(QMetaObject::invokeMethod(more, "open"));
        QTRY_VERIFY(more->property("opened").toBool());
        QQuickItem *entry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerMoreMenu"))) {
            if (item->property("subMenu").value<QObject *>() == menu) {
                entry = item;
                break;
            }
        }
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Video Enhancement"));
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        // The menu asked the player to read the folder and the flag again
        QVERIFY(stub.calls.contains(QStringLiteral("refreshEnhancements")));
        QQuickItem *deband = menu->findChild<QQuickItem *>(QStringLiteral("playerDeband"));
        QVERIFY(deband && deband->property("checkable").toBool());
        QVERIFY(!deband->property("checked").toBool());
        QQuickItem *none = menu->findChild<QQuickItem *>(QStringLiteral("playerNoShaders"));
        QVERIFY(none);
        QVERIFY(!none->isVisible());
        QQuickItem *grain = nullptr;
        QQuickItem *upscale = nullptr;
        QTRY_VERIFY((grain = menu->findChild<QQuickItem *>(QStringLiteral("playerShader_0")))
                    != nullptr);
        QTRY_VERIFY((upscale = menu->findChild<QQuickItem *>(QStringLiteral("playerShader_1")))
                    != nullptr);
        // The names are plain text, the active one is checked, and the entries come after the Deband entry
        QCOMPARE(grain->property("plainText").toString(), hostile);
        QCOMPARE(upscale->property("plainText").toString(), QStringLiteral("Upscale"));
        QVERIFY(grain->property("checked").toBool());
        QVERIFY(!upscale->property("checked").toBool());
        QVERIFY(grain->y() > deband->y() && upscale->y() > grain->y());
        // Each one changes the player and shows what it answers
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(deband, "click"));
        QCOMPARE(stub.calls, QStringList{QStringLiteral("setDeband true")});
        QTRY_VERIFY(deband->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(upscale, "click"));
        QVERIFY(stub.calls.contains(QStringLiteral("setShader b.hook on")));
        // Switching one keeps the entries and moves the checks
        QTRY_VERIFY(upscale->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(grain, "click"));
        QVERIFY(stub.calls.contains(QStringLiteral("setShader a.glsl off")));
        QTRY_VERIFY(!grain->property("checked").toBool());
        QVERIFY(upscale->property("checked").toBool());
        QCOMPARE(menu->findChild<QQuickItem *>(QStringLiteral("playerShader_0")), grain);
        // A folder with nothing in it says so
        stub.shaders.clear();
        Q_EMIT stub.changed();
        QTRY_VERIFY(none->isVisible());
        QTRY_VERIFY(!menu->findChild<QQuickItem *>(QStringLiteral("playerShader_0")));
        // Not while casting
        stub.casting = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!menu->property("enabled").toBool());
    }

    // A file dropped on the player goes to the player, one at a time and whatever it is (the player says what is wrong with it); the Subtitles menu has the same way in; the shell answers the player with a notification, and an administrator is offered the upload
    void playerTakesADroppedSubtitleFileAndTheShellAnswers()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        const auto drop = [&](const QList<QUrl> &urls) {
            QMimeData mime;
            mime.setUrls(urls);
            const QPoint at(ui.window->width() / 2, ui.window->height() / 3);
            QDragEnterEvent enter(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(ui.window, &enter);
            QDropEvent dropped(at, Qt::CopyAction, &mime, Qt::LeftButton, Qt::NoModifier);
            QCoreApplication::sendEvent(ui.window, &dropped);
            return enter.isAccepted();
        };
        const QUrl srt = QUrl::fromLocalFile(QStringLiteral("/tmp/film.srt"));
        stub.calls.clear();
        QVERIFY(drop({srt}));
        QCOMPARE(stub.calls, QStringList{QStringLiteral("addSubtitleFile ") + srt.toString()});
        // Any file goes to the player, which says why it is wrong
        stub.calls.clear();
        const QUrl other = QUrl::fromLocalFile(QStringLiteral("/tmp/film.mkv"));
        QVERIFY(drop({other}));
        QCOMPARE(stub.calls, QStringList{QStringLiteral("addSubtitleFile ") + other.toString()});
        // Two files at once are refused by the page, which names the rule
        stub.calls.clear();
        drop({srt, other});
        QVERIFY(stub.calls.isEmpty());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Drop one subtitle file at a time")));
        // A drag that holds no file is not taken
        QMimeData text;
        text.setText(QStringLiteral("not a file"));
        QDragEnterEvent plain(QPoint(100, 100), Qt::CopyAction, &text, Qt::LeftButton,
                              Qt::NoModifier);
        QCoreApplication::sendEvent(ui.window, &plain);
        QVERIFY(!plain.isAccepted());
        // Nothing is taken while a renderer plays
        stub.casting = true;
        Q_EMIT stub.changed();
        stub.calls.clear();
        drop({srt});
        QVERIFY(stub.calls.isEmpty());
        stub.casting = false;
        Q_EMIT stub.changed();

        // The player's answers: a refusal says why, an added file says so, and an administrator is offered the upload
        Q_EMIT stub.subtitleFileRefused(
            QStringLiteral("The file is not an srt, ass, ssa, or vtt subtitle"));
        QTRY_VERIFY(
            ui.showsText(QStringLiteral("The file is not an srt, ass, ssa, or vtt subtitle")));
        Q_EMIT stub.subtitleFileAdded(QStringLiteral("film"), srt);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Subtitle added")));
        QVERIFY(!ui.showsText(QStringLiteral("Upload to Server…")));
        stub.uploadable = true;
        stub.title = QStringLiteral("<i>Some</i> Film");
        Q_EMIT stub.subtitleFileAdded(QStringLiteral("<b>film</b>"), srt);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Upload to Server…")));
        QVERIFY(ui.clickButton(QStringLiteral("Upload to Server…")));
        QObject *upload = ui.popup(QStringLiteral("uploadSubtitleDialog"));
        QTRY_VERIFY(upload && upload->property("opened").toBool());
        QCOMPARE(upload->property("fileTitle").toString(), QStringLiteral("<b>film</b>"));
        QCOMPARE(upload->property("itemId").toString(), stub.itemId);
        QCOMPARE(upload->property("itemName").toString(), QStringLiteral("<i>Some</i> Film"));
        // No answer is announced for an upload this dialog did not start
        QVERIFY(!upload->property("uploading").toBool());
        // The language is two or three letters or none; Upload waits for it
        QObject *language = ui.popup(QStringLiteral("uploadSubtitleLanguage"));
        QVERIFY(language);
        QVERIFY(language->setProperty("text", QStringLiteral("x1")));
        QTRY_VERIFY(!upload->property("languageValid").toBool());
        QObject *invalid = ui.popup(QStringLiteral("uploadSubtitleLanguageInvalid"));
        QVERIFY(invalid);
        QTRY_VERIFY(invalid->property("visible").toBool());
        QVERIFY(language->setProperty("text", QStringLiteral("nld")));
        QTRY_VERIFY(upload->property("languageValid").toBool());
        QTRY_VERIFY(!invalid->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(upload, "close"));
    }

    // The Subtitles menu has Add Subtitle File…, off while casting
    void theSubtitlesMenuOffersAddSubtitleFile()
    {
        PlayerStub stub;
        stub.subtitleTracks = {QVariantMap{{QStringLiteral("id"), 3},
                                           {QStringLiteral("name"), QStringLiteral("English")},
                                           {QStringLiteral("selected"), false}}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        QObject *menu = ui.popup(QStringLiteral("playerSubtitlesMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSubtitlesMenu"))) {
            if (item->objectName() == QLatin1String("playerAddFile"))
                entry = item;
        }
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Add Subtitle File…"));
        QVERIFY(entry->isEnabled());
        // The names of the tracks line up with the labels of the style's own entries, as the entry with an icon makes the style keep a column for it
        const auto labelX = [](QQuickItem *item, const QString &text) {
            for (QQuickItem *child : allItems(item)) {
                if (child->inherits("QQuickText")
                    && child->property("text").toString().contains(text))
                    return child->mapToScene(QPointF(0, 0)).x();
            }
            return -1.0;
        };
        QQuickItem *off = nullptr;
        QQuickItem *track = nullptr;
        for (QQuickItem *item : ui.menuItems(QStringLiteral("playerSubtitlesMenu"))) {
            if (item->objectName() == QLatin1String("playerSubtitlesOff"))
                off = item;
            else if (!item->property("plainText").toString().isEmpty())
                track = item;
        }
        QVERIFY(off && track);
        QTRY_VERIFY(labelX(track, QStringLiteral("English")) > 0);
        QCOMPARE(labelX(off, QStringLiteral("Off")), labelX(track, QStringLiteral("English")));
        stub.casting = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!entry->isEnabled());
    }

    // L loops the marked part, the period and the comma step a frame, Shift+I shows Playback Info and I alone still marks the start
    void playerLoopFrameStepAndInfoKeys()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        const auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            stub.calls.clear();
            QTest::keyClick(ui.window, key, modifiers);
        };
        press(Qt::Key_L);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("setClipLooping true")});
        press(Qt::Key_L);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("setClipLooping false")});
        press(Qt::Key_Period);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("frameStep")});
        press(Qt::Key_Comma);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("frameBackStep")});
        // I alone marks the start; with Shift it toggles Playback Info instead
        press(Qt::Key_I);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("markClipStart")});
        QVERIFY(!page->property("playbackInfoShown").toBool());
        press(Qt::Key_I, Qt::ShiftModifier);
        QVERIFY(stub.calls.isEmpty());
        QVERIFY(page->property("playbackInfoShown").toBool());
        press(Qt::Key_I, Qt::ShiftModifier);
        QVERIFY(!page->property("playbackInfoShown").toBool());
        // A file on this device has Playback Info too
        stub.localPlayback = true;
        Q_EMIT stub.changed();
        press(Qt::Key_I, Qt::ShiftModifier);
        QVERIFY(stub.calls.isEmpty());
        QVERIFY(page->property("playbackInfoShown").toBool());
        press(Qt::Key_I, Qt::ShiftModifier);
        QVERIFY(!page->property("playbackInfoShown").toBool());
        // and the entry of More Actions
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu && QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QObject *entry = menu->findChild<QObject *>(QStringLiteral("playerPlaybackInfoItem"));
        QVERIFY(entry && entry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    // Z and X step the subtitle delay, Shift in half seconds, Ctrl+- and Ctrl++ the audio delay and Ctrl+0 clears it; each says the new value over the picture, the limits are ten seconds, and a renderer takes none of it
    void playerDelayKeysStepTheDelaysAndSayTheValue()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        page->findChild<QObject *>(QStringLiteral("playerChromeTimer"))
            ->setProperty("interval", 600000);
        QQuickItem *notice = ui.item(QStringLiteral("playerVolumeNotice"));
        QVERIFY(notice && !notice->isVisible());
        const auto said = [&](const QString &label, double seconds) {
            return QStringLiteral("%1: %2 s").arg(label, QLocale().toString(seconds, 'f', 1));
        };
        const auto press = [&](Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
            stub.calls.clear();
            QTest::keyClick(ui.window, key, modifiers);
        };

        // The subtitles: Z earlier, X later, and the notice says where the delay is now
        stub.subtitleDelay = 0.3;
        Q_EMIT stub.changed();
        press(Qt::Key_X);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustSubtitleDelay 0.4")});
        QTRY_VERIFY(notice->isVisible());
        QCOMPARE(notice->property("text").toString(), said(QStringLiteral("Subtitle delay"), 0.4));
        QCOMPARE(notice->property("textFormat").toInt(), int(Qt::PlainText));
        press(Qt::Key_Z);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustSubtitleDelay 0.2")});
        press(Qt::Key_X, Qt::ShiftModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustSubtitleDelay 0.8")});
        press(Qt::Key_Z, Qt::ShiftModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustSubtitleDelay -0.2")});

        // The audio: Ctrl+- earlier, Ctrl++ and Ctrl+= later, Ctrl+0 back to none
        stub.audioDelay = 0.3;
        Q_EMIT stub.changed();
        press(Qt::Key_Minus, Qt::ControlModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustAudioDelay 0.2")});
        QCOMPARE(notice->property("text").toString(), said(QStringLiteral("Audio delay"), 0.2));
        press(Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustAudioDelay 0.4")});
        press(Qt::Key_Equal, Qt::ControlModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustAudioDelay 0.4")});
        press(Qt::Key_0, Qt::ControlModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustAudioDelay 0")});
        QCOMPARE(notice->property("text").toString(), said(QStringLiteral("Audio delay"), 0));
        // Ten seconds either way is the end
        stub.audioDelay = 9.95;
        stub.subtitleDelay = -9.8;
        Q_EMIT stub.changed();
        press(Qt::Key_Plus, Qt::ControlModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustAudioDelay 10")});
        press(Qt::Key_Z, Qt::ShiftModifier);
        QCOMPARE(stub.calls, QStringList{QStringLiteral("adjustSubtitleDelay -10")});

        // The notice goes away by itself, and the volume has its own words again
        QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible(), 5000);
        QVERIFY(QMetaObject::invokeMethod(page, "stepVolume", Q_ARG(QVariant, 1)));
        QTRY_VERIFY(notice->isVisible());
        QVERIFY2(notice->property("text").toString().startsWith(QStringLiteral("Volume")),
                 qPrintable(notice->property("text").toString()));
        QTRY_VERIFY_WITH_TIMEOUT(!notice->isVisible(), 5000);

        // A renderer has no such delay
        stub.casting = true;
        Q_EMIT stub.changed();
        press(Qt::Key_X);
        press(Qt::Key_Plus, Qt::ControlModifier);
        QTest::qWait(200);
        QVERIFY(!stub.calls.contains(QStringLiteral("adjustSubtitleDelay 0.1")));
        QVERIFY2(stub.calls.isEmpty(), qPrintable(stub.calls.join(QLatin1Char(','))));
        QVERIFY(!notice->isVisible());
    }

    // The delay entries of the AV Sync menu say the delay as the language writes it, and move it a step at a time within ten seconds
    void playerDelayEntriesUseTheLocaleAndStayWithinTenSeconds()
    {
        const QLocale previous;
        QLocale::setDefault(QLocale(QLocale::Italian, QLocale::Italy));
        const auto restore = qScopeGuard([&previous] { QLocale::setDefault(previous); });
        PlayerStub stub;
        stub.audioDelay = 0.5;
        stub.subtitleDelay = -1.5;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        timer->setProperty("interval", 60000);
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(menu);
        ui.clickCenter(ui.item(QStringLiteral("playerMoreButton")));
        QTRY_VERIFY(menu->property("opened").toBool());
        const auto entry = [menu](const QString &prefix) -> QObject * {
            for (QObject *child : menu->findChildren<QObject *>()) {
                if (child->property("text").toString().startsWith(prefix))
                    return child;
            }
            return nullptr;
        };
        const auto text = [&entry](const QString &prefix) {
            QObject *found = entry(prefix);
            return found ? found->property("text").toString() : QStringLiteral("<no entry>");
        };
        // A decimal comma with one digit, and the minus sign of the language
        QCOMPARE(text(QStringLiteral("Audio delay:")), QStringLiteral("Audio delay: 0,5 s"));
        QCOMPARE(text(QStringLiteral("Subtitle delay:")),
                 QStringLiteral("Subtitle delay: %1 s").arg(QLocale().toString(-1.5, 'f', 1)));
        QVERIFY(!entry(QStringLiteral("Audio delay:"))->property("enabled").toBool());
        // The steps go to the player as numbers, not as text
        stub.calls.clear();
        QObject *later = entry(QStringLiteral("Audio later"));
        QObject *earlier = entry(QStringLiteral("Audio earlier"));
        QVERIFY(later && earlier);
        QVERIFY(QMetaObject::invokeMethod(later, "click"));
        QVERIFY(QMetaObject::invokeMethod(earlier, "click"));
        QObject *subtitlesLater = entry(QStringLiteral("Subtitles later"));
        QVERIFY(subtitlesLater);
        QVERIFY(QMetaObject::invokeMethod(subtitlesLater, "click"));
        QCOMPARE(stub.calls, (QStringList{QStringLiteral("adjustAudioDelay 0.6"),
                                          QStringLiteral("adjustAudioDelay 0.4"),
                                          QStringLiteral("adjustSubtitleDelay -1.4")}));
        // Ten seconds either way is the end
        stub.calls.clear();
        stub.audioDelay = 9.95;
        stub.changed();
        QVERIFY(QMetaObject::invokeMethod(later, "click"));
        stub.audioDelay = -9.95;
        stub.changed();
        QVERIFY(QMetaObject::invokeMethod(earlier, "click"));
        QCOMPARE(stub.calls, (QStringList{QStringLiteral("adjustAudioDelay 10"),
                                          QStringLiteral("adjustAudioDelay -10")}));
        QTRY_COMPARE(text(QStringLiteral("Audio delay:")),
                     QStringLiteral("Audio delay: %1 s").arg(QLocale().toString(-9.95, 'f', 1)));
        // Reset puts a delay back to none, and is off when there is none
        QObject *resetAudio = entry(QStringLiteral("Reset the Audio Delay"));
        QObject *resetSubtitles = entry(QStringLiteral("Reset the Subtitle Delay"));
        QVERIFY(resetAudio && resetSubtitles);
        QVERIFY(resetAudio->property("enabled").toBool());
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(resetAudio, "click"));
        QVERIFY(QMetaObject::invokeMethod(resetSubtitles, "click"));
        QCOMPARE(stub.calls, (QStringList{QStringLiteral("adjustAudioDelay 0"),
                                          QStringLiteral("adjustSubtitleDelay 0")}));
        stub.audioDelay = 0;
        stub.subtitleDelay = 0;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!resetAudio->property("enabled").toBool());
        QVERIFY(!resetSubtitles->property("enabled").toBool());
    }

    void playerPlaybackInfoSaysItWaitsWhileThereIsNothingToShow()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *overlay = ui.item(QStringLiteral("playbackInfoOverlay"));
        QQuickItem *waiting = ui.item(QStringLiteral("playbackInfoWaiting"));
        QVERIFY(overlay && waiting);
        QVERIFY(page->setProperty("playbackInfoShown", true));
        QTRY_VERIFY(overlay->isVisible());
        // While the item opens or restarts one line takes the place of the rows
        QTRY_VERIFY(waiting->isVisible());
        QCOMPARE(waiting->property("text").toString(), QStringLiteral("Waiting for playback"));
        QVERIFY(showsPlainText(waiting));
        QVERIFY(!ui.item(QStringLiteral("playbackInfoSection_playback")));
        stub.info = {{QStringLiteral("playMethod"), QStringLiteral("DirectPlay")}};
        QTRY_VERIFY(ui.item(QStringLiteral("playbackInfoSection_playback")));
        QVERIFY(!waiting->isVisible());
        stub.info.clear();
        QTRY_VERIFY(waiting->isVisible());
        QVERIFY(!ui.item(QStringLiteral("playbackInfoSection_playback")));
    }

    void playerEscapeClosesThePlaybackInfoBeforeLeavingThePlayer()
    {
        PlayerStub stub;
        stub.info = {{QStringLiteral("playMethod"), QStringLiteral("DirectPlay")}};
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
        QVERIFY(timer);
        timer->setProperty("interval", 60000);
        QQuickItem *overlay = ui.item(QStringLiteral("playbackInfoOverlay"));
        QObject *menu = ui.popup(QStringLiteral("playerMoreMenu"));
        QVERIFY(overlay && menu);
        // The menu opens through its own method: in a full-screen window the button can lie outside the window the test clicks in
        const auto open = [&] {
            QVERIFY(QMetaObject::invokeMethod(menu, "open"));
            QTRY_VERIFY(menu->property("opened").toBool());
            QObject *entry = menu->findChild<QObject *>(QStringLiteral("playerPlaybackInfoItem"));
            QVERIFY(entry);
            QVERIFY(QMetaObject::invokeMethod(entry, "click"));
            QTRY_VERIFY(overlay->isVisible());
            QTRY_VERIFY(!menu->property("visible").toBool());
        };
        open();
        if (QTest::currentTestFailed())
            return;
        // Esc closes the panel and stays; a second one leaves the player
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!overlay->isVisible());
        QTest::qWait(100);
        QCOMPARE(ui.currentDetails(), page);
        QObject *entry = menu->findChild<QObject *>(QStringLiteral("playerPlaybackInfoItem"));
        QVERIFY(entry && !entry->property("checked").toBool());
        // The panel comes back from the menu, and it closes before the full screen the player entered
        QVERIFY(QMetaObject::invokeMethod(ui.engine.rootObjects().constFirst(),
                                          "togglePlayerFullscreen"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        open();
        if (QTest::currentTestFailed())
            return;
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!overlay->isVisible());
        QTest::qWait(100);
        QCOMPARE(ui.window->visibility(), QWindow::FullScreen);
        QCOMPARE(ui.currentDetails(), page);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);
        QCOMPARE(ui.currentDetails(), page);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }

    // Under the HDR video the window is transparent: the page the player came from, which the unclipped page row would show beside the player over the rail, draws nothing while the HDR video shows and the player is in front
    void thePagesBehindTheHdrVideoDrawNothing()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.opensWindowOfWidth(1280, 900));
        QVERIFY(ui.railShows());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        const QPointer<QQuickItem> details = openDetails(ui, kMovieId);
        QVERIFY(details);
        QQuickItem *play = Ui::itemIn(details, QStringLiteral("detailsPlay"));
        QVERIFY(play);
        QTRY_VERIFY(play->isVisible() && play->isEnabled());
        ui.clickCenter(play);
        QQuickItem *page = nullptr;
        QTRY_VERIFY((page = ui.currentDetails())
                    && page->objectName() == QStringLiteral("playerPage")
                    && page->property("isShowing").toBool());
        QCOMPARE(details->scale(), 1.0);
        Kinefin::HdrOutput *hdr = hdrOutputOf(ui);
        QVERIFY(hdr);
        hdr->setActiveForTesting(true);
        QTRY_COMPARE(details->scale(), 0.0);
        QCOMPARE(page->scale(), 1.0);
        hdr->setActiveForTesting(false);
        QTRY_COMPARE(details->scale(), 1.0);
        // Leaving the player with the HDR video still up shows the page again for the slide back
        hdr->setActiveForTesting(true);
        QTRY_COMPARE(details->scale(), 0.0);
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(ui.currentDetails() == details.data());
        QCOMPARE(details->scale(), 1.0);
    }

    // In a window with the rail, the bars reach out over it: Back, Pause and the speaker stand there and take the clicks of a pointer moved onto them, from Play on a details page and each time the mini player hands the video back
    void playerBarsTakeClicksOverTheRail()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.opensWindowOfWidth(1280, 900));
        QVERIFY(ui.railShows());
        const qreal rail = ui.sidebarWidth();
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        // A click on Pause leaves the stub playing, so every round starts from the same state
        stub.pauseChangesNothing = true;
        QQuickItem *details = openDetails(ui, kMovieId);
        QVERIFY(details);
        QQuickItem *play = Ui::itemIn(details, QStringLiteral("detailsPlay"));
        QVERIFY(play);
        QTRY_VERIFY(play->isVisible() && play->isEnabled());
        ui.clickCenter(play);
        const auto hoverAndClick = [&ui](QQuickItem *button) {
            const QPoint center =
                button->mapToScene(QPointF(button->width() / 2, button->height() / 2)).toPoint();
            QTest::mouseMove(ui.window, center + QPoint(1, 1));
            QTest::mouseMove(ui.window, center);
            ui.clickCenter(button);
        };
        for (int round = 0; round < 3; ++round) {
            QQuickItem *page = nullptr;
            QTRY_VERIFY((page = ui.currentDetails())
                        && page->objectName() == QStringLiteral("playerPage")
                        && page->property("isShowing").toBool()
                        && ui.window->property("headerOpacity").toReal() == 0.0);
            // The bars stay up for the whole round, however slow the machine
            QObject *timer = page->findChild<QObject *>(QStringLiteral("playerChromeTimer"));
            QVERIFY(timer);
            timer->setProperty("interval", 60000);
            QQuickItem *osd = Ui::itemIn(page, QStringLiteral("playerOsd"));
            QVERIFY(osd);
            QTRY_VERIFY(osd->isVisible());
            QQuickItem *pause = Ui::itemIn(page, QStringLiteral("playerPauseButton"));
            QQuickItem *speaker = Ui::itemIn(page, QStringLiteral("playerMuteButton"));
            QQuickItem *back = Ui::itemIn(page, QStringLiteral("playerBackButton"));
            QVERIFY(pause && speaker && back);
            for (const QQuickItem *button : {pause, speaker, back})
                QVERIFY2(button->mapToScene(QPointF(button->width() / 2, 0)).x() < rail,
                         qPrintable(button->objectName()));
            const qsizetype pauses = stub.calls.count(QStringLiteral("togglePause"));
            hoverAndClick(pause);
            QTRY_COMPARE(stub.calls.count(QStringLiteral("togglePause")), pauses + 1);
            const qsizetype mutes = stub.calls.count(QStringLiteral("toggleMute"));
            hoverAndClick(speaker);
            QTRY_COMPARE(stub.calls.count(QStringLiteral("toggleMute")), mutes + 1);
            hoverAndClick(back);
            QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
            QTRY_VERIFY(shownMiniPlayer(ui));
            QVERIFY(QMetaObject::invokeMethod(root, "expandPlayer"));
        }
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiPlayer>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_player.moc"
