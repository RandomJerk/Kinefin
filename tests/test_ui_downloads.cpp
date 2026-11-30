// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the Downloads page, the download rules, offline mode and the download count on the rail
#include "UiHarness.h"

class TestUiDownloads : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    // The button at the end of the Downloads row opens Settings at its Downloads section
    void theDownloadsPageOpensItsSettings()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(900));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = ui.item(QStringLiteral("downloadSettingsButton"))) != nullptr
                    && button->isVisible() && button->width() > 0);
        QCOMPARE(button->property("text").toString(), QStringLiteral("Download Settings"));
        // At the end of the row, after the page's own actions
        const QQuickItem *toolbar = ui.item(QStringLiteral("downloadsToolbar"));
        QVERIFY(toolbar);
        QTRY_VERIFY(sceneRect(button).left() >= sceneRect(toolbar).right() - 0.5);
        ui.clickCenter(button);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
        QTRY_COMPARE(ui.currentDetails()->property("activeSection").toString(),
                     QStringLiteral("downloads"));
        QTRY_VERIFY(!ui.itemsWithText(QStringLiteral("Delete Watched Downloads")).isEmpty());
    }

    // An item watched in the player loses its download only while Delete Watched Downloads is on: the shell hands the player's word to the downloads
    void aWatchedItemLosesItsDownloadOnlyWhenTheSettingIsOn()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(openPlayer(ui, stub));
        Kinefin::DownloadsController *downloads = ui.controller.downloads();
        QVERIFY(putDownload(ui, 4096, 4096, QStringLiteral("completed")));
        const auto stored = [&] {
            return downloads->store()
                ->find(downloads->ownerServerId(), downloads->ownerUserId(), kMovieId)
                .has_value();
        };
        QVERIFY(stored());
        Q_EMIT stub.watchedHere(kMovieId, false);
        QTest::qWait(100);
        QVERIFY(stored());
        downloads->setDeleteWatched(true);
        Q_EMIT stub.watchedHere(kMovieId, false);
        QTRY_VERIFY(!stored());
    }

    void aDownloadInProgressShowsItsCountOnTheDownloadsEntry()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QTRY_COMPARE(ui.tabButtons().size(), 6);
        const QQuickItem *badge = ui.item(QStringLiteral("sidebarBadge_downloads"));
        QVERIFY(badge);
        QVERIFY(!badge->isVisible());
        // A download the server holds back stays queued or running: the count follows it
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_VERIFY(badge->isVisible());
        QTRY_COMPARE(badge->property("count").toInt(), 1);
        QVERIFY2(
            ui.sectionEntry(QStringLiteral("downloads"))
                ->property("entryLabel")
                .toString()
                .contains(QStringLiteral("1 active")),
            qPrintable(
                ui.sectionEntry(QStringLiteral("downloads"))->property("entryLabel").toString()));
        // A Compact window shows it at the end of the row of the drawer
        QVERIFY(ui.opensWindowOfWidth(ui.window->property("compactLimit").toInt() - 40));
        QVERIFY(ui.openNavigationDrawer());
        QQuickItem *rowBadge = nullptr;
        QTRY_VERIFY((rowBadge = ui.item(QStringLiteral("drawerRowBadge_downloads"))) != nullptr
                    && rowBadge->isVisible());
        QCOMPARE(rowBadge->property("count").toInt(), 1);
        QObject *drawer = ui.popup(QStringLiteral("navigationDrawer"));
        QVERIFY(QMetaObject::invokeMethod(drawer, "close"));
        QTRY_VERIFY(!drawer->property("visible").toBool());
        ui.server.holdDownload = false;
        ui.server.releaseDownloads();
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId),
                                  QStringLiteral("completed"), scaled(10000));
        QVERIFY(ui.opensWindowOfWidth(1000));
        QTRY_VERIFY(!ui.item(QStringLiteral("sidebarBadge_downloads"))->isVisible());
    }

    // A download played offline whose item the server saw played later, without a watched mark: the page asks which state stays
    void theDownloadsPageAsksWhichStateStaysAfterAWatchedConflict_data()
    {
        QTest::addColumn<bool>("keepServer");
        QTest::newRow("keep the server's state") << true;
        QTest::newRow("mark as watched") << false;
    }

    void theDownloadsPageAsksWhichStateStaysAfterAWatchedConflict()
    {
        QFETCH(bool, keepServer);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject source = sources.first().toObject();
        source.insert(QStringLiteral("Size"), 64 * 1024);
        source.insert(QStringLiteral("ETag"), QStringLiteral("etag-1"));
        sources.replace(0, source);
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId),
                                  QStringLiteral("completed"), scaled(10000));
        QQuickItem *box = ui.item(QStringLiteral("downloadsOutboxConflicts"));
        QVERIFY(box);
        QVERIFY(!box->isVisible());

        // Played offline; meanwhile the server saw a later play that did not mark it as watched
        ui.controller.downloads()->updateLocalProgress(ui.controller.playbackClient().serverId(),
                                                       ui.controller.playbackClient().userId(),
                                                       kMovieId, 600000000, true);
        movie.insert(QStringLiteral("UserData"),
                     QJsonObject{{QStringLiteral("Played"), false},
                                 {QStringLiteral("LastPlayedDate"),
                                  QStringLiteral("2099-01-01T00:00:00Z")}});
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        ui.controller.downloads()->reconcileOutbox();
        QTRY_VERIFY_WITH_TIMEOUT(box->isVisible(), scaled(10000));
        QTRY_VERIFY(ui.showsText(QStringLiteral("was played on another device"), false));
        QVERIFY(ui.showsText(QStringLiteral("Arcturus (2012)"), false));
        QVERIFY(ui.server.playedWrites.isEmpty());
        // The conflicted event is not sent and is still counted: it waits for the answer
        QCOMPARE(ui.controller.downloads()->pendingSyncCount(), 1);

        QVERIFY(ui.clickButton(keepServer ? QStringLiteral("Keep Server State")
                                          : QStringLiteral("Mark as Watched")));
        QTRY_VERIFY(!box->isVisible());
        QVERIFY(ui.controller.downloads()->outboxConflicts().isEmpty());
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->pendingSyncCount(), 0, scaled(10000));
        if (keepServer) {
            QTest::qWait(300);
            QVERIFY(ui.server.playedWrites.isEmpty());
        } else {
            QTRY_COMPARE_WITH_TIMEOUT(ui.server.playedWrites.size(), 1, scaled(10000));
        }
    }

    void theDownloadsTabDownloadsAnItem()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        // The fake sends 64 KiB from its Download route: the record the page reads must expect that file
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject source = sources.first().toObject();
        source.insert(QStringLiteral("Size"), 64 * 1024);
        source.insert(QStringLiteral("ETag"), QStringLiteral("etag-1"));
        sources.replace(0, source);
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));

        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("downloads"));
        QVERIFY(ui.showsText(QStringLiteral("No downloads yet")));
        // The footer label has the page margin on its left, and says there are none instead of counting them
        QQuickItem *footer = ui.item(QStringLiteral("downloadsFooter"));
        QVERIFY(footer);
        QQuickItem *count = ui.item(QStringLiteral("downloadsFooterCount"));
        QVERIFY(count);
        const QPointF at = count->mapToItem(footer, QPointF(0, 0));
        QVERIFY2(at.x() >= 4, qPrintable(QString::number(at.x())));
        QCOMPARE(count->property("text").toString(), QStringLiteral("No downloads"));

        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_VERIFY_WITH_TIMEOUT(ui.showsText(QStringLiteral("Arcturus (2012)")), scaled(10000));
        QTRY_VERIFY_WITH_TIMEOUT(ui.showsText(QStringLiteral("Available on This Device")),
                                 scaled(10000));
        QCOMPARE(ui.controller.downloads()->downloadState(kMovieId), QStringLiteral("completed"));
        // The completed row offers Play; the shell test has no player, so only its presence is checked
        QQuickItem *play = ui.item(QStringLiteral("downloadPlay_") + kMovieId);
        QVERIFY(play && play->isVisible());
        QQuickItem *poster = ui.item(QStringLiteral("downloadPoster_") + kMovieId);
        QVERIFY(poster);
        QVERIFY(poster->property("source").toUrl().isValid());
        // A local completion queues one watched-state event, which the sign-in reconciliation sends
        ui.controller.downloads()->updateLocalProgress(ui.controller.playbackClient().serverId(),
                                                       ui.controller.playbackClient().userId(),
                                                       kMovieId, 600000000, true);
        QCOMPARE(ui.controller.downloads()->pendingSyncCount(), 1);
        QVERIFY(ui.showsText(QStringLiteral("1 item to sync")));
        ui.controller.downloads()->reconcileOutbox();
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->pendingSyncCount(), 0, scaled(5000));
        // Export keeps the sandbox copy and writes the host layout below the chosen folder
        QTemporaryDir host;
        QVERIFY(host.isValid());
        ui.controller.downloads()->setKodiSidecars(true);
        ui.controller.downloads()->exportDownload(ui.controller.playbackClient().serverId(),
                                                  ui.controller.playbackClient().userId(), kMovieId,
                                                  QUrl::fromLocalFile(host.path()));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId),
                                  QStringLiteral("exported"), scaled(5000));
        QVERIFY(QFile::exists(host.path() + QStringLiteral("/Movies/Arcturus (2012) (2012).nfo")));
        QVERIFY2(QDir(host.path() + QStringLiteral("/Movies")).exists(),
                 qPrintable(QDir(host.path())
                                .entryList(QDir::AllEntries | QDir::NoDotAndDotDot)
                                .join(QLatin1Char(','))));
        QVERIFY(QFile::exists(host.path() + QStringLiteral("/Movies/Arcturus (2012) (2012).mkv")));
        // The completed row has Play, Export and Delete Download as buttons of their own, each named after the item, and no overflow menu; Delete Download asks first, then drops the row and the record
        QQuickItem *remove = nullptr;
        QTRY_VERIFY((remove = ui.item(QStringLiteral("downloadDelete_") + kMovieId)) != nullptr
                    && remove->isVisible());
        QVERIFY(remove->isEnabled());
        QQuickItem *exportButton = ui.item(QStringLiteral("downloadExport_") + kMovieId);
        QVERIFY(exportButton && exportButton->isVisible() && exportButton->isEnabled());
        QCOMPARE(exportButton->property("text").toString(), QStringLiteral("Export…"));
        QCOMPARE(accessibleNameOf(exportButton), QStringLiteral("Export Arcturus (2012)"));
        QCOMPARE(accessibleNameOf(remove), QStringLiteral("Delete Download of Arcturus (2012)"));
        QCOMPARE(accessibleNameOf(ui.item(QStringLiteral("downloadPlay_") + kMovieId)),
                 QStringLiteral("Play Arcturus (2012)"));
        QVERIFY(!ui.item(QStringLiteral("downloadCancel_") + kMovieId)->isVisible());
        QVERIFY(ui.itemsStartingWith(QStringLiteral("downloadMore_")).isEmpty());
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("downloadPlay_")).size(), 1);
        // In a window at its least size the three buttons stay inside the row and leave its status line room
        ui.window->resize(ui.window->minimumWidth(), ui.window->minimumHeight());
        QTRY_COMPARE(ui.window->width(), ui.window->minimumWidth());
        QTRY_VERIFY2(downloadRowProblem(ui, kMovieId).isEmpty(),
                     qPrintable(downloadRowProblem(ui, kMovieId)));
        QObject *dialog =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("downloadsPageRemoveDialog"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(ui.controller.downloads()->downloadState(kMovieId), QStringLiteral("exported"));
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QObject *confirm = dialog->findChild<QObject *>(QStringLiteral("removeDownloadConfirm"));
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
        QTRY_VERIFY_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId).isEmpty(),
                                 scaled(5000));
        QTRY_VERIFY(ui.showsText(QStringLiteral("No downloads yet")));
    }

    // A download the server holds back stays active: Pause and Cancel Download are buttons of the row, and Cancel Download acts without a question
    void anActiveDownloadRowHasPauseAndACancelButtonThatActsAtOnce()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        serveDownloadable(ui, kMovieId);
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QQuickItem *cancel = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT((cancel = ui.item(QStringLiteral("downloadCancel_") + kMovieId))
                                         != nullptr
                                     && cancel->isVisible(),
                                 scaled(10000));
        QQuickItem *pause = ui.item(QStringLiteral("downloadPlay_") + kMovieId);
        QVERIFY(pause && pause->isVisible());
        QCOMPARE(pause->property("text").toString(), QStringLiteral("Pause"));
        QCOMPARE(accessibleNameOf(pause), QStringLiteral("Pause Arcturus (2012)"));
        QCOMPARE(cancel->property("text").toString(), QStringLiteral("Cancel Download"));
        QCOMPARE(accessibleNameOf(cancel), QStringLiteral("Cancel Download of Arcturus (2012)"));
        // Nothing to delete or export yet, and no overflow menu on any row
        QVERIFY(!ui.item(QStringLiteral("downloadDelete_") + kMovieId)->isVisible());
        QVERIFY(!ui.item(QStringLiteral("downloadExport_") + kMovieId)->isVisible());
        QVERIFY(ui.itemsStartingWith(QStringLiteral("downloadMore_")).isEmpty());
        // In a window at its least width the two buttons stay inside the row and leave its status line room
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_VERIFY2(downloadRowProblem(ui, kMovieId).isEmpty(),
                     qPrintable(downloadRowProblem(ui, kMovieId)));
        // Cancel Download removes the download and the row at once: the confirmation dialog stays closed
        QObject *dialog =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("downloadsPageRemoveDialog"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("downloadCancel_") + kMovieId),
                                          "click"));
        QTRY_VERIFY_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId).isEmpty(),
                                 scaled(5000));
        QVERIFY(!dialog->property("visible").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("No downloads yet")));
        QVERIFY(ui.itemsStartingWith(QStringLiteral("downloadRow_")).isEmpty());
    }

    // A paused row has Resume and Delete Download as buttons of its own; Delete Download asks first
    void aPausedDownloadRowHasADeleteButtonThatAsksFirst()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        serveDownloadable(ui, kMovieId);
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QQuickItem *pause = nullptr;
        QTRY_VERIFY_WITH_TIMEOUT(
            (pause = ui.item(QStringLiteral("downloadPlay_") + kMovieId)) != nullptr
                && pause->isVisible()
                && pause->property("text").toString() == QLatin1String("Pause"),
            scaled(10000));
        QVERIFY(QMetaObject::invokeMethod(pause, "click"));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId),
                                  QStringLiteral("paused"), scaled(5000));
        QQuickItem *resume = nullptr;
        QTRY_VERIFY((resume = ui.item(QStringLiteral("downloadPlay_") + kMovieId)) != nullptr
                    && resume->property("text").toString() == QLatin1String("Resume"));
        QCOMPARE(accessibleNameOf(resume), QStringLiteral("Resume Arcturus (2012)"));
        QQuickItem *remove = nullptr;
        QTRY_VERIFY((remove = ui.item(QStringLiteral("downloadDelete_") + kMovieId)) != nullptr
                    && remove->isVisible());
        QVERIFY(remove->isEnabled());
        QCOMPARE(remove->property("text").toString(), QStringLiteral("Delete Download…"));
        QCOMPARE(accessibleNameOf(remove), QStringLiteral("Delete Download of Arcturus (2012)"));
        QVERIFY(!ui.item(QStringLiteral("downloadCancel_") + kMovieId)->isVisible());
        QVERIFY(!ui.item(QStringLiteral("downloadExport_") + kMovieId)->isVisible());
        QVERIFY(ui.itemsStartingWith(QStringLiteral("downloadMore_")).isEmpty());
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_VERIFY2(downloadRowProblem(ui, kMovieId).isEmpty(),
                     qPrintable(downloadRowProblem(ui, kMovieId)));
        // The button asks first: closing the dialog keeps the download, the confirmation removes it
        QObject *dialog =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("downloadsPageRemoveDialog"));
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(ui.controller.downloads()->downloadState(kMovieId), QStringLiteral("paused"));
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QObject *confirm = dialog->findChild<QObject *>(QStringLiteral("removeDownloadConfirm"));
        QVERIFY(confirm);
        QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
        QTRY_VERIFY_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId).isEmpty(),
                                 scaled(5000));
        QTRY_VERIFY(ui.showsText(QStringLiteral("No downloads yet")));
    }

    // The first heading of the list sits as far under the bar as the first row of another list, whichever section comes first; a heading under rows keeps the header's own top padding
    void theFirstHeadingOfTheDownloadsPageSitsAsFarUnderTheBarAsAnotherPagesFirstRow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        ui.serveShow();
        serveDownloadable(ui, kMovieId);
        serveDownloadable(ui, kEpisodeId);

        // The room the Playlists list leaves above its first row
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("playlistsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("playlists"));
        QQuickItem *grid = nullptr;
        QTRY_VERIFY((grid = ui.item(QStringLiteral("playlistsGrid"))) != nullptr);
        const qreal reference = grid->property("topMargin").toReal();
        QVERIFY(reference > 0);

        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QTRY_VERIFY(!ui.tabSwitching());
        // The top of a heading under the top of the list, whose edge is the bottom of the bar
        const auto under = [&ui](const QString &section) {
            const QQuickItem *list = ui.item(QStringLiteral("downloadsList"));
            const QQuickItem *header = ui.item(QStringLiteral("downloadsSection_") + section);
            const QQuickItem *heading =
                header ? header->property("contentItem").value<QQuickItem *>() : nullptr;
            return list && heading ? heading->mapToItem(list, QPointF(0, 0)).y() : -1000.0;
        };

        // A finished download alone: its heading is the first
        QVERIFY(ui.controller.downloads()->downloadItem(kEpisodeId));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kEpisodeId),
                                  QStringLiteral("completed"), scaled(10000));
        QTRY_VERIFY2(qAbs(under(QStringLiteral("completed")) - reference) < 1,
                     qPrintable(QStringLiteral("%1 px under the bar, %2 wanted")
                                    .arg(under(QStringLiteral("completed")))
                                    .arg(reference)));

        // A running one comes first and takes that place; the finished ones are under its rows
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_VERIFY_WITH_TIMEOUT(
            ui.item(QStringLiteral("downloadsSection_active")) != nullptr
                && ui.item(QStringLiteral("downloadsSection_active"))->isVisible(),
            scaled(10000));
        QTRY_VERIFY2(qAbs(under(QStringLiteral("active")) - reference) < 1,
                     qPrintable(QStringLiteral("%1 px under the bar, %2 wanted")
                                    .arg(under(QStringLiteral("active")))
                                    .arg(reference)));
        const QQuickItem *list = ui.item(QStringLiteral("downloadsList"));
        const QQuickItem *later = ui.item(QStringLiteral("downloadsSection_completed"));
        // The heading shows with the count, the card with the next layout pass
        const QQuickItem *rows = nullptr;
        QTRY_VERIFY((rows = ui.item(QStringLiteral("downloadRow_") + kMovieId)) != nullptr);
        QVERIFY(list && later);
        const qreal padding = later->property("topPadding").toReal();
        QVERIFY(padding > 0);
        const qreal between = under(QStringLiteral("completed"))
                              - rows->mapToItem(list, QPointF(0, rows->height())).y();
        QVERIFY2(
            qAbs(between - padding) < 1,
            qPrintable(
                QStringLiteral("%1 px above the heading, %2 wanted").arg(between).arg(padding)));
    }

    // The downloads are cards: two to a row where the reading width holds them, one below that, each with the year or the episode and the running time, and once on this device its size and the day it was queued; the footer says the free space of the disk
    void theDownloadsAreCardsInColumnsWithTheirDetails()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        serveDownloadable(ui, kMovieId);
        serveDownloadable(ui, kEpisodeId);
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1400));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        for (const QString &id : {kMovieId, kEpisodeId}) {
            QVERIFY(ui.controller.downloads()->downloadItem(id));
            QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(id),
                                      QStringLiteral("completed"), scaled(10000));
        }
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QQuickItem *movie = nullptr;
        QQuickItem *episode = nullptr;
        QTRY_VERIFY((movie = ui.item(QStringLiteral("downloadRow_") + kMovieId)) != nullptr
                    && (episode = ui.item(QStringLiteral("downloadRow_") + kEpisodeId)) != nullptr);
        // Side by side at this width, as wide as each other
        const auto sideBySide = [&] {
            return qAbs(sceneRect(movie).top() - sceneRect(episode).top()) < 1
                   && qAbs(sceneRect(movie).left() - sceneRect(episode).left())
                          >= movie->width() - 1
                   && qAbs(movie->width() - episode->width()) < 1;
        };
        QTRY_VERIFY(sideBySide());
        // The movie's year and running time, then its size, and the day it was queued
        const QQuickItem *detail = ui.item(QStringLiteral("downloadDetail_") + kMovieId);
        QVERIFY(detail && detail->isVisible());
        QCOMPARE(detail->property("text").toString(), QStringLiteral("2012 · 18 min"));
        const QString status =
            ui.item(QStringLiteral("downloadStatus_") + kMovieId)->property("text").toString();
        QVERIFY2(status.contains(QStringLiteral(" · added ")), qPrintable(status));
        // The footer says how much the disk of the downloads has left
        const QQuickItem *free = ui.item(QStringLiteral("downloadsFooterFree"));
        QVERIFY(free && free->isVisible());
        QVERIFY2(free->property("text").toString().endsWith(QStringLiteral(" free")),
                 qPrintable(free->property("text").toString()));
        // A narrower window has one column
        QVERIFY(ui.opensWindowOfWidth(900));
        QTRY_VERIFY(qAbs(sceneRect(movie).left() - sceneRect(episode).left()) < 1
                    && qAbs(sceneRect(movie).top() - sceneRect(episode).top())
                           >= movie->height() - 1);
    }

    // The status line of a card that fetches keeps the written size and the percentage in the room of their widest text while the numbers change, so that what follows never moves; the card and its line stay one item with one accessible name
    void theStatusLineOfAFetchingDownloadKeepsItsPartsInPlace()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(900));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        Kinefin::DownloadsController *downloads = ui.controller.downloads();
        const qint64 size = 21'800'000'000;
        QVERIFY(putDownload(ui, size, 0));
        const auto named = [&](const char *prefix) {
            return ui.item(QString::fromLatin1(prefix) + kMovieId);
        };
        QQuickItem *status = nullptr;
        QQuickItem *transfer = nullptr;
        QQuickItem *percent = nullptr;
        QQuickItem *speed = nullptr;
        QQuickItem *left = nullptr;
        QTRY_VERIFY((status = named("downloadStatus_")) != nullptr
                    && (transfer = named("downloadStatusTransfer_")) != nullptr
                    && (percent = named("downloadStatusPercent_")) != nullptr
                    && (speed = named("downloadStatusSpeed_")) != nullptr
                    && (left = named("downloadStatusLeft_")) != nullptr);
        const QQuickItem *parts = named("downloadStatusParts_");
        QQuickItem *row = named("downloadRow_");
        QVERIFY(parts && row);
        // The line has the room for its parts at this width
        QVERIFY2(sceneRect(status).width() > 15 * gridUnitOf(ui),
                 qPrintable(QString::number(sceneRect(status).width())));
        // What the line says, as the parts say it: no part is cut, and a part with nothing to say (no speed yet) is not there
        const auto textProblem = [&](const QString &text) -> QString {
            QString joined;
            for (const QQuickItem *part : {transfer, percent, speed, left}) {
                joined += part->property("text").toString();
                if (part->property("truncated").toBool())
                    return part->objectName() + QStringLiteral(" is cut");
            }
            if (joined != text)
                return QStringLiteral("the parts say \"%1\", the line \"%2\"").arg(joined, text);
            if (speed->isVisible() || left->isVisible())
                return QStringLiteral("a part with nothing to say shows");
            return {};
        };
        qreal transferWidth = -1;
        qreal percentWidth = -1;
        // Each part keeps the width it had and the next one its place, whatever the numbers
        const auto placeProblem = [&]() -> QString {
            if (qAbs(transfer->width() - transferWidth) > 0.5
                || qAbs(percent->width() - percentWidth) > 0.5
                || qAbs(percent->x() - transferWidth) > 0.5)
                return QStringLiteral(
                           "widths %1 and %2, the percentage at %3; %4, %5 and %6 wanted")
                    .arg(transfer->width())
                    .arg(percent->width())
                    .arg(percent->x())
                    .arg(transferWidth)
                    .arg(percentWidth)
                    .arg(transferWidth);
            return {};
        };
        // From nothing to the whole file, across the units of the size and the digits of the percentage
        const QList<qint64> steps{0,           512,           700'000,        55'000'000,
                                  218'000'000, 2'180'000'000, 20'000'000'000, size};
        for (const qint64 written : steps) {
            const QString text =
                QStringLiteral("%1 of %2 · %3%")
                    .arg(downloads->formattedSize(written), downloads->formattedSize(size),
                         QString::number(written * 100 / size));
            QVERIFY(putDownload(ui, size, written));
            QTRY_COMPARE(status->property("text").toString(), text);
            QTRY_VERIFY2(textProblem(text).isEmpty(), qPrintable(textProblem(text)));
            if (transferWidth < 0) {
                transferWidth = transfer->width();
                percentWidth = percent->width();
                QVERIFY(transferWidth > 0 && percentWidth > 0);
            }
            QTRY_VERIFY2(placeProblem().isEmpty(), qPrintable(placeProblem()));
            // It is still the same card and the same line
            QCOMPARE(named("downloadRow_"), row);
            QCOMPARE(named("downloadStatus_"), status);
            QCOMPARE(named("downloadStatusParts_"), parts);
        }
        // The line is one item with one accessible name, its labels and the ones that measure out of the way of a screen reader
        QCOMPARE(accessibleNameOf(status), status->property("text").toString());
        int labels = 0;
        for (QQuickItem *item : allItems(status)) {
            if (!item->inherits("QQuickText"))
                continue;
            ++labels;
            QVERIFY2(QQmlProperty(item, QStringLiteral("Accessible.ignored"), qmlContext(item))
                         .read()
                         .toBool(),
                     qPrintable(Ui::describe(item)));
        }
        QVERIFY(labels >= 4);
        // A pause turns it back into one label: the parts go, the words of the state take their place, and the card keeps its height
        const qreal height = row->height();
        QVERIFY(putDownload(ui, size, size / 2, QStringLiteral("paused")));
        QTRY_VERIFY(named("downloadStatusParts_") == nullptr);
        QTRY_COMPARE(status->property("text").toString(), QStringLiteral("Paused"));
        QTRY_VERIFY2(qAbs(row->height() - height) <= 1, qPrintable(QString::number(row->height())));
        QVERIFY(ui.showsText(QStringLiteral("Paused")));
        QCOMPARE(accessibleNameOf(status), QStringLiteral("Paused"));
        // Resumed, the parts come back, each in the place it had
        QVERIFY(putDownload(ui, size, size / 2));
        QTRY_VERIFY((parts = named("downloadStatusParts_")) != nullptr);
        transfer = named("downloadStatusTransfer_");
        percent = named("downloadStatusPercent_");
        speed = named("downloadStatusSpeed_");
        left = named("downloadStatusLeft_");
        QVERIFY(transfer && percent && speed && left);
        const QString half =
            QStringLiteral("%1 of %2 · 50%")
                .arg(downloads->formattedSize(size / 2), downloads->formattedSize(size));
        QTRY_COMPARE(status->property("text").toString(), half);
        QTRY_VERIFY2(textProblem(half).isEmpty(), qPrintable(textProblem(half)));
        QTRY_VERIFY2(placeProblem().isEmpty(), qPrintable(placeProblem()));
        QTRY_VERIFY2(qAbs(row->height() - height) <= 1, qPrintable(QString::number(row->height())));
        // A size the server did not give has no percentage to hold a place for: the plain label shows what was written
        QVERIFY(putDownload(ui, -1, 5'000'000));
        QTRY_VERIFY(named("downloadStatusParts_") == nullptr);
        QTRY_COMPARE(status->property("text").toString(), downloads->formattedSize(5'000'000));
        QVERIFY(ui.showsText(downloads->formattedSize(5'000'000)));
        QTRY_VERIFY2(qAbs(row->height() - height) <= 1, qPrintable(QString::number(row->height())));
    }

    // A failed card says why and what to do, in the engine's words (DownloadManager::errorText through the controller, which the desktop notification shares)
    void aFailedDownloadSaysWhyOnItsCard()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(900));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        const QString reason = QStringLiteral("Not enough disk space: free some space, then retry");
        QCOMPARE(ui.controller.downloads()->errorText(QStringLiteral("nospace")), reason);
        QVERIFY(putDownload(ui, 4096, 1024, QStringLiteral("error"), QStringLiteral("nospace")));
        QQuickItem *status = nullptr;
        QTRY_VERIFY((status = ui.item(QStringLiteral("downloadStatus_") + kMovieId)) != nullptr);
        QTRY_COMPARE(status->property("text").toString(), reason);
        QVERIFY(ui.showsText(reason));
    }

    // The end of a download run while the window is in front shows in the window, where Show Downloads opens the tab; with the tab in front nothing shows, since its cards already say it
    void theEndOfADownloadRunShowsInTheWindow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(900));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        const QString title = QStringLiteral("Download finished");
        const QString text = QStringLiteral("Arcturus (2012)");
        const QString message = title + QLatin1Char('\n') + text;
        QVERIFY(QMetaObject::invokeMethod(ui.window, "showDownloadsSummary", Q_ARG(QVariant, title),
                                          Q_ARG(QVariant, text)));
        QTRY_VERIFY(ui.showsText(message));
        QQuickItem *show = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *item : ui.itemsWithText(QStringLiteral("Show Downloads"))) {
                if (item->isVisible())
                    show = item;
            }
            return show != nullptr;
        }());
        QVERIFY(QMetaObject::invokeMethod(show, "clicked"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QTRY_VERIFY(!ui.showsText(message));

        QVERIFY(QMetaObject::invokeMethod(ui.window, "showDownloadsSummary", Q_ARG(QVariant, title),
                                          Q_ARG(QVariant, text)));
        QTest::qWait(300);
        QVERIFY(!ui.showsText(message));
    }

    // In a window at its least width the parts of the line stay inside it and clear of the buttons: a part is cut only to what the ones before it leave, and the written size is never cut while another part shows
    void theStatusLineOfAFetchingDownloadFitsTheLeastWindow()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QVERIFY(putDownload(ui, 21'800'000'000, 2'180'000'000));
        const QQuickItem *status = nullptr;
        QTRY_VERIFY((status = ui.item(QStringLiteral("downloadStatus_") + kMovieId)) != nullptr
                    && ui.item(QStringLiteral("downloadStatusParts_") + kMovieId) != nullptr);
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        const auto problem = [&]() -> QString {
            const QString row = downloadRowProblem(ui, kMovieId);
            if (!row.isEmpty())
                return row;
            const QRectF line = sceneRect(status);
            QList<const QQuickItem *> shown;
            for (const char *prefix : {"downloadStatusTransfer_", "downloadStatusPercent_",
                                       "downloadStatusSpeed_", "downloadStatusLeft_"}) {
                const QQuickItem *part = ui.item(QString::fromLatin1(prefix) + kMovieId);
                if (!part)
                    return QStringLiteral("a part is missing");
                if (part->isVisible())
                    shown << part;
            }
            if (shown.isEmpty())
                return QStringLiteral("no part shows");
            for (qsizetype at = 0; at < shown.size(); ++at) {
                const QRectF rect = sceneRect(shown.at(at));
                if (rect.right() > line.right() + 0.5 || rect.left() < line.left() - 0.5)
                    return QStringLiteral("%1 is out of the line").arg(shown.at(at)->objectName());
                if (at > 0 && rect.left() < sceneRect(shown.at(at - 1)).right() - 0.5)
                    return QStringLiteral("%1 is over the part before it")
                        .arg(shown.at(at)->objectName());
                // A part before another is whole
                if (at + 1 < shown.size() && shown.at(at)->property("truncated").toBool())
                    return QStringLiteral("%1 is cut while another part shows")
                        .arg(shown.at(at)->objectName());
            }
            return {};
        };
        QTRY_VERIFY2(problem().isEmpty(), qPrintable(problem()));
        // The window grows again: the line takes the room back
        QVERIFY(ui.opensWindowOfWidth(900));
        QTRY_VERIFY2(problem().isEmpty(), qPrintable(problem()));
        QTRY_VERIFY(!ui.item(QStringLiteral("downloadStatusTransfer_") + kMovieId)
                         ->property("truncated")
                         .toBool());
        QTRY_VERIFY(!ui.item(QStringLiteral("downloadStatusPercent_") + kMovieId)
                         ->property("truncated")
                         .toBool());
    }

    // The same line from right to left: the written size is at the leading end of the line and the percentage follows it toward the trailing end
    void theStatusLineOfAFetchingDownloadFollowsTheLayoutDirection()
    {
        const Qt::LayoutDirection direction = QGuiApplication::layoutDirection();
        QGuiApplication::setLayoutDirection(Qt::RightToLeft);
        const auto restoreDirection =
            qScopeGuard([direction] { QGuiApplication::setLayoutDirection(direction); });
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(900));
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QVERIFY(putDownload(ui, 21'800'000'000, 2'180'000'000));
        const QQuickItem *status = nullptr;
        const QQuickItem *transfer = nullptr;
        QQuickItem *percent = nullptr;
        QTRY_VERIFY(
            (status = ui.item(QStringLiteral("downloadStatus_") + kMovieId)) != nullptr
            && (transfer = ui.item(QStringLiteral("downloadStatusTransfer_") + kMovieId)) != nullptr
            && (percent = ui.item(QStringLiteral("downloadStatusPercent_") + kMovieId)) != nullptr);
        // The first part starts at the right end of the line, and the next one is to its left without overlapping it
        const auto problem = [&]() -> QString {
            const QRectF line = sceneRect(status);
            const QRectF first = sceneRect(transfer);
            const QRectF next = sceneRect(percent);
            const QString where =
                QStringLiteral("line %1 to %2, size %3 to %4, percentage %5 to %6")
                    .arg(line.left())
                    .arg(line.right())
                    .arg(first.left())
                    .arg(first.right())
                    .arg(next.left())
                    .arg(next.right());
            if (first.width() <= 0 || next.width() <= 0)
                return QStringLiteral("a part has no width: ") + where;
            if (qAbs(first.right() - line.right()) > 1)
                return QStringLiteral("the size is not at the leading end: ") + where;
            if (next.right() > first.left() + 0.5 || next.left() < line.left() - 0.5)
                return QStringLiteral("the percentage is not after the size: ") + where;
            return {};
        };
        QTRY_VERIFY2(problem().isEmpty(), qPrintable(problem()));
        // The numbers change and the places stay
        const QRectF before = sceneRect(percent);
        QVERIFY(putDownload(ui, 21'800'000'000, 21'800'000'000));
        QTRY_VERIFY(percent->property("text").toString().contains(QStringLiteral("100%")));
        QTRY_VERIFY2(problem().isEmpty(), qPrintable(problem()));
        QVERIFY(qAbs(sceneRect(percent).right() - before.right()) <= 0.5);
    }

    // The pieces the status line is built from: the parts of a download that fetches (the written size, the percentage, the speed, the time left, each empty when not known), the line they make, and the widest text a part can take with its digits as zeros
    void theStatusLineOfADownloadIsBuiltFromItsParts()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QQuickItem *page = ui.currentDetails();
        Kinefin::DownloadsController *downloads = ui.controller.downloads();
        // The functions of the page, called with the values a delegate gives them; a call that does not go through returns an invalid value, which the checks below do not accept
        const auto call = [&](const char *function, const QVariant &first) {
            QVariant result;
            QMetaObject::invokeMethod(page, function, Q_RETURN_ARG(QVariant, result),
                                      Q_ARG(QVariant, first));
            return result;
        };
        const auto callFour = [&](const char *function, const QVariant &first,
                                  const QVariant &second, const QVariant &third,
                                  const QVariant &fourth) {
            QVariant result;
            QMetaObject::invokeMethod(page, function, Q_RETURN_ARG(QVariant, result),
                                      Q_ARG(QVariant, first), Q_ARG(QVariant, second),
                                      Q_ARG(QVariant, third), Q_ARG(QVariant, fourth));
            return result;
        };
        const qint64 size = 1'000'000;
        // The parts of a download with a size, a speed and a time left
        const QStringList known = stringsOf(callFour("fetchParts", size, 400'000, 0.4, 50'000));
        QCOMPARE(known.size(), 4);
        QCOMPARE(known.at(0),
                 QStringLiteral("%1 of %2")
                     .arg(downloads->formattedSize(400'000), downloads->formattedSize(size)));
        QCOMPARE(known.at(1), QStringLiteral("40%"));
        QCOMPARE(known.at(2), downloads->formattedSize(50'000) + QStringLiteral("/s"));
        QVERIFY(known.at(3).contains(QStringLiteral("left")));
        // The line joins what is known, with the dot between the parts
        const auto line = [&](const QStringList &fetched) {
            QVariant result;
            QMetaObject::invokeMethod(page, "rowStatus", Q_RETURN_ARG(QVariant, result),
                                      Q_ARG(QVariant, QStringLiteral("fetching")),
                                      Q_ARG(QVariant, QString()), Q_ARG(QVariant, size),
                                      Q_ARG(QVariant, fetched), Q_ARG(QVariant, false),
                                      Q_ARG(QVariant, 0));
            return result.toString();
        };
        QCOMPARE(line(known), known.join(QStringLiteral(" · ")));
        // No speed yet: two parts, and the line says them with one dot
        const QStringList slow = stringsOf(callFour("fetchParts", size, 400'000, 0.4, 0));
        QCOMPARE(slow.size(), 4);
        QCOMPARE(slow.at(0), known.at(0));
        QCOMPARE(slow.at(1), known.at(1));
        QVERIFY(slow.at(2).isEmpty() && slow.at(3).isEmpty());
        QCOMPARE(line(slow), slow.at(0) + QStringLiteral(" · ") + slow.at(1));
        // No size: what was written, and no percentage
        const QStringList unsized = stringsOf(callFour("fetchParts", -1, 5'000'000, -1.0, 0));
        QCOMPARE(unsized.at(0), downloads->formattedSize(5'000'000));
        QVERIFY(unsized.at(1).isEmpty());
        // Nothing known at all: the word of the state
        QCOMPARE(line({QString(), QString(), QString(), QString()}), QStringLiteral("Downloading"));
        // The widest text of a part, whatever the size: below one kilobyte, at the edge of a unit, and past it
        const auto onlyZeros = [](const QString &text) {
            return !text.contains(QRegularExpression(QStringLiteral("[1-9]")));
        };
        for (const qint64 total :
             {qint64(1000), qint64(5) * 1024 * 1024, qint64(1) << 30, qint64(21'800'000'000)}) {
            const QString widest = call("widestTransfer", total).toString();
            QVERIFY2(!widest.isEmpty() && onlyZeros(widest), qPrintable(widest));
            for (const qint64 written : {qint64(0), qint64(1), qint64(1023), qint64(1024),
                                         qint64(1024) * 1024 - 1, total / 2, total}) {
                const QString text = call("figures", QStringLiteral("%1 of %2")
                                                         .arg(downloads->formattedSize(written),
                                                              downloads->formattedSize(total)))
                                         .toString();
                QVERIFY2(text.size() <= widest.size(),
                         qPrintable(QStringLiteral("%1 is wider than %2").arg(text, widest)));
            }
            const QString fastest = call("widestSpeed", total).toString();
            QVERIFY2(!fastest.isEmpty() && onlyZeros(fastest), qPrintable(fastest));
            for (const qint64 rate :
                 {qint64(1), qint64(1023), qint64(1024) * 1024 - 1, total, total * 5}) {
                const QString text = call("figures", call("speedText", rate).toString()).toString();
                QVERIFY2(text.size() <= fastest.size(),
                         qPrintable(QStringLiteral("%1 is wider than %2").arg(text, fastest)));
            }
        }
    }

    // Each section is a tab stop of its own; Down from its last row reaches the first of the next and Up comes back, and the keyboard shows its ring on the current card only
    void theArrowsGoFromOneSectionOfTheDownloadsToTheOther()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.serveShow();
        serveDownloadable(ui, kMovieId);
        serveDownloadable(ui, kEpisodeId);
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(ui.controller.downloads()->downloadItem(kEpisodeId));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kEpisodeId),
                                  QStringLiteral("completed"), scaled(10000));
        ui.server.holdDownload = true;
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        // The record of the running one exists before the page opens: the first section with cards takes the keys then
        QTRY_VERIFY_WITH_TIMEOUT(!ui.controller.downloads()->downloadState(kMovieId).isEmpty(),
                                 scaled(5000));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QQuickItem *active = ui.item(QStringLiteral("downloadsActive"));
        QQuickItem *completed = ui.item(QStringLiteral("downloadsCompleted"));
        QVERIFY(active && completed);
        QTRY_VERIFY(active->property("count").toInt() == 1
                    && completed->property("count").toInt() == 1);
        QQuickItem *movie = nullptr;
        QTRY_VERIFY((movie = ui.item(QStringLiteral("downloadRow_") + kMovieId)) != nullptr);
        // The page opens with the active section holding the keys at its first card, unlit until a key is pressed
        QTRY_VERIFY(active->hasActiveFocus());
        QCOMPARE(active->property("currentIndex").toInt(), 0);
        QVERIFY(!movie->property("ring").toBool());
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTRY_VERIFY(movie->property("ring").toBool());
        QCOMPARE(active->property("currentIndex").toInt(), 0);
        // Past its last row the next section takes the keys, at the first card
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(completed->hasActiveFocus());
        QCOMPARE(completed->property("currentIndex").toInt(), 0);
        QQuickItem *episode = ui.item(QStringLiteral("downloadRow_") + kEpisodeId);
        QVERIFY(episode);
        QTRY_VERIFY(episode->property("ring").toBool());
        QVERIFY(!movie->property("ring").toBool());
        // And Up goes back
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_VERIFY(active->hasActiveFocus());
        QTRY_VERIFY(movie->property("ring").toBool());
        // Delete asks before it removes a card it can remove: the running one cannot, the downloaded one can
        QTest::keyClick(ui.window, Qt::Key_Delete);
        QObject *dialog =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("downloadsPageRemoveDialog"));
        QVERIFY(dialog);
        QTest::qWait(200);
        QVERIFY(!dialog->property("visible").toBool());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_VERIFY(completed->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Delete);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(ui.controller.downloads()->downloadState(kEpisodeId), QStringLiteral("completed"));
    }

    void aSeriesRuleFollowsTheSeriesPage()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QObject *action =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("automaticDownloadsAction"));
        QVERIFY(action);
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QObject *dialog = ui.currentDetails()->findChild<QObject *>(QStringLiteral("ruleDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QObject *save = dialog->findChild<QObject *>(QStringLiteral("ruleDialogSave"));
        QVERIFY(save);
        QVERIFY(QMetaObject::invokeMethod(save, "trigger"));
        QTRY_COMPARE(ui.controller.downloads()
                         ->seriesRule(kSeriesId)
                         .value(QStringLiteral("kind"))
                         .toString(),
                     QStringLiteral("nextN"));
        QObject *stop =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("stopDownloadsAction"));
        QVERIFY(stop);
        QVERIFY(QMetaObject::invokeMethod(stop, "trigger"));
        QTRY_VERIFY(ui.controller.downloads()->seriesRule(kSeriesId).isEmpty());
    }

    void theRulesPageListsPausesEditsAndStopsARule()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        Kinefin::DownloadsController *downloads = ui.controller.downloads();
        QVERIFY(downloads->setSeriesRule(kSeriesId, QStringLiteral("Series"),
                                         QStringLiteral("nextN"), -1, 3));
        QVERIFY(ui.clickTab(QStringLiteral("Downloads")));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        // The rules are no longer a block of the Downloads page
        QVERIFY(!ui.item(QStringLiteral("trackedRulesRepeater")));
        QObject *open =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("downloadRulesAction"));
        QVERIFY(open);
        QVERIFY(QMetaObject::invokeMethod(open, "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadRulesPage"));
        QQuickItem *page = ui.currentDetails();
        QTRY_VERIFY(ui.item(QStringLiteral("downloadRule_") + kSeriesId) != nullptr);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Next 3 episodes")));
        QVERIFY(!ui.item(QStringLiteral("downloadRulesEmpty"))->isVisible());

        // Pause and resume, from the switch of the row
        QQuickItem *toggle = ui.item(QStringLiteral("downloadRuleSwitch_") + kSeriesId);
        QVERIFY(toggle);
        QVERIFY(toggle->property("checked").toBool());
        ui.clickCenter(toggle);
        QTRY_VERIFY(!downloads->seriesRule(kSeriesId).value(QStringLiteral("enabled")).toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Next 3 episodes · Paused")));
        QTRY_VERIFY(!toggle->property("checked").toBool());
        ui.clickCenter(toggle);
        QTRY_VERIFY(downloads->seriesRule(kSeriesId).value(QStringLiteral("enabled")).toBool());
        QTRY_VERIFY(toggle->property("checked").toBool());

        // Edit opens the rule dialog on what is stored
        QQuickItem *edit = ui.item(QStringLiteral("downloadRuleEdit_") + kSeriesId);
        QVERIFY(edit);
        QVERIFY(QMetaObject::invokeMethod(edit, "click"));
        QObject *dialog = page->findChild<QObject *>(QStringLiteral("ruleDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(dialog->property("selectedKind").toString(), QStringLiteral("nextN"));
        QCOMPARE(dialog->property("seriesId").toString(), kSeriesId);
        QObject *newEpisodes = dialog->findChild<QObject *>(QStringLiteral("ruleKindNewEpisodes"));
        QVERIFY(newEpisodes);
        QVERIFY(QMetaObject::invokeMethod(newEpisodes, "toggle"));
        QVERIFY(QMetaObject::invokeMethod(newEpisodes, "toggled"));
        QObject *save = dialog->findChild<QObject *>(QStringLiteral("ruleDialogSave"));
        QVERIFY(QMetaObject::invokeMethod(save, "trigger"));
        QTRY_COMPARE(downloads->seriesRule(kSeriesId).value(QStringLiteral("kind")).toString(),
                     QStringLiteral("newEpisodes"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("New episodes")));

        // Stop removes the rule and the page says how to make one
        QQuickItem *stop = ui.item(QStringLiteral("downloadRuleStop_") + kSeriesId);
        QVERIFY(stop);
        QSignalSpy revisions(downloads, &Kinefin::DownloadsController::rulesRevisionChanged);
        QVERIFY(QMetaObject::invokeMethod(stop, "click"));
        QTRY_VERIFY(downloads->seriesRule(kSeriesId).isEmpty());
        QCOMPARE(revisions.size(), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("downloadRulesEmpty"))->isVisible());
        QTRY_VERIFY(!ui.item(QStringLiteral("downloadRule_") + kSeriesId));
    }

    void theRulesPageOpensAboveTheDownloadsTabFromAnyPage()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openDownloadRules"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadRulesPage"));
        // The Downloads tab is under it, and the details page gave way
        QCOMPARE(ui.stackDepth(), 2);
        const QQuickItem *rules = ui.currentDetails();
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openDownloadRules"));
        QTest::qWait(200);
        QCOMPARE(ui.stackDepth(), 2);
        QCOMPARE(ui.currentDetails(), rules);
        QVERIFY(ui.item(QStringLiteral("downloadsPage")) != nullptr);
    }

    void theSettingsLinkNamesHowManySeriesAreTrackedAndOpensThem()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(ui.controller.downloads()->setSeriesRule(kSeriesId, QStringLiteral("Series"),
                                                         QStringLiteral("nextN"), -1, 3));
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QQuickItem *settings = ui.item(QStringLiteral("settingsPage"));
        // Only the Downloads entry has the link
        QVERIFY(!ui.item(QStringLiteral("settingsLinkToRules"))
                || !ui.item(QStringLiteral("settingsRulesCard"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(settings, "selectSection",
                                          Q_ARG(QVariant, QStringLiteral("downloads"))));
        QQuickItem *link = nullptr;
        QTRY_VERIFY((link = ui.item(QStringLiteral("settingsLinkToRules"))) != nullptr);
        QTRY_VERIFY(link->isVisible());
        QTRY_VERIFY(ui.showsText(QStringLiteral("1 series tracked")));
        ui.clickCenter(link);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadRulesPage"));
        QTRY_VERIFY(ui.item(QStringLiteral("downloadRule_") + kSeriesId) != nullptr);
        // Settings stays below the page, the header still marks it, and Back returns to it
        QVERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QCOMPARE(ui.window->property("currentSection").toString(), QStringLiteral("settings"));
        QVERIFY(QMetaObject::invokeMethod(ui.window, "escapeBack"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("settingsPage"));
    }

    // A series or a season is downloaded by its episodes: one top-bar action with a menu, and a dialog that counts what the batch holds before anything is queued
    void theDownloadMenuOfASeriesOffersDownloadAllAndAutomaticDownloads()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        const auto episode = [](int number, bool played) {
            QJsonObject row = fixtureObject(QStringLiteral("episode_item"));
            row.insert(QStringLiteral("Id"),
                       QStringLiteral("%1").arg(number, 32, 16, QLatin1Char('d')));
            row.insert(QStringLiteral("Name"), QStringLiteral("Episode %1").arg(number));
            row.insert(QStringLiteral("CanDownload"), true);
            row.insert(QStringLiteral("UserData"), QJsonObject{{QStringLiteral("Played"), played}});
            return row;
        };
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            QJsonDocument(QJsonObject{{QStringLiteral("Items"),
                                       QJsonArray{episode(1, false), episode(2, true)}},
                                      {QStringLiteral("TotalRecordCount"), 2}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QObject *menu = series->findChild<QObject *>(QStringLiteral("downloadMenuAction"));
        QVERIFY(menu);
        QTRY_VERIFY(menu->property("visible").toBool());
        QCOMPARE(menu->property("text").toString(), QStringLiteral("Download"));
        QCOMPARE(QQmlListReference(menu, "children").count(), 2);
        QObject *all = series->findChild<QObject *>(QStringLiteral("downloadAllAction"));
        QVERIFY(all);
        QVERIFY(QMetaObject::invokeMethod(all, "trigger"));
        QObject *dialog = series->findChild<QObject *>(QStringLiteral("downloadAllDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QObject *summary = dialog->findChild<QObject *>(QStringLiteral("downloadAllSummary"));
        QVERIFY(summary);
        // The count, and the size the sources add up to
        QTRY_VERIFY(summary->property("text").toString().startsWith(
            QStringLiteral("1 episode will be downloaded (")));
        QVERIFY(summary->property("text").toString().endsWith(QStringLiteral(" in all)")));
        QObject *confirm = dialog->findChild<QObject *>(QStringLiteral("downloadAllConfirm"));
        QVERIFY(confirm);
        QVERIFY(confirm->property("enabled").toBool());
        // Leaving the watched ones in changes the count, not the server
        const int reads = ui.server.itemsRoutes.size();
        ui.controller.downloads()->setDownloadAllUnwatchedOnly(false);
        QTRY_VERIFY(summary->property("text").toString().startsWith(
            QStringLiteral("2 episodes will be downloaded (")));
        QCOMPARE(ui.server.itemsRoutes.size(), reads);
        QVERIFY(ui.controller.downloads()
                    ->downloadState(QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('d')))
                    .isEmpty());
        QVERIFY(QMetaObject::invokeMethod(confirm, "trigger"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QVERIFY(!ui.controller.downloads()
                     ->downloadState(QStringLiteral("%1").arg(1, 32, 16, QLatin1Char('d')))
                     .isEmpty());
        QVERIFY(!ui.controller.downloads()
                     ->downloadState(QStringLiteral("%1").arg(2, 32, 16, QLatin1Char('d')))
                     .isEmpty());

        // Closing the dialog drops its plan
        QVERIFY(QMetaObject::invokeMethod(all, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(
            ui.controller.downloads()->downloadAllPlan().value(QStringLiteral("state")).toString(),
            QStringLiteral("idle"));

        // A season has it too, a movie only the plain Download
        QQuickItem *season = openDetails(ui, kSeasonId);
        QVERIFY(season);
        QObject *seasonMenu = season->findChild<QObject *>(QStringLiteral("downloadMenuAction"));
        QVERIFY(seasonMenu);
        QTRY_VERIFY(seasonMenu->property("visible").toBool());
    }

    // The dialog of a paused rule says so, and says where to switch it on
    void theRuleDialogOfAPausedRuleSaysSo()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(ui.controller.downloads()->setSeriesRule(kSeriesId, QStringLiteral("Series"),
                                                         QStringLiteral("nextN"), -1, 2));
        QVERIFY(ui.controller.downloads()->setSeriesRuleEnabled(kSeriesId, false));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QObject *action = series->findChild<QObject *>(QStringLiteral("automaticDownloadsAction"));
        QObject *dialog = series->findChild<QObject *>(QStringLiteral("ruleDialog"));
        QVERIFY(action);
        QVERIFY(dialog);
        QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(dialog->property("paused").toBool());
        QObject *note = dialog->findChild<QObject *>(QStringLiteral("ruleDialogPaused"));
        QVERIFY(note);
        QVERIFY(note->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        // Switched on, the note goes
        QVERIFY(ui.controller.downloads()->setSeriesRuleEnabled(kSeriesId, true));
        QTRY_VERIFY(!dialog->property("paused").toBool());
    }

    void reopeningTheRuleDialogShowsTheStoredKind()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QVERIFY(ui.controller.downloads()->setSeriesRule(kSeriesId, QStringLiteral("Series"),
                                                         QStringLiteral("newEpisodes")));
        QQuickItem *series = openDetails(ui, kSeriesId);
        QVERIFY(series);
        QObject *action =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("automaticDownloadsAction"));
        QVERIFY(action);
        QObject *dialog = ui.currentDetails()->findChild<QObject *>(QStringLiteral("ruleDialog"));
        QVERIFY(dialog);
        for (int round = 0; round < 2; ++round) {
            QVERIFY(QMetaObject::invokeMethod(action, "trigger"));
            QTRY_VERIFY(dialog->property("opened").toBool());
            QCOMPARE(dialog->property("selectedKind").toString(), QStringLiteral("newEpisodes"));
            QObject *radio = dialog->findChild<QObject *>(QStringLiteral("ruleKindNewEpisodes"));
            QVERIFY(radio);
            QVERIFY(radio->property("checked").toBool());
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("opened").toBool());
        }
    }

    void anItemThatCannotBeDownloadedHasNoAction()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        movie.insert(QStringLiteral("CanDownload"), false);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));

        QSignalSpy failed(ui.controller.downloads(), &Kinefin::DownloadsController::downloadFailed);
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_COMPARE(failed.count(), 1);
        QCOMPARE(failed.first().at(1).toString(), QStringLiteral("unsupported"));
        QVERIFY(ui.controller.downloads()->downloadState(kMovieId).isEmpty());

        // The details page hides the action for the same item
        QVERIFY(QMetaObject::invokeMethod(ui.window, "openItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, QVariant())));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTRY_VERIFY(!ui.currentDetails()->property("downloadable").toBool());
    }

    void workOfflineShowsTheDownloadsWithoutASession()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        ui.serveMovie();
        QJsonObject movie = QJsonDocument::fromJson(ui.server.itemsById.value(kMovieId)).object();
        QJsonArray sources = movie.value(QStringLiteral("MediaSources")).toArray();
        QJsonObject source = sources.first().toObject();
        source.insert(QStringLiteral("Size"), 64 * 1024);
        source.insert(QStringLiteral("ETag"), QStringLiteral("etag-1"));
        sources.replace(0, source);
        movie.insert(QStringLiteral("MediaSources"), sources);
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.controller.downloads()->downloadItem(kMovieId));
        QTRY_COMPARE_WITH_TIMEOUT(ui.controller.downloads()->downloadState(kMovieId),
                                  QStringLiteral("completed"), scaled(10000));

        // Work Offline belongs to a connection that failed or ended, not to a live session
        ui.controller.cancel();
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QVERIFY(ui.controller.canWorkOffline());
        QVERIFY(ui.controller.workOffline());
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Offline);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Arcturus (2012)")));
        // Only the Downloads tab is offered, and the menu leaves Offline
        QVERIFY(!ui.shellAction(QStringLiteral("homeTabAction"))->property("visible").toBool());
        QVERIFY(ui.shellAction(QStringLiteral("downloadsTabAction"))->property("visible").toBool());
        QVERIFY(ui.shellAction(QStringLiteral("leaveOfflineAction"))->property("visible").toBool());
        // A downloaded item plays without a session: the player page opens in Offline and leaves with the playback
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVariant shown;
        QVERIFY(QMetaObject::invokeMethod(root, "showPlayerPage", Q_RETURN_ARG(QVariant, shown)));
        QVERIFY(shown.toBool());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playerPage"));
        QVERIFY(QMetaObject::invokeMethod(root, "endPlayback"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("leaveOfflineAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.controller.state(), ConnectionController::Idle);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("serversPage"));
    }

    void theDownloadsPageFollowsTheServerPolicy()
    {
        Ui ui(m_home->path());
        ui.server.canDownload = false;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QCOMPARE(ui.controller.downloads()->canDownload(), false);

        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
        QTRY_VERIFY(ui.item(QStringLiteral("downloadsPermissionNote"))->isVisible());
        QVERIFY(ui.showsText(QStringLiteral("This server does not allow downloads for this user"),
                             false));
        // Settings has no Downloads section for this user: the page offers no way to it
        QVERIFY(ui.item(QStringLiteral("downloadSettingsButton")) == nullptr);

        // The Settings entry disappears with the permission
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("settingsAction")), "trigger"));
        QTRY_VERIFY(ui.item(QStringLiteral("settingsPage")) != nullptr);
        QVERIFY(!ui.item(QStringLiteral("settingsCategory_downloads")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("downloadsTabAction")),
                                          "trigger"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("downloadsPage"));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiDownloads>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_downloads.moc"
