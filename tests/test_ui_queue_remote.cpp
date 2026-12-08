// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
// UI tests of the queue, playlists, cast, SyncPlay, remote sessions and remote input
#include "UiHarness.h"

namespace {
// Opens Remote Sessions and waits for `rows` rows
QObject *openRemoteSessions(const Ui &ui, int rows = 2)
{
    if (!QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                   "trigger"))
        return nullptr;
    QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
    const bool shown =
        dialog
        && qWaitForScaled(
            [&] {
                return dialog->property("opened").toBool()
                       && ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).size() == rows;
            },
            10000);
    return shown ? dialog : nullptr;
}

// The entry of a menu with this object name, null when it has none
QQuickItem *menuEntry(const Ui &ui, const QString &menuName, const QString &entryName)
{
    for (QQuickItem *entry : ui.menuItems(menuName)) {
        if (entry->objectName() == entryName)
            return entry;
    }
    return nullptr;
}

const QString kSignedInUser = QStringLiteral("d5ed5d4e2e5447b58e9f2b6f7bd5c96a");
const QString kOwnSession = QStringLiteral("c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1c1");
const QString kPlayingSession = QStringLiteral("11111111222233334444555566667777");

// The sessions fixture, with `watchers` as AdditionalUsers of its first session, and this device's own session with `ownWatchers`, so Remote Sessions has Also Watching on This Device
QByteArray sessionsWithWatchers(Ui &ui, const QJsonArray &watchers, const QJsonArray &ownWatchers)
{
    QJsonArray sessions = QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
    QJsonObject first = sessions.at(0).toObject();
    first.insert(QStringLiteral("AdditionalUsers"), watchers);
    sessions.replace(0, first);
    sessions.append(
        QJsonObject{{QStringLiteral("Id"), kOwnSession},
                    {QStringLiteral("DeviceId"), ui.controller.playbackClient().deviceId()},
                    {QStringLiteral("DeviceName"), QStringLiteral("This one")},
                    {QStringLiteral("UserId"), kSignedInUser},
                    {QStringLiteral("AdditionalUsers"), ownWatchers}});
    return QJsonDocument(sessions).toJson(QJsonDocument::Compact);
}

QJsonObject watcher(const QString &id, const QString &name)
{
    return QJsonObject{{QStringLiteral("UserId"), id}, {QStringLiteral("UserName"), name}};
}

// The sessions fixture with `name` set to `value` on its first session, the playing one
QByteArray sessionsWithFirstSet(const QString &name, const QJsonValue &value)
{
    QJsonArray sessions = QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
    QJsonObject first = sessions.at(0).toObject();
    first.insert(name, value);
    sessions.replace(0, first);
    return QJsonDocument(sessions).toJson(QJsonDocument::Compact);
}

// The sessions fixture whose playing session plays the fixture episode: its series with a poster, season 1 episode 3, markup in the series name
QByteArray sessionsPlayingAnEpisode()
{
    QJsonArray sessions = QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
    QJsonObject first = sessions.at(0).toObject();
    QJsonObject now = first.value(QStringLiteral("NowPlayingItem")).toObject();
    now.insert(QStringLiteral("Id"), kEpisodeId);
    now.insert(QStringLiteral("Name"), QStringLiteral("The Silent Sea"));
    now.insert(QStringLiteral("Type"), QStringLiteral("Episode"));
    now.insert(QStringLiteral("SeriesName"), QStringLiteral("<b>Night</b> Show"));
    now.insert(QStringLiteral("SeriesId"), kSeriesId);
    now.insert(QStringLiteral("SeriesPrimaryImageTag"), QStringLiteral("seriestag"));
    now.insert(QStringLiteral("ParentIndexNumber"), 1);
    now.insert(QStringLiteral("IndexNumber"), 3);
    now.insert(QStringLiteral("ImageTags"),
               QJsonObject{{QStringLiteral("Primary"), QStringLiteral("epitag")}});
    first.insert(QStringLiteral("NowPlayingItem"), now);
    sessions.replace(0, first);
    return QJsonDocument(sessions).toJson(QJsonDocument::Compact);
}

// The item with this name in the first row of Remote Sessions (the sessions fixture's playing session)
QQuickItem *firstRowItem(const Ui &ui, const QString &name)
{
    const QList<QQuickItem *> rows = ui.itemsStartingWith(QStringLiteral("remoteSessionRow"));
    return rows.isEmpty() ? nullptr : Ui::itemIn(rows.constFirst(), name);
}

// The one visible item whose name starts with `prefix`, null when there is none or more
QQuickItem *visibleItem(const Ui &ui, const QString &prefix)
{
    QQuickItem *found = nullptr;
    for (QQuickItem *candidate : ui.itemsStartingWith(prefix)) {
        if (!candidate->isVisible())
            continue;
        if (found)
            return nullptr;
        found = candidate;
    }
    return found;
}
} // namespace

class TestUiQueueRemote : public UiTestCase {
    Q_OBJECT

