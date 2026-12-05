// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// Where a video plays: This Computer first, then the user's other Jellyfin apps when an item is to play, then the DLNA renderers and Google Cast devices a search finds while the dialog is open. One window of one size: the search, the devices and the empty state share the room under This Computer. A pick closes the dialog
Kirigami.Dialog {
    id: dialog
    objectName: "castDialog"

    required property var player
    property string itemId: ""
    property real startTicks: 0
    // The version of the item to play, empty for the server's choice
    property string sourceId: ""
    // The tracks chosen on the details page, which only a Jellyfin app takes: -1 and -2 leave them to it, a subtitle of -1 turns subtitles off
    property int audioStreamIndex: -1
    property int subtitleStreamIndex: -2
    // The SessionTargetsModel of the user's other Jellyfin apps, null to list none
    property var sessions: null
    readonly property int sessionCount: sessions ? sessions.count : 0
    // The row the keys are on while no device is current: This Computer (0) or a Jellyfin app (1 and up)
    property int headerRow: 0

    readonly property var cast: player ? player.cast : null
    readonly property var targets: cast ? cast.targets : null
    readonly property bool searching: cast ? cast.searching : false
    readonly property string searchError: cast ? cast.error : ""
    readonly property string currentTarget: player?.castTargetId ?? ""
    // An empty list means "no devices" only once a search has ended: until then it is still searching
    property bool searchedOnce: false

    // `udn` is "local" for This Computer; `name` is the device's name, empty for This Computer
    signal targetChosen(string udn, string name)
    // A Jellyfin app of `sessions`, with the name its row shows
    signal sessionChosen(string sessionId, string name)

    title: KI18n.i18nc("@title:window", "Cast")
    // One size in every state: the dialog sizes a list by its rows, and the search, the devices and the empty state must not move it
    preferredWidth: Kirigami.Units.gridUnit * 22
    preferredHeight: Kirigami.Units.gridUnit * 20
    // Many Jellyfin apps scroll in that size instead of growing the dialog to the window's height, where Kirigami 6.24 loops on its y (it centres the dialog on its height, which Qt cuts to the window while the dialog slides in)
    maximumHeight: preferredHeight
    standardButtons: Kirigami.Dialog.Cancel
    padding: 0
    customFooterActions: [
        Kirigami.Action {
            objectName: "castSearchAgain"
            text: KI18n.i18nc("@action:button", "Search Again")
            icon.name: "view-refresh"
            enabled: !!dialog.cast && !dialog.searching
            onTriggered: dialog.startSearch()
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    // While devices are listed the search goes on beside the buttons; an empty list shows it in its own room
    footerLeadingComponent: RowLayout {
        spacing: Kirigami.Units.smallSpacing
        visible: dialog.searching && list.count > 0
        Controls.BusyIndicator {
            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
            running: parent.visible
        }
        Controls.Label {
            objectName: "castStillSearching"
            text: KI18n.i18nc("@info:status", "Searching for devices…")
        }
    }

    function startSearch() {
        // Without a cast controller there is nothing to search: the empty state, never an endless search
        if (!cast) {
            searchedOnce = true;
            return;
        }
        searchedOnce = false;
        cast.search();
        // A search that could not start has ended already: its error shows
        if (!cast.searching)
            searchedOnce = true;
    }

    onSearchingChanged: {
        if (!searching)
            searchedOnce = true;
    }
    // Before the first frame: the dialog opens on the search, never on an empty list
    onAboutToShow: {
        startSearch();
        // The apps of an earlier opening may be gone: the list fills again from the server's answer
        if (sessions) {
            sessions.clear();
            sessions.reload();
        }
    }
    onOpened: {
        // The keys start on the device the video plays on, else on This Computer
        headerRow = 0;
        list.currentIndex = targets && currentTarget !== "" ? targets.indexOf(currentTarget) : -1;
        list.forceActiveFocus(Qt.PopupFocusReason);
    }
    onClosed: {
        if (cast)
            cast.stopSearch();
    }
    // A Jellyfin app that went away takes the keys back to the last one listed
    onSessionCountChanged: headerRow = Math.min(headerRow, sessionCount)

    function choose(udn, name) {
        close();
        targetChosen(udn, name);
    }

    function chooseSession(sessionId, name) {
        sessionChosen(sessionId, name);
        close();
    }

    // The kind of device a Jellyfin app runs on, as the Remote Sessions dialog shows it
    function sessionIcon(kind) {
        switch (kind) {
        case "tv":
            return "video-television";
        case "tablet":
            return "tablet";
        case "phone":
            return "smartphone";
        case "browser":
            return "internet-web-browser";
        case "computer":
            return "computer";
        }
        return "network-server";
    }

    ListView {
        id: list
        objectName: "castTargets"

        implicitWidth: Kirigami.Units.gridUnit * 22
        clip: true
        model: dialog.targets
        currentIndex: -1
        keyNavigationEnabled: true
        activeFocusOnTab: true
        Accessible.role: Accessible.List
        Accessible.name: dialog.title

        // Up from the first device reaches the rows of the header (This Computer and the Jellyfin apps), which the list marks with no current row and dialog.headerRow
        Keys.onUpPressed: event => {
            if (list.currentIndex > 0) {
                event.accepted = false;
                return;
            }
            if (list.currentIndex === 0) {
                list.currentIndex = -1;
                dialog.headerRow = dialog.sessionCount;
            } else {
                dialog.headerRow = Math.max(0, dialog.headerRow - 1);
            }
            list.showHeaderRow();
        }
        Keys.onDownPressed: event => {
            if (list.currentIndex >= 0) {
                event.accepted = false;
            } else if (dialog.headerRow < dialog.sessionCount) {
                dialog.headerRow += 1;
                list.showHeaderRow();
            } else if (list.count > 0) {
                list.currentIndex = 0;
            }
        }
        // The list scrolls only to its current device: a row of the header the keys reach is brought into view here
        function showHeaderRow() {
            const row = list.headerItem ? list.headerItem.rowAt(dialog.headerRow) : null;
            if (!row)
                return;
            const top = row.mapToItem(list.contentItem, 0, 0).y;
            if (top < list.contentY)
                list.contentY = top;
            else if (top + row.height > list.contentY + list.height)
                list.contentY = top + row.height - list.height;
        }
        function activateCurrent() {
            const session = list.currentItem || dialog.headerRow === 0 || !list.headerItem ? null : list.headerItem.sessionAt(dialog.headerRow - 1);
            if (list.currentItem)
                dialog.choose(list.currentItem.udn, list.currentItem.text);
            else if (session)
                dialog.chooseSession(session.sessionId, session.deviceName);
            else
                dialog.choose("local", "");
        }
        Keys.onReturnPressed: activateCurrent()
        Keys.onEnterPressed: activateCurrent()
        Keys.onSpacePressed: activateCurrent()

        header: ColumnLayout {
            width: list.width
            spacing: 0

            // The row of the Jellyfin app `index`, for the keys
            function sessionAt(index) {
                return sessionRows.itemAt(index);
            }
            // The row `dialog.headerRow` names: This Computer (0) or a Jellyfin app
            function rowAt(headerRow) {
                return headerRow === 0 ? thisComputer : sessionAt(headerRow - 1);
            }

            CastTargetRow {
                id: thisComputer
                objectName: "castThisComputer"
                Layout.fillWidth: true
                text: KI18n.i18nc("@item:inlistbox the local player", "This Computer")
                iconName: "computer"
                markable: true
                current: dialog.currentTarget === ""
                highlighted: list.activeFocus && list.currentIndex < 0 && dialog.headerRow === 0
                onClicked: dialog.choose("local", "")
            }
            // Without the listing the section of the Jellyfin apps stays hidden: say so, the devices still work
            MessageBox {
                objectName: "castSessionsFailed"
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: dialog.sessions !== null && dialog.sessions.status === SessionTargetsModel.Failed
                type: Kirigami.MessageType.Warning
                text: KI18n.i18n("Your other Jellyfin apps could not be listed: check the connection to the server")
                actions: [
                    Kirigami.Action {
                        objectName: "castSessionsRetry"
                        text: KI18n.i18nc("@action:button", "Try Again")
                        icon.name: "view-refresh"
                        onTriggered: dialog.sessions.reload()
                    }
                ]
            }
            // The user's other Jellyfin apps: the server tells them to play the item, which they stream themselves
            Kirigami.ListSectionHeader {
                objectName: "castSessionsHeading"
                Layout.fillWidth: true
                // The list keeps the keys when a heading is clicked
                focusPolicy: Qt.NoFocus
                visible: dialog.sessionCount > 0
                text: KI18n.i18nc("@title:group apps of Jellyfin signed in elsewhere", "Jellyfin Apps")
            }
            Repeater {
                id: sessionRows
                model: dialog.sessions
                delegate: CastTargetRow {
                    required property int index
                    required property string sessionId
                    required property string deviceName
                    required property string clientName
                    required property string userName
                    required property bool otherUser
                    required property string deviceKind
                    objectName: "castSession_" + sessionId
                    Layout.fillWidth: true
                    text: deviceName.length > 0 ? deviceName : KI18n.i18n("Unknown device")
                    subtitle: otherUser && userName.length > 0 ? KI18n.i18nc("@info a Jellyfin app and the user signed in to it", "%1 · %2", clientName, userName) : clientName
                    iconName: dialog.sessionIcon(deviceKind)
                    highlighted: list.activeFocus && list.currentIndex < 0 && dialog.headerRow === index + 1
                    onClicked: dialog.chooseSession(sessionId, deviceName)
                }
            }
            Kirigami.ListSectionHeader {
                Layout.fillWidth: true
                focusPolicy: Qt.NoFocus
                visible: dialog.sessionCount > 0
                text: KI18n.i18nc("@title:group DLNA and Google Cast devices", "Devices")
            }
            Kirigami.Separator {
                Layout.fillWidth: true
                visible: dialog.sessionCount === 0
            }
            // The search could not start on this network
            MessageBox {
                objectName: "castError"
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing
                visible: dialog.searchError.length > 0
                type: Kirigami.MessageType.Error
                text: dialog.searchError
            }
        }

        delegate: CastTargetRow {
            required property string udn
            required property string name
            required property string detail
            width: ListView.view.width
            text: name
            subtitle: detail
            iconName: "video-television"
            markable: true
            current: dialog.currentTarget === udn
            highlighted: ListView.isCurrentItem && ListView.view.activeFocus
            onClicked: dialog.choose(udn, name)
        }

        // The room under This Computer while nothing is listed: the search, then the empty state, in the same place
        ColumnLayout {
            objectName: "castSearching"
            anchors.centerIn: parent
            anchors.verticalCenterOffset: list.headerItem ? list.headerItem.height / 2 : 0
            width: parent.width - Kirigami.Units.gridUnit * 2
            visible: list.count === 0 && dialog.searchError.length === 0 && (dialog.searching || !dialog.searchedOnce)
            spacing: Kirigami.Units.largeSpacing
            Controls.BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                running: parent.visible
            }
            Controls.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: KI18n.i18nc("@info:status", "Searching for devices…")
            }
        }

        Kirigami.PlaceholderMessage {
            FadeInOnShow {}
            objectName: "castNoDevices"
            anchors.centerIn: parent
            anchors.verticalCenterOffset: list.headerItem ? list.headerItem.height / 2 : 0
            width: parent.width - Kirigami.Units.gridUnit * 2
            visible: list.count === 0 && dialog.searchError.length === 0 && !dialog.searching && dialog.searchedOnce
            icon.name: "video-television"
            text: KI18n.i18nc("@info:placeholder", "No devices found")
            explanation: KI18n.i18nc("@info:placeholder", "TVs and players that accept video over DLNA or Google Cast appear here when they are on this network.")
        }
    }
}
