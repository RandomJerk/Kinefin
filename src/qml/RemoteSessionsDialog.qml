// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The devices connected to the server, with pause, resume, stop and the position for the ones that are playing and controllable, and a menu of the other commands each session lists. The model polls while the dialog is open and keeps the rows of the sessions that stay, so a focused button survives a poll
Kirigami.Dialog {
    id: dialog
    objectName: "remoteSessionsDialogContent"

    required property ConnectionController connection
    readonly property RemoteSessionsModel remote: connection.remoteSessions
    // Null in a window that is not Main
    readonly property var shell: body.host

    // Send Message… chose its session (RemoteSessionsModel::prepareMessage): the owner closes this dialog and opens the message one, never a dialog over a dialog
    signal messageRequested()
    // Set while the focus still waits for the first answer, which decides whether a row or the footer takes it
    property bool focusPending: false
    // Set when the focus left what focusPrimary gave it: the dialog never takes it back
    property bool focusMoved: false
    property bool focusing: false
    // The item focusPrimary gave the focus to: the window handing it back after being inactive is no move
    property Item focusGiven: null
    // The last answer since the dialog opened (Idle before the first): the boxes follow it, so a poll that runs does not make them flicker
    property int answer: RemoteSessionsModel.Idle
    readonly property bool hasAnswered: answer !== RemoteSessionsModel.Idle
    // Set by Retry, cleared by the next answer: the error box gives way to the spinner meanwhile, while a poll in flight changes nothing on screen
    property bool retrying: false
    readonly property bool showsEmpty: answer === RemoteSessionsModel.Ready && remote.count === 0

    title: KI18n.i18nc("@title:window", "Remote Sessions")
    preferredWidth: Kirigami.Units.gridUnit * 30
    maximumWidth: Kirigami.Units.gridUnit * 34
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    customFooterActions: [
        // This computer's own session, which the rows leave out, for an administrator: who watches along on it. Anyone else could only add themselves, which the server refuses on their own session
        Kirigami.Action {
            objectName: "remoteOwnWatchAction"
            text: KI18n.i18nc("@action:button", "Also Watching on This Device")
            icon.name: "system-users"
            visible: dialog.connection.currentUserIsAdministrator && dialog.remote.ownSessionId.length > 0
            // The menu hangs from the footer's button that triggered the action, and that button closes it again; qmllint of Qt 6.11 reads the overload of QQuickAction::triggered that has no source
            // qmllint disable signal-handler-parameters
            onTriggered: source => {
                if (ownWatchMenu.showing)
                    ownWatchMenu.close();
                else if (source instanceof Item)
                    ownWatchPlacement.openFor(source);
                else
                    ownWatchMenu.popup();
            }
            // qmllint enable signal-handler-parameters
        },
        Kirigami.Action {
            id: refreshAction
            objectName: "remoteRefreshAction"
            text: KI18n.i18nc("@action:button", "Refresh")
            icon.name: "view-refresh"
            // Always shown, also under the empty placeholder: a footer that came and went would resize the dialog. The last action, at the right end of the footer
            onTriggered: dialog.remote.reload()
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    // The row is the delegate of the repeater, which has no type to name
    function primaryOf(row) {
        return row?.primary;
    }

    // The first Pause or Resume button of the rows, else the first button of the footer
    function focusPrimary() {
        focusing = true;
        let target = null;
        for (let i = 0; i < rows.count && !target; ++i) {
            const primary = primaryOf(rows.itemAt(i));
            if (primary?.visible)
                target = primary;
        }
        // The keyboard is there, but its frame shows only for a user on the keyboard: opened with the pointer, no button looks chosen until the pointer is on it. With no row to take it, Refresh does, not the menu of Also Watching on This Device
        (target ?? footerButton(refreshAction) ?? footer.nextItemInFocusChain(true))?.forceActiveFocus((shell?.keyboardDriven ?? true) ? Qt.TabFocusReason : Qt.OtherFocusReason);
        focusGiven = shell?.activeFocusItem ?? null;
        focusing = false;
    }

    // The footer's button of an action, which Kirigami makes and does not name
    function footerButton(action) {
        const find = item => {
            for (const child of item.children) {
                if (child instanceof T.AbstractButton && child.action === action)
                    return child;
                const found = find(child);
                if (found)
                    return found;
            }
            return null;
        };
        return footer ? find(footer) : null;
    }

    function focusAfterAnswer() {
        if (!focusMoved)
            focusPrimary();
    }

    // What the menu of a row shows, group by group: the row reads it for its More Controls button, the menu for the row it was opened for
    function menuGroups(row) {
        const has = name => row.commands.indexOf(name) >= 0;
        const mute = has("ToggleMute") || (has("Mute") && has("Unmute"));
        const audio = row.playing && has("SetAudioStreamIndex") && row.audioTracks.length > 1;
        const subtitles = row.playing && has("SetSubtitleStreamIndex") && row.subtitleTracks.length > 0;
        return {
            transport: row.canControl,
            mute: mute,
            volume: mute || has("VolumeUp") || has("VolumeDown"),
            audio: audio,
            subtitles: subtitles,
            tracks: audio || subtitles || has("ToggleFullscreen"),
            watch: row.watchable,
            message: has("DisplayMessage"),
            open: row.openable,
            other: row.watchable || has("DisplayMessage") || row.openable
        };
    }

    // The details page of what a session plays opens once the dialog has gone: a page opened under the fading dialog would lose the keyboard to it. A window that is not Main has no page to open
    property var afterClose: null
    function openItem(itemId) {
        const window = shell;
        afterClose = () => window?.openItem?.(itemId);
        close();
    }

    // The line that names who watches along on a session, empty when nobody does
    function alsoWatchingText(users) {
        const names = users.map(user => user.name);
        return names.length > 0 ? KI18n.i18nc("@info %1 is a list of user names", "Also watching: %1", names.join(", ")) : "";
    }

    // Who watches along on a session (a row's or this device's own), checked when they do: a submenu of a row's menu and the menu of Also Watching on This Device in the footer. The choices are read again whenever the users or the session's list change
    component WatchMenu: QQC2.Menu {
        id: watchMenu

        property string sessionId: ""
        property var additionalUsers: []
        // The submenu entry of a row's menu shows only when this is true
        property bool shown: true
        readonly property var choices: {
            dialog.remote.serverUsers; // the binding follows the users and the session's list
            watchMenu.additionalUsers;
            return sessionId.length > 0 ? dialog.remote.watchChoices(sessionId) : [];
        }

        title: KI18n.i18nc("@title:menu users who watch along on a session and get its watched marks", "Also Watching")
        icon.name: "system-users"

        QQC2.MenuItem {
            objectName: "remoteWatchUsersFailed"
            text: KI18n.i18n("Could not load the users of the server")
            enabled: false
            visible: dialog.remote.usersFailed && watchMenu.choices.length === 0
            height: visible ? implicitHeight : 0
        }
        Instantiator {
            model: watchMenu.choices
            delegate: PlainMenuItem {
                required property var modelData
                objectName: "remoteWatchUser"
                plainText: modelData.name
                checkable: true
                checked: modelData.checked
                onTriggered: {
                    dialog.remote.setSessionUser(watchMenu.sessionId, modelData.id, !modelData.checked);
                    // The click toggled the check: the server's answer decides it
                    checked = Qt.binding(() => modelData.checked);
                }
            }
            onObjectAdded: (index, object) => watchMenu.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => watchMenu.removeItem(object)
        }
    }

    // The player's time format (PlayerController::timeText, keep the two in step): hours only when the runtime has one
    function timeText(ticks, runtimeTicks) {
        const seconds = Math.floor(Math.max(0, ticks) / 10000000);
        const two = value => String(value).padStart(2, "0");
        const withHours = runtimeTicks >= 36000000000;
        const text = two(withHours ? Math.floor(seconds / 60) % 60 : Math.floor(seconds / 60)) + ":" + two(seconds % 60);
        return withHours ? two(Math.floor(seconds / 3600)) + ":" + text : text;
    }

    // The last showing's answer goes before the opening transition can show it: the dialog opens on the spinner, and the new answer takes its place once
    onAboutToShow: {
        answer = RemoteSessionsModel.Idle;
        retrying = false;
        remote.open();
    }
    onOpened: {
        focusMoved = false;
        focusPending = remote.status !== RemoteSessionsModel.Ready;
        focusPrimary();
    }
    onClosed: {
        focusPending = false;
        remote.close();
        const next = afterClose;
        afterClose = null;
        if (next)
            Qt.callLater(next);
    }

    Connections {
        target: dialog.shell
        function onActiveFocusItemChanged() {
            // A window that loses or regains the focus (alt-tab) is no choice of the user
            const item = dialog.shell?.activeFocusItem;
            if (dialog.opened && !dialog.focusing && body.host?.active && item && item !== dialog.focusGiven)
                dialog.focusMoved = true;
        }
        // The first key after an opening with the pointer shows where the keyboard is: the frame of a button follows the reason it took the focus for, so it takes it again as from the keyboard
        function onKeyboardDrivenChanged() {
            const item = dialog.focusGiven;
            if (!dialog.opened || !dialog.shell?.keyboardDriven || !item?.activeFocus || (item as T.Control)?.visualFocus !== false)
                return;
            dialog.focusing = true;
            item.focus = false;
            item.forceActiveFocus(Qt.TabFocusReason);
            dialog.focusing = false;
        }
    }

    // A session that ended must not leave the dialog over the server the user left
    Connections {
        target: dialog.connection
        function onStateChanged() {
            if (dialog.connection.state !== ConnectionController.Authenticated)
                dialog.close();
        }
    }

    Connections {
        target: dialog.remote
        function onStatusChanged() {
            const status = dialog.remote.status;
            if (status === RemoteSessionsModel.Ready || status === RemoteSessionsModel.Failed) {
                dialog.answer = status;
                dialog.retrying = false;
            }
            if (dialog.focusPending && status !== RemoteSessionsModel.Loading) {
                dialog.focusPending = false;
                Qt.callLater(dialog.focusAfterAnswer);
            }
        }
    }

    // The panel of the Playback Info button of a row: how the session plays and, for a transcode, into what and why, in the words and sections of the player's own panel. It follows the row it was opened for and closes when that row goes, or the dialog
    QQC2.Popup {
        id: infoPopup
        objectName: "remoteInfoPopup"

        // The delegate of the repeater, which has no type to name
        property var row: null
        readonly property var info: row?.playbackInfo ?? ({})
        // The sections, each with its rows (label, text); a row or a section with nothing to show is left out
        readonly property var sections: {
            const result = [];
            const addSection = (title, rows) => {
                const shown = rows.filter(entry => entry.text.length > 0);
                if (shown.length > 0)
                    result.push({ title: title, rows: shown });
            };
            const method = PlaybackText.methodText(info.method ?? "");
            const client = row?.clientName ?? "";
            addSection(KI18n.i18nc("@title:group", "Playback Info"), [
                { label: KI18n.i18nc("@label", "Player"), text: client.length > 0 && method.length > 0 ? PlaybackText.withDetail(client, method) : client + method }
            ]);
            if (info.method === "Transcode") {
                const reasons = Array.from(info.reasons ?? []).map(name => PlaybackText.reasonText(String(name))).filter(sentence => sentence.length > 0);
                addSection(KI18n.i18nc("@title:group", "Transcoding Info"), [
                    { label: KI18n.i18nc("@label", "Target codecs"), text: [info.videoCodec ?? "", info.audioCodec ?? ""].filter(codec => codec.length > 0).join(", ") },
                    { label: KI18n.i18nc("@label", "Bitrate"), text: Number(info.bitrate ?? 0) > 0 ? PlaybackText.megabits(Number(info.bitrate)) : "" },
                    { label: KI18n.i18nc("@label", "Reasons"), text: reasons.join("\n") }
                ]);
            }
            // The titles of the streams, which name more than their codecs
            addSection(KI18n.i18nc("@title:group", "Original Media Info"), [
                { label: KI18n.i18nc("@label video stream", "Video"), text: info.video ?? "" },
                { label: KI18n.i18nc("@label audio stream", "Audio"), text: info.audio ?? "" }
            ]);
            return result;
        }

        // A second click on the button that opened the panel closes it
        function toggleFor(target, button) {
            if (opened && row === target) {
                close();
                return;
            }
            row = target;
            infoPlacement.openFor(button);
        }

        readonly property bool playing: row?.playing ?? false
        onRowChanged: if (!row) close()
        onPlayingChanged: if (!playing) close()
        // With the focus, Escape closes the panel and not the dialog under it
        focus: true
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent
        padding: Kirigami.Units.largeSpacing
        width: Math.min(Kirigami.Units.gridUnit * 22, dialog.width - Kirigami.Units.largeSpacing * 2)

        // A Flickable, which PopupPlacement makes interactive when the room left cuts the panel
        contentItem: Flickable {
            id: infoFlick
            implicitWidth: infoColumn.implicitWidth
            implicitHeight: infoColumn.implicitHeight
            contentHeight: infoColumn.implicitHeight
            interactive: false
            clip: true
            boundsBehavior: Flickable.StopAtBounds

            ColumnLayout {
                id: infoColumn
                width: infoFlick.width
                spacing: Kirigami.Units.largeSpacing
                Accessible.role: Accessible.Grouping
                Accessible.name: KI18n.i18nc("@title:group %1 device", "Playback Info for %1", infoPopup.row?.shownName ?? "")

                Repeater {
                    model: infoPopup.sections
                    delegate: ColumnLayout {
                        id: infoSection
                        required property var modelData
                        Layout.fillWidth: true
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Heading {
                            Layout.fillWidth: true
                            level: 5
                            text: infoSection.modelData.title
                        }
                        Repeater {
                            model: infoSection.modelData.rows
                            delegate: RowLayout {
                                id: infoRow
                                required property var modelData
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.largeSpacing

                                QQC2.Label {
                                    Layout.preferredWidth: Kirigami.Units.gridUnit * 7
                                    Layout.alignment: Qt.AlignTop
                                    opacity: 0.7
                                    wrapMode: Text.Wrap
                                    text: infoRow.modelData.label
                                }
                                // Server text, the titles of the streams included
                                QQC2.Label {
                                    objectName: "remoteInfoValue"
                                    Layout.fillWidth: true
                                    wrapMode: Text.Wrap
                                    textFormat: Text.PlainText
                                    text: infoRow.modelData.text
                                }
                            }
                        }
                    }
                }
            }
        }
        PopupPlacement { id: infoPlacement; popup: infoPopup }
    }

    // The menu of the More Controls button of a row; it follows the row it was opened for and closes when that row goes, or the dialog
    QQC2.Menu {
        id: sessionMenu
        objectName: "remoteSessionMenu"

        // The delegate of the repeater, which has no type to name
        property var row: null
        readonly property var groups: row?.menuGroups ?? ({})

        function has(name) {
            return row ? row.commands.indexOf(name) >= 0 : false;
        }
        // The button of the row the menu shows for closes it again
        function openFor(target, button) {
            if (showing && row === target) {
                close();
                return;
            }
            row = target;
            placement.openFor(button);
        }
        // A press on the button it hangs from leaves the menu to the button's click, which closes it: closed by the press, the click would open it again
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent
        // From the opening to the start of the closing
        property bool showing: false
        onAboutToShow: showing = true
        onAboutToHide: showing = false
        function control(command) {
            if (row)
                dialog.remote.control(row.sessionId, command);
        }
        function send(name, value) {
            if (row)
                dialog.remote.command(row.sessionId, name, value ?? 0);
        }

        onRowChanged: if (!row) close()

        // The entry of a submenu is the menu's own: it hides like the others, through the submenu's `shown`
        Component.onCompleted: {
            for (let i = 0; i < count; ++i) {
                const entry = itemAt(i);
                const submenu = entry?.subMenu ?? null;
                if (submenu && submenu.shown !== undefined) {
                    entry.objectName = submenu.objectName + "Entry";
                    entry.visible = Qt.binding(() => submenu.shown);
                    entry.height = Qt.binding(() => entry.visible ? entry.implicitHeight : 0);
                }
            }
        }

        PopupPlacement { id: placement; popup: sessionMenu }

        QQC2.MenuItem {
            objectName: "remotePreviousItem"
            text: KI18n.i18n("Previous")
            icon.name: "media-skip-backward"
            visible: !!sessionMenu.groups.transport
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.control("PreviousTrack")
        }
        QQC2.MenuItem {
            objectName: "remoteNextItem"
            text: KI18n.i18n("Next")
            icon.name: "media-skip-forward"
            visible: !!sessionMenu.groups.transport
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.control("NextTrack")
        }
        QQC2.MenuItem {
            objectName: "remoteRewindItem"
            text: KI18n.i18n("Rewind")
            icon.name: "media-seek-backward"
            visible: !!sessionMenu.groups.transport
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.control("Rewind")
        }
        QQC2.MenuItem {
            objectName: "remoteFastForwardItem"
            text: KI18n.i18n("Fast Forward")
            icon.name: "media-seek-forward"
            visible: !!sessionMenu.groups.transport
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.control("FastForward")
        }
        // Each separator stands before its group, when the group shows and one above it does
        QQC2.MenuSeparator {
            visible: !!sessionMenu.groups.volume && !!sessionMenu.groups.transport
            height: visible ? implicitHeight : 0
        }
        QQC2.MenuItem {
            objectName: "remoteMuteItem"
            text: KI18n.i18n("Mute")
            icon.name: "audio-volume-muted"
            checkable: true
            checked: sessionMenu.row?.muted ?? false
            visible: !!sessionMenu.groups.mute
            height: visible ? implicitHeight : 0
            onTriggered: {
                const muting = !(sessionMenu.row?.muted ?? false);
                sessionMenu.send(sessionMenu.has("Mute") && sessionMenu.has("Unmute") ? (muting ? "Mute" : "Unmute") : "ToggleMute");
                // The click toggled the check: the session's answer decides it
                checked = Qt.binding(() => sessionMenu.row?.muted ?? false);
            }
        }
        QQC2.MenuItem {
            objectName: "remoteVolumeUpItem"
            text: KI18n.i18n("Volume Up")
            icon.name: "audio-volume-high"
            visible: sessionMenu.has("VolumeUp")
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.send("VolumeUp")
        }
        QQC2.MenuItem {
            objectName: "remoteVolumeDownItem"
            text: KI18n.i18n("Volume Down")
            icon.name: "audio-volume-low"
            visible: sessionMenu.has("VolumeDown")
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.send("VolumeDown")
        }
        QQC2.MenuSeparator {
            visible: !!sessionMenu.groups.tracks && (!!sessionMenu.groups.transport || !!sessionMenu.groups.volume)
            height: visible ? implicitHeight : 0
        }
        QQC2.Menu {
            id: audioMenu
            objectName: "remoteAudioMenu"
            readonly property bool shown: !!sessionMenu.groups.audio
            title: KI18n.i18nc("@action:button audio tracks", "Audio")
            icon.name: "audio-headphones"
            Instantiator {
                model: audioMenu.shown ? sessionMenu.row?.audioTracks ?? [] : []
                delegate: PlainMenuItem {
                    required property var modelData
                    objectName: "remoteAudioTrack"
                    plainText: modelData.label.length > 0 ? modelData.label : KI18n.i18n("Track %1", modelData.index)
                    checkable: true
                    autoExclusive: true
                    checked: modelData.index === sessionMenu.row?.audioIndex
                    onTriggered: sessionMenu.send("SetAudioStreamIndex", modelData.index)
                }
                onObjectAdded: (index, object) => audioMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => audioMenu.removeItem(object)
            }
        }
        QQC2.Menu {
            id: subtitlesMenu
            objectName: "remoteSubtitlesMenu"
            readonly property bool shown: !!sessionMenu.groups.subtitles
            title: KI18n.i18nc("@action:button subtitle tracks", "Subtitles")
            icon.name: "media-view-subtitles-symbolic"
            QQC2.MenuItem {
                objectName: "remoteSubtitlesOff"
                text: KI18n.i18nc("@item:inmenu no subtitles", "Off")
                checkable: true
                autoExclusive: true
                checked: (sessionMenu.row?.subtitleIndex ?? -1) < 0
                onTriggered: sessionMenu.send("SetSubtitleStreamIndex", -1)
            }
            Instantiator {
                model: subtitlesMenu.shown ? sessionMenu.row?.subtitleTracks ?? [] : []
                delegate: PlainMenuItem {
                    required property var modelData
                    objectName: "remoteSubtitleTrack"
                    plainText: modelData.label.length > 0 ? modelData.label : KI18n.i18n("Track %1", modelData.index)
                    checkable: true
                    autoExclusive: true
                    checked: modelData.index === sessionMenu.row?.subtitleIndex
                    onTriggered: sessionMenu.send("SetSubtitleStreamIndex", modelData.index)
                }
                onObjectAdded: (index, object) => subtitlesMenu.insertItem(index + 1, object)
                onObjectRemoved: (index, object) => subtitlesMenu.removeItem(object)
            }
        }
        QQC2.MenuItem {
            objectName: "remoteFullScreenItem"
            text: KI18n.i18n("Toggle Full Screen")
            icon.name: "view-fullscreen"
            visible: sessionMenu.has("ToggleFullscreen")
            height: visible ? implicitHeight : 0
            onTriggered: sessionMenu.send("ToggleFullscreen")
        }
        QQC2.MenuSeparator {
            visible: !!sessionMenu.groups.other && (!!sessionMenu.groups.transport || !!sessionMenu.groups.volume || !!sessionMenu.groups.tracks)
            height: visible ? implicitHeight : 0
        }
        WatchMenu {
            objectName: "remoteAlsoWatchingMenu"
            sessionId: sessionMenu.row?.sessionId ?? ""
            additionalUsers: sessionMenu.row?.additionalUsers ?? []
            shown: !!sessionMenu.groups.watch
        }
        QQC2.MenuItem {
            objectName: "remoteSendMessageItem"
            text: KI18n.i18n("Send Message…")
            icon.name: "mail-message-new"
            visible: !!sessionMenu.groups.message
            height: visible ? implicitHeight : 0
            onTriggered: {
                if (sessionMenu.row && dialog.remote.prepareMessage(sessionMenu.row.sessionId))
                    dialog.messageRequested();
            }
        }
        QQC2.MenuItem {
            objectName: "remoteGoToItem"
            text: KI18n.i18n("Go to Item")
            icon.name: "go-next"
            visible: !!sessionMenu.groups.open
            height: visible ? implicitHeight : 0
            onTriggered: {
                if (sessionMenu.row)
                    dialog.openItem(sessionMenu.row.itemId);
            }
        }
    }

    // The menu of Also Watching on This Device, in the footer
    WatchMenu {
        id: ownWatchMenu
        objectName: "remoteOwnWatchMenu"
        sessionId: dialog.remote.ownSessionId
        additionalUsers: dialog.remote.ownAdditionalUsers
        // As the menu of a row: the footer's button closes it again
        closePolicy: QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnPressOutsideParent
        property bool showing: false
        onAboutToShow: showing = true
        onAboutToHide: showing = false

        PopupPlacement { id: ownWatchPlacement; popup: ownWatchMenu }
    }

    QQC2.Control {
        id: body

        readonly property var host: Window.window
        padding: Kirigami.Units.largeSpacing
        // A floor that fits the empty placeholder and the error box, so the dialog opens at the size it keeps when the first answer arrives; only more rows than fit make it taller
        implicitHeight: Math.max(implicitContentHeight + topPadding + bottomPadding, Kirigami.Units.gridUnit * 16)

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing

            QQC2.BusyIndicator {
                FadeInOnShow {}
                objectName: "remoteSessionsBusy"
                Layout.alignment: Qt.AlignHCenter
                running: !dialog.hasAnswered || dialog.retrying
                visible: running
            }

            Kirigami.PlaceholderMessage {
                FadeInOnShow {}
                objectName: "remoteSessionsEmpty"
                Layout.fillWidth: true
                visible: dialog.showsEmpty
                icon.name: "input-tvremote"
                text: KI18n.i18n("No connected devices found")
            }

            // One box at a time, the first that applies: the list that failed to load, then the command that failed
            MessageBox {
                objectName: "remoteSessionsFailed"
                Layout.fillWidth: true
                visible: dialog.answer === RemoteSessionsModel.Failed && !dialog.retrying
                type: Kirigami.MessageType.Error
                text: KI18n.i18n("Could not load connected devices")
                actions: [
                    Kirigami.Action {
                        text: KI18n.i18n("Retry")
                        icon.name: "view-refresh"
                        onTriggered: {
                            dialog.retrying = true;
                            dialog.remote.reload();
                        }
                    }
                ]
            }

            MessageBox {
                objectName: "remoteCommandFailed"
                Layout.fillWidth: true
                visible: dialog.remote.commandFailed && dialog.answer !== RemoteSessionsModel.Failed
                type: Kirigami.MessageType.Error
                text: dialog.remote.failedUserChangeStatus === 403 ? KI18n.i18n("The server did not allow this change")
                    : dialog.remote.failedUserChangeStatus >= 0 ? KI18n.i18n("Could not change who is watching: refresh the devices and try again")
                    : KI18n.i18n("The remote command failed. Refresh the devices and try again")
            }

            QQC2.Label {
                Layout.fillWidth: true
                visible: dialog.remote.truncated
                wrapMode: Text.Wrap
                text: KI18n.i18n("Only the first 100 connected devices are shown")
            }

            Repeater {
                id: rows
                model: dialog.remote
                delegate: QQC2.Frame {
                    id: deviceFrame
                    objectName: "remoteSessionRow"
                    Layout.fillWidth: true
                    required property string sessionId
                    required property string deviceName
                    required property string clientName
                    required property string userName
                    required property string nowPlaying
                    required property bool playing
                    required property bool paused
                    required property bool canControl
                    required property string deviceKind
                    required property var commands
                    required property real positionTicks
                    required property real runtimeTicks
                    required property bool canSeek
                    required property bool muted
                    required property int audioIndex
                    required property int subtitleIndex
                    required property var audioTracks
                    required property var subtitleTracks
                    required property var additionalUsers
                    required property bool watchable
                    required property string itemId
                    required property string itemType
                    required property string seriesName
                    required property int seasonNumber
                    required property int episodeNumber
                    required property int year
                    required property url imageUrl
                    required property bool openable
                    required property var playbackInfo

                    // The name for the screen reader of the buttons: a tooltip never carries it
                    readonly property string shownName: deviceName.length > 0 ? deviceName : KI18n.i18n("Unknown device")
                    readonly property Item primary: pauseButton
                    readonly property string stateText: paused ? KI18n.i18nc("@info a session that is paused, %1 title", "Paused: %1", nowPlaying) : playing ? KI18n.i18n("Playing: %1", nowPlaying) : KI18n.i18n("Nothing playing")
                    readonly property var menuGroups: dialog.menuGroups(deviceFrame)
                    // Under the title: an episode's series and the year, an episode's or a movie's, then an episode's numbers in a badge
                    readonly property bool episode: playing && itemType === "Episode"
                    readonly property string detailLine: playing ? [episode ? seriesName : "", year > 0 ? String(year) : ""].filter(part => part.length > 0).join(" · ") : ""
                    readonly property string episodeLabel: episode && episodeNumber >= 0 ? EpisodeLabel.label(seasonNumber, episodeNumber) : ""
                    readonly property string spokenEpisodeLabel: episode && episodeNumber >= 0 ? EpisodeLabel.spoken(seasonNumber, episodeNumber) : ""

                    // The position of the last answer that moved it, and when it came: between polls it runs on while the session plays, up to the runtime
                    property real positionBase: 0
                    property double positionAt: 0
                    property double clock: 0
                    readonly property real shownTicks: Math.min(runtimeTicks, positionBase + (playing && !paused ? Math.max(0, clock - positionAt) * 10000 : 0))

                    function restartPosition(ticks) {
                        positionBase = ticks;
                        positionAt = Date.now();
                        clock = positionAt;
                    }
                    function seekTo(ticks) {
                        const target = Math.round(ticks);
                        if (dialog.remote.seek(deviceFrame.sessionId, target))
                            restartPosition(target);
                    }
                    function openMenu() {
                        if (moreButton.visible)
                            sessionMenu.openFor(deviceFrame, moreButton);
                    }

                    Component.onCompleted: restartPosition(positionTicks)
                    // A session that goes takes its open menu with it
                    Component.onDestruction: {
                        if (sessionMenu.row === deviceFrame)
                            sessionMenu.row = null;
                        if (infoPopup.row === deviceFrame)
                            infoPopup.row = null;
                    }
                    onPositionTicksChanged: restartPosition(positionTicks)
                    onPausedChanged: restartPosition(positionTicks)
                    Keys.onMenuPressed: openMenu()
                    Keys.onPressed: event => {
                        if (event.modifiers === Qt.ShiftModifier && event.key === Qt.Key_F10 && moreButton.visible) {
                            openMenu();
                            event.accepted = true;
                        }
                    }

                    Timer {
                        interval: 1000
                        repeat: true
                        running: dialog.opened && deviceFrame.playing && !deviceFrame.paused && deviceFrame.runtimeTicks > 0
                        onTriggered: deviceFrame.clock = Date.now()
                    }

                    contentItem: RowLayout {
                        spacing: Kirigami.Units.largeSpacing

                        // The cover of what plays opens its details page, as Go to Item in the menu does; a narrow card leaves its room to the text
                        QQC2.AbstractButton {
                            id: coverButton
                            objectName: "remoteCover"
                            // As tall as the lines beside it, in the 2:3 frame of a poster
                            Layout.fillHeight: true
                            Layout.preferredWidth: Math.round(height * 2 / 3)
                            visible: deviceFrame.playing && deviceFrame.width > Kirigami.Units.gridUnit * 24
                            enabled: deviceFrame.openable
                            padding: 0
                            text: KI18n.i18nc("@action:button %1 title of what plays", "Go to %1", deviceFrame.nowPlaying)
                            Accessible.name: text
                            onClicked: dialog.openItem(deviceFrame.itemId)

                            // The title is the server's text: the style's tooltip would let Qt guess its format
                            PlainToolTip {
                                visible: coverButton.hovered || coverButton.visualFocus
                                text: coverButton.text
                            }

                            background: Rectangle {
                                color: Kirigami.Theme.alternateBackgroundColor
                                radius: Kirigami.Units.cornerRadius
                            }
                            contentItem: Item {
                                Kirigami.Icon {
                                    anchors.centerIn: parent
                                    width: Kirigami.Units.iconSizes.medium
                                    height: width
                                    source: "video-x-generic"
                                    visible: cover.opacity < 1
                                }
                                Kirigami.ShadowedImage {
                                    id: cover
                                    objectName: "remoteCoverImage"
                                    anchors.fill: parent
                                    radius: Kirigami.Units.cornerRadius
                                    // The image fades in once loaded, over the fallback icon
                                    opacity: status === Image.Ready ? 1 : 0
                                    Behavior on opacity {
                                        NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                                    }
                                    asynchronous: true
                                    Accessible.ignored: true
                                    fillMode: Image.PreserveAspectCrop
                                    // A constant size, so that the layout settling the height does not decode the image again
                                    sourceSize.width: Kirigami.Units.gridUnit * 5 * Screen.devicePixelRatio
                                    // Only URLs built by JellyfinClient::imageUrl belong here, never a raw server string
                                    source: deviceFrame.imageUrl
                                }
                                // The pointer over the cover, as the other buttons show it
                                Rectangle {
                                    anchors.fill: parent
                                    visible: coverButton.hovered && coverButton.enabled
                                    color: Qt.alpha(Kirigami.Theme.highlightColor, 0.2)
                                    radius: Kirigami.Units.cornerRadius
                                }
                                // The keyboard focus, drawn over the picture
                                Rectangle {
                                    anchors.fill: parent
                                    visible: coverButton.visualFocus
                                    color: "transparent"
                                    radius: Kirigami.Units.cornerRadius
                                    border.width: 2
                                    border.color: Kirigami.Theme.focusColor
                                }
                            }
                        }

                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing

                            // The device in a badge, as the facts of a details page: its kind and name, then its client and user, and the menu of the session
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.smallSpacing

                                FactBadge {
                                    objectName: "remoteDeviceBadge"
                                    Layout.fillWidth: true
                                    // Rounded up: a width that cuts the last fraction of a pixel elides the text
                                    Layout.maximumWidth: Math.ceil(implicitWidth)
                                    Layout.minimumWidth: Math.min(Math.ceil(implicitWidth), Kirigami.Units.gridUnit * 6)
                                    strong: true
                                    caption: deviceFrame.shownName
                                    // The kind of device, guessed from its client and name; symbolic at this size, and a theme without the symbolic name falls back to the plain one
                                    iconName: {
                                        switch (deviceFrame.deviceKind) {
                                        case "tv":
                                            return "video-television-symbolic";
                                        case "tablet":
                                            return "tablet-symbolic";
                                        case "phone":
                                            return "smartphone-symbolic";
                                        case "browser":
                                            return "internet-web-browser-symbolic";
                                        case "computer":
                                            return "computer-symbolic";
                                        }
                                        return "network-server-symbolic";
                                    }
                                }
                                QQC2.Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    textFormat: Text.PlainText
                                    opacity: 0.7
                                    font: Kirigami.Theme.smallFont
                                    text: [deviceFrame.clientName, deviceFrame.userName].filter(value => value.length > 0).join(" · ")
                                }
                                QQC2.ToolButton {
                                    id: moreButton
                                    objectName: "remoteMoreButton"
                                    visible: deviceFrame.menuGroups.transport || deviceFrame.menuGroups.volume || deviceFrame.menuGroups.tracks || deviceFrame.menuGroups.other
                                    text: KI18n.i18nc("@action:button", "More Controls")
                                    icon.name: "overflow-menu"
                                    display: QQC2.AbstractButton.IconOnly
                                    // Down while its menu shows, as Kirigami's menu buttons
                                    down: pressed || (sessionMenu.showing && sessionMenu.row === deviceFrame)
                                    Accessible.name: KI18n.i18nc("@action:button %1 device", "More Controls for %1", deviceFrame.shownName)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: (hovered || visualFocus) && !sessionMenu.showing
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                    onClicked: deviceFrame.openMenu()
                                }
                            }
                            QQC2.Label {
                                id: alsoWatchingLabel
                                objectName: "remoteAlsoWatching"
                                Layout.fillWidth: true
                                visible: text.length > 0
                                elide: Text.ElideRight
                                textFormat: Text.PlainText
                                opacity: 0.7
                                font: Kirigami.Theme.smallFont
                                text: dialog.alsoWatchingText(deviceFrame.additionalUsers)
                            }

                            // What plays: the title, under it the series and the year with an episode's numbers, and the buttons that control it; with nothing playing, that alone
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.largeSpacing

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 0

                                    Kirigami.Heading {
                                        objectName: "remoteNowPlaying"
                                        Layout.fillWidth: true
                                        level: deviceFrame.playing ? 2 : 4
                                        elide: Text.ElideRight
                                        maximumLineCount: 1
                                        textFormat: Text.PlainText
                                        opacity: deviceFrame.playing ? 1 : 0.7
                                        text: deviceFrame.playing ? deviceFrame.nowPlaying : KI18n.i18n("Nothing playing")
                                        Accessible.name: deviceFrame.stateText
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        visible: deviceFrame.detailLine.length > 0 || deviceFrame.episodeLabel.length > 0
                                        spacing: Kirigami.Units.smallSpacing

                                        QQC2.Label {
                                            objectName: "remoteNowPlayingDetail"
                                            Layout.fillWidth: true
                                            Layout.maximumWidth: Math.ceil(implicitWidth)
                                            Layout.minimumWidth: 0
                                            visible: text.length > 0
                                            // A long series name gives way in the middle, so the year stays
                                            elide: Text.ElideMiddle
                                            maximumLineCount: 1
                                            textFormat: Text.PlainText
                                            opacity: 0.7
                                            text: deviceFrame.detailLine
                                        }
                                        FactBadge {
                                            objectName: "remoteEpisodeBadge"
                                            // Whole however narrow the card: the series beside it gives way instead
                                            Layout.minimumWidth: Math.ceil(implicitWidth)
                                            visible: caption.length > 0
                                            caption: deviceFrame.episodeLabel
                                            accessibleName: deviceFrame.spokenEpisodeLabel
                                        }
                                    }
                                }

                                // The controls of the playback, framed buttons grouped apart from the flat Playback Info; they stay enabled while a poll or a command runs: a disabled button would drop the keyboard focus, and the model refuses a command it cannot take
                                RowLayout {
                                    spacing: Kirigami.Units.smallSpacing
                                    visible: deviceFrame.canControl

                                    // Previous for an episode only: a movie has no item before it, and the menu keeps the command for any session
                                    QQC2.Button {
                                        objectName: "remotePreviousButton"
                                        visible: deviceFrame.episode
                                        text: KI18n.i18nc("@action:button", "Previous Episode")
                                        icon.name: "media-skip-backward"
                                        display: QQC2.AbstractButton.IconOnly
                                        Accessible.name: KI18n.i18nc("@action:button %1 device", "Previous Episode on %1", deviceFrame.shownName)
                                        QQC2.ToolTip.text: text
                                        QQC2.ToolTip.visible: hovered || visualFocus
                                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                        onClicked: dialog.remote.control(deviceFrame.sessionId, "PreviousTrack")
                                    }
                                    QQC2.Button {
                                        id: pauseButton
                                        objectName: "remotePauseButton"
                                        text: deviceFrame.paused ? KI18n.i18nc("@action:button", "Resume") : KI18n.i18nc("@action:button", "Pause")
                                        icon.name: deviceFrame.paused ? "media-playback-start" : "media-playback-pause"
                                        display: QQC2.AbstractButton.IconOnly
                                        Accessible.name: deviceFrame.paused
                                            ? KI18n.i18nc("@action:button %1 device", "Resume %1", deviceFrame.shownName)
                                            : KI18n.i18nc("@action:button %1 device", "Pause %1", deviceFrame.shownName)
                                        QQC2.ToolTip.text: text
                                        QQC2.ToolTip.visible: hovered || visualFocus
                                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                        onClicked: dialog.remote.control(deviceFrame.sessionId, deviceFrame.paused ? "Unpause" : "Pause")
                                    }
                                    QQC2.Button {
                                        objectName: "remoteStopButton"
                                        text: KI18n.i18nc("@action:button", "Stop")
                                        icon.name: "media-playback-stop"
                                        display: QQC2.AbstractButton.IconOnly
                                        Accessible.name: KI18n.i18nc("@action:button %1 device", "Stop %1", deviceFrame.shownName)
                                        QQC2.ToolTip.text: text
                                        QQC2.ToolTip.visible: hovered || visualFocus
                                        QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                        onClicked: dialog.remote.control(deviceFrame.sessionId, "Stop")
                                    }
                                }
                                QQC2.ToolButton {
                                    id: infoButton
                                    objectName: "remoteInfoButton"
                                    visible: deviceFrame.playing
                                    text: KI18n.i18nc("@action:button", "Playback Info")
                                    icon.name: "documentinfo"
                                    display: QQC2.AbstractButton.IconOnly
                                    Accessible.name: KI18n.i18nc("@action:button %1 device", "Playback Info for %1", deviceFrame.shownName)
                                    QQC2.ToolTip.text: text
                                    QQC2.ToolTip.visible: hovered || visualFocus
                                    QQC2.ToolTip.delay: Kirigami.Units.toolTipDelay
                                    onClicked: infoPopup.toggleFor(deviceFrame, infoButton)
                                }
                            }
                            // Where it plays: a drag seeks on release, a key step once the keys rest for half a second
                            RowLayout {
                                objectName: "remotePositionLine"
                                Layout.fillWidth: true
                                visible: deviceFrame.playing && deviceFrame.runtimeTicks > 0
                                spacing: Kirigami.Units.smallSpacing

                                // A paused session that offers no Resume button still shows it is paused
                                Kirigami.Icon {
                                    objectName: "remotePausedIcon"
                                    Layout.preferredWidth: Kirigami.Units.iconSizes.small
                                    Layout.preferredHeight: Kirigami.Units.iconSizes.small
                                    visible: deviceFrame.paused && !deviceFrame.canControl
                                    source: "media-playback-paused"
                                    Accessible.ignored: true
                                }
                                // Tabular digits, every one as wide as 0, so the bar beside it does not move while the numbers change; timeText pads every field, so the number of characters never changes either
                                QQC2.Label {
                                    objectName: "remoteElapsed"
                                    textFormat: Text.PlainText
                                    opacity: 0.7
                                    font.family: Kirigami.Theme.smallFont.family
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    font.features: { "tnum": 1 }
                                    text: dialog.timeText(deviceFrame.shownTicks, deviceFrame.runtimeTicks)
                                }
                                QQC2.Slider {
                                    id: seekSlider
                                    objectName: "remoteSeekSlider"
                                    Layout.fillWidth: true
                                    from: 0
                                    to: deviceFrame.runtimeTicks
                                    // Ten seconds a key step
                                    stepSize: 100000000
                                    // A tick every ten seconds would read as chapter marks
                                    Kirigami.StyleHints.tickMarkStepSize: -1
                                    enabled: deviceFrame.canControl && deviceFrame.canSeek
                                    Accessible.name: KI18n.i18nc("@label:slider %1 device", "Position on %1", deviceFrame.shownName)

                                    // Where the user moved it: the binding below may set the value back before the release is handled
                                    property real target: 0
                                    property bool dragged: false
                                    // The slider is pressed while an arrow key is held as well: that step waits for the keys to rest, it is no drag
                                    property bool keyStep: false

                                    Keys.onPressed: event => {
                                        if (event.key === Qt.Key_Left || event.key === Qt.Key_Right)
                                            keyStep = true;
                                        event.accepted = false;
                                    }
                                    onMoved: {
                                        target = value;
                                        if (pressed && !keyStep)
                                            dragged = true;
                                        else
                                            stepPause.restart();
                                    }
                                    onPressedChanged: {
                                        if (pressed)
                                            return;
                                        keyStep = false;
                                        if (!dragged)
                                            return;
                                        dragged = false;
                                        deviceFrame.seekTo(target);
                                    }

                                    Timer {
                                        id: stepPause
                                        interval: 500
                                        onTriggered: deviceFrame.seekTo(seekSlider.target)
                                    }
                                    Binding on value {
                                        when: !seekSlider.pressed && !stepPause.running
                                        value: deviceFrame.shownTicks
                                        restoreMode: Binding.RestoreNone
                                    }
                                }
                                QQC2.Label {
                                    objectName: "remoteRuntime"
                                    textFormat: Text.PlainText
                                    opacity: 0.7
                                    font.family: Kirigami.Theme.smallFont.family
                                    font.pointSize: Kirigami.Theme.smallFont.pointSize
                                    font.features: { "tnum": 1 }
                                    text: dialog.timeText(deviceFrame.runtimeTicks, deviceFrame.runtimeTicks)
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