  private Q_SLOTS:
    void theSyncPlayDialogListsTheGroupsAsPlainText()
    {
        Ui ui(m_home->path());
        // Markup in a group's or a member's name must show as typed
        ui.server.syncPlayListBody = QByteArrayLiteral(
            "[{\"GroupId\":\"5f1e2d3c4b5a69788796a5b4c3d2e1f0\",\"GroupName\":\"<b>Night</b> "
            "&amp; day\",\"LastUpdatedAt\":\"2026-11-16T16:37:44.5Z\",\"Participants\":[\"alice\","
            "\"<i>bob</i>\"],\"State\":\"Playing\"}]");
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openSyncPlayDialog(ui));
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayGroupRow")).size(), 1);
        QQuickItem *name = ui.item(QStringLiteral("syncPlayRowName"));
        QQuickItem *members = ui.item(QStringLiteral("syncPlayRowMembers"));
        QVERIFY(name && members);
        QCOMPARE(name->property("text").toString(), QStringLiteral("<b>Night</b> &amp; day"));
        QCOMPARE(name->property("textFormat").toInt(), int(Qt::PlainText));
        QCOMPARE(members->property("text").toString(), QStringLiteral("alice, <i>bob</i>"));
        QCOMPARE(members->property("textFormat").toInt(), int(Qt::PlainText));
        // The policy is unknown here, so a new group is offered, with a name already filled in
        QVERIFY(ui.item(QStringLiteral("syncPlayNewGroup"))->isVisible());
        QVERIFY(
            !ui.item(QStringLiteral("syncPlayNameField"))->property("text").toString().isEmpty());
        QVERIFY(!ui.item(QStringLiteral("syncPlayNoGroups"))->isVisible());
    }

    // Opened with the pointer, the SyncPlay dialog shows nothing chosen: a Join button takes the keyboard without its frame, and the name field, whose frame shows whatever the reason, leaves it to the dialog; the first key shows where the keyboard is, and an opening from the keyboard shows it at once
    void theSyncPlayDialogShowsTheFocusOnlyToTheKeyboard_data()
    {
        QTest::addColumn<bool>("groups");
        QTest::newRow("a group to join") << true;
        QTest::newRow("only a new group") << false;
    }

    void theSyncPlayDialogShowsTheFocusOnlyToTheKeyboard()
    {
        QFETCH(bool, groups);
        Ui ui(m_home->path());
        if (!groups)
            ui.server.syncPlayListBody = QByteArrayLiteral("[]");
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QQuickItem *name = nullptr;
        const auto shown = [&] {
            QQuickItem *focused = ui.window->activeFocusItem();
            return focused && (focused == name || focused->property("visualFocus").toBool());
        };
        for (const bool keyboard : {false, true}) {
            ui.window->setProperty("keyboardDriven", keyboard);
            QObject *dialog = openSyncPlayDialog(ui);
            QVERIFY(dialog);
            QTRY_VERIFY((name = ui.item(QStringLiteral("syncPlayNameField"))) != nullptr);
            auto *body = dialog->property("contentItem").value<QQuickItem *>();
            QTRY_VERIFY(body && ui.window->activeFocusItem()
                        && (body->isAncestorOf(ui.window->activeFocusItem())
                            || ui.window->activeFocusItem() == body));
            QTest::qWait(300);
            QCOMPARE(shown(), keyboard);
            QCOMPARE(ui.window->activeFocusItem() == name, keyboard && !groups);
            ui.window->setProperty("keyboardDriven", true);
            QTRY_VERIFY(shown());
            QCOMPARE(ui.window->activeFocusItem() == name, !groups);
            if (groups) {
                // A reload makes the rows anew: the focus stays in the dialog, on the new Join
                QVERIFY(QMetaObject::invokeMethod(dialog->property("groups").value<QObject *>(),
                                                  "reload"));
                QTest::qWait(300);
                QTRY_VERIFY(shown());
                QTRY_COMPARE(ui.window->activeFocusItem()->objectName(),
                             QStringLiteral("syncPlayJoinButton"));
            }
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("visible").toBool());
        }
    }

    void joiningAndLeavingFromTheSyncPlayDialog()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openSyncPlayDialog(ui));
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayGroupRow")).size(), 1);
        QQuickItem *join = ui.item(QStringLiteral("syncPlayJoinButton"));
        QVERIFY(join);
        QVERIFY(QMetaObject::invokeMethod(join, "clicked"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("Join")), 1);
        QCOMPARE(lastSyncPlayBody(ui, QStringLiteral("Join"))
                     .value(QStringLiteral("GroupId"))
                     .toString(),
                 kSyncPlayGroup);
        QTRY_VERIFY(ui.item(QStringLiteral("syncPlayJoining"))->isVisible());
        ui.server.lastConnection()->sendText(
            QString::fromUtf8(fixture(QStringLiteral("ws_syncplay_group_joined"))));
        QTRY_VERIFY(ui.item(QStringLiteral("syncPlayGroup"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("syncPlayGroupName"))->property("text").toString(),
                 QStringLiteral("Movie night"));
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayMember")).size(), 1);
        QVERIFY(ui.itemsStartingWith(QStringLiteral("syncPlayGroupRow")).isEmpty());
        QObject *leave = ui.popup(QStringLiteral("syncPlayLeaveAction"));
        QVERIFY(leave && leave->property("visible").toBool());
        QVERIFY(!ui.popup(QStringLiteral("syncPlayRefreshAction"))->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(leave, "trigger"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("Leave")), 1);
        QTRY_VERIFY(!ui.item(QStringLiteral("syncPlayGroup"))->isVisible());
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayGroupRow")).size(), 1);
    }

    void creatingASyncPlayGroupSendsItsNameAndARefusalShows()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openSyncPlayDialog(ui));
        QQuickItem *field = ui.item(QStringLiteral("syncPlayNameField"));
        QVERIFY(field);
        field->setProperty("text", QStringLiteral("Movie night"));
        QVERIFY(
            QMetaObject::invokeMethod(ui.item(QStringLiteral("syncPlayCreateButton")), "clicked"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("New")), 1);
        QCOMPARE(lastSyncPlayBody(ui, QStringLiteral("New")),
                 (QJsonObject{{QStringLiteral("GroupName"), QStringLiteral("Movie night")}}));
        ui.server.lastConnection()->sendText(syncPlayUpdate(
            QStringLiteral("CreateGroupDenied"), QString(), QString(32, QLatin1Char('0'))));
        QQuickItem *failure = ui.item(QStringLiteral("syncPlayFailure"));
        QVERIFY(failure);
        QTRY_VERIFY(failure->isVisible());
        QVERIFY(!ui.item(QStringLiteral("syncPlayJoining"))->isVisible());
    }

    void theSyncPlayEntryFollowsTheUsersPolicy()
    {
        Ui ui(m_home->path());
        ui.server.syncPlayAccess = QStringLiteral("JoinGroups");
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Joining only: no new group, and the empty list says whom to ask
        ui.server.syncPlayListBody = QByteArrayLiteral("[]");
        QVERIFY(openSyncPlayDialog(ui));
        QQuickItem *empty = ui.item(QStringLiteral("syncPlayNoGroups"));
        QVERIFY(empty);
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(!ui.item(QStringLiteral("syncPlayNewGroup"))->isVisible());
        QVERIFY(!ui.syncPlay.canCreate());
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("syncPlayDialog")), "close"));
        // No SyncPlay at all: the entry goes, at the next answer of /Users/Me
        ui.server.syncPlayAccess = QStringLiteral("None");
        QVERIFY(ui.controller.playbackClient().verifySession());
        QObject *action = ui.shellAction(QStringLiteral("syncPlayAction"));
        QTRY_VERIFY(!action->property("visible").toBool());
        QVERIFY(!ui.syncPlay.available());
    }

    void theSyncPlayGroupsThatFailToLoadOfferRetry()
    {
        Ui ui(m_home->path());
        ui.server.syncPlayListStatus = 500;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openSyncPlayDialog(ui));
        QQuickItem *failed = ui.item(QStringLiteral("syncPlayGroupsFailed"));
        QVERIFY(failed);
        QTRY_VERIFY(failed->isVisible());
        QVERIFY(!ui.item(QStringLiteral("syncPlayGroupsBusy"))->isVisible());
        ui.server.syncPlayListStatus = 200;
        const int asked = ui.server.syncPlayListRequests;
        QVERIFY(QMetaObject::invokeMethod(ui.popup(QStringLiteral("syncPlayRefreshAction")),
                                          "trigger"));
        QTRY_VERIFY(ui.server.syncPlayListRequests > asked);
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayGroupRow")).size(), 1);
        QVERIFY(!failed->isVisible());
    }

    // The rail's SyncPlay entry opens the dialog; while a group is joined it opens the group's menu with the quick actions of the dialog, and its accessible name, and its tooltip while the playback is out of step or the group waits, say who is in it, whether the playback keeps in step and whether the group waits
    void theRailShowsTheJoinedSyncPlayGroupAndItsQuickActions()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1200));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *button = ui.item(QStringLiteral("syncPlayButton"));
        QVERIFY(button);
        QTRY_VERIFY(ui.syncPlay.available() && ui.server.lastConnection());
        // Outside a group the entry opens the dialog, under its own name
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(button->property("text").toString(), QStringLiteral("SyncPlay"));
        QCOMPARE(accessibleNameOf(button), QStringLiteral("SyncPlay"));
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QObject *dialog = ui.popup(QStringLiteral("syncPlayDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());
        // Joined, with a name that is markup and twelve people
        QVERIFY(ui.syncPlay.joinGroup(kSyncPlayGroup));
        QStringList people;
        for (int i = 1; i <= 12; ++i)
            people << QStringLiteral("<i>guest</i> %1").arg(i);
        ui.server.lastConnection()->sendText(syncPlayUpdate(
            QStringLiteral("GroupJoined"),
            QJsonObject{{QStringLiteral("GroupId"), kSyncPlayGroup},
                        {QStringLiteral("GroupName"), QStringLiteral("<b>Night</b> & day")},
                        {QStringLiteral("State"), QStringLiteral("Idle")},
                        {QStringLiteral("Participants"), QJsonArray::fromStringList(people)},
                        {QStringLiteral("LastUpdatedAt"),
                         QStringLiteral("2026-11-16T16:37:42.0164616Z")}}));
        QTRY_COMPARE(button->property("summary").toString(),
                     QStringLiteral("SyncPlay group <b>Night</b> & day: 12 people"));
        QCOMPARE(accessibleNameOf(button), button->property("summary").toString());
        // The label under the icon stays
        QCOMPARE(button->property("text").toString(), QStringLiteral("SyncPlay"));
        QCOMPARE(button->property("iconOpacity").toDouble(), 1.0);
        QVERIFY(!ui.item(QStringLiteral("syncPlayWaitingBadge"))->isVisible());
        // The entry stands in the rail, under the remote sessions and above the main menu
        const QQuickItem *rail = ui.sidebar();
        QVERIFY(rail && rail->isAncestorOf(button));
        const auto top = [](const QQuickItem *item) { return item->mapToScene(QPointF(0, 0)).y(); };
        QVERIFY(top(ui.item(QStringLiteral("remoteSessionsButton"))) < top(button));
        QVERIFY(top(button) < top(ui.item(QStringLiteral("sidebarMenuButton"))));

        // The menu: the group, ten names and "and 2 more", then the actions
        QObject *menu = ui.popup(QStringLiteral("syncPlayGroupMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        const auto named = [&](const QString &name) {
            QList<QQuickItem *> found;
            for (QQuickItem *item : ui.menuItems(QStringLiteral("syncPlayGroupMenu"))) {
                if (item->objectName() == name)
                    found.append(item);
            }
            return found;
        };
        QCOMPARE(named(QStringLiteral("syncPlayMenuGroup")).size(), 1);
        QCOMPARE(named(QStringLiteral("syncPlayMenuGroup"))
                     .constFirst()
                     ->property("plainText")
                     .toString(),
                 QStringLiteral("<b>Night</b> & day"));
        QTRY_COMPARE(named(QStringLiteral("syncPlayMenuMember")).size(), 10);
        QCOMPARE(named(QStringLiteral("syncPlayMenuMember"))
                     .constFirst()
                     ->property("plainText")
                     .toString(),
                 QStringLiteral("<i>guest</i> 1"));
        QQuickItem *more = named(QStringLiteral("syncPlayMenuMore")).constFirst();
        QVERIFY(more->isVisible());
        QCOMPARE(more->property("text").toString(), QStringLiteral("and 2 more"));
        QCOMPARE(
            named(QStringLiteral("syncPlayMenuFollow")).constFirst()->property("text").toString(),
            QStringLiteral("Stop Following"));
        // The popup sits by its button, inside the window
        QTRY_VERIFY2(popupProblem(menu, button, ui.window, false, true).isEmpty(),
                     qPrintable(popupProblem(menu, button, ui.window, false, true)));

        // Stop Following sends what the dialog's button sends, and the icon of the button dims
        QVERIFY(QMetaObject::invokeMethod(named(QStringLiteral("syncPlayMenuFollow")).constFirst(),
                                          "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("SetIgnoreWait")), 1);
        QTRY_VERIFY(button->property("iconOpacity").toDouble() < 1.0);
        QVERIFY(button->property("summary").toString().endsWith(QStringLiteral("Not following")));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(
            named(QStringLiteral("syncPlayMenuFollow")).constFirst()->property("text").toString(),
            QStringLiteral("Follow Again"));
        QVERIFY(QMetaObject::invokeMethod(named(QStringLiteral("syncPlayMenuFollow")).constFirst(),
                                          "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("SetIgnoreWait")), 2);
        QTRY_COMPARE(button->property("iconOpacity").toDouble(), 1.0);

        // The group waits for someone: a badge on the icon and the words in the tooltip
        ui.server.lastConnection()->sendText(
            syncPlayUpdate(QStringLiteral("StateUpdate"),
                           QJsonObject{{QStringLiteral("State"), QStringLiteral("Waiting")},
                                       {QStringLiteral("Reason"), QStringLiteral("Buffer")}}));
        QTRY_VERIFY(ui.item(QStringLiteral("syncPlayWaitingBadge"))->isVisible());
        QVERIFY(
            button->property("summary").toString().endsWith(QStringLiteral("Waiting for others")));

        // A window too narrow for the rail keeps the group in the drawer's row: the main menu has no SyncPlay of its own
        QVERIFY(ui.opensWindowOfWidth(ui.window->minimumWidth()));
        QTRY_VERIFY(!button->isVisible());
        QObject *main = ui.openMainMenuByClick();
        QVERIFY(main);
        QVERIFY(!ui.shellHeader()->findChild<QObject *>(QStringLiteral("syncPlayGroupSubmenu")));
        QVERIFY(!ui.shownMenuNames(QStringLiteral("mainMenu"))
                     .contains(QStringLiteral("menuSyncPlayItem")));
        QVERIFY(Ui::closeMenu(main));

        // Leave Group leaves, and the entry stays for the dialog
        QVERIFY(ui.opensWindowOfWidth(1200));
        QTRY_VERIFY(button->isVisible());
        QVERIFY(QMetaObject::invokeMethod(button, "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(named(QStringLiteral("syncPlayMenuLeave")).constFirst(),
                                          "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("Leave")), 1);
        ui.server.lastConnection()->sendText(
            QString::fromUtf8(fixture(QStringLiteral("ws_syncplay_group_left"))));
        QTRY_VERIFY(button->property("summary").toString().isEmpty());
        QVERIFY(button->isVisible());
        QCOMPARE(accessibleNameOf(button), QStringLiteral("SyncPlay"));
        QCOMPARE(button->property("iconOpacity").toDouble(), 1.0);
    }

    void theSyncPlayDialogShowsAndEditsTheGroupQueue()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(syncPlayJoined(ui));
        const QString first = QStringLiteral("9a8b7c6d5e4f40312a1b2c3d4e5f6071");
        const QString second = QStringLiteral("9a8b7c6d5e4f40312a1b2c3d4e5f6072");
        ui.server.lastConnection()->sendText(syncPlayUpdate(
            QStringLiteral("PlayQueue"),
            QJsonObject{{QStringLiteral("Reason"), QStringLiteral("NewPlaylist")},
                        {QStringLiteral("LastUpdate"),
                         QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)},
                        {QStringLiteral("Playlist"),
                         QJsonArray{QJsonObject{{QStringLiteral("ItemId"), kMovieId},
                                                {QStringLiteral("PlaylistItemId"), first}},
                                    QJsonObject{{QStringLiteral("ItemId"), kMovieId},
                                                {QStringLiteral("PlaylistItemId"), second}}}},
                        {QStringLiteral("PlayingItemIndex"), 0},
                        {QStringLiteral("StartPositionTicks"), 0},
                        {QStringLiteral("IsPlaying"), false},
                        {QStringLiteral("ShuffleMode"), QStringLiteral("Sorted")},
                        {QStringLiteral("RepeatMode"), QStringLiteral("RepeatNone")}}));
        QVERIFY(openSyncPlayDialog(ui));
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayQueueRow")).size(), 2);
        // The names come from the server, as plain text
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayQueueTitle"))
                         .first()
                         ->property("text")
                         .toString(),
                     QStringLiteral("Arcturus (2012)"));
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("syncPlayQueueTitle"))
                     .first()
                     ->property("textFormat")
                     .toInt(),
                 int(Qt::PlainText));
        QVERIFY(ui.itemsStartingWith(QStringLiteral("syncPlayQueueRow"))
                    .first()
                    ->property("highlighted")
                    .toBool());
        // The second entry: up and out are in its More Actions menu, play is beside it
        QQuickItem *more = ui.itemsStartingWith(QStringLiteral("syncPlayQueueMore")).at(1);
        QVERIFY(QMetaObject::invokeMethod(more, "click"));
        QObject *moveUp = more->findChild<QObject *>(QStringLiteral("syncPlayQueueUp"));
        QVERIFY(moveUp);
        // The menu sits beside its button, inside the window
        QObject *queueMenu = moveUp->property("menu").value<QObject *>();
        QVERIFY(queueMenu);
        QTRY_VERIFY(queueMenu->property("opened").toBool());
        QTRY_VERIFY2(popupProblem(queueMenu, more, ui.window).isEmpty(),
                     qPrintable(popupProblem(queueMenu, more, ui.window)));
        QVERIFY(QMetaObject::invokeMethod(moveUp, "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("MovePlaylistItem")), 1);
        QCOMPARE(lastSyncPlayBody(ui, QStringLiteral("MovePlaylistItem"))
                     .value(QStringLiteral("NewIndex"))
                     .toInt(),
                 0);
        QVERIFY(QMetaObject::invokeMethod(
            ui.itemsStartingWith(QStringLiteral("syncPlayQueuePlay")).at(1), "clicked"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("SetPlaylistItem")), 1);
        QCOMPARE(lastSyncPlayBody(ui, QStringLiteral("SetPlaylistItem"))
                     .value(QStringLiteral("PlaylistItemId"))
                     .toString(),
                 second);
        more = ui.itemsStartingWith(QStringLiteral("syncPlayQueueMore")).at(1);
        QVERIFY(QMetaObject::invokeMethod(more, "click"));
        QObject *removeEntry = more->findChild<QObject *>(QStringLiteral("syncPlayQueueRemove"));
        QVERIFY(removeEntry);
        QVERIFY(QMetaObject::invokeMethod(removeEntry, "click"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("RemoveFromPlaylist")), 1);
        // Not following, then following again
        QObject *follow = ui.popup(QStringLiteral("syncPlayFollowAction"));
        QVERIFY(follow && follow->property("visible").toBool());
        QCOMPARE(follow->property("text").toString(), QStringLiteral("Stop Following"));
        QVERIFY(QMetaObject::invokeMethod(follow, "trigger"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("SetIgnoreWait")), 1);
        QTRY_VERIFY(ui.item(QStringLiteral("syncPlayNotFollowing"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(follow, "trigger"));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("SetIgnoreWait")), 2);
        QTRY_VERIFY(!ui.item(QStringLiteral("syncPlayNotFollowing"))->isVisible());
    }

    void playNextGoesToTheSyncPlayGroupWhileItFollows()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(syncPlayJoined(ui));
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(QMetaObject::invokeMethod(root, "queueItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, true)));
        QTRY_COMPARE(syncPlayRequests(ui, QStringLiteral("Queue")), 1);
        QCOMPARE(
            lastSyncPlayBody(ui, QStringLiteral("Queue")).value(QStringLiteral("Mode")).toString(),
            QStringLiteral("QueueNext"));
        QCOMPARE(ui.controller.queue()->count(), 0);
        // Not following, the user's own queue takes it
        ui.syncPlay.stopFollowing();
        QVERIFY(QMetaObject::invokeMethod(root, "queueItem", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, false)));
        QTRY_COMPARE(ui.controller.queue()->count(), 1);
        QCOMPARE(syncPlayRequests(ui, QStringLiteral("Queue")), 1);
    }

    void thePlayerShowsTheSyncPlayGroup()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QVERIFY(!page->property("grouped").toBool());
        QVERIFY(syncPlayJoined(ui));
        QTRY_VERIFY(page->property("grouped").toBool());
        QObject *button = ui.item(QStringLiteral("playerSyncPlayButton"));
        QVERIFY(button);
        // The group's dialog opens over the player, whose page hides the shell's header
        QVERIFY(QMetaObject::invokeMethod(button, "clicked"));
        QObject *dialog = ui.popup(QStringLiteral("syncPlayDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("syncPlayGroup"))->isVisible());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        // The group plays at its own pace; its repeat is the group's, and there is no queue to shuffle yet
        QVERIFY(!ui.popup(QStringLiteral("playerSpeedMenu"))->property("enabled").toBool());
        QVERIFY(ui.popup(QStringLiteral("playerRepeatMenu"))->property("enabled").toBool());
        QVERIFY(!ui.popup(QStringLiteral("playerShuffleItem"))->property("enabled").toBool());
        ui.server.lastConnection()->sendText(
            syncPlayUpdate(QStringLiteral("StateUpdate"),
                           QJsonObject{{QStringLiteral("State"), QStringLiteral("Waiting")},
                                       {QStringLiteral("Reason"), QStringLiteral("Buffer")}}));
        QTRY_VERIFY(ui.item(QStringLiteral("playerGroupWaiting"))->isVisible());
        ui.server.lastConnection()->sendText(
            syncPlayUpdate(QStringLiteral("UserJoined"), QStringLiteral("<b>bob</b>")));
        QQuickItem *notice = ui.item(QStringLiteral("playerGroupNotice"));
        QVERIFY(notice);
        QTRY_VERIFY(notice->isVisible());
        QVERIFY(notice->property("text").toString().contains(QStringLiteral("<b>bob</b>")));
        QCOMPARE(notice->property("textFormat").toInt(), int(Qt::PlainText));
        // Left, the menus are the user's again
        ui.syncPlay.leaveGroup();
        QTRY_VERIFY(ui.popup(QStringLiteral("playerSpeedMenu"))->property("enabled").toBool());
        QVERIFY(!ui.item(QStringLiteral("playerGroupWaiting"))->isVisible());
    }

    void theSyncPlayGroupsItemOpensThePlayer()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(ui.engine.rootObjects().constFirst()->setProperty(
            "player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(syncPlayJoined(ui));
        const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
        ui.server.lastConnection()->sendText(syncPlayUpdate(
            QStringLiteral("PlayQueue"),
            QJsonObject{
                {QStringLiteral("Reason"), QStringLiteral("NewPlaylist")},
                {QStringLiteral("LastUpdate"), now},
                {QStringLiteral("Playlist"),
                 QJsonArray{QJsonObject{{QStringLiteral("ItemId"), kMovieId},
                                        {QStringLiteral("PlaylistItemId"),
                                         QStringLiteral("9a8b7c6d5e4f40312a1b2c3d4e5f6071")}}}},
                {QStringLiteral("PlayingItemIndex"), 0},
                {QStringLiteral("StartPositionTicks"), 0},
                {QStringLiteral("IsPlaying"), false},
                {QStringLiteral("ShuffleMode"), QStringLiteral("Sorted")},
                {QStringLiteral("RepeatMode"), QStringLiteral("RepeatNone")}}));
        QTRY_VERIFY(ui.currentDetails()
                    && ui.currentDetails()->objectName() == QStringLiteral("playerPage"));
    }

    void theRemoteSessionsDialogExplainsAnEmptyListAndOffersOneRefresh()
    {
        Ui ui(m_home->path());
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("[]"));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *empty = ui.item(QStringLiteral("remoteSessionsEmpty"));
        QVERIFY(empty);
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(!ui.item(QStringLiteral("remoteSessionsBusy"))->isVisible());
        QVERIFY(!ui.item(QStringLiteral("remoteSessionsFailed"))->isVisible());
        QVERIFY(ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).isEmpty());

        // The footer keeps its Refresh under the placeholder, so the dialog keeps its size
        QObject *footerRefresh = ui.popup(QStringLiteral("remoteRefreshAction"));
        QVERIFY(footerRefresh);
        QVERIFY(footerRefresh->property("visible").toBool());
        const int asked = ui.server.listingRoutes.value(QStringLiteral("Sessions")).size();
        QVERIFY(QMetaObject::invokeMethod(footerRefresh, "trigger"));
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Sessions")).size() > asked);
        QTRY_COMPARE(ui.controller.remoteSessions()->status(), Kinefin::RemoteSessionsModel::Ready);
        QVERIFY(empty->isVisible());
    }

    void theRemoteSessionsDialogSpinsUntilTheFirstAnswerAndOnRetryOnly()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        Kinefin::RemoteSessionsModel *remote = ui.controller.remoteSessions();
        // The held replies are answered with the report status: a failing one
        ui.server.reportStatus = 500;
        ui.server.heldFamilies.insert(QStringLiteral("Sessions"));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *busy = ui.item(QStringLiteral("remoteSessionsBusy"));
        QQuickItem *failed = ui.item(QStringLiteral("remoteSessionsFailed"));
        QVERIFY(busy && failed);
        QTRY_VERIFY(busy->isVisible());
        QVERIFY(!failed->isVisible());

        // The first answer stops the spinner, and a failure shows the box
        QTRY_VERIFY(ui.server.heldCount() >= 1);
        ui.server.heldFamilies.clear();
        ui.server.releaseHeld();
        QTRY_VERIFY(failed->isVisible());
        QVERIFY(!busy->isVisible());
        QVERIFY(!dialog->property("retrying").toBool());

        // Retry: the box gives way to the spinner while the request is out
        ui.server.listingStatus.insert(QStringLiteral("Sessions"), 500);
        ui.server.heldFamilies.insert(QStringLiteral("Sessions"));
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_VERIFY(busy->isVisible());
        QVERIFY(!failed->isVisible());
        QVERIFY(dialog->property("retrying").toBool());

        // A retry that fails again brings the box back and stops the spinner
        QTRY_VERIFY(ui.server.heldCount() >= 1);
        ui.server.heldFamilies.clear();
        ui.server.releaseHeld();
        QTRY_VERIFY(failed->isVisible());
        QVERIFY(!busy->isVisible());
        QVERIFY(!dialog->property("retrying").toBool());

        // One that works shows the devices
        ui.server.listingStatus.remove(QStringLiteral("Sessions"));
        QVERIFY(ui.clickButton(QStringLiteral("Retry")));
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).size(), 2);
        QVERIFY(!failed->isVisible());
        QVERIFY(!busy->isVisible());
        // Each row shows the kind of its device: a desktop client and a browser
        QStringList icons;
        for (QQuickItem *badge : ui.itemsStartingWith(QStringLiteral("remoteDeviceBadge")))
            icons << badge->property("iconName").toString();
        icons.sort();
        QCOMPARE(icons, (QStringList{QStringLiteral("computer-symbolic"),
                                     QStringLiteral("internet-web-browser-symbolic")}));
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);

        // A poll after an answer changes nothing on screen: no spinner, the rows stay
        ui.server.heldFamilies.insert(QStringLiteral("Sessions"));
        remote->reload();
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Loading);
        QTest::qWait(100);
        QVERIFY(!busy->isVisible());
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).size(), 2);
    }

    void theRemoteSessionsDialogReportsAFailedCommandUntilTheNextOne()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QString message =
            QStringLiteral("The remote command failed. Refresh the devices and try again");
        ui.server.remoteCommandStatus = 500;
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QQuickItem *pause = nullptr;
        QTRY_VERIFY((pause = ui.item(QStringLiteral("remotePauseButton")))
                    && pause->hasActiveFocus());
        QVERIFY(!ui.showsText(message));
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_VERIFY(ui.controller.remoteSessions()->commandFailed());
        QTRY_VERIFY(ui.showsText(message));

        // The next command that goes out clears the box
        ui.server.remoteCommandStatus = 204;
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_VERIFY(!ui.showsText(message));
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 2);
    }

    void remoteSessionsDialogControlsASession()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const int depth = ui.stackDepth();
        Kinefin::RemoteSessionsModel *remote = ui.controller.remoteSessions();
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        // A dialog, not a page: the stack keeps its depth
        QCOMPARE(ui.stackDepth(), depth);
        QTRY_COMPARE(ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).size(), 2);

        // Only the playing session offers its buttons, and the keyboard starts on the first one
        QQuickItem *pause = ui.item(QStringLiteral("remotePauseButton"));
        QVERIFY(pause);
        QVERIFY(pause->isVisible());
        QTRY_VERIFY(pause->hasActiveFocus());

        const int polls = ui.server.listingRoutes.value(QStringLiteral("Sessions")).size();
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 1);
        QVERIFY(ui.server.remoteCommandRoutes.constFirst().endsWith("/Playing/Pause"));
        // The command reloads the sessions: the rows stay, and so does the focus
        QTRY_VERIFY(ui.server.listingRoutes.value(QStringLiteral("Sessions")).size() > polls);
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        QTRY_VERIFY(!remote->commandPending());
        QCOMPARE(ui.item(QStringLiteral("remotePauseButton")), pause);
        QVERIFY(pause->hasActiveFocus());
        remote->reload();
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        QCOMPARE(ui.item(QStringLiteral("remotePauseButton")), pause);
        QVERIFY(pause->hasActiveFocus());

        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Idle);
        QCOMPARE(ui.stackDepth(), depth);
    }

    void theRemoteCardNamesTheEpisodeAndOpensItsPage()
    {
        Ui ui(m_home->path());
        ui.serveShow();
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"), sessionsPlayingAnEpisode());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const int depth = ui.stackDepth();
        QObject *dialog = openRemoteSessions(ui);
        QVERIFY(dialog);

        // The title, then the series and the year, and the episode in a badge, as plain text; the cover is the series poster
        QQuickItem *title = firstRowItem(ui, QStringLiteral("remoteNowPlaying"));
        QQuickItem *detail = firstRowItem(ui, QStringLiteral("remoteNowPlayingDetail"));
        QQuickItem *episode = firstRowItem(ui, QStringLiteral("remoteEpisodeBadge"));
        QQuickItem *cover = firstRowItem(ui, QStringLiteral("remoteCoverImage"));
        QQuickItem *open = firstRowItem(ui, QStringLiteral("remoteCover"));
        QVERIFY(title && detail && episode && cover && open);
        QCOMPARE(title->property("text").toString(), QStringLiteral("The Silent Sea"));
        QCOMPARE(detail->property("text").toString(), QStringLiteral("<b>Night</b> Show · 2012"));
        QCOMPARE(detail->property("textFormat").toInt(), int(Qt::PlainText));
        QVERIFY(episode->isVisible());
        QCOMPARE(episode->property("caption").toString(), QStringLiteral("S1:E3"));
        QCOMPARE(episode->property("accessibleName").toString(),
                 QStringLiteral("Season 1, Episode 3"));
        // An episode has Previous beside Pause and Stop, framed as they are, and it goes to the session
        QQuickItem *previous = firstRowItem(ui, QStringLiteral("remotePreviousButton"));
        QVERIFY(previous && previous->isVisible());
        for (QQuickItem *button : {previous, firstRowItem(ui, QStringLiteral("remotePauseButton")),
                                   firstRowItem(ui, QStringLiteral("remoteStopButton"))})
            QVERIFY2(!button->inherits("QQuickToolButton"), qPrintable(button->objectName()));
        QVERIFY(firstRowItem(ui, QStringLiteral("remoteInfoButton"))->inherits("QQuickToolButton"));
        QVERIFY(QMetaObject::invokeMethod(previous, "click"));
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 1);
        QVERIFY(ui.server.remoteCommandRoutes.constFirst().endsWith("/Playing/PreviousTrack"));
        // A narrow card keeps the episode badge whole: the series beside it gives way
        const int wide = ui.window->width();
        QVERIFY(ui.opensWindowOfWidth(440));
        QTRY_VERIFY(!open->isVisible());
        QVERIFY(episode->width() >= episode->implicitWidth());
        QVERIFY(ui.opensWindowOfWidth(wide));
        QTRY_VERIFY(open->isVisible());
        int found = 0;
        const QStringList problems = ui.notPlainText(QStringLiteral("<b>Night</b>"), &found);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
        QVERIFY(found >= 1);
        QCOMPARE(cover->property("source").toUrl(),
                 ui.controller.playbackClient().imageUrl(kSeriesId, QStringLiteral("Primary"),
                                                         Kinefin::RemoteSessionsModel::ImageWidth,
                                                         QStringLiteral("seriestag")));
        QVERIFY(open->isVisible() && open->isEnabled());
        QCOMPARE(open->property("text").toString(), QStringLiteral("Go to The Silent Sea"));

        // The idle session has neither a cover nor a button
        const QList<QQuickItem *> rows = ui.itemsStartingWith(QStringLiteral("remoteSessionRow"));
        QCOMPARE(rows.size(), 2);
        QVERIFY(!Ui::itemIn(rows.at(1), QStringLiteral("remoteCover"))->isVisible());
        QVERIFY(!Ui::itemIn(rows.at(1), QStringLiteral("remoteNowPlayingDetail"))->isVisible());

        // The cover closes the dialog and opens the episode's own page, not the series'
        QVERIFY(QMetaObject::invokeMethod(open, "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("itemDetailsPage")
                    && ui.currentDetails()->property("itemId").toString() == kEpisodeId);
        // The page opened once the dialog had gone, so the keyboard is on it
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && (ui.window->activeFocusItem() == ui.currentDetails()
                        || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
    }

    // A paused session that takes no commands has no Resume button to show its state: a pause mark stands before its position
    void aPausedSessionWithoutControlsShowsItsState()
    {
        Ui ui(m_home->path());
        QJsonArray sessions =
            QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
        QJsonObject first = sessions.at(0).toObject();
        QJsonObject state = first.value(QStringLiteral("PlayState")).toObject();
        state.insert(QStringLiteral("IsPaused"), true);
        first.insert(QStringLiteral("PlayState"), state);
        first.insert(QStringLiteral("SupportsMediaControl"), false);
        sessions.replace(0, first);
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        QJsonDocument(sessions).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        QVERIFY(!firstRowItem(ui, QStringLiteral("remotePauseButton"))->isVisible());
        QVERIFY(firstRowItem(ui, QStringLiteral("remotePausedIcon"))->isVisible());
    }

    // The elapsed time has tabular digits and the width of its widest text: the bar beside it stays where it is while the numbers change
    void theRemoteBarStaysWhileTheTimeChanges()
    {
        Ui ui(m_home->path());
        // Within the fixture's 18 minutes: 11:11, narrow in a proportional font, then 08:08, wide
        const auto at = [](qint64 seconds) {
            QJsonArray sessions =
                QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
            QJsonObject first = sessions.at(0).toObject();
            QJsonObject state = first.value(QStringLiteral("PlayState")).toObject();
            state.insert(QStringLiteral("PositionTicks"), seconds * 10'000'000);
            state.insert(QStringLiteral("IsPaused"), true);
            first.insert(QStringLiteral("PlayState"), state);
            sessions.replace(0, first);
            return QJsonDocument(sessions).toJson(QJsonDocument::Compact);
        };
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"), at(11 * 60 + 11));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        QQuickItem *elapsed = firstRowItem(ui, QStringLiteral("remoteElapsed"));
        QQuickItem *slider = firstRowItem(ui, QStringLiteral("remoteSeekSlider"));
        QVERIFY(elapsed && slider);
        const QString narrow = elapsed->property("text").toString();
        const qreal x = slider->mapToScene(QPointF(0, 0)).x();
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"), at(8 * 60 + 8));
        QVERIFY(
            QMetaObject::invokeMethod(ui.popup(QStringLiteral("remoteRefreshAction")), "trigger"));
        QTRY_VERIFY(elapsed->property("text").toString() != narrow);
        QCOMPARE(slider->mapToScene(QPointF(0, 0)).x(), x);
        QCOMPARE(elapsed->property("font").value<QFont>().featureValue(QFont::Tag("tnum")), 1U);
    }

    void theRemoteCardShowsAMoviesYearAndCover()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        QQuickItem *detail = firstRowItem(ui, QStringLiteral("remoteNowPlayingDetail"));
        QQuickItem *episode = firstRowItem(ui, QStringLiteral("remoteEpisodeBadge"));
        // The bar has no tick marks, which would read as chapters
        QQuickItem *slider = firstRowItem(ui, QStringLiteral("remoteSeekSlider"));
        QVERIFY(slider);
        bool styled = false;
        for (QQuickItem *item : allItems(slider)) {
            const QVariant control = item->property("activeControl");
            if (control.isValid()) {
                styled = true;
                QCOMPARE(control.toString(), QString());
            }
        }
        QVERIFY(styled);
        QQuickItem *cover = firstRowItem(ui, QStringLiteral("remoteCoverImage"));
        QVERIFY(detail && episode && cover);
        // A movie has its year under its title, no episode badge and no Previous, which a single movie has nothing for
        QCOMPARE(detail->property("text").toString(), QStringLiteral("2012"));
        QVERIFY(detail->isVisible());
        QVERIFY(!episode->isVisible());
        QVERIFY(!firstRowItem(ui, QStringLiteral("remotePreviousButton"))->isVisible());
        QVERIFY(firstRowItem(ui, QStringLiteral("remotePauseButton"))->isVisible());
        QCOMPARE(cover->property("source").toUrl(),
                 ui.controller.playbackClient().imageUrl(kMovieId, QStringLiteral("Primary"),
                                                         Kinefin::RemoteSessionsModel::ImageWidth,
                                                         QStringLiteral("arcturusprimarytag")));

        // A narrow card leaves the cover out, and Go to Item in the session's menu does what it does
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(dialog && menu);
        QQuickItem *coverButton = firstRowItem(ui, QStringLiteral("remoteCover"));
        QVERIFY(coverButton && coverButton->isVisible());
        QVERIFY(ui.opensWindowOfWidth(440));
        QTRY_VERIFY(!coverButton->isVisible());
        const int depth = ui.stackDepth();
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            menuEntry(ui, QStringLiteral("remoteSessionMenu"), QStringLiteral("remoteGoToItem")),
            "click"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(ui.stackDepth(), depth + 1);
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("itemDetailsPage")
                    && ui.currentDetails()->property("itemId").toString() == kMovieId);
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && (ui.window->activeFocusItem() == ui.currentDetails()
                        || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
    }

    // Opened with the pointer, the dialog gives the keyboard to the first Pause button without its focus frame, so nothing looks chosen until the pointer is on it; opened from the keyboard, the frame shows where the keys are
    void theRemoteDialogShowsTheFocusFrameOnlyToTheKeyboard()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        for (const bool keyboard : {false, true}) {
            ui.window->setProperty("keyboardDriven", keyboard);
            QObject *dialog = openRemoteSessions(ui);
            QVERIFY(dialog);
            QQuickItem *pause = nullptr;
            QTRY_VERIFY((pause = firstRowItem(ui, QStringLiteral("remotePauseButton")))
                        && pause->hasActiveFocus());
            QCOMPARE(pause->property("visualFocus").toBool(), keyboard);
            // The first key after a pointer opening shows the frame
            ui.window->setProperty("keyboardDriven", true);
            QTRY_VERIFY(pause->property("visualFocus").toBool());
            QVERIFY(pause->hasActiveFocus());
            QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
            QTRY_VERIFY(!dialog->property("visible").toBool());
        }
    }

    // The Playback Info button of a playing row opens the panel of how it plays: the client and its method, a transcode's target codecs, bitrate and reasons in words, and the titles of the streams as plain text; a session that plays nothing has no button
    void theRemoteInfoButtonShowsHowTheSessionPlays()
    {
        Ui ui(m_home->path());
        QJsonArray sessions =
            QJsonDocument::fromJson(fixture(QStringLiteral("sessions_list"))).array();
        QJsonObject first = sessions.at(0).toObject();
        QJsonObject state = first.value(QStringLiteral("PlayState")).toObject();
        state.insert(QStringLiteral("PlayMethod"), QStringLiteral("Transcode"));
        state.insert(QStringLiteral("AudioStreamIndex"), 2);
        state.insert(QStringLiteral("IsPaused"), true);
        first.insert(QStringLiteral("PlayState"), state);
        first.insert(QStringLiteral("TranscodingInfo"),
                     QJsonObject{{QStringLiteral("VideoCodec"), QStringLiteral("h264")},
                                 {QStringLiteral("AudioCodec"), QStringLiteral("aac")},
                                 {QStringLiteral("Bitrate"), 8000000},
                                 {QStringLiteral("TranscodeReasons"),
                                  QJsonArray{QStringLiteral("ContainerNotSupported")}}});
        sessions.replace(0, first);
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        QJsonDocument(sessions).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        const QList<QQuickItem *> rows = ui.itemsStartingWith(QStringLiteral("remoteSessionRow"));
        QCOMPARE(rows.size(), 2);
        QVERIFY(!Ui::itemIn(rows.at(1), QStringLiteral("remoteInfoButton"))->isVisible());
        QQuickItem *button = Ui::itemIn(rows.at(0), QStringLiteral("remoteInfoButton"));
        QVERIFY(button && button->isVisible());
        // The paused session's Resume button shows its state: no pause mark beside the position
        QVERIFY(!Ui::itemIn(rows.at(0), QStringLiteral("remotePausedIcon"))->isVisible());
        QCOMPARE(Ui::itemIn(rows.at(0), QStringLiteral("remotePauseButton"))
                     ->property("text")
                     .toString(),
                 QStringLiteral("Resume"));
        QObject *popup = ui.popup(QStringLiteral("remoteInfoPopup"));
        QVERIFY(popup);
        ui.clickCenter(button);
        QTRY_VERIFY(popup->property("opened").toBool());
        QStringList values;
        for (QQuickItem *item : allItems(popup->property("contentItem").value<QQuickItem *>())) {
            if (item->objectName() == QLatin1String("remoteInfoValue") && item->isVisible()) {
                values << item->property("text").toString();
                QCOMPARE(item->property("textFormat").toInt(), int(Qt::PlainText));
            }
        }
        QVERIFY2(values.size() == 6, qPrintable(values.join(QLatin1Char('|'))));
        QVERIFY2(values.at(0).contains(QStringLiteral("Transcoding")), qPrintable(values.at(0)));
        QCOMPARE(values.at(1), QStringLiteral("h264, aac"));
        QCOMPARE(values.at(2), QStringLiteral("8.0 Mbps"));
        QCOMPARE(values.at(3), QStringLiteral("The container is not supported"));
        QCOMPARE(values.at(4), QStringLiteral("1080p H264"));
        QCOMPARE(values.at(5), QStringLiteral("<b>Commentary</b> - AC3 - 5.1"));
        int found = 0;
        const QStringList problems = ui.notPlainText(QStringLiteral("<b>Commentary</b>"), &found);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));

        // Escape closes the panel and leaves the dialog open, with the focus back on the button
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QVERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(button->hasActiveFocus());
        // A second click on the button closes the panel it opened
        ui.clickCenter(button);
        QTRY_VERIFY(popup->property("opened").toBool());
        ui.clickCenter(button);
        QTRY_VERIFY(!popup->property("visible").toBool());
        QVERIFY(dialog->property("opened").toBool());
    }

    void remoteSessionsDialogClosesWithTheSession()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(ui.controller.remoteSessions()->status(), Kinefin::RemoteSessionsModel::Ready);
        // The session ends under the dialog, as Switch Server on the users page ends it
        ui.controller.cancel();
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QTRY_COMPARE(ui.controller.remoteSessions()->status(), Kinefin::RemoteSessionsModel::Idle);
    }

    void remoteDialogKeepsItsSizeFromOpeningToTheAnswer_data()
    {
        QTest::addColumn<bool>("empty");
        QTest::newRow("no sessions") << true;
        QTest::newRow("sessions") << false;
    }

    void remoteDialogKeepsItsSizeFromOpeningToTheAnswer()
    {
        QFETCH(bool, empty);
        Ui ui(m_home->path());
        if (empty)
            ui.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("[]"));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // The answer is held, so the size is taken while the dialog still only spins
        ui.server.heldFamilies.insert(QStringLiteral("Sessions"));
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("remoteSessionsDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(ui.server.heldCount() >= 1);
        // The baseline is taken once the popup's size pass has settled: two reads apart agree
        const auto settledSize = [dialog] {
            QSizeF last(-1, -1);
            for (int i = 0; i < 50; ++i) {
                const QSizeF now(dialog->property("width").toReal(),
                                 dialog->property("height").toReal());
                if (now == last)
                    return now;
                last = now;
                QTest::qWait(50);
            }
            return QSizeF();
        };
        const QSizeF opened = settledSize();
        const qreal width = opened.width();
        const qreal height = opened.height();
        QVERIFY(height > 0);

        // The fake answers a held request with an empty body, which fails it: the footer's Refresh then asks again at once instead of the next poll
        ui.server.heldFamilies.clear();
        ui.server.releaseHeld();
        QTRY_COMPARE(ui.controller.remoteSessions()->status(),
                     Kinefin::RemoteSessionsModel::Failed);
        QVERIFY(
            QMetaObject::invokeMethod(ui.popup(QStringLiteral("remoteRefreshAction")), "trigger"));
        QTRY_COMPARE(ui.controller.remoteSessions()->status(), Kinefin::RemoteSessionsModel::Ready);
        if (empty)
            QTRY_VERIFY(ui.item(QStringLiteral("remoteSessionsEmpty"))->isVisible());
        else
            QTRY_VERIFY(!ui.itemsStartingWith(QStringLiteral("remoteSessionRow")).isEmpty());
        QVERIFY(settledSize().isValid());
        QVERIFY(qAbs(dialog->property("width").toReal() - width) <= 1);
        QVERIFY2(
            qAbs(dialog->property("height").toReal() - height) <= 1,
            qPrintable(
                QStringLiteral("%1 -> %2").arg(height).arg(dialog->property("height").toReal())));
    }

    void theRemoteRowMenuOffersOnlyWhatTheSessionSupports()
    {
        Ui ui(m_home->path());
        // Not an administrator, so both sessions, the user's own, have no Also Watching
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *dialog = openRemoteSessions(ui);
        QVERIFY(dialog);
        // The idle session lists no command: only the playing one has More Controls
        QCOMPARE(ui.itemsStartingWith(QStringLiteral("remoteMoreButton")).size(), 2);
        QCOMPARE(visibleItem(ui, QStringLiteral("remoteMoreButton")),
                 firstRowItem(ui, QStringLiteral("remoteMoreButton")));
        QVERIFY(ui.server.usersListRoutes.isEmpty());
        QQuickItem *pause = nullptr;
        QTRY_VERIFY((pause = ui.item(QStringLiteral("remotePauseButton")))
                    && pause->hasActiveFocus());

        // The Menu key opens the row's menu: the transport, the volume and the tracks it lists, no full screen
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(ui.shownMenuNames(QStringLiteral("remoteSessionMenu")),
                 (QStringList{
                     QStringLiteral("remotePreviousItem"), QStringLiteral("remoteNextItem"),
                     QStringLiteral("remoteRewindItem"), QStringLiteral("remoteFastForwardItem"),
                     QStringLiteral("remoteMuteItem"), QStringLiteral("remoteVolumeUpItem"),
                     QStringLiteral("remoteVolumeDownItem"), QStringLiteral("remoteAudioMenuEntry"),
                     QStringLiteral("remoteSubtitlesMenuEntry"),
                     QStringLiteral("remoteSendMessageItem"), QStringLiteral("remoteGoToItem")}));
        QQuickItem *mute =
            menuEntry(ui, QStringLiteral("remoteSessionMenu"), QStringLiteral("remoteMuteItem"));
        QVERIFY(mute && !mute->property("checked").toBool());

        // Escape closes the menu, not the dialog; Shift+F10 opens it again
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QVERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(pause->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_F10, Qt::ShiftModifier);
        QTRY_VERIFY(menu->property("opened").toBool());

        // Mute sends Mute, as the session lists Mute and Unmute
        QVERIFY(QMetaObject::invokeMethod(mute, "click"));
        QTRY_COMPARE(ui.server.sessionCommandBodies.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(ui.server.sessionCommandBodies.constFirst())
                     .object()
                     .value(QStringLiteral("Name"))
                     .toString(),
                 QStringLiteral("Mute"));
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTRY_VERIFY(!ui.controller.remoteSessions()->commandPending());
        QTRY_COMPARE(ui.controller.remoteSessions()->status(), Kinefin::RemoteSessionsModel::Ready);

        // Next goes to the session's playstate route
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            menuEntry(ui, QStringLiteral("remoteSessionMenu"), QStringLiteral("remoteNextItem")),
            "click"));
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 1);
        QVERIFY(ui.server.remoteCommandRoutes.constFirst().endsWith("/Playing/NextTrack"));
    }

    void theRemoteRowMenuFollowsTheCommandsTheSessionLists_data()
    {
        QTest::addColumn<QStringList>("commands");
        QTest::addColumn<QStringList>("shown");
        const auto withTransport = [](const QString &entry) {
            return QStringList{QStringLiteral("remotePreviousItem"),
                               QStringLiteral("remoteNextItem"),
                               QStringLiteral("remoteRewindItem"),
                               QStringLiteral("remoteFastForwardItem"),
                               entry,
                               QStringLiteral("remoteGoToItem")};
        };
        QTest::newRow("Mute without Unmute, no message")
            << QStringList{QStringLiteral("Mute"), QStringLiteral("VolumeUp")}
            << withTransport(QStringLiteral("remoteVolumeUpItem"));
        QTest::newRow("ToggleMute alone") << QStringList{QStringLiteral("ToggleMute")}
                                          << withTransport(QStringLiteral("remoteMuteItem"));
        QTest::newRow("DisplayMessage alone")
            << QStringList{QStringLiteral("DisplayMessage")}
            << withTransport(QStringLiteral("remoteSendMessageItem"));
    }

    // The menu of a playing session shows Mute only for ToggleMute or Mute with Unmute, and Send Message only for DisplayMessage, whatever else the session lists
    void theRemoteRowMenuFollowsTheCommandsTheSessionLists()
    {
        QFETCH(QStringList, commands);
        QFETCH(QStringList, shown);
        Ui ui(m_home->path());
        // Not an administrator, so the rows have no Also Watching
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        sessionsWithFirstSet(QStringLiteral("SupportedCommands"),
                                                             QJsonArray::fromStringList(commands)));
        QVERIFY(openRemoteSessions(ui));
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(ui.shownMenuNames(QStringLiteral("remoteSessionMenu")), shown);
    }

    void theRemoteTracksMenuSetsTheAudioTrack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QQuickItem *more = firstRowItem(ui, QStringLiteral("remoteMoreButton"));
        QVERIFY(more);
        // The button stays down while its menu shows, and a second click closes the menu: a press on the button does not close it for the click to open it again
        ui.clickCenter(more);
        QTRY_VERIFY(menu->property("opened").toBool());
        QVERIFY(more->property("down").toBool());
        ui.clickCenter(more);
        QTRY_VERIFY(!menu->property("visible").toBool());
        QTest::qWait(400);
        QVERIFY(!menu->property("visible").toBool());
        QVERIFY(!more->property("down").toBool());
        ui.clickCenter(more);
        QTRY_VERIFY(menu->property("opened").toBool());

        // The current audio track is checked
        const QList<QQuickItem *> audio = ui.menuItems(QStringLiteral("remoteAudioMenu"));
        QCOMPARE(audio.size(), 2);
        QCOMPARE(audio.at(0)->property("plainText").toString(),
                 QStringLiteral("English - AAC - Stereo - Default"));
        QVERIFY(audio.at(0)->property("checked").toBool());
        QVERIFY(!audio.at(1)->property("checked").toBool());
        // Subtitles: Off first, checked as none is on, then the tracks
        const QList<QQuickItem *> subtitles = ui.menuItems(QStringLiteral("remoteSubtitlesMenu"));
        QCOMPARE(subtitles.size(), 3);
        QCOMPARE(subtitles.at(0)->objectName(), QStringLiteral("remoteSubtitlesOff"));
        QVERIFY(subtitles.at(0)->property("checked").toBool());
        QCOMPARE(subtitles.at(2)->property("plainText").toString(),
                 QStringLiteral("Italiano - SUBRIP - External"));

        QVERIFY(QMetaObject::invokeMethod(audio.at(1), "click"));
        QTRY_COMPARE(ui.server.sessionCommandBodies.size(), 1);
        QCOMPARE(QJsonDocument::fromJson(ui.server.sessionCommandBodies.constFirst()).object(),
                 (QJsonObject{{QStringLiteral("Name"), QStringLiteral("SetAudioStreamIndex")},
                              {QStringLiteral("Arguments"),
                               QJsonObject{{QStringLiteral("Index"), QStringLiteral("2")}}}}));
        QTRY_VERIFY(!menu->property("visible").toBool());
    }

    void theRemoteSeekSliderSeeksOnReleaseAndAfterKeys()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        Kinefin::RemoteSessionsModel *remote = ui.controller.remoteSessions();
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        // Only the playing session has a position line
        QQuickItem *slider = visibleItem(ui, QStringLiteral("remoteSeekSlider"));
        QVERIFY(slider);
        QVERIFY(slider->isEnabled());
        QCOMPARE(slider->property("to").toReal(), 10'800'000'000.0);
        QVERIFY(slider->property("value").toReal() >= 3'200'000'000.0);
        QVERIFY(ui.showsText(QStringLiteral("18:00")));
        QCOMPARE(accessibleNameOf(slider), QStringLiteral("Position on Kinefin test"));

        // Two key steps of ten seconds make one Seek, once the keys rest
        slider->forceActiveFocus(Qt::TabFocusReason);
        const qreal before = slider->property("value").toReal();
        QTest::keyClick(ui.window, Qt::Key_Right);
        QTest::keyClick(ui.window, Qt::Key_Right);
        QCOMPARE(ui.server.remoteCommandRoutes.size(), 0);
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 1);
        QTest::qWait(600);
        QCOMPARE(ui.server.remoteCommandRoutes.size(), 1);
        const QByteArray keyed = ui.server.remoteCommandRoutes.constFirst();
        QVERIFY2(keyed.contains("/Playing/Seek?"), keyed.constData());
        const qint64 keyedTicks = FakeJellyfin::capturedListingQuery(keyed)
                                      .queryItemValue(QStringLiteral("seekPositionTicks"))
                                      .toLongLong();
        QVERIFY2(keyedTicks >= qint64(before) + 200'000'000
                     && keyedTicks <= qint64(before) + 230'000'000,
                 keyed.constData());

        // A press and a drag send nothing until the release
        QTRY_VERIFY(!remote->commandPending());
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        const QPoint middle =
            slider->mapToScene(QPointF(slider->width() / 2, slider->height() / 2)).toPoint();
        QTest::mousePress(ui.window, Qt::LeftButton, Qt::NoModifier, middle);
        QTest::mouseMove(ui.window, middle + QPoint(20, 0));
        QTest::qWait(200);
        QCOMPARE(ui.server.remoteCommandRoutes.size(), 1);
        QTest::mouseRelease(ui.window, Qt::LeftButton, Qt::NoModifier, middle + QPoint(20, 0));
        QTRY_COMPARE(ui.server.remoteCommandRoutes.size(), 2);
        const qint64 dragged =
            FakeJellyfin::capturedListingQuery(ui.server.remoteCommandRoutes.at(1))
                .queryItemValue(QStringLiteral("seekPositionTicks"))
                .toLongLong();
        QVERIFY2(dragged > 4'000'000'000LL && dragged < 8'000'000'000LL,
                 ui.server.remoteCommandRoutes.at(1).constData());
        // The slider stays where it was sent, not where the last answer had the session
        QVERIFY(qAbs(slider->property("value").toReal() - qreal(dragged)) < 50'000'000);
    }

    // Send Message gives way from Remote Sessions to its dialog, sends the text to the session, and names the device the session chose in the dialog title and in the notification as plain text
    void sendMessageClosesRemoteSessionsAndSendsTheText()
    {
        const QString device = QStringLiteral("<b>Kinefin</b> test");
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        sessionsWithFirstSet(QStringLiteral("DeviceName"), device));
        QObject *remoteDialog = openRemoteSessions(ui);
        QVERIFY(remoteDialog);
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = menuEntry(ui, QStringLiteral("remoteSessionMenu"),
                                      QStringLiteral("remoteSendMessageItem"));
        QVERIFY(entry && entry->isVisible());
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Send Message…"));
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));

        // Remote Sessions gives way to the message dialog: one dialog at a time
        QObject *messageDialog = ui.popup(QStringLiteral("sendMessageDialog"));
        QVERIFY(messageDialog);
        QTRY_VERIFY(messageDialog->property("opened").toBool());
        QTRY_VERIFY(!remoteDialog->property("visible").toBool());
        QCOMPARE(messageDialog->property("title").toString(),
                 QStringLiteral("Send Message to ") + device);
        int found = 0;
        const QStringList notPlain =
            ui.notPlainText(QStringLiteral("Send Message to ") + device, &found);
        QVERIFY(found >= 1);
        QVERIFY2(notPlain.isEmpty(), qPrintable(notPlain.join(QLatin1Char('\n'))));
        QQuickItem *field = ui.item(QStringLiteral("sendMessageText"));
        QVERIFY(field);
        QTRY_VERIFY(field->hasActiveFocus());
        QObject *send = ui.popup(QStringLiteral("sendMessageAction"));
        QVERIFY(send);
        QVERIFY(!send->property("enabled").toBool());
        ui.type(QStringLiteral("   "));
        QVERIFY(!send->property("enabled").toBool());
        ui.type(QStringLiteral("Dinner is ready"));
        QTRY_VERIFY(send->property("enabled").toBool());
        QTest::keyClick(ui.window, Qt::Key_Return);

        QTRY_COMPARE(ui.server.sessionMessageBodies.size(), 1);
        QVERIFY(ui.server.sessionMessageRoutes.constFirst().endsWith(
            "/Sessions/11111111222233334444555566667777/Message"));
        QCOMPARE(QJsonDocument::fromJson(ui.server.sessionMessageBodies.constFirst())
                     .object()
                     .value(QStringLiteral("Text"))
                     .toString(),
                 QStringLiteral("Dinner is ready"));
        QTRY_VERIFY(!messageDialog->property("visible").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Message sent to ‹b>Kinefin‹/b> test")));
    }

    // A device name of the longest length does not size the Send Message dialog: its title is elided and the dialog stays near the width of the others
    void aLongDeviceNameDoesNotWidenTheSendMessageDialog()
    {
        const QString device = QString(128, QLatin1Char('W'));
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        sessionsWithFirstSet(QStringLiteral("DeviceName"), device));
        QObject *remoteDialog = openRemoteSessions(ui);
        QVERIFY(remoteDialog);
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = menuEntry(ui, QStringLiteral("remoteSessionMenu"),
                                      QStringLiteral("remoteSendMessageItem"));
        QVERIFY(entry && entry->isVisible());
        QVERIFY(QMetaObject::invokeMethod(entry, "click"));
        QObject *messageDialog = ui.popup(QStringLiteral("sendMessageDialog"));
        QVERIFY(messageDialog);
        QTRY_VERIFY(messageDialog->property("opened").toBool());
        auto *bar = messageDialog->property("header").value<QQuickItem *>();
        QVERIFY(bar);
        const QQuickItem *title = Ui::itemIn(bar, QStringLiteral("dialogTitleText"));
        QVERIFY(title);
        QTRY_VERIFY(title->property("truncated").toBool());
        QTRY_VERIFY(messageDialog->property("width").toReal() > 0);
        // The cap of the title bar is 24 units, with the room of its icon-sized button and its insets
        QVERIFY(messageDialog->property("width").toReal() <= 28 * gridUnitOf(ui));
    }

    void aMessageFromAnotherSessionShowsAsPlainText_data()
    {
        QTest::addColumn<QString>("header");
        QTest::addColumn<QString>("shown");
        QTest::newRow("with a title")
            << QStringLiteral("Alice")
            << QStringLiteral("Message from another session (Alice): ‹b>Dinner‹/b> is ready");
        QTest::newRow("without a title")
            << QString() << QStringLiteral("Message from another session: ‹b>Dinner‹/b> is ready");
    }

    // A text another session sent shows framed as such, with the sender's title when it gave one, and its markup shows as the characters it is
    void aMessageFromAnotherSessionShowsAsPlainText()
    {
        QFETCH(QString, header);
        QFETCH(QString, shown);
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        Kinefin::RemoteCommands *remote = ui.controller.remoteCommands();
        QVERIFY(remote);
        QVariantMap arguments{{QStringLiteral("Text"), QStringLiteral("<b>Dinner</b> is ready")}};
        if (!header.isEmpty())
            arguments.insert(QStringLiteral("Header"), header);
        remote->handleGeneralCommand(QStringLiteral("DisplayMessage"), arguments);
        QTRY_VERIFY(ui.showsText(shown));
    }

    // An opening shows the spinner from its first frame, never the last showing's answer, which would show through the opening transition, go and come back with the new one
    void theDialogsOpenOnTheSpinnerNotOnTheirLastAnswer()
    {
        Ui ui(m_home->path());
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"), QByteArrayLiteral("[]"));
        ui.server.syncPlayListBody = QByteArrayLiteral("[]");
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QObject *remote = openRemoteSessions(ui, 0);
        QVERIFY(remote);
        QQuickItem *empty = ui.item(QStringLiteral("remoteSessionsEmpty"));
        QTRY_VERIFY(empty && empty->isVisible());
        QVERIFY(QMetaObject::invokeMethod(remote, "close"));
        QTRY_VERIFY(!remote->property("visible").toBool());
        // Checked before any event runs, so before the answer can come
        QVERIFY(QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("remoteSessionsAction")),
                                          "trigger"));
        QVERIFY(!empty->isVisible());
        QVERIFY(ui.item(QStringLiteral("remoteSessionsBusy"))->isVisible());
        QTRY_VERIFY(remote->property("opened").toBool());
        QTRY_VERIFY(empty->isVisible());
        QVERIFY(QMetaObject::invokeMethod(remote, "close"));
        QTRY_VERIFY(!remote->property("visible").toBool());

        QObject *sync = openSyncPlayDialog(ui);
        QVERIFY(sync);
        QQuickItem *none = nullptr;
        QTRY_VERIFY((none = ui.item(QStringLiteral("syncPlayNoGroups"))) && none->isVisible());
        QVERIFY(QMetaObject::invokeMethod(sync, "close"));
        QTRY_VERIFY(!sync->property("visible").toBool());
        QVERIFY(
            QMetaObject::invokeMethod(ui.shellAction(QStringLiteral("syncPlayAction")), "trigger"));
        QVERIFY(!none->isVisible());
        QTRY_VERIFY(none->isVisible());
    }

    // Refresh stands at the right end of the footer, after Also Watching on This Device, and takes the keyboard of an opening with no row to give it to
    void refreshEndsTheFooterAndTakesTheKeyboardWithoutRows()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        const QJsonArray own{
            QJsonObject{{QStringLiteral("Id"), kOwnSession},
                        {QStringLiteral("DeviceId"), ui.controller.playbackClient().deviceId()},
                        {QStringLiteral("DeviceName"), QStringLiteral("This one")},
                        {QStringLiteral("UserId"), kSignedInUser}}};
        ui.server.listingRawBody.insert(QStringLiteral("Sessions"),
                                        QJsonDocument(own).toJson(QJsonDocument::Compact));
        ui.window->setProperty("keyboardDriven", true);
        QVERIFY(openRemoteSessions(ui, 0));
        QQuickItem *watch = nullptr;
        QTRY_VERIFY((watch = footerButtonOf(ui, QStringLiteral("remoteSessionsDialog"),
                                            QStringLiteral("remoteOwnWatchAction")))
                    && watch->isVisible());
        QQuickItem *refresh = footerButtonOf(ui, QStringLiteral("remoteSessionsDialog"),
                                             QStringLiteral("remoteRefreshAction"));
        QVERIFY(refresh);
        QVERIFY(refresh->mapToScene(QPointF(0, 0)).x() > watch->mapToScene(QPointF(0, 0)).x());
        QTRY_VERIFY(refresh->hasActiveFocus());
    }

    void alsoWatchingAddsTheUserAndShowsTheLine()
    {
        const QString viewer = QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1");
        const QString editor = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            sessionsWithWatchers(ui, {}, {watcher(editor, QStringLiteral("Editor Two"))}));
        QVERIFY(openRemoteSessions(ui));
        Kinefin::RemoteSessionsModel *remote = ui.controller.remoteSessions();
        // Also Watching on This Device, for an administrator, in the footer
        QQuickItem *own = nullptr;
        QTRY_VERIFY((own = footerButtonOf(ui, QStringLiteral("remoteSessionsDialog"),
                                          QStringLiteral("remoteOwnWatchAction")))
                    && own->isVisible());

        // A row's menu offers every user of the server but the session's own
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QQuickItem *entry = menuEntry(ui, QStringLiteral("remoteSessionMenu"),
                                      QStringLiteral("remoteAlsoWatchingMenuEntry"));
        QVERIFY(entry && entry->isVisible());
        QList<QQuickItem *> users;
        QTRY_COMPARE((users = ui.menuItems(QStringLiteral("remoteAlsoWatchingMenu"))).size(), 3);
        QCOMPARE(users.at(0)->objectName(), QStringLiteral("remoteWatchUsersFailed"));
        QCOMPARE(users.at(1)->property("plainText").toString(), QStringLiteral("Viewer One"));
        QCOMPARE(users.at(2)->property("plainText").toString(),
                 QStringLiteral("<b>Editor</b> Two"));
        QVERIFY(!users.at(1)->property("checked").toBool());

        // Viewer One is added, and the row names them once the server lists them
        ui.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            sessionsWithWatchers(ui, {watcher(viewer, QStringLiteral("Viewer One"))},
                                 {watcher(editor, QStringLiteral("Editor Two"))}));
        QVERIFY(QMetaObject::invokeMethod(users.at(1), "click"));
        QTRY_COMPARE(ui.server.sessionUserRequests.size(), 1);
        QCOMPARE(ui.server.sessionUserRequests.constFirst(),
                 QByteArray(QByteArrayLiteral("POST /jellyfin/Sessions/"
                                              "11111111222233334444555566667777/User/")
                            + viewer.toLatin1()));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Also watching: Viewer One")));
        QTRY_VERIFY(!remote->commandPending());
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);

        // The footer's button: Editor Two is checked, and a click takes them off
        QObject *ownMenu = ui.popup(QStringLiteral("remoteOwnWatchMenu"));
        QVERIFY(ownMenu);
        ui.clickCenter(own);
        QTRY_VERIFY(ownMenu->property("opened").toBool());
        // A second click on the button closes its menu, which a press would close for the click to open it again
        ui.clickCenter(own);
        QTRY_VERIFY(!ownMenu->property("visible").toBool());
        QTest::qWait(400);
        QVERIFY(!ownMenu->property("visible").toBool());
        ui.clickCenter(own);
        QTRY_VERIFY(ownMenu->property("opened").toBool());
        const QList<QQuickItem *> ownUsers = ui.menuItems(QStringLiteral("remoteOwnWatchMenu"));
        QCOMPARE(ownUsers.size(), 3);
        QVERIFY(!ownUsers.at(1)->property("checked").toBool());
        QVERIFY(ownUsers.at(2)->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(ownUsers.at(2), "click"));
        QTRY_COMPARE(ui.server.sessionUserRequests.size(), 2);
        QCOMPARE(ui.server.sessionUserRequests.at(1),
                 QByteArray(QByteArrayLiteral("DELETE /jellyfin/Sessions/") + kOwnSession.toLatin1()
                            + QByteArrayLiteral("/User/") + editor.toLatin1()));
        QTRY_VERIFY(!ownMenu->property("visible").toBool());

        // A refusal of the server says so in the dialog
        QTRY_VERIFY(!remote->commandPending());
        QTRY_COMPARE(remote->status(), Kinefin::RemoteSessionsModel::Ready);
        ui.server.sessionUserStatus = 403;
        QVERIFY(remote->setSessionUser(kPlayingSession, editor, true));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The server did not allow this change")));
    }

    void aUserCanAddOnlyThemselves()
    {
        const QString theirs = QStringLiteral("a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2a2");
        Ui ui(m_home->path());
        ui.server.administrator = false;
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        // Another user's session, which the server lets this user control, and this device's own
        ui.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            QJsonDocument(
                QJsonArray{
                    QJsonObject{{QStringLiteral("Id"), theirs},
                                {QStringLiteral("DeviceId"), QStringLiteral("tv")},
                                {QStringLiteral("DeviceName"), QStringLiteral("Living room")},
                                {QStringLiteral("UserId"),
                                 QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1")},
                                {QStringLiteral("UserName"), QStringLiteral("Viewer One")}},
                    QJsonObject{
                        {QStringLiteral("Id"), kOwnSession},
                        {QStringLiteral("DeviceId"), ui.controller.playbackClient().deviceId()},
                        {QStringLiteral("UserId"), kSignedInUser}}})
                .toJson(QJsonDocument::Compact));
        QVERIFY(openRemoteSessions(ui, 1));
        // No Also Watching on This Device and no users read: only an administrator adds others
        QVERIFY(!ui.popup(QStringLiteral("remoteOwnWatchAction"))->property("visible").toBool());
        QVERIFY(ui.server.usersListRoutes.isEmpty());

        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        QCOMPARE(ui.shownMenuNames(QStringLiteral("remoteSessionMenu")),
                 QStringList{QStringLiteral("remoteAlsoWatchingMenuEntry")});
        const QList<QQuickItem *> users = ui.menuItems(QStringLiteral("remoteAlsoWatchingMenu"));
        QCOMPARE(users.size(), 2);
        QCOMPARE(users.at(1)->property("plainText").toString(), QStringLiteral("demo"));
        QVERIFY(QMetaObject::invokeMethod(users.at(1), "click"));
        QTRY_COMPARE(ui.server.sessionUserRequests.size(), 1);
        QCOMPARE(ui.server.sessionUserRequests.constFirst(),
                 QByteArray(QByteArrayLiteral("POST /jellyfin/Sessions/") + theirs.toLatin1()
                            + QByteArrayLiteral("/User/") + kSignedInUser.toLatin1()));
    }

    void sessionUserNamesStayPlainText()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        ui.server.listingRawBody.insert(
            QStringLiteral("Sessions"),
            sessionsWithWatchers(ui,
                                 {watcher(QStringLiteral("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa1"),
                                          QStringLiteral("<i>Viewer</i> One"))},
                                 {watcher(QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2"),
                                          QStringLiteral("<b>Editor</b> Two"))}));
        QVERIFY(openRemoteSessions(ui));
        QTRY_VERIFY(ui.popup(QStringLiteral("remoteOwnWatchAction"))->property("visible").toBool());
        for (const QString &needle : {QStringLiteral("<i>Viewer</i>")}) {
            int found = 0;
            const QStringList problems = ui.notPlainText(needle, &found);
            QVERIFY2(problems.isEmpty(), qPrintable(problems.join(QLatin1Char('\n'))));
            QVERIFY2(found >= 1, qPrintable(needle));
        }
        // The names of the users' menu are the labels of their entries, in plain text
        QTRY_COMPARE(ui.menuItems(QStringLiteral("remoteOwnWatchMenu")).size(), 3);
        QQuickItem *editor = ui.menuItems(QStringLiteral("remoteOwnWatchMenu")).value(2);
        QVERIFY(editor->property("text").toString().isEmpty());
        int labels = 0;
        for (QQuickItem *child : allItems(editor)) {
            if (!child->property("text").toString().contains(QStringLiteral("<b>Editor</b>")))
                continue;
            ++labels;
            QCOMPARE(child->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QCOMPARE(labels, 1);
    }

    void remoteTrackNamesStayPlainText()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QVERIFY(openRemoteSessions(ui));
        QObject *menu = ui.popup(QStringLiteral("remoteSessionMenu"));
        QVERIFY(menu);
        QVERIFY(QMetaObject::invokeMethod(firstRowItem(ui, QStringLiteral("remoteMoreButton")),
                                          "click"));
        QTRY_VERIFY(menu->property("opened").toBool());
        // The track name with markup is the label of its entry, in plain text; the entry's own text, which the style reads as markup, stays empty
        QQuickItem *commentary = ui.menuItems(QStringLiteral("remoteAudioMenu")).value(1);
        QVERIFY(commentary);
        QVERIFY(commentary->property("text").toString().isEmpty());
        int labels = 0;
        for (QQuickItem *child : allItems(commentary)) {
            if (!child->property("text").toString().contains(QStringLiteral("<b>Commentary</b>")))
                continue;
            ++labels;
            QCOMPARE(child->property("textFormat").toInt(), int(Qt::PlainText));
        }
        QCOMPARE(labels, 1);
    }

    void theCardMenuPlayOnIsDisabledWhileFollowingAGroup()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        ui.server.listingRawBody.insert(QStringLiteral("NextUp"), envelope({}));
        ui.server.listingRawBody.insert(
            QStringLiteral("Items"),
            envelope(QJsonArray{fixtureObject(QStringLiteral("movie_item"))}));
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("library")));
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QQuickItem *page = ui.item(QStringLiteral("libraryPage"));
        QQuickItem *card = nullptr;
        QTRY_VERIFY((card = Ui::itemIn(page, QStringLiteral("mediaCard_") + kMovieId)) != nullptr);
        const auto menuVisible = [&ui] {
            QObject *menu = ui.popup(QStringLiteral("cardMenu"));
            return menu && menu->property("visible").toBool();
        };
        // The visible Cast entry of a menu opened on the card, null when it does not show
        const auto openMenu = [&]() -> QQuickItem * {
            const QPointF center = card->mapToScene(QPointF(card->width() / 2, card->height() / 3));
            QTest::mouseClick(ui.window, Qt::RightButton, Qt::NoModifier, center.toPoint());
            QQuickItem *entry = nullptr;
            const bool shown = QTest::qWaitFor([&] {
                entry = menuVisible() ? ui.item(QStringLiteral("cardMenuPlayOn")) : nullptr;
                return entry && entry->isVisible();
            });
            return shown ? entry : nullptr;
        };
        QQuickItem *entry = openMenu();
        QVERIFY(entry);
        QCOMPARE(entry->property("text").toString(), QStringLiteral("Cast…"));
        QVERIFY(entry->isEnabled());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menuVisible());
        QVERIFY(syncPlayJoined(ui));
        QTRY_VERIFY(root->property("groupRouting").toBool());
        entry = openMenu();
        QVERIFY(entry);
        QTRY_VERIFY(!entry->isEnabled());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!menuVisible());
        QVERIFY(stub.calls.isEmpty());
    }

    void theOsdOffersPlayOnForAnythingButALocalFile()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *button = nullptr;
        QTRY_VERIFY((button = Ui::itemIn(page, QStringLiteral("playerCastButton"))) != nullptr);
        QTRY_VERIFY(button->isVisible());
        QCOMPARE(button->property("text").toString(), QStringLiteral("Cast…"));
        // In the top bar, before Picture-in-Picture
        QQuickItem *pictureInPicture =
            Ui::itemIn(page, QStringLiteral("playerPictureInPictureButton"));
        QVERIFY(pictureInPicture);
        QTRY_VERIFY(sceneRect(button).right() <= sceneRect(pictureInPicture).left() + 1);
        // A downloaded file plays here only
        stub.localPlayback = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!button->isVisible());
        stub.localPlayback = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(button->isVisible());
        // A device without a volume has no speaker button; one with a volume keeps it
        QQuickItem *mute = Ui::itemIn(page, QStringLiteral("playerMuteButton"));
        QVERIFY(mute);
        QVERIFY(mute->isVisible());
        stub.casting = true;
        stub.castTargetName = QStringLiteral("Living room");
        Q_EMIT stub.changed();
        QTRY_VERIFY(!mute->isVisible());
        QVERIFY(button->isVisible());
        stub.castHasVolume = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(mute->isVisible());
        // Picture-in-Picture is off while casting, and the pointer over it shows why: a disabled button still gets hover (Qt 6.11)
        QQuickItem *pip = Ui::itemIn(page, QStringLiteral("playerPictureInPictureButton"));
        QVERIFY(pip);
        QTRY_VERIFY(!pip->isEnabled());
        QTest::mouseMove(ui.window,
                         pip->mapToScene(QPointF(pip->width() / 2, pip->height() / 2)).toPoint());
        const auto tooltipOf = [](QQuickItem *item, const char *name) {
            return QQmlProperty(item, QStringLiteral("Controls.ToolTip.") + QLatin1String(name),
                                qmlContext(item))
                .read();
        };
        QTRY_VERIFY(tooltipOf(pip, "visible").toBool());
        QCOMPARE(tooltipOf(pip, "text").toString(), QStringLiteral("Not available while casting"));
        // What the bar disables the context menu disables too
        QObject *clipMenu = ui.popup(QStringLiteral("playerContextMoreClipMenu"));
        QObject *subtitlesMenu = ui.popup(QStringLiteral("playerContextSubtitlesMenu"));
        QVERIFY(clipMenu && subtitlesMenu);
        QVERIFY(!clipMenu->property("enabled").toBool());
        QVERIFY(!subtitlesMenu->property("enabled").toBool());
        stub.casting = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(clipMenu->property("enabled").toBool());
        QTRY_VERIFY(subtitlesMenu->property("enabled").toBool());
        // In a SyncPlay group the group decides what plays: the button stays, disabled
        QVERIFY(syncPlayJoined(ui));
        QTRY_VERIFY(!button->isEnabled());
        QVERIFY(button->isVisible());
        // Left, it is the user's again, and a click opens the dialog
        ui.syncPlay.leaveGroup();
        QTRY_VERIFY(button->isEnabled());
        ui.clickCenter(button);
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
    }

    void theErrorOverlayOffersContinueHereAfterACastFailure()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *button = Ui::itemIn(page, QStringLiteral("playerContinueHereButton"));
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        stub.active = false;
        stub.errorText = QStringLiteral("The device stopped responding.");
        stub.canContinueHere = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(button->isVisible() && button->width() > 0);
        QCOMPARE(button->property("text").toString(), QStringLiteral("Continue Here"));
        QVERIFY(button->property("highlighted").toBool());
        stub.calls.clear();
        // The row lays its buttons out a frame after they show
        QQuickItem *close = Ui::itemIn(page, QStringLiteral("playerCloseAfterErrorButton"));
        QVERIFY(close);
        QTRY_VERIFY(close->isVisible() && !sceneRect(button).intersects(sceneRect(close)));
        ui.clickCenter(button);
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("castTo local")));
        stub.canContinueHere = false;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!button->isVisible());
    }

    void theCastViewSaysItIsOpeningAndTheLoadingOverlayStaysOut()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        QQuickItem *overlay = Ui::itemIn(page, QStringLiteral("playerLoadingOverlay"));
        QQuickItem *view = Ui::itemIn(page, QStringLiteral("playerCastView"));
        QQuickItem *status = Ui::itemIn(page, QStringLiteral("playerCastStatus"));
        QQuickItem *busy = Ui::itemIn(page, QStringLiteral("playerCastBusy"));
        QQuickItem *video = ui.item(QStringLiteral("videoRenderer"));
        QVERIFY(overlay && view && status && busy && video);
        // Opening on this computer: the overlay alone, over the picture
        stub.loading = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(overlay->isVisible());
        QVERIFY(!view->isVisible());
        QCOMPARE(video->opacity(), 1.0);
        // The server negotiates the stream for a device, also between two items of a cast: the cast view says so already, and neither the overlay nor the last frame shows
        stub.castTargetId = QStringLiteral("uuid:tv");
        stub.castTargetName = QStringLiteral("Living room");
        Q_EMIT stub.changed();
        QTRY_VERIFY(view->isVisible());
        QVERIFY(!overlay->isVisible());
        QTRY_COMPARE(video->opacity(), 0.0);
        QCOMPARE(status->property("text").toString(), QStringLiteral("Opening on Living room…"));
        QVERIFY(busy->isVisible());
        // The device opens the stream, then plays
        stub.casting = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(!overlay->isVisible());
        QVERIFY(busy->isVisible());
        stub.loading = false;
        Q_EMIT stub.changed();
        QTRY_COMPARE(status->property("text").toString(), QStringLiteral("Playing on Living room"));
        QVERIFY(!busy->isVisible());
        QVERIFY(!overlay->isVisible());
        QVERIFY(view->isVisible());
        // A failure of the device is the overlay's again, still over black
        stub.casting = false;
        stub.castTargetId.clear();
        stub.errorText = QStringLiteral("The device stopped responding.");
        stub.canContinueHere = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(overlay->isVisible());
        QVERIFY(!view->isVisible());
        QCOMPARE(video->opacity(), 0.0);
        // Back on this computer the picture shows again
        stub.errorText.clear();
        stub.canContinueHere = false;
        Q_EMIT stub.changed();
        QTRY_COMPARE(video->opacity(), 1.0);
    }

    void theCastDialogListsThisComputerFirstAndShowsNamesLiterally()
    {
        PlayerStub stub;
        CastStub cast;
        cast.model.setTargets(
            {{QStringLiteral("uuid:tv"), QStringLiteral("<b>Living</b> room"),
              QStringLiteral("<i>Acme</i> TV")},
             {QStringLiteral("uuid:bar"), QStringLiteral("Bar & <u>Grill</u>"), QString()}});
        stub.cast = &cast;
        stub.casting = true;
        stub.castTargetId = QStringLiteral("uuid:bar");
        stub.castTargetName = QStringLiteral("Bar & <u>Grill</u>");
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QVERIFY(QMetaObject::invokeMethod(root, "castCurrent"));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_COMPARE(cast.searches, 1);
        QQuickItem *list = nullptr;
        QTRY_VERIFY((list = ui.item(QStringLiteral("castTargets"))) != nullptr);
        QTRY_COMPARE(list->property("count").toInt(), 2);
        // This Computer stays above the devices while one plays: it is the way back
        QQuickItem *thisComputer = ui.item(QStringLiteral("castThisComputer"));
        QVERIFY(thisComputer && thisComputer->isVisible());
        QCOMPARE(thisComputer->property("text").toString(), QStringLiteral("This Computer"));
        QVERIFY(!thisComputer->property("current").toBool());
        // The devices, their names as the markup characters they are
        QTRY_COMPARE(castDeviceRows(list).size(), 2);
        const QList<QQuickItem *> rows = castDeviceRows(list);
        QVERIFY(sceneRect(thisComputer).bottom() <= sceneRect(rows.at(0)).top() + 1);
        QCOMPARE(rows.at(0)->property("text").toString(), QStringLiteral("<b>Living</b> room"));
        QCOMPARE(rows.at(1)->property("text").toString(), QStringLiteral("Bar & <u>Grill</u>"));
        int found = 0;
        QVERIFY(ui.notPlainText(QStringLiteral("<b>Living</b>"), &found).isEmpty());
        QVERIFY(found >= 1);
        found = 0;
        QVERIFY(ui.notPlainText(QStringLiteral("<i>Acme</i> TV"), &found).isEmpty());
        QVERIFY(found >= 1);
        // The one that plays now is marked, and the keys start on it
        QVERIFY(!rows.at(0)->property("current").toBool());
        QVERIFY(rows.at(1)->property("current").toBool());
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        stub.castTargetId.clear();
        Q_EMIT stub.changed();
        QTRY_VERIFY(thisComputer->property("current").toBool());
        QVERIFY(!rows.at(1)->property("current").toBool());
        // The error of the search shows in a box
        QQuickItem *error = ui.item(QStringLiteral("castError"));
        QVERIFY(error);
        QVERIFY(!error->isVisible());
        cast.error = QStringLiteral("The network search failed");
        Q_EMIT cast.changed();
        QTRY_VERIFY(error->isVisible());
        // Without an item (the OSD) a pick moves the playing video
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(rows.at(0), "clicked"));
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(stub.calls, QStringList{QStringLiteral("castTo uuid:tv")});
        QTRY_VERIFY(cast.stops >= 1);
    }

    void theCastDialogOpensOnTheSearchAndKeepsItsSize()
    {
        PlayerStub stub;
        CastStub cast;
        stub.cast = &cast;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        // Before it opens the dialog is outside the window's items: its parts are found under it
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        auto *searching = dialog->findChild<QQuickItem *>(QStringLiteral("castSearching"));
        auto *noDevices = dialog->findChild<QQuickItem *>(QStringLiteral("castNoDevices"));
        QVERIFY(searching && noDevices);
        // The empty state never shows before a search ended, not even for a frame of the opening
        int emptyShown = 0;
        NotifyHook hook(noDevices, "visible", [&] {
            if (noDevices->isVisible() && cast.searching)
                ++emptyShown;
        });
        QVERIFY(QMetaObject::invokeMethod(root, "castCurrent"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(cast.searches, 1);
        QVERIFY(searching->isVisible());
        QVERIFY(!noDevices->isVisible());
        QCOMPARE(emptyShown, 0);
        // The search shows in the room under This Computer, not over it
        QQuickItem *thisComputer = ui.item(QStringLiteral("castThisComputer"));
        QVERIFY(thisComputer);
        QVERIFY(sceneRect(searching).top() >= sceneRect(thisComputer).bottom());
        auto *content = dialog->property("contentItem").value<QQuickItem *>();
        QVERIFY(content);
        const QSizeF size(content->width(), content->height());
        // The search ends with nothing: the same room shows the empty state, and the window keeps its size
        cast.searching = false;
        Q_EMIT cast.changed();
        QTRY_VERIFY(noDevices->isVisible());
        QVERIFY(!searching->isVisible());
        QVERIFY(sceneRect(noDevices).top() >= sceneRect(thisComputer).bottom());
        QCOMPARE(QSizeF(content->width(), content->height()), size);
        // Search Again goes back to the search in place
        QObject *again = nullptr;
        QQmlListReference footer(dialog, "customFooterActions");
        for (qsizetype i = 0; i < footer.count(); ++i) {
            if (footer.at(i)->objectName() == QStringLiteral("castSearchAgain"))
                again = footer.at(i);
        }
        QVERIFY(again);
        // cppcheck-suppress nullPointer ; QVERIFY returns on failure, which cppcheck's Qt library models as an expression with no return
        QVERIFY(again->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(again, "trigger"));
        QCOMPARE(cast.searches, 2);
        QTRY_VERIFY(searching->isVisible());
        QVERIFY(!noDevices->isVisible());
        QVERIFY(!again->property("enabled").toBool());
        QCOMPARE(QSizeF(content->width(), content->height()), size);
        // A search that cannot start shows its error, not a search that never ends
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        cast.searchStarts = false;
        cast.error = QStringLiteral("Could not search the network");
        QVERIFY(QMetaObject::invokeMethod(root, "castCurrent"));
        QTRY_VERIFY(dialog->property("opened").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("castError"))->isVisible());
        QVERIFY(!searching->isVisible());
        QVERIFY(!noDevices->isVisible());
    }

    void theCastDialogPicksWithTheKeys()
    {
        PlayerStub stub;
        CastStub cast;
        cast.model.setTargets({{QStringLiteral("uuid:tv"), QStringLiteral("TV"), QString()},
                               {QStringLiteral("uuid:kodi"), QStringLiteral("Kodi"), QString()}});
        stub.cast = &cast;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        QObject *dialog = ui.popup(QStringLiteral("castDialog"));
        QVERIFY(dialog);
        const auto open = [&] {
            QVERIFY(QMetaObject::invokeMethod(root, "castCurrent"));
            QTRY_VERIFY(dialog->property("opened").toBool());
        };
        open();
        QQuickItem *list = ui.item(QStringLiteral("castTargets"));
        QQuickItem *thisComputer = ui.item(QStringLiteral("castThisComputer"));
        QVERIFY(list && thisComputer);
        QTRY_VERIFY(list->hasActiveFocus());
        // Nothing plays elsewhere: the keys start on This Computer, shown as the current row
        QCOMPARE(list->property("currentIndex").toInt(), -1);
        QVERIFY(thisComputer->property("highlighted").toBool());
        // Down reaches the devices, Up from the first goes back to This Computer
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 0);
        QVERIFY(!thisComputer->property("highlighted").toBool());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QTRY_COMPARE(list->property("currentIndex").toInt(), -1);
        QTRY_VERIFY(thisComputer->property("highlighted").toBool());
        // Return on This Computer picks it
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Return);
        // Closed to the end of its exit transition before the next opening: a popup opened again while it closes may skip its aboutToShow or stay closed
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QCOMPARE(stub.calls, QStringList{QStringLiteral("castTo local")});
        // Space on a device picks the device
        open();
        QTRY_VERIFY(list->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        stub.calls.clear();
        QTest::keyClick(ui.window, Qt::Key_Space);
        QTRY_VERIFY(!dialog->property("opened").toBool());
        QCOMPARE(stub.calls, QStringList{QStringLiteral("castTo uuid:kodi")});
    }

    void playOnWithAnItemPlaysItThereAndNotesARefusal()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        const auto chooseThisComputer = [&] {
            QObject *dialog = ui.popup(QStringLiteral("castDialog"));
            QVERIFY(dialog);
            QTRY_VERIFY(dialog->property("opened").toBool());
            QQuickItem *row = nullptr;
            QTRY_VERIFY((row = ui.item(QStringLiteral("castThisComputer"))) != nullptr
                        && row->isVisible());
            QVERIFY(QMetaObject::invokeMethod(row, "clicked"));
            QTRY_VERIFY(!dialog->property("opened").toBool());
        };
        // With an item, This Computer plays that item here
        // A QML function is invoked with all its parameters: the version and the tracks are the server's
        QVERIFY(QMetaObject::invokeMethod(root, "playOn", Q_ARG(QVariant, kMovieId),
                                          Q_ARG(QVariant, 12345), Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, -1), Q_ARG(QVariant, -2)));
        chooseThisComputer();
        QVERIFY(stub.calls.contains(QStringLiteral("playItemOn local %1 12345").arg(kMovieId)));
        QTRY_VERIFY(ui.item(QStringLiteral("playerPage")) != nullptr);
        // A refusal says so
        stub.castRefused = true;
        QVERIFY(QMetaObject::invokeMethod(root, "castCurrent"));
        chooseThisComputer();
        QVERIFY(stub.calls.contains(QStringLiteral("castTo local")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not start playback: try again"), true));
        // A device that stops on its own: named in a notification, and its markup is not read
        Q_EMIT stub.castStoppedElsewhere(QStringLiteral("<b>TV</b>"));
        QTRY_VERIFY(ui.showsText(QStringLiteral("Playback was stopped on ‹b>TV‹/b>"), true));
    }

    void theMiniPlayerSaysWhereACastPlays()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QQuickItem *mini = openMiniPlayer(ui, stub);
        QVERIFY(mini);
        QQuickItem *view = Ui::itemIn(mini, QStringLiteral("miniPlayerCastView"));
        QVERIFY(view);
        QVERIFY(!view->isVisible());
        stub.casting = true;
        stub.castTargetName = QStringLiteral("<b>Living</b> room");
        Q_EMIT stub.changed();
        QTRY_VERIFY(view->isVisible());
        int found = 0;
        QVERIFY(ui.notPlainText(QStringLiteral("Playing on <b>Living</b> room"), &found).isEmpty());
        QCOMPARE(found, 1);
        // Until the device plays, it says that the device opens the stream
        stub.loading = true;
        Q_EMIT stub.changed();
        QTRY_VERIFY(ui.showsText(QStringLiteral("Opening on <b>Living</b> room…")));
    }

    // The queue dialog of a queue holding the five fixture episodes, open
    QQuickItem *openQueueWithEpisodes(Ui &ui)
    {
        if (!buildState(ui, QStringLiteral("queue")))
            return nullptr;
        return ui.item(QStringLiteral("queueList"));
    }

    // The Queue entry opens the queue as a dialog over the page in front, with its title, its list holding the keys and its actions in the footer; the entry takes no state from the dialog, and Escape closes it
    void theQueueButtonOpensItsDialogOverThePage()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *button = ui.item(QStringLiteral("queueButton"));
        QObject *dialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(button && dialog);
        ui.clickCenter(button);
        QTRY_VERIFY(dialog->property("opened").toBool());
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QCOMPARE(ui.stackDepth(), 1);
        QCOMPARE(dialog->property("title").toString(), QStringLiteral("Queue"));
        QTRY_VERIFY(ui.item(QStringLiteral("queueList"))->hasActiveFocus());
        for (const char *name : {"resumeQueueAction", "undoQueueAction", "clearQueueAction"})
            QVERIFY2(ui.queueAction(QLatin1String(name)), name);
        QVERIFY(!ui.queueAction(QStringLiteral("playQueueAction")));
        QVERIFY(!button->property("opened").toBool());
        QVERIFY(!button->property("marked").toBool());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!dialog->property("visible").toBool());
    }

    void anEmptyQueueSaysSo()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("queueEmpty")));
        QTRY_VERIFY(ui.showsText(QStringLiteral("The queue is empty")));
        QObject *clear = ui.queueAction(QStringLiteral("clearQueueAction"));
        QVERIFY(clear);
        QVERIFY(!clear->property("enabled").toBool());
    }

    void aFailedRestoreOffersRetryInTheQueue()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        auto *queue = ui.controller.queue();
        queue->setSaveDelay(std::chrono::milliseconds(20));
        QVERIFY(queue->add(kMovieId, Kinefin::PlayQueue::Last));
        // One file per owner in the queues folder: the only one is the signed-in user's
        const QString queuesPath =
            m_home->filePath(QStringLiteral("data/kinefin/profiles/default/queues"));
        const auto queueFiles = [&] {
            return QDir(queuesPath).entryList({QStringLiteral("*.json")}, QDir::Files);
        };
        QTRY_COMPARE(queueFiles().size(), 1);
        QFile stored(queuesPath + QLatin1Char('/') + queueFiles().constFirst());
        QVERIFY(stored.open(QIODevice::ReadOnly));
        const QJsonObject owner = QJsonDocument::fromJson(stored.readAll()).object();
        // The restore after the next sign-in fails
        ui.server.listingStatus.insert(QStringLiteral("Items"), 500);
        queue->restoreFor(owner.value(QStringLiteral("serverId")).toString(),
                          owner.value(QStringLiteral("userId")).toString());
        QTRY_VERIFY(queue->restoreFailed());
        QVERIFY(ui.openQueueDialog());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Could not restore the queue"), false));
        QVERIFY(!ui.showsText(QStringLiteral("The queue is empty")));
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        ui.server.listingStatus.clear();
        QQuickItem *retry = nullptr;
        QTRY_VERIFY([&] {
            for (QQuickItem *candidate : allItems(ui.queueDialogItem())) {
                if (candidate->metaObject()->indexOfMethod("click()") >= 0
                    && candidate->property("text").toString() == QStringLiteral("Retry")
                    && candidate->isVisible() && candidate->width() > 0)
                    retry = candidate;
            }
            return retry != nullptr;
        }());
        QMetaObject::invokeMethod(retry, "click");
        QTRY_COMPARE(queue->count(), 1);
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Could not restore the queue"), false));
    }

    void theQueueListIsReachedByTabAndKeepsItsKeys()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(ui.opensWindowOfWidth(1000));
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        // The list has the focus when the page opens and is the one stop of the page
        QTRY_VERIFY(list->hasActiveFocus());
        bool reached = false;
        QStringList stops;
        for (QQuickItem *item : ui.tabCycle(200)) {
            reached = reached || item == list || list->isAncestorOf(item);
            stops << Ui::describe(item);
        }
        QVERIFY2(reached, qPrintable(stops.join(QLatin1Char('\n'))));
    }

    void keyboardReordersAndRemovesRows()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        auto *queue = ui.controller.queue();
        const auto nameAt = [queue](int row) {
            return queue->data(queue->index(row), Kinefin::PlayQueue::NameRole).toString();
        };
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(nameAt(0), QStringLiteral("Episode 1"));
        QTest::keyClick(ui.window, Qt::Key_Down, Qt::ControlModifier);
        QTRY_COMPARE(nameAt(1), QStringLiteral("Episode 1"));
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Up, Qt::ControlModifier);
        QTRY_COMPARE(nameAt(0), QStringLiteral("Episode 1"));
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        // Ctrl+Up on the first row does nothing
        QTest::keyClick(ui.window, Qt::Key_Up, Qt::ControlModifier);
        QCOMPARE(nameAt(0), QStringLiteral("Episode 1"));
        QTest::keyClick(ui.window, Qt::Key_Delete);
        QTRY_COMPARE(queue->count(), 4);
        QCOMPARE(nameAt(0), QStringLiteral("Episode 2"));
        QCOMPARE(list->property("currentIndex").toInt(), 0);
    }

    void theQueueUndoesTheLastRemovalWithCtrlZ()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        auto *queue = ui.controller.queue();
        QTRY_COMPARE(queue->count(), 5);
        QTRY_VERIFY(list->hasActiveFocus());
        QObject *undo = ui.undoQueueAction();
        QVERIFY(undo);
        QVERIFY(undo->property("enabled").toBool());
        QTest::keyClick(ui.window, Qt::Key_Delete);
        QTRY_COMPARE(queue->count(), 4);
        QTest::keyClick(ui.window, Qt::Key_Z, Qt::ControlModifier);
        QTRY_COMPARE(queue->count(), 5);
        QCOMPARE(queue->data(queue->index(0), Kinefin::PlayQueue::NameRole).toString(),
                 QStringLiteral("Episode 1"));
        QTRY_VERIFY(!undo->property("enabled").toBool());
        QCOMPARE(list->property("currentIndex").toInt(), 0);
    }

    // Return on a row closes the dialog and opens the item's page above the page in front, with the keys; Back returns to that page
    void aRowOpensItsItemAndClosesTheDialog()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        QObject *dialog = ui.popup(QStringLiteral("queueDialog"));
        QVERIFY(dialog);
        const QString below = ui.currentDetails()->objectName();
        QTRY_VERIFY(list->hasActiveFocus());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTRY_COMPARE(list->property("currentIndex").toInt(), 1);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(!dialog->property("visible").toBool());
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("itemDetailsPage"));
        QTRY_VERIFY(ui.window->activeFocusItem()
                    && (ui.window->activeFocusItem() == ui.currentDetails()
                        || ui.currentDetails()->isAncestorOf(ui.window->activeFocusItem())));
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_COMPARE(ui.currentDetails()->objectName(), below);
        QVERIFY(!dialog->property("visible").toBool());
    }

    void theMenuKeyOpensTheRowMenuAndEscapeClosesItFirst()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        QTRY_VERIFY(list->hasActiveFocus());
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Move Down")));
        QVERIFY(ui.showsText(QStringLiteral("Remove")));
        QVERIFY(ui.showsText(QStringLiteral("Go to Item")));
        const int depth = ui.stackDepth();
        QTest::keyClick(ui.window, Qt::Key_Escape);
        QTRY_VERIFY(!ui.showsText(QStringLiteral("Move Down")));
        QTest::qWait(300);
        QCOMPARE(ui.stackDepth(), depth);
        QVERIFY(ui.popup(QStringLiteral("queueDialog"))->property("opened").toBool());
        // Open again and remove the row from the menu with the keyboard
        QTest::keyClick(ui.window, Qt::Key_Menu);
        QTRY_VERIFY(ui.showsText(QStringLiteral("Remove")));
        for (QQuickItem *item : ui.itemsWithText(QStringLiteral("Remove"))) {
            if (item->isVisible() && item->metaObject()->indexOfMethod("click()") >= 0) {
                QMetaObject::invokeMethod(item, "click");
                break;
            }
        }
        QTRY_COMPARE(ui.controller.queue()->count(), 4);
    }

    // Clear Queue empties the queue at once and asks nothing: Undo brings it back
    void clearEmptiesTheQueueAtOnceAndUndoBringsItBack()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QQuickItem *list = openQueueWithEpisodes(ui);
        QVERIFY(list);
        QTRY_VERIFY(ui.layoutProblems().isEmpty());
        QObject *clear = ui.queueAction(QStringLiteral("clearQueueAction"));
        QVERIFY(clear);
        QCOMPARE(clear->property("text").toString(), QStringLiteral("Clear Queue"));
        QTRY_VERIFY(clear->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(clear, "trigger"));
        QTRY_COMPARE(ui.controller.queue()->count(), 0);
        QTRY_VERIFY(ui.showsText(QStringLiteral("The queue is empty")));
        QVERIFY(ui.popup(QStringLiteral("queueDialog"))->property("opened").toBool());
        QObject *undo = ui.undoQueueAction();
        QVERIFY(undo);
        QVERIFY(undo->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(undo, "trigger"));
        QTRY_COMPARE(ui.controller.queue()->count(), 5);
        QTRY_VERIFY(!undo->property("enabled").toBool());
    }

    void queueTextStaysPlainText()
    {
        Ui ui(m_home->path());
        const QString hostile =
            QStringLiteral("<b>Bold</b> <img src=\"http://evil.invalid/x.png\">");
        ui.serveMovie();
        const QJsonObject movie{{QStringLiteral("Id"), kMovieId},
                                {QStringLiteral("Type"), QStringLiteral("Movie")},
                                {QStringLiteral("Name"), hostile}};
        ui.server.itemsById.insert(kMovieId, QJsonDocument(movie).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(ui.controller.queue()->add(kMovieId, Kinefin::PlayQueue::Last));
        QTRY_COMPARE(ui.controller.queue()->count(), 1);
        QVERIFY(ui.openQueueDialog());
        QTRY_VERIFY(!ui.itemsWithText(hostile, false).isEmpty());
        for (QQuickItem *label : ui.itemsWithText(hostile, false))
            QCOMPARE(label->property("textFormat").toInt(), int(Qt::PlainText));
        QTest::qWait(300);
        QVERIFY(gWarnings.filter(QStringLiteral("evil.invalid")).isEmpty());
    }

    void aLostSessionEmptiesTheQueue()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(openQueueWithEpisodes(ui));
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + kMovies) != nullptr);
        // The rows have their pictures: signing out while they load makes the image fetcher refuse the late requests
        QTRY_VERIFY(ui.server.imageRequests >= 1);
        QTest::qWait(500);
        ui.controller.signOut();
        QCOMPARE(ui.controller.queue()->count(), 0);
        QTRY_VERIFY(ui.item(QStringLiteral("serversPage")) != nullptr);
    }

    void queueButtonShowsTheQueueCount()
    {
        Ui ui(m_home->path());
        QVERIFY(ui.load());
        QVERIFY(buildState(ui, QStringLiteral("home")));
        QQuickItem *button = ui.item(QStringLiteral("queueButton"));
        QQuickItem *badge = ui.item(QStringLiteral("queueCountBadge"));
        QVERIFY(button && badge);
        QVERIFY(!badge->isVisible());
        ui.fillQueue();
        QTRY_COMPARE(ui.controller.queue()->count(), 5);
        QTRY_VERIFY(badge->isVisible());
        QVERIFY(!ui.itemsWithText(QStringLiteral("5")).isEmpty());
        bool inBadge = false;
        for (QQuickItem *label : ui.itemsWithText(QStringLiteral("5")))
            inBadge = inBadge || badge->isAncestorOf(label);
        QVERIFY(inBadge);
        // The badge sits on the corner of the icon: its centre is inside the entry and it overhangs the entry by less than half its size
        const QRectF entry = button->mapRectToScene(button->boundingRect());
        const QRectF corner = badge->mapRectToScene(badge->boundingRect());
        QVERIFY(entry.contains(corner.center()));
        QVERIFY(entry
                    .adjusted(-corner.height() / 2, -corner.height() / 2, corner.height() / 2,
                              corner.height() / 2)
                    .contains(corner));
        ui.controller.queue()->clear();
        QTRY_VERIFY(!badge->isVisible());
    }

    void playlistsOpenFromTheirTileAndTheMainMenuAndPlayAsTheQueue()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString playlistsView = QStringLiteral("e0e0e0e0e0e0e0e0e0e0e0e0e0e0e0e0");
        ui.serveViews({{kMovies, QStringLiteral("Movies"), QStringLiteral("movies")},
                       {playlistsView, QStringLiteral("Playlists"), QStringLiteral("playlists")}});
        QStringList films;
        for (int i = 1; i <= 2; ++i) {
            const QString id = QStringLiteral("f1%1").arg(i, 30, 16, QLatin1Char('0'));
            ui.server.itemsById.insert(
                id, QJsonDocument(
                        QJsonObject{{QStringLiteral("Id"), id},
                                    {QStringLiteral("Name"), QStringLiteral("Film %1").arg(i)},
                                    {QStringLiteral("Type"), QStringLiteral("Movie")}})
                        .toJson(QJsonDocument::Compact));
            films.append(id);
        }
        // The first film twice: the queue takes it once
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"),
                                                       {films.at(0), films.at(1), films.at(0)});
        ui.server.itemsById.insert(
            evening,
            QJsonDocument(QJsonObject{{QStringLiteral("Id"), evening},
                                      {QStringLiteral("Name"), QStringLiteral("Evening")},
                                      {QStringLiteral("Type"), QStringLiteral("Playlist")}})
                .toJson(QJsonDocument::Compact));
        const QString empty = ui.server.seedPlaylist(QStringLiteral("Anime"), {});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        // The server's Playlists view is a tile that opens the Playlists page
        QTRY_VERIFY(ui.item(QStringLiteral("libraryCard_") + playlistsView) != nullptr);
        QQuickItem *tile = ui.item(QStringLiteral("libraryCard_") + playlistsView);
        QVERIFY(tile->isEnabled());
        ui.clickCenter(tile);
        QTRY_VERIFY(ui.item(QStringLiteral("playlistsPage")) != nullptr);
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        QVERIFY(ui.item(QStringLiteral("mediaCard_") + empty) != nullptr);
        QCOMPARE(root->property("currentSection").toString(), QStringLiteral("playlists"));
        // The tile opens it as the root of the stack, and the Playlists tab is the one marked; the menu has no entry for it
        QTRY_COMPARE(ui.rootTab(), QStringLiteral("playlists"));
        QCOMPARE(ui.stackDepth(), 1);
        // Only a movie library: Home, Movies, Favorites, Playlists
        const auto playlistsTab = [&ui] {
            return ui.tabButtons().value(ui.tabNames().indexOf(QStringLiteral("Playlists")));
        };
        QVERIFY(playlistsTab());
        QTRY_VERIFY(playlistsTab()->property("checked").toBool());
        QVERIFY(QMetaObject::invokeMethod(root, "goHome"));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistsPage")) == nullptr);
        QVERIFY(!playlistsTab()->property("checked").toBool());
        QVERIFY(!ui.shellAction(QStringLiteral("playlistsAction")));
        QVERIFY(ui.clickTab(QStringLiteral("Playlists")));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        // An empty playlist says so
        ui.clickCenter(ui.item(QStringLiteral("mediaCard_") + empty));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistEmpty"))
                    && ui.item(QStringLiteral("playlistEmpty"))->isVisible());
        QQuickItem *page = ui.currentDetails();
        QCOMPARE(page->objectName(), QStringLiteral("playlistPage"));
        QCOMPARE(page->property("title").toString(), QStringLiteral("Anime"));
        QVERIFY(!page->findChild<QObject *>(QStringLiteral("playPlaylistAction"))
                     ->property("enabled")
                     .toBool());
        // A playlist lists its entries in order, under its name
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        ui.clickCenter(ui.item(QStringLiteral("mediaCard_") + evening));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistRow_2")) != nullptr);
        page = ui.currentDetails();
        QCOMPARE(page->property("title").toString(), QStringLiteral("Evening"));
        QCOMPARE(ui.item(QStringLiteral("playlistRow_0"))->property("name").toString(),
                 QStringLiteral("Film 1"));
        QCOMPARE(ui.item(QStringLiteral("playlistRow_1"))->property("name").toString(),
                 QStringLiteral("Film 2"));
        QCOMPARE(root->property("currentSection").toString(), QStringLiteral("playlists"));
        // Play From Here makes the playlist the queue, each item once, and starts at the row's item
        QVERIFY(QMetaObject::invokeMethod(page, "play", Q_ARG(QVariant, films.at(1)),
                                          Q_ARG(QVariant, false)));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 1")));
        QCOMPARE(ui.controller.queue()->itemIds(), films);
        // Play starts it at the top, Shuffle in a random order of the same items
        stub.calls.clear();
        QObject *play = page->findChild<QObject *>(QStringLiteral("playPlaylistAction"));
        QVERIFY(play && play->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(play, "trigger"));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 0")));
        stub.calls.clear();
        QVERIFY(QMetaObject::invokeMethod(page, "play", Q_ARG(QVariant, QString()),
                                          Q_ARG(QVariant, true)));
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 0")));
        QStringList queued = ui.controller.queue()->itemIds();
        std::sort(queued.begin(), queued.end());
        QCOMPARE(queued, films);
        // Undo on the queue takes the last replacement back
        QVERIFY(ui.controller.queue()->canUndo());
        // Back on the page from an item, the playlist is read again
        const auto reads = [&ui] {
            return std::count_if(ui.server.playlistRequests.cbegin(),
                                 ui.server.playlistRequests.cend(),
                                 [](const auto &request) { return request.method == "GET"; });
        };
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(
            root, "openPlaylist", Q_ARG(QVariant, evening),
            Q_ARG(QVariant, QVariant::fromValue<QObject *>(ui.currentDetails())),
            Q_ARG(QVariant, QString())));
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("playlistPage"));
        page = ui.currentDetails();
        QTRY_COMPARE(page->property("loading").toBool(), false);
        const qsizetype before = reads();
        QVERIFY(QMetaObject::invokeMethod(root, "openItem", Q_ARG(QVariant, films.at(0)),
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(page))));
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("itemDetailsPage"));
        QTest::keyClick(ui.window, Qt::Key_Left, Qt::AltModifier);
        QTRY_VERIFY(ui.currentDetails() == page);
        QTRY_VERIFY(reads() > before);
        // The card menu's Open takes a playlist card to its page, not to the details of the item
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        QQuickItem *card = ui.item(QStringLiteral("mediaCard_") + evening);
        QVERIFY(QMetaObject::invokeMethod(
            root, "openCardMenu", Q_ARG(QVariant, QVariant::fromValue<QObject *>(card)),
            Q_ARG(QVariant, evening), Q_ARG(QVariant, QStringLiteral("Playlist")),
            Q_ARG(QVariant, QString()), Q_ARG(QVariant, 0), Q_ARG(QVariant, 0), Q_ARG(QVariant, -1),
            Q_ARG(QVariant, false), Q_ARG(QVariant, false)));
        QObject *open = ui.popup(QStringLiteral("cardMenuOpen"));
        QTRY_VERIFY(open && open->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(open, "click"));
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("playlistPage"));
        QCOMPARE(ui.currentDetails()->property("playlistId").toString(), evening);
    }

    void playlistsSayWhenThereAreNone()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistsEmpty"))
                    && ui.item(QStringLiteral("playlistsEmpty"))->isVisible());
        QCOMPARE(ui.item(QStringLiteral("playlistsEmpty"))->property("text").toString(),
                 QStringLiteral("No playlists"));
    }

    void playlistsAreEditedFromTheKeysTheMenuAndTheirDialogs()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QStringList films;
        for (int i = 1; i <= 3; ++i) {
            const QString id = QStringLiteral("f2%1").arg(i, 30, 16, QLatin1Char('0'));
            ui.server.itemsById.insert(
                id, QJsonDocument(
                        QJsonObject{{QStringLiteral("Id"), id},
                                    {QStringLiteral("Name"), QStringLiteral("Film %1").arg(i)},
                                    {QStringLiteral("Type"), QStringLiteral("Movie")}})
                        .toJson(QJsonDocument::Compact));
            films.append(id);
        }
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), films);
        const QString other = ui.server.seedPlaylist(QStringLiteral("Other"), {films.at(0)});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        ui.clickCenter(ui.item(QStringLiteral("mediaCard_") + evening));
        QTRY_VERIFY(ui.item(QStringLiteral("playlistRow_2")) != nullptr);
        QQuickItem *page = ui.currentDetails();
        QCOMPARE(page->objectName(), QStringLiteral("playlistPage"));
        QTRY_COMPARE(page->property("loading").toBool(), false);
        QQuickItem *list = ui.item(QStringLiteral("playlistEntries"));
        QVERIFY(list);
        QVERIFY(QMetaObject::invokeMethod(page, "focusPrimary"));
        QTRY_VERIFY(list->hasActiveFocus());
        // Ctrl+Down moves the current entry and the row follows it; the server gets the same order
        QCOMPARE(list->property("currentIndex").toInt(), 0);
        QTest::keyClick(ui.window, Qt::Key_Down, Qt::ControlModifier);
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        QCOMPARE(ui.item(QStringLiteral("playlistRow_1"))->property("itemId").toString(),
                 films.at(0));
        QTRY_COMPARE(ui.server.playlistItemIds(evening),
                     (QStringList{films.at(1), films.at(0), films.at(2)}));
        // Delete asks first, and nothing goes before the answer
        QTest::keyClick(ui.window, Qt::Key_Delete);
        QObject *removeDialog = ui.popup(QStringLiteral("removePlaylistEntryDialog"));
        QTRY_VERIFY(removeDialog && removeDialog->property("opened").toBool());
        QCOMPARE(ui.server.playlistItemIds(evening),
                 (QStringList{films.at(1), films.at(0), films.at(2)}));
        // Confirming removes it, and the next entry takes its row
        QObject *removeConfirm =
            removeDialog->findChild<QObject *>(QStringLiteral("removePlaylistEntryConfirm"));
        QVERIFY(removeConfirm);
        QVERIFY(QMetaObject::invokeMethod(removeConfirm, "trigger"));
        QTRY_COMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(1), films.at(2)}));
        // The dialog gives the keys back to the list before the next key goes in
        QTRY_VERIFY(!removeDialog->property("opened").toBool());
        QTRY_VERIFY(list->hasActiveFocus());
        QCOMPARE(list->property("currentIndex").toInt(), 1);
        QTRY_COMPARE(page->property("loading").toBool(), false);
        // A change the server refuses comes back, and the page says why
        ui.server.playlistWriteStatus = 403;
        QTest::keyClick(ui.window, Qt::Key_Up, Qt::ControlModifier);
        QQuickItem *refused = ui.item(QStringLiteral("playlistEditFailed"));
        QTRY_VERIFY(refused && refused->isVisible());
        QCOMPARE(refused->property("text").toString(),
                 QStringLiteral("Missing permission to change this playlist"));
        QTRY_COMPARE(page->property("loading").toBool(), false);
        QTRY_COMPARE(ui.item(QStringLiteral("playlistRow_0"))->property("itemId").toString(),
                     films.at(1));
        ui.server.playlistWriteStatus = 0;
        // The row menu moves and removes too; the next change clears the message
        QQuickItem *first = ui.item(QStringLiteral("playlistRow_0"));
        QVERIFY(QMetaObject::invokeMethod(page, "openMenu",
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(first)),
                                          Q_ARG(QVariant, 0), Q_ARG(QVariant, 0)));
        QObject *up = ui.popup(QStringLiteral("playlistMenuMoveUp"));
        QObject *down = ui.popup(QStringLiteral("playlistMenuMoveDown"));
        QObject *remove = ui.popup(QStringLiteral("playlistMenuRemove"));
        QVERIFY(up && down && remove);
        QTRY_VERIFY(down->property("visible").toBool());
        QVERIFY(!up->property("enabled").toBool());
        QVERIFY(down->property("enabled").toBool());
        QVERIFY(remove->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(down, "click"));
        QTRY_COMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(2), films.at(1)}));
        QTRY_VERIFY(!refused->isVisible());
        QTRY_COMPARE(page->property("loading").toBool(), false);
        // Remove from Playlist… names the video and asks first: Cancel keeps it, Remove takes it away
        const auto openRowMenu = [&] {
            return QMetaObject::invokeMethod(page, "openMenu",
                                             Q_ARG(QVariant, QVariant::fromValue<QObject *>(ui.item(
                                                                 QStringLiteral("playlistRow_0")))),
                                             Q_ARG(QVariant, 0), Q_ARG(QVariant, 0));
        };
        QVERIFY(openRowMenu());
        QTRY_VERIFY(remove->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(removeDialog->property("opened").toBool());
        QTRY_VERIFY(ui.showsText(QStringLiteral("Remove Film 3 from this playlist?"), false));
        QVERIFY(QMetaObject::invokeMethod(removeDialog, "close"));
        QTRY_VERIFY(!removeDialog->property("visible").toBool());
        QCOMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(2), films.at(1)}));
        QVERIFY(openRowMenu());
        QTRY_VERIFY(remove->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(remove, "click"));
        QTRY_VERIFY(removeDialog->property("opened").toBool());
        QVERIFY(QMetaObject::invokeMethod(removeConfirm, "trigger"));
        QTRY_COMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(1)}));
        QTRY_VERIFY(!removeDialog->property("visible").toBool());
        QTRY_COMPARE(page->property("loading").toBool(), false);
        // Rename… asks for the new name, filled with the old one, and the page takes it
        QObject *renameAction = page->findChild<QObject *>(QStringLiteral("renamePlaylistAction"));
        QVERIFY(renameAction && renameAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(renameAction, "trigger"));
        QObject *renameDialog = ui.popup(QStringLiteral("playlistNameDialog"));
        QTRY_VERIFY(renameDialog && renameDialog->property("opened").toBool());
        QObject *field = ui.popup(QStringLiteral("playlistNameField"));
        QVERIFY(field);
        QCOMPARE(field->property("text").toString(), QStringLiteral("Evening"));
        QVERIFY(!renameDialog->property("acceptable").toBool());
        QObject *invalid = ui.popup(QStringLiteral("playlistNameInvalid"));
        QVERIFY(invalid && !invalid->property("visible").toBool());
        QVERIFY(field->setProperty("text", QStringLiteral("   ")));
        QVERIFY(!renameDialog->property("acceptable").toBool());
        QTRY_VERIFY(invalid->property("visible").toBool());
        QVERIFY(field->setProperty("text", QStringLiteral("  Late Night  ")));
        QVERIFY(renameDialog->property("acceptable").toBool());
        QTRY_VERIFY(!invalid->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(renameDialog, "accept"));
        QTRY_COMPARE(ui.server.playlistById(evening)->name, QStringLiteral("Late Night"));
        QTRY_COMPARE(page->property("title").toString(), QStringLiteral("Late Night"));
        // Delete… asks first; deleting closes the page
        QTRY_VERIFY(!renameDialog->property("visible").toBool());
        QObject *deleteAction = page->findChild<QObject *>(QStringLiteral("deletePlaylistAction"));
        QTRY_VERIFY(deleteAction && deleteAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(deleteAction, "trigger"));
        QObject *deleteDialog = ui.popup(QStringLiteral("deletePlaylistDialog"));
        QTRY_VERIFY(deleteDialog && deleteDialog->property("opened").toBool());
        QVERIFY(ui.server.playlistById(evening));
        QVERIFY(QMetaObject::invokeMethod(deleteDialog, "confirm"));
        QTRY_VERIFY(ui.server.playlistById(evening) == nullptr);
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) == nullptr);
        // The card menu of a playlist renames and deletes it; other cards have no such entries
        QTRY_VERIFY(!deleteDialog->property("visible").toBool());
        QQuickItem *card = ui.item(QStringLiteral("mediaCard_") + other);
        QVERIFY(card);
        const auto openCardMenu = [&](const QString &id, const QString &type) {
            return QMetaObject::invokeMethod(
                root, "openCardMenu", Q_ARG(QVariant, QVariant::fromValue<QObject *>(card)),
                Q_ARG(QVariant, id), Q_ARG(QVariant, type), Q_ARG(QVariant, QString()),
                Q_ARG(QVariant, 0), Q_ARG(QVariant, 0), Q_ARG(QVariant, -1), Q_ARG(QVariant, false),
                Q_ARG(QVariant, false));
        };
        QObject *cardMenu = ui.popup(QStringLiteral("cardMenu"));
        QObject *renameEntry = ui.popup(QStringLiteral("cardMenuRenamePlaylist"));
        QObject *deleteEntry = ui.popup(QStringLiteral("cardMenuDeletePlaylist"));
        QVERIFY(cardMenu && renameEntry && deleteEntry);
        QVERIFY(openCardMenu(films.at(0), QStringLiteral("Movie")));
        QTRY_VERIFY(cardMenu->property("opened").toBool());
        QVERIFY(!renameEntry->property("visible").toBool());
        QVERIFY(!deleteEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(cardMenu, "close"));
        QTRY_VERIFY(!cardMenu->property("visible").toBool());
        QVERIFY(openCardMenu(other, QStringLiteral("Playlist")));
        QTRY_VERIFY(renameEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(renameEntry, "click"));
        QTRY_VERIFY(renameDialog->property("opened").toBool());
        QCOMPARE(field->property("text").toString(), QStringLiteral("Other"));
        QVERIFY(QMetaObject::invokeMethod(renameDialog, "close"));
        QTRY_VERIFY(!renameDialog->property("visible").toBool());
        // A playlist the server says the user may not delete is never sent a DELETE
        ui.server.playlistsDeletable = false;
        QVERIFY(openCardMenu(other, QStringLiteral("Playlist")));
        QTRY_VERIFY(deleteEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(deleteEntry, "click"));
        QTRY_VERIFY(deleteDialog->property("opened").toBool());
        const qsizetype requests = ui.server.playlistRequests.size();
        QVERIFY(QMetaObject::invokeMethod(deleteDialog, "confirm"));
        QTRY_VERIFY(ui.server.playlistRequests.size() > requests);
        QTRY_VERIFY(!ui.controller.playlists()->writing());
        QVERIFY(ui.server.playlistById(other));
        QVERIFY(std::none_of(ui.server.playlistRequests.cbegin() + requests,
                             ui.server.playlistRequests.cend(),
                             [](const auto &request) { return request.method == "DELETE"; }));
    }

    // The owner shares a playlist from its page; a user it is open to for viewing only gets no Rename…, no Share… and no row edits, and the page says why
    void aPlaylistIsSharedByItsOwnerAndOnlyViewedByOthers()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString film = QStringLiteral("f3%1").arg(1, 30, 16, QLatin1Char('0'));
        ui.server.itemsById.insert(
            film, QJsonDocument(QJsonObject{{QStringLiteral("Id"), film},
                                            {QStringLiteral("Name"), QStringLiteral("Film")},
                                            {QStringLiteral("Type"), QStringLiteral("Movie")}})
                      .toJson(QJsonDocument::Compact));
        const QString mine = ui.server.seedPlaylist(QStringLiteral("Mine"), {film, film});
        const QString theirs = ui.server.seedPlaylist(QStringLiteral("Theirs"), {film});
        const QString editor = QStringLiteral("bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb2");
        ui.server.playlistById(theirs)->ownerId = editor;
        ui.server.playlistById(theirs)->openAccess = true;
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        const auto openPlaylist = [&](const QString &id) {
            return QMetaObject::invokeMethod(
                root, "openPlaylist", Q_ARG(QVariant, id),
                Q_ARG(QVariant, QVariant::fromValue<QObject *>(ui.currentDetails())),
                Q_ARG(QVariant, QString()));
        };

        // The owner: Share… in the overflow, no read-only box, rows that move
        QVERIFY(openPlaylist(mine));
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("playlistPage"));
        QQuickItem *page = ui.currentDetails();
        QObject *share = page->findChild<QObject *>(QStringLiteral("sharePlaylistAction"));
        QObject *rename = page->findChild<QObject *>(QStringLiteral("renamePlaylistAction"));
        QVERIFY(share && rename);
        QTRY_VERIFY(share->property("visible").toBool());
        QTRY_VERIFY(share->property("enabled").toBool());
        QVERIFY(rename->property("visible").toBool());
        QVERIFY(!ui.item(QStringLiteral("playlistReadOnly"))->isVisible());

        QVERIFY(QMetaObject::invokeMethod(share, "trigger"));
        QObject *dialog = ui.popup(QStringLiteral("playlistShareDialog"));
        QTRY_VERIFY(dialog && dialog->property("opened").toBool());
        QQuickItem *none = nullptr;
        QTRY_VERIFY((none = ui.item(QStringLiteral("playlistShareNone"))) && none->isVisible());
        // The users of the server load with the dialog: the signed-in user is not offered
        QQuickItem *userBox = nullptr;
        QTRY_VERIFY((userBox = ui.item(QStringLiteral("playlistShareUser")))
                    && userBox->isVisible());
        QTRY_COMPARE(userBox->property("count").toInt(), 2);
        QVERIFY(userBox->setProperty("currentIndex", 0));
        QCOMPARE(userBox->property("currentValue").toString(), editor);
        QQuickItem *newCanEdit = ui.item(QStringLiteral("playlistShareNewCanEdit"));
        QVERIFY(newCanEdit);
        QVERIFY(QMetaObject::invokeMethod(newCanEdit, "toggle"));
        QVERIFY(QMetaObject::invokeMethod(ui.item(QStringLiteral("playlistShareAdd")), "click"));
        QTRY_COMPARE(ui.server.playlistById(mine)->shares.size(), 1);
        QCOMPARE(ui.server.playlistById(mine)->shares.constFirst().userId, editor);
        QVERIFY(ui.server.playlistById(mine)->shares.constFirst().canEdit);
        // The row names the user as plain text, and the user is no longer offered
        QTRY_VERIFY(ui.item(QStringLiteral("playlistShareRow_0")) != nullptr);
        QTRY_COMPARE(userBox->property("count").toInt(), 1);
        int found = 0;
        QVERIFY(ui.notPlainText(QStringLiteral("<b>Editor</b> Two"), &found).isEmpty());
        QVERIFY(found > 0);
        QQuickItem *openToAll = ui.item(QStringLiteral("playlistSharePublic"));
        QTRY_VERIFY(openToAll->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(openToAll, "toggle"));
        QVERIFY(QMetaObject::invokeMethod(openToAll, "toggled"));
        QTRY_VERIFY(ui.server.playlistById(mine)->openAccess);
        QTRY_VERIFY(openToAll->property("checked").toBool());
        QQuickItem *stop = nullptr;
        QTRY_VERIFY((stop = ui.item(QStringLiteral("playlistShareStop_0"))) && stop->isEnabled());
        QVERIFY(QMetaObject::invokeMethod(stop, "click"));
        QTRY_VERIFY(ui.server.playlistById(mine)->shares.isEmpty());
        QTRY_VERIFY(none->isVisible());
        QVERIFY(QMetaObject::invokeMethod(dialog, "close"));
        QTRY_VERIFY(!dialog->property("visible").toBool());

        // A playlist open to every user, owned by another one: viewing only
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QVERIFY(openPlaylist(theirs));
        QTRY_VERIFY(ui.currentDetails()->objectName() == QLatin1String("playlistPage"));
        page = ui.currentDetails();
        QQuickItem *readOnly = nullptr;
        QTRY_VERIFY((readOnly = Ui::itemIn(page, QStringLiteral("playlistReadOnly")))
                    && readOnly->isVisible());
        share = page->findChild<QObject *>(QStringLiteral("sharePlaylistAction"));
        rename = page->findChild<QObject *>(QStringLiteral("renamePlaylistAction"));
        QVERIFY(!share->property("visible").toBool());
        QVERIFY(!rename->property("visible").toBool());
        QVERIFY(!page->findChild<QObject *>(QStringLiteral("deletePlaylistAction"))
                     ->property("visible")
                     .toBool());
        QVERIFY(!page->property("canEditRows").toBool());
        QQuickItem *row = nullptr;
        QTRY_VERIFY((row = Ui::itemIn(page, QStringLiteral("playlistRow_0"))) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(page, "openMenu",
                                          Q_ARG(QVariant, QVariant::fromValue<QObject *>(row)),
                                          Q_ARG(QVariant, 0), Q_ARG(QVariant, 0)));
        // The menu of this page: the one of the page before may still wait for its deletion
        QObject *remove = page->findChild<QObject *>(QStringLiteral("playlistMenuRemove"));
        QTRY_VERIFY(remove && remove->property("visible").toBool());
        QVERIFY(!remove->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(
            page->findChild<QObject *>(QStringLiteral("playlistMenu")), "close"));
        QVERIFY(std::none_of(ui.server.playlistRequests.cbegin(), ui.server.playlistRequests.cend(),
                             [&theirs](const auto &request) {
                                 return request.method != "GET"
                                        && request.route.contains(theirs.toUtf8());
                             }));
    }

    void videosGoIntoPlaylistsFromTheirMenuTheirPageAndANewPlaylist()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        QStringList films;
        for (int i = 1; i <= 3; ++i) {
            const QString id = QStringLiteral("f3%1").arg(i, 30, 16, QLatin1Char('0'));
            ui.server.itemsById.insert(
                id, QJsonDocument(
                        QJsonObject{{QStringLiteral("Id"), id},
                                    {QStringLiteral("Name"), QStringLiteral("Film %1").arg(i)},
                                    {QStringLiteral("Type"), QStringLiteral("Movie")}})
                        .toJson(QJsonDocument::Compact));
            films.append(id);
        }
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), {films.at(0)});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        const auto playlistNamed = [&ui](const QString &name) {
            for (const auto &playlist : std::as_const(ui.server.playlists)) {
                if (playlist.name == name)
                    return playlist.id;
            }
            return QString();
        };
        // New Playlist… on the Playlists page makes an empty one and stays on the list
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + evening) != nullptr);
        QObject *newAction =
            ui.currentDetails()->findChild<QObject *>(QStringLiteral("newPlaylistAction"));
        QVERIFY(newAction && newAction->property("enabled").toBool());
        QVERIFY(QMetaObject::invokeMethod(newAction, "trigger"));
        QObject *nameDialog = ui.popup(QStringLiteral("playlistNameDialog"));
        QTRY_VERIFY(nameDialog && nameDialog->property("opened").toBool());
        QCOMPARE(nameDialog->property("title").toString(), QStringLiteral("New Playlist"));
        QObject *field = ui.popup(QStringLiteral("playlistNameField"));
        QVERIFY(field && field->property("text").toString().isEmpty());
        QVERIFY(!nameDialog->property("acceptable").toBool());
        // "/" is text in the name field, not the Search shortcut
        QVERIFY(QMetaObject::invokeMethod(field, "forceActiveFocus"));
        QTRY_VERIFY(qobject_cast<QQuickItem *>(field)->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Slash, Qt::NoModifier, '/');
        QTRY_COMPARE(field->property("text").toString(), QStringLiteral("/"));
        QVERIFY(!ui.searchPopupOpen());
        QVERIFY(nameDialog->property("opened").toBool());
        QVERIFY(field->setProperty("text", QStringLiteral(" Weekend ")));
        QVERIFY(nameDialog->property("acceptable").toBool());
        QVERIFY(QMetaObject::invokeMethod(nameDialog, "accept"));
        QTRY_VERIFY(!playlistNamed(QStringLiteral("Weekend")).isEmpty());
        const QString weekend = playlistNamed(QStringLiteral("Weekend"));
        QVERIFY(ui.server.playlistItemIds(weekend).isEmpty());
        QTRY_VERIFY(ui.item(QStringLiteral("mediaCard_") + weekend) != nullptr);
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QTRY_VERIFY(!nameDialog->property("visible").toBool());
        // A video's card menu offers Add to Playlist…, a series' does not
        QQuickItem *card = ui.item(QStringLiteral("mediaCard_") + evening);
        const auto openCardMenu = [&](const QString &id, const QString &type) {
            return QMetaObject::invokeMethod(
                root, "openCardMenu", Q_ARG(QVariant, QVariant::fromValue<QObject *>(card)),
                Q_ARG(QVariant, id), Q_ARG(QVariant, type), Q_ARG(QVariant, QString()),
                Q_ARG(QVariant, 0), Q_ARG(QVariant, 0), Q_ARG(QVariant, -1), Q_ARG(QVariant, false),
                Q_ARG(QVariant, false));
        };
        QObject *cardMenu = ui.popup(QStringLiteral("cardMenu"));
        QObject *addEntry = ui.popup(QStringLiteral("cardMenuAddToPlaylist"));
        QVERIFY(cardMenu && addEntry);
        QVERIFY(openCardMenu(films.at(0), QStringLiteral("Series")));
        QTRY_VERIFY(cardMenu->property("opened").toBool());
        QVERIFY(!addEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(cardMenu, "close"));
        QTRY_VERIFY(!cardMenu->property("visible").toBool());
        // The picker lists the playlists by name; a pick adds the video at the end
        QVERIFY(openCardMenu(films.at(1), QStringLiteral("Movie")));
        QTRY_VERIFY(addEntry->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(addEntry, "click"));
        QObject *picker = ui.popup(QStringLiteral("addToPlaylistDialog"));
        QTRY_VERIFY(picker && picker->property("opened").toBool());
        QCOMPARE(picker->property("itemId").toString(), films.at(1));
        QTRY_VERIFY(ui.item(QStringLiteral("addToPlaylistRow_1")) != nullptr);
        // The rows are delegates, items of the popup's overlay rather than QObject children of the window
        QQuickItem *first = ui.item(QStringLiteral("addToPlaylistRow_0"));
        QCOMPARE(first->property("name").toString(), QStringLiteral("Evening"));
        QCOMPARE(ui.item(QStringLiteral("addToPlaylistRow_1"))->property("name").toString(),
                 QStringLiteral("Weekend"));
        QVERIFY(QMetaObject::invokeMethod(first, "click"));
        QTRY_COMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(0), films.at(1)}));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTRY_VERIFY(!ui.controller.playlists()->writing());
        // A video already in the playlist is not added twice
        const auto posts = [&ui] {
            return std::count_if(ui.server.playlistRequests.cbegin(),
                                 ui.server.playlistRequests.cend(),
                                 [](const auto &request) { return request.method == "POST"; });
        };
        const qsizetype postsBefore = posts();
        QSignalSpy already(ui.controller.playlists(),
                           &Kinefin::PlaylistsController::alreadyInPlaylist);
        QVERIFY(QMetaObject::invokeMethod(root, "addToPlaylist", Q_ARG(QVariant, films.at(0))));
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_VERIFY(ui.item(QStringLiteral("addToPlaylistRow_0")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(picker, "pick", Q_ARG(QVariant, evening)));
        QTRY_COMPARE(already.size(), 1);
        QCOMPARE(posts(), postsBefore);
        QCOMPARE(ui.server.playlistItemIds(evening), (QStringList{films.at(0), films.at(1)}));
        QTRY_VERIFY(!picker->property("visible").toBool());
        // New Playlist… in the picker asks for a name and makes a playlist holding the video
        QVERIFY(QMetaObject::invokeMethod(root, "addToPlaylist", Q_ARG(QVariant, films.at(2))));
        QTRY_VERIFY(picker->property("opened").toBool());
        QVERIFY(ui.item(QStringLiteral("addToNewPlaylist")) != nullptr);
        QVERIFY(QMetaObject::invokeMethod(picker, "requestNewPlaylist"));
        QTRY_VERIFY(nameDialog->property("opened").toBool());
        QCOMPARE(nameDialog->property("title").toString(), QStringLiteral("New Playlist"));
        QVERIFY(field->property("text").toString().isEmpty());
        QVERIFY(field->setProperty("text", QStringLiteral("Late")));
        QVERIFY(QMetaObject::invokeMethod(nameDialog, "accept"));
        QTRY_VERIFY(!playlistNamed(QStringLiteral("Late")).isEmpty());
        QCOMPARE(ui.server.playlistItemIds(playlistNamed(QStringLiteral("Late"))),
                 QStringList{films.at(2)});
        QTRY_VERIFY(!nameDialog->property("visible").toBool());
        QTRY_VERIFY(!ui.controller.playlists()->writing());
        // The details page of a video has the same entry
        QQuickItem *details = openDetails(ui, kMovieId);
        QVERIFY(details);
        QObject *detailsAction =
            details->findChild<QObject *>(QStringLiteral("addToPlaylistAction"));
        QTRY_VERIFY(detailsAction && detailsAction->property("visible").toBool());
        QVERIFY(QMetaObject::invokeMethod(detailsAction, "trigger"));
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(picker->property("itemId").toString(), kMovieId);
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_VERIFY(!picker->property("visible").toBool());
        // The picker reads the list beside the Playlists page: closing it leaves the page's reading alone
        QVERIFY(QMetaObject::invokeMethod(root, "openPlaylists"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("playlistsPage"));
        QTRY_COMPARE(root->property("playlistsPages").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(root, "addToPlaylist", Q_ARG(QVariant, kMovieId)));
        QTRY_VERIFY(picker->property("opened").toBool());
        QCOMPARE(root->property("playlistsPages").toInt(), 2);
        QTRY_VERIFY(ui.item(QStringLiteral("addToPlaylistRow_0")) != nullptr);
        // Up from the first playlist reaches New Playlist…, whose Return hands over to the name dialog
        QQuickItem *pickerList = ui.item(QStringLiteral("addToPlaylistList"));
        QVERIFY(pickerList);
        QTRY_VERIFY(pickerList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QCOMPARE(pickerList->property("currentIndex").toInt(), 0);
        QTest::keyClick(ui.window, Qt::Key_Up);
        QCOMPARE(pickerList->property("currentIndex").toInt(), -1);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(nameDialog->property("opened").toBool());
        QTRY_VERIFY(field->property("activeFocus").toBool());
        QTRY_VERIFY(!picker->property("visible").toBool());
        QCOMPARE(root->property("playlistsPages").toInt(), 1);
        QVERIFY(QMetaObject::invokeMethod(nameDialog, "close"));
        QTRY_VERIFY(!nameDialog->property("visible").toBool());
        // Down and Return pick the first playlist
        QVERIFY(QMetaObject::invokeMethod(root, "addToPlaylist", Q_ARG(QVariant, kMovieId)));
        QTRY_VERIFY(picker->property("opened").toBool());
        QTRY_VERIFY(pickerList->hasActiveFocus());
        QTest::keyClick(ui.window, Qt::Key_Down);
        QTest::keyClick(ui.window, Qt::Key_Return);
        QTRY_VERIFY(ui.server.playlistItemIds(evening).contains(kMovieId));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTRY_VERIFY(!ui.controller.playlists()->writing());
        // A picker closed while it still opens leaves the count of readers as it was
        QVERIFY(QMetaObject::invokeMethod(root, "addToPlaylist", Q_ARG(QVariant, kMovieId)));
        QVERIFY(QMetaObject::invokeMethod(picker, "close"));
        QTRY_VERIFY(!picker->property("visible").toBool());
        QTest::qWait(100);
        QCOMPARE(root->property("playlistsPages").toInt(), 1);
    }

    void anotherSessionsKeysNeverTypeOrConfirmInADialog()
    {
        Ui ui(m_home->path());
        ui.serveMovie();
        const QString evening = ui.server.seedPlaylist(QStringLiteral("Evening"), {});
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QObject *root = ui.engine.rootObjects().constFirst();
        Kinefin::RemoteInputServer keys(QString(), QStringLiteral("1.2.3"));
        keys.setWindow(ui.window);
        // A page in front takes the navigation keys
        QTRY_VERIFY(ui.currentDetails() != nullptr);
        QVERIFY(keys.dispatchNetworkKeycode(QStringLiteral("down")));
        // The rename dialog's field has the focus: Select would submit what the user types
        QVERIFY(QMetaObject::invokeMethod(root, "renamePlaylist", Q_ARG(QVariant, evening),
                                          Q_ARG(QVariant, QStringLiteral("Evening"))));
        QObject *nameDialog = ui.popup(QStringLiteral("playlistNameDialog"));
        QTRY_VERIFY(nameDialog && nameDialog->property("opened").toBool());
        QTRY_VERIFY(
            ui.popup(QStringLiteral("playlistNameField"))->property("activeFocus").toBool());
        QVERIFY(!keys.dispatchNetworkKeycode(QStringLiteral("select")));
        QVERIFY(!keys.dispatchNetworkKeycode(QStringLiteral("left")));
        QVERIFY(QMetaObject::invokeMethod(nameDialog, "close"));
        QTRY_VERIFY(!nameDialog->property("visible").toBool());
        // The delete question: whatever has the focus in it, Select never confirms
        QVERIFY(QMetaObject::invokeMethod(root, "askDeletePlaylist", Q_ARG(QVariant, evening)));
        QObject *deleteDialog = ui.popup(QStringLiteral("deletePlaylistDialog"));
        QTRY_VERIFY(deleteDialog && deleteDialog->property("opened").toBool());
        QVERIFY(!keys.dispatchNetworkKeycode(QStringLiteral("select")));
        QVERIFY(!keys.dispatchNetworkKeycode(QStringLiteral("down")));
        QTest::qWait(100);
        QVERIFY(ui.server.playlistById(evening));
        QVERIFY(QMetaObject::invokeMethod(deleteDialog, "close"));
        QTRY_VERIFY(!deleteDialog->property("visible").toBool());
    }

    void anotherSessionDrivesThePlayerAndTheQueue()
    {
        PlayerStub stub;
        Ui ui(m_home->path());
        ui.serveMovie();
        QStringList films;
        for (int i = 1; i <= 3; ++i) {
            const QString id = QStringLiteral("f4%1").arg(i, 30, 16, QLatin1Char('0'));
            ui.server.itemsById.insert(
                id, QJsonDocument(
                        QJsonObject{{QStringLiteral("Id"), id},
                                    {QStringLiteral("Name"), QStringLiteral("Film %1").arg(i)},
                                    {QStringLiteral("Type"), QStringLiteral("Movie")}})
                        .toJson(QJsonDocument::Compact));
            films.append(id);
        }
        // Not a video: a queue leaves it out
        const QString collection = QStringLiteral("b4%1").arg(1, 30, 16, QLatin1Char('0'));
        const QJsonObject box{{QStringLiteral("Id"), collection},
                              {QStringLiteral("Name"), QStringLiteral("Collection")},
                              {QStringLiteral("Type"), QStringLiteral("BoxSet")}};
        ui.server.itemsById.insert(collection, QJsonDocument(box).toJson(QJsonDocument::Compact));
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        Kinefin::RemoteCommands *remote = ui.controller.remoteCommands();
        QObject *root = ui.engine.rootObjects().constFirst();
        QVERIFY(root->setProperty("player", QVariant::fromValue<QObject *>(&stub)));
        // Nothing plays: a seek goes nowhere
        remote->handlePlaystate(QStringLiteral("Seek"), 600);
        QTest::qWait(50);
        QVERIFY(!stub.calls.contains(QStringLiteral("seek 600")));
        QVERIFY(openPlayer(ui, stub));
        stub.calls.clear();
        // While something plays the player takes the commands that carry arguments
        remote->handlePlaystate(QStringLiteral("Seek"), 600);
        remote->handleGeneralCommand(QStringLiteral("SetVolume"),
                                     {{QStringLiteral("Volume"), QStringLiteral("40")}});
        remote->handleGeneralCommand(QStringLiteral("Mute"), {});
        remote->handleGeneralCommand(QStringLiteral("SetAudioStreamIndex"),
                                     {{QStringLiteral("Index"), QStringLiteral("2")}});
        remote->handleGeneralCommand(QStringLiteral("SetSubtitleStreamIndex"),
                                     {{QStringLiteral("Index"), QStringLiteral("-1")}});
        remote->handleGeneralCommand(QStringLiteral("SetRepeatMode"),
                                     {{QStringLiteral("RepeatMode"), QStringLiteral("RepeatAll")}});
        remote->handleGeneralCommand(QStringLiteral("SetShuffleQueue"),
                                     {{QStringLiteral("ShuffleMode"), QStringLiteral("Shuffle")}});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("setShuffle true")));
        for (const char *call :
             {"seek 600", "setVolume 40", "toggleMute", "selectAudioStreamIndex 2",
              "selectSubtitleStreamIndex -1", "setRepeatMode 1"})
            QVERIFY2(stub.calls.contains(QLatin1String(call)), call);
        // Unmute while already unmuted changes nothing
        stub.calls.clear();
        remote->handleGeneralCommand(QStringLiteral("Unmute"), {});
        QTest::qWait(50);
        QVERIFY(!stub.calls.contains(QStringLiteral("toggleMute")));
        // PlayNow of several videos makes them the queue and starts at the one named, at its position
        remote->handlePlay({QStringLiteral("PlayNow"), films, 500, 1, {}});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 1")));
        QCOMPARE(stub.lastStartTicks, 500);
        QCOMPARE(stub.lastQueueSourceId, QString());
        QCOMPARE(ui.controller.queue()->itemIds(), films);
        // A version named plays for the start item
        const QString version = QStringLiteral("0a1b2c3d4e5f60718293a4b5c6d7e8f9");
        stub.calls.clear();
        remote->handlePlay({QStringLiteral("PlayNow"), films, 700, 2, version});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 2")));
        QCOMPARE(stub.lastStartTicks, 700);
        QCOMPARE(stub.lastQueueSourceId, version);
        // A start item the queue left out starts at the top, from the beginning, in no named version
        stub.calls.clear();
        const QStringList withCollection{films.at(0), collection, films.at(1), films.at(2)};
        remote->handlePlay({QStringLiteral("PlayNow"), withCollection, 700, 1, version});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 0")));
        QCOMPARE(stub.lastStartTicks, 0);
        QCOMPARE(stub.lastQueueSourceId, QString());
        QCOMPARE(ui.controller.queue()->itemIds(), films);
        // One video plays on its own and leaves the queue alone
        stub.calls.clear();
        remote->handlePlay({QStringLiteral("PlayNow"), {kMovieId}, 300, -1, {}});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playItem ") + kMovieId));
        QCOMPARE(ui.controller.queue()->itemIds(), films);
        // In the version named
        stub.calls.clear();
        remote->handlePlay({QStringLiteral("PlayNow"), {kMovieId}, 300, -1, version});
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playItemWithStreams ") + kMovieId
                                        + QLatin1Char(' ') + version));
        QCOMPARE(ui.controller.queue()->itemIds(), films);
        // PlayLast puts the items at the end, PlayNext after the current one in the order sent
        QTRY_VERIFY(!ui.controller.queue()->busy());
        remote->handlePlay({QStringLiteral("PlayLast"), {kMovieId}, -1, -1, {}});
        QTRY_COMPARE(ui.controller.queue()->itemIds().size(), 4);
        QCOMPARE(ui.controller.queue()->itemIds().constLast(), kMovieId);
        QTRY_VERIFY(!ui.controller.queue()->busy());
        ui.controller.queue()->setCurrentPlaybackItemId(films.at(0));
        remote->handlePlay({QStringLiteral("PlayNext"), {films.at(2), kMovieId}, -1, -1, {}});
        QTRY_COMPARE(ui.controller.queue()->itemIds(),
                     (QStringList{films.at(0), films.at(2), kMovieId, films.at(1)}));
        // Commands that come while the queue is busy run after it, in their order
        QTRY_VERIFY(!ui.controller.queue()->busy());
        ui.server.holdListings = true;
        remote->handlePlay({QStringLiteral("PlayLast"), {films.at(0)}, -1, -1, {}});
        QTRY_VERIFY(ui.controller.queue()->busy());
        stub.calls.clear();
        remote->handlePlay({QStringLiteral("PlayNow"), {films.at(1), films.at(2)}, -1, 0, {}});
        ui.server.holdListings = false;
        ui.server.releaseHeld();
        QTRY_VERIFY(stub.calls.contains(QStringLiteral("playQueue 0")));
        QCOMPARE(ui.controller.queue()->itemIds(), (QStringList{films.at(1), films.at(2)}));
    }

    void remoteHomeAndBack()
    {
        RemoteStub remote;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(attach(ui, "remoteInput", &remote));
        QTRY_VERIFY(ui.item(QStringLiteral("homePage")) != nullptr);
        QVERIFY(ui.pointerLeaves());

        // Back on the first page has nowhere to go
        Q_EMIT remote.actionRequested(QStringLiteral("back"));
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QCOMPARE(ui.stackDepth(), 1);

        // Back leaves the details page like Esc does
        QVERIFY(openDetails(ui, kMovieId));
        QTRY_COMPARE(ui.stackDepth(), 2);
        Q_EMIT remote.actionRequested(QStringLiteral("back"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);

        // With a popup open Back never moves the page under it
        QVERIFY(openDetails(ui, kMovieId));
        QTRY_COMPARE(ui.stackDepth(), 2);
        QObject *menu = ui.popup(QStringLiteral("mainMenu"));
        QVERIFY(menu && QMetaObject::invokeMethod(menu, "open"));
        QTRY_VERIFY(menu->property("opened").toBool());
        Q_EMIT remote.actionRequested(QStringLiteral("back"));
        QCOMPARE(ui.stackDepth(), 2);
        QVERIFY(QMetaObject::invokeMethod(menu, "close"));
        QTRY_VERIFY(!menu->property("visible").toBool());

        // Home drops the pages above the Home tab
        Q_EMIT remote.actionRequested(QStringLiteral("home"));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
        QTRY_COMPARE(ui.stackDepth(), 1);

        // A name nobody knows does nothing
        Q_EMIT remote.actionRequested(QStringLiteral("bogus"));
        QCOMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }

    void remotePlayerActionsNeedPlayerPage()
    {
        PlayerStub stub;
        RemoteStub remote;
        Ui ui(m_home->path());
        ui.serveMovie();
        QVERIFY(ui.load());
        QVERIFY(ui.signIn());
        QVERIFY(attach(ui, "remoteInput", &remote));
        QVERIFY(attach(ui, "player", &stub));
        const QStringList commands =
            QStringLiteral("playpause play pause stop next previous fastforward rewind volumeup "
                           "volumedown togglemute togglefullscreen")
                .split(QLatin1Char(' '));

        // Without a playback nothing reaches the player
        for (const QString &command : commands)
            Q_EMIT remote.actionRequested(command);
        QVERIFY(stub.calls.isEmpty());
        QCOMPARE(ui.window->visibility(), QWindow::Windowed);

        QQuickItem *page = openPlayer(ui, stub);
        QVERIFY(page);
        stub.calls.clear();
        const QStringList sequence =
            QStringLiteral("playpause pause pause play play next previous fastforward rewind "
                           "volumedown volumeup togglemute bogus")
                .split(QLatin1Char(' '));
        for (const QString &command : sequence)
            Q_EMIT remote.actionRequested(command);
        // Pause and play act only on the state they change; the stub starts at full volume
        QCOMPARE(stub.calls,
                 QStringList({QStringLiteral("togglePause"), QStringLiteral("resume"),
                              QStringLiteral("next"), QStringLiteral("previous"),
                              QStringLiteral("seekRelative 10"), QStringLiteral("seekRelative -10"),
                              QStringLiteral("setVolume 95"), QStringLiteral("setVolume 100"),
                              QStringLiteral("toggleMute")}));
        QCOMPARE(ui.currentDetails(), page);

        Q_EMIT remote.actionRequested(QStringLiteral("togglefullscreen"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::FullScreen);
        Q_EMIT remote.actionRequested(QStringLiteral("togglefullscreen"));
        QTRY_COMPARE(ui.window->visibility(), QWindow::Windowed);

        // Stop leaves the player page
        stub.calls.clear();
        Q_EMIT remote.actionRequested(QStringLiteral("stop"));
        QCOMPARE(stub.calls, QStringList({QStringLiteral("stop")}));
        QTRY_COMPARE(ui.currentDetails()->objectName(), QStringLiteral("homePage"));
    }
};

int main(int argc, char *argv[])
{
    return runUiTests<TestUiQueueRemote>(argc, argv);
}
#include "moc_UiHarness.cpp"
#include "test_ui_queue_remote.moc"
