// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// The Downloads tab: the active queue first, then what is available on this device, each a grid of cards. Every card is an item the engine owns; the page never builds a path and never talks to the server. A server that denies downloads still lists what was downloaded before, with the reason at the top
Kirigami.ScrollablePage {
    id: page
    objectName: "downloadsPage"

    // The darker View background on every page: a page without a list (a plain flickable) would get the lighter Window one, and the sections would not match
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    required property ConnectionController connection

    readonly property DownloadsController downloads: connection.downloads
    readonly property DownloadsModel downloadsModel: downloads.model
    // The cards, their headings and the notes above them are capped at the shell's reading width and centred, as the other lists are, and keep the page margin from the edges below that width
    readonly property real sideMargin: Math.max(PageMetrics.margin, (width - (page.Window.window?.readingWidth ?? width)) / 2)

    title: i18n("Downloads")
    // The sections reach the edges of the page: the margins are the cards' own
    leftPadding: 0
    rightPadding: 0
    topPadding: 0
    bottomPadding: 0
    // As the Movies and Shows tabs: no title bar, the toolbar above the list names the page in a Compact window
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    Accessible.role: Accessible.Pane
    Accessible.name: title

    // The mini player docks above the footer instead of over its counts
    readonly property real miniPlayerClearance: footer.height

    header: PageToolbar {
        title: (page.Window.window?.compactHeader ?? false) ? page.title : ""
        actions: page.actions
        toolbarObjectName: "downloadsToolbar"
        titleObjectName: "downloadsHeading"
        // The settings of the downloads, at the end of the row; only where Settings has them: in a session whose user may download, as the Settings page decides
        trailingAction: page.connection.state === ConnectionController.Authenticated && page.downloads.canDownload ? downloadSettingsAction : null
    }

    Kirigami.Action {
        id: downloadSettingsAction
        objectName: "downloadSettingsButton"
        text: i18n("Download Settings")
        icon.name: "configure"
        onTriggered: page.Window.window.openSettingsSection("downloads")
    }

    // The rules that add episodes by themselves have a page of their own above this one
    actions: [
        Kirigami.Action {
            objectName: "downloadRulesAction"
            text: i18n("Automatic Downloads")
            icon.name: "download-later-symbolic"
            onTriggered: page.Window.window.openDownloadRules()
        }
    ]

    Component.onCompleted: {
        if (!connection.offline)
            downloads.reconcileOutbox();
    }

    // Read once per change: the box, the header and the resolution share it
    readonly property var outboxConflicts: downloads.outboxConflicts
    // The top padding of a section header, set on the headers with no top margin on the list: the first heading then sits as far under the bar as the first row of the other lists (the page margin)
    readonly property real sectionPadding: PageMetrics.margin

    // An icon-only button of a card, with its text as the tooltip, which a press held on a touch screen shows too (and the release then does nothing)
    component RowButton: Controls.ToolButton {
        property bool held: false

        display: Controls.AbstractButton.IconOnly
        // A click on a button leaves the keys on the grid: Tab still reaches the buttons
        focusPolicy: Qt.TabFocus
        Controls.ToolTip.text: text
        Controls.ToolTip.visible: hovered || visualFocus || held
        Controls.ToolTip.delay: held ? 0 : Kirigami.Units.toolTipDelay
        onPressAndHold: held = true
        onReleased: held = false
        onCanceled: held = false
    }

    // The first section with cards takes the keys as soon as the page shows
    function focusPrimary() {
        (activeGrid.count > 0 ? activeGrid : completedGrid).forceActiveFocus(Qt.TabFocusReason);
    }

    // A section that empties while it holds the keys hands them to the other one; a page that opened with no cards gives them to the first section that gets one
    function settleFocus() {
        const grids = [activeGrid, completedGrid];
        const focused = grids.find(grid => grid.activeFocus);
        const filled = grids.find(grid => grid.count > 0);
        if (!filled || (focused && focused.count > 0))
            return;
        if (focused || page.Window.window?.activeFocusItem === page || page.Window.window?.activeFocusItem === content)
            filled.enter(0, false);
    }

    function stateText(state) {
        switch (state) {
        case "queued":
            return i18n("Queued");
        case "fetching":
            return i18n("Downloading");
        case "paused":
            return i18n("Paused");
        case "waiting":
            return i18n("Waiting for the network");
        case "error":
            return i18n("Failed");
        case "completed":
            return i18n("Downloaded");
        case "exported":
            return i18n("Exported");
        }
        return "";
    }

    function errorText(error) {
        switch (error) {
        case "network":
            return i18n("No connection to the server: check the network, then retry");
        case "http":
            return i18n("The server refused the download: check that this account may download, then retry");
        case "protocol":
            return i18n("The server’s answer was not understood: retry later");
        case "size":
            return i18n("The file size did not match what the server announced: retry");
        case "changed":
            return i18n("The file changed on the server: retry to download the new version");
        case "io":
            return i18n("The file could not be written: check the permissions and the free space, then retry");
        case "nospace":
            return i18n("Not enough disk space: free some space, then retry");
        case "cancelled":
            return i18n("Cancelled");
        }
        return "";
    }

    // The series and the episode, or the year of a movie, then the running time
    function detailText(seriesName, seasonNumber, episodeNumber, year, runtimeTicks) {
        const parts = [];
        if (seriesName.length > 0)
            parts.push(seriesName);
        if (seasonNumber > 0 && episodeNumber > 0)
            parts.push(EpisodeLabel.label(seasonNumber, episodeNumber));
        else if (year > 0)
            parts.push(String(year));
        // 10 000 000 ticks a second
        const minutes = Math.round(runtimeTicks / 600000000);
        if (minutes > 0)
            parts.push(minutes >= 60 ? i18n("%1 h %2 min", Math.floor(minutes / 60), minutes % 60) : i18n("%1 min", minutes));
        return parts.join(" · ");
    }

    // Between the parts of a status line
    readonly property string partSeparator: " · "

    // Every digit as wide as 0, which tabular figures make them all
    function figures(text) {
        return text.replace(/[0-9]/g, "0");
    }

    function transferText(written, total) {
        return i18nc("@info download progress, bytes written of the total size", "%1 of %2", written, total);
    }

    function percentText(percent) {
        return i18nc("@info download progress in percent", "%1%", percent);
    }

    // The widest text that `format` makes of a number of bytes up to `most`: the units differ in width, so it is the longest text among the values at the top of each unit (such as 1023.9 KB)
    function widestText(most, format) {
        let widest = "";
        let top = 1;
        do {
            top *= 1024;
            const text = format(Math.min(most, top - 1));
            if (text.length > widest.length)
                widest = text;
        } while (top <= most);
        return page.figures(widest);
    }

    function widestTransfer(size) {
        const total = page.downloads.formattedSize(size);
        return page.widestText(size, bytes => page.transferText(page.downloads.formattedSize(bytes), total));
    }

    // SpeedAverage divides what was written in the last 3 s, at most the whole file, by a span of at least 200 ms: a fifth of a second is the fastest it reads
    function widestSpeed(size) {
        return page.widestText(size * 5, bytes => page.speedText(bytes));
    }

    // The speed in the unit family of the sizes: "12.4 MB/s"; empty when nothing moves
    function speedText(bytesPerSecond) {
        return bytesPerSecond > 0 ? i18nc("@info a transfer speed, %1 is a size such as 12.4 MB", "%1/s", page.downloads.formattedSize(bytesPerSecond)) : "";
    }

    // What is left at the current speed, to the minute; empty without a size or a speed
    function timeLeftText(size, bytesWritten, bytesPerSecond) {
        if (size <= 0 || bytesPerSecond <= 0 || bytesWritten >= size)
            return "";
        const minutes = Math.round((size - bytesWritten) / bytesPerSecond / 60);
        if (minutes < 1)
            return i18n("less than a minute left");
        if (minutes < 60)
            return i18n("about %1 min left", minutes);
        if (minutes < 24 * 60)
            return i18nc("@info time left, hours and minutes", "about %1 h %2 min left", Math.floor(minutes / 60), minutes % 60);
        return i18n("more than a day left");
    }

    // The parts of the line of a download that fetches, each in the place it keeps: the bytes (written of the total once that is known), the percentage, the speed and the time left; a part that is not known is empty
    function fetchParts(size, bytesWritten, progress, bytesPerSecond) {
        const written = page.downloads.formattedSize(bytesWritten);
        let transferred = "";
        if (size > 0)
            transferred = page.transferText(written, page.downloads.formattedSize(size));
        else if (bytesWritten > 0)
            transferred = written;
        return [transferred, size > 0 ? page.percentText(Math.floor(Math.max(0, progress) * 100)) : "", page.speedText(bytesPerSecond), page.timeLeftText(size, bytesWritten, bytesPerSecond)];
    }

    // The one muted line of a card: while it fetches the parts that are known (see fetchParts); once on this device its size, whether it was watched and when it was queued; else the state in plain words
    function rowStatus(state, error, size, fetched, played, addedAt) {
        if (state === "fetching") {
            const parts = fetched.filter(part => part.length > 0);
            return parts.length > 0 ? parts.join(page.partSeparator) : page.stateText(state);
        }
        if (state === "completed" || state === "exported") {
            const parts = [page.downloads.formattedSize(size)];
            if (played)
                parts.push(i18nc("@info the downloaded item was watched", "watched"));
            if (addedAt > 0)
                parts.push(i18nc("@info when the item was put in the download queue, %1 is a date", "added %1", Qt.formatDate(new Date(addedAt), Locale.ShortFormat)));
            return parts.filter(part => part.length > 0).join(" · ");
        }
        if (state === "error")
            return page.errorText(error);
        return page.stateText(state);
    }

    function pauseRow(serverId, userId, itemId) {
        page.downloads.pauseDownload(serverId, userId, itemId);
    }

    function resumeRow(serverId, userId, itemId) {
        page.downloads.retryDownload(serverId, userId, itemId);
    }

    function cancelRow(serverId, userId, itemId) {
        page.downloads.removeDownload(serverId, userId, itemId);
    }

    // The conflicts are resolved together: the summary box has no choice per item
    function resolveConflicts(keepServer) {
        for (const conflict of page.outboxConflicts)
            page.downloads.resolveOutboxConflict(conflict.serverId, conflict.userId, conflict.itemId, keepServer);
    }

    function askRemove(serverId, userId, itemId, name) {
        removeDialog.serverId = serverId;
        removeDialog.userId = userId;
        removeDialog.itemId = itemId;
        removeDialog.itemName = name;
        removeDialog.open();
    }

    Kirigami.PromptDialog {
        id: removeDialog
        objectName: "downloadsPageRemoveDialog"

        property string serverId
        property string userId
        property string itemId
        property string itemName

        title: i18n("Delete Download")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                objectName: "removeDownloadConfirm"
                text: i18n("Delete Download")
                icon.name: "edit-delete"
                onTriggered: {
                    page.downloads.removeDownload(removeDialog.serverId, removeDialog.userId, removeDialog.itemId);
                    removeDialog.close();
                }
            }
        ]

        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: removeDialog.itemName.length > 0
                ? i18n("Delete %1? The file stays on the server", removeDialog.itemName)
                : i18n("Delete this download? The file stays on the server")
        }
    }

    FolderDialog {
        id: exportDialog

        property string serverId
        property string userId
        property string itemId

        title: i18n("Export Download")
        onAccepted: page.connection.downloads.exportDownload(serverId, userId, itemId, selectedFolder)
    }

    // A label of a status line in the small font with tabular figures, so that the widest text of a part is measured the way the part is drawn
    component FigureLabel: Controls.Label {
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Kirigami.Theme.disabledTextColor
        font.family: Kirigami.Theme.smallFont.family
        font.pointSize: Kirigami.Theme.smallFont.pointSize
        font.features: { "tnum": 1 }
        Accessible.ignored: true
    }

    // A section of the downloads as a grid of cards: two columns where the reading width holds two cards, one below that. It grows with its cards and the page scrolls. One tab stop: the arrows move inside it and on to the other section, Return plays a downloaded card, Delete asks to delete one
    component DownloadGrid: GridView {
        id: grid

        // The sections before and after this one, which Up and Down reach past the first and the last row
        property GridView previous: null
        property GridView next: null
        readonly property real gap: Kirigami.Units.largeSpacing
        readonly property int columns: width >= Kirigami.Units.gridUnit * 52 + gap ? 2 : 1

        // The current card at `column` of the first or the last row, with the keys and in view
        function enter(column, fromBelow) {
            const lastRow = Math.floor((count - 1) / columns);
            currentIndex = Math.min(count - 1, (fromBelow ? lastRow * columns : 0) + column);
            forceActiveFocus(Qt.TabFocusReason);
            if (currentItem)
                Spatial.reveal(currentItem);
        }

        function playCurrent() {
            const card = currentItem;
            if (card && card.downloaded)
                page.Window.window.playDownload(card.serverId, card.userId, card.itemId);
        }

        Layout.fillWidth: true
        // The cards' outer edges line up with the headings: the gap is shared out to both sides of each card
        Layout.leftMargin: page.sideMargin - gap / 2
        Layout.rightMargin: page.sideMargin - gap / 2
        Layout.preferredHeight: contentHeight
        visible: count > 0
        interactive: false
        cellWidth: Math.floor(width / columns)
        cellHeight: Kirigami.Units.gridUnit * 6 + Kirigami.Units.largeSpacing * 2 + gap
        activeFocusOnTab: true
        keyNavigationEnabled: true
        // The first card is current, so Return and Delete act at once; its ring shows only once the keys drive the window
        currentIndex: 0
        Accessible.role: Accessible.List
        // The page scrolls, not the grid: the card the keys moved to comes into view
        onCurrentItemChanged: {
            if (currentItem && activeFocus)
                Spatial.reveal(currentItem);
        }
        onCountChanged: {
            // A section that filled again has a current card, as when the page opened
            if (count > 0 && currentIndex < 0)
                currentIndex = 0;
            page.settleFocus();
        }

        Keys.onDownPressed: event => {
            const row = currentIndex < 0 ? -1 : Math.floor(currentIndex / columns);
            const lastRow = Math.floor((count - 1) / columns);
            if (count > 0 && row >= 0 && row === lastRow && grid.next !== null && grid.next.count > 0) {
                grid.next.enter(currentIndex % columns, false);
                event.accepted = true;
            } else if (row >= 0 && row < lastRow && currentIndex + columns > count - 1) {
                // A last row shorter than this one has no card right below: the last card is the next
                currentIndex = count - 1;
                event.accepted = true;
            } else {
                event.accepted = false;
            }
        }
        Keys.onUpPressed: event => {
            event.accepted = currentIndex >= 0 && currentIndex < columns && grid.previous !== null && grid.previous.count > 0;
            if (event.accepted)
                grid.previous.enter(currentIndex % columns, true);
        }
        Keys.onReturnPressed: playCurrent()
        Keys.onEnterPressed: playCurrent()
        Keys.onDeletePressed: {
            const card = grid.currentItem;
            if (card && card.removable)
                page.askRemove(card.serverId, card.userId, card.itemId, card.name);
        }

        delegate: Controls.ItemDelegate {
            id: row

            required property int index
            required property string serverId
            required property string userId
            required property string itemId
            required property string name
            required property string seriesName
            required property string type
            required property string primaryTag
            required property int seasonNumber
            required property int episodeNumber
            required property int year
            required property string recordState
            required property string error
            required property real size
            required property real bytesWritten
            required property real progress
            required property real bytesPerSecond
            required property bool active
            required property bool downloaded
            required property real runtimeTicks
            required property bool played
            required property real addedAt
            readonly property var statusParts: recordState === "fetching" ? page.fetchParts(size, bytesWritten, progress, bytesPerSecond) : []
            // A running download of a known size keeps the parts of its line in their places while the numbers change
            readonly property bool steadyStatus: recordState === "fetching" && size > 0
            // One status line shared by the card and its accessible description
            readonly property string statusText: page.rowStatus(recordState, error, size, statusParts, played, addedAt)
            readonly property string detailText: page.detailText(seriesName, seasonNumber, episodeNumber, year, runtimeTicks)
            readonly property bool cancellable: ["queued", "fetching", "waiting"].indexOf(recordState) >= 0
            readonly property bool removable: ["paused", "error", "completed", "exported"].indexOf(recordState) >= 0
            // The ring the keyboard and the pad show, as the cards of the other pages
            readonly property bool ring: GridView.isCurrentItem && GridView.view.activeFocus && (GridView.view.Window.window?.keyboardDriven ?? true)

            objectName: "downloadRow_" + itemId
            width: GridView.view.cellWidth
            height: GridView.view.cellHeight
            // The cell holds the gap around the card: only the card shows and takes the pointer
            leftInset: grid.gap / 2
            rightInset: grid.gap / 2
            topInset: grid.gap / 2
            bottomInset: grid.gap / 2
            leftPadding: grid.gap / 2 + Kirigami.Units.largeSpacing
            rightPadding: grid.gap / 2 + Kirigami.Units.largeSpacing
            topPadding: grid.gap / 2 + Kirigami.Units.largeSpacing
            bottomPadding: grid.gap / 2 + Kirigami.Units.largeSpacing
            containmentMask: QtObject {
                function contains(point: point): bool {
                    return point.x >= row.leftInset && point.x <= row.width - row.rightInset && point.y >= row.topInset && point.y <= row.height - row.bottomInset;
                }
            }
            // Only a downloaded card acts on a click: no hover feedback elsewhere
            hoverEnabled: downloaded
            onClicked: {
                if (row.downloaded)
                    page.Window.window.playDownload(row.serverId, row.userId, row.itemId);
            }
            Accessible.role: Accessible.ListItem
            Accessible.name: row.name
            Accessible.description: [row.detailText, row.statusText].filter(part => part.length > 0).join(", ")

            // A card: the style's row highlight would fill it, so the hover is a tint and the keyboard a ring
            background: Rectangle {
                radius: Kirigami.Units.cornerRadius
                color: row.downloaded && row.pressed ? Qt.alpha(Kirigami.Theme.highlightColor, 0.3) : row.hovered ? Qt.alpha(Kirigami.Theme.highlightColor, 0.15) : Kirigami.Theme.alternateBackgroundColor
                border.width: row.ring ? 2 : 1
                border.color: row.ring ? Kirigami.Theme.highlightColor : Kirigami.ColorUtils.linearInterpolation(Kirigami.Theme.backgroundColor, Kirigami.Theme.textColor, Kirigami.Theme.frameContrast)
            }

            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing

                Item {
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 4
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 6

                    Kirigami.Icon {
                        anchors.centerIn: parent
                        width: Kirigami.Units.iconSizes.medium
                        height: Kirigami.Units.iconSizes.medium
                        source: row.type === "Episode" ? "video-television" : "video-symbolic"
                        visible: poster.status !== Image.Ready
                        Accessible.ignored: true
                    }
                    Image {
                        id: poster
                        objectName: "downloadPoster_" + row.itemId
                        anchors.fill: parent
                        // Only URLs built by JellyfinClient::imageUrl reach the image fetcher's allowlist
                        source: {
                            // The poster may be written after the completion: a finished card looks again when one is written, a running one has none to find
                            if (row.downloaded)
                                page.connection.downloads.posterRevision;
                            return page.connection.downloads.posterSource(row.serverId, row.userId, row.itemId, row.primaryTag);
                        }
                        fillMode: Image.PreserveAspectCrop
                        asynchronous: true
                        sourceSize.width: width * Screen.devicePixelRatio
                        sourceSize.height: height * Screen.devicePixelRatio
                        visible: status === Image.Ready
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    spacing: Kirigami.Units.smallSpacing / 2

                    Controls.Label {
                        id: nameLabel
                        Layout.fillWidth: true
                        text: row.name
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        font.weight: Font.DemiBold
                        HoverHandler { id: nameHover }
                        PlainToolTip {
                            visible: nameLabel.truncated && nameHover.hovered
                            text: nameLabel.text
                        }
                    }
                    Controls.Label {
                        objectName: "downloadDetail_" + row.itemId
                        Layout.fillWidth: true
                        visible: text.length > 0
                        text: row.detailText
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        color: Kirigami.Theme.disabledTextColor
                    }
                    // The whole line as one item with one accessible name, drawn by the label or, while a running download has its parts in place, by the parts
                    Item {
                        id: statusLine
                        objectName: "downloadStatus_" + row.itemId
                        readonly property string text: row.statusText
                        Layout.fillWidth: true
                        implicitWidth: statusLabel.implicitWidth
                        implicitHeight: stepped.item ? stepped.item.implicitHeight : statusLabel.implicitHeight
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text

                        Controls.Label {
                            id: statusLabel
                            anchors.left: parent.left
                            anchors.right: parent.right
                            visible: !row.steadyStatus
                            text: row.statusText
                            textFormat: Text.PlainText
                            // An error ends with what to do: it wraps instead of losing that end, in the room the bar leaves
                            wrapMode: row.recordState === "error" ? Text.Wrap : Text.NoWrap
                            maximumLineCount: row.recordState === "error" ? 3 : 1
                            elide: Text.ElideRight
                            color: row.recordState === "error" ? Kirigami.Theme.negativeTextColor : Kirigami.Theme.disabledTextColor
                            font: Kirigami.Theme.smallFont
                            Accessible.ignored: true
                        }
                        // The parts that precede another are as wide as the widest text they can take for this download, so nothing after them moves while the numbers change; the time left ends the line and has nothing to hold. The separator leads its part and elides with it, and a part is cut only to what the ones before it leave, so the line elides at its end as one text does
                        Loader {
                            id: stepped
                            anchors.fill: parent
                            active: row.steadyStatus
                            sourceComponent: Row {
                                id: line
                                objectName: "downloadStatusParts_" + row.itemId
                                readonly property real room: statusLine.width
                                readonly property real transferWidth: widthOf(transfer, transferWidest.implicitWidth, 0)
                                readonly property real percentWidth: widthOf(percent, percentWidest.implicitWidth, transferWidth)
                                readonly property real speedWidth: widthOf(speed, speedWidest.implicitWidth, transferWidth + percentWidth)
                                readonly property real leftWidth: widthOf(timeLeft, 0, transferWidth + percentWidth + speedWidth)

                                // The part that is at `index`, empty while the line has fewer
                                function part(index) {
                                    return row.statusParts[index] ?? "";
                                }
                                function led(index) {
                                    const text = part(index);
                                    return text.length > 0 ? page.partSeparator + text : "";
                                }
                                // The room a part takes: the width it keeps or its text when that is wider, no more than what is left after the `taken`, and none when it is empty
                                function widthOf(label, kept, taken) {
                                    return label.text.length > 0 ? Math.max(0, Math.min(Math.max(kept, label.implicitWidth), room - taken)) : 0;
                                }

                                FigureLabel {
                                    id: transfer
                                    objectName: "downloadStatusTransfer_" + row.itemId
                                    width: line.transferWidth
                                    text: line.part(0)
                                }
                                FigureLabel {
                                    id: percent
                                    objectName: "downloadStatusPercent_" + row.itemId
                                    visible: text.length > 0 && line.percentWidth > 0
                                    width: line.percentWidth
                                    text: line.led(1)
                                }
                                FigureLabel {
                                    id: speed
                                    objectName: "downloadStatusSpeed_" + row.itemId
                                    visible: text.length > 0 && line.speedWidth > 0
                                    width: line.speedWidth
                                    text: line.led(2)
                                }
                                FigureLabel {
                                    id: timeLeft
                                    objectName: "downloadStatusLeft_" + row.itemId
                                    visible: text.length > 0 && line.leftWidth > 0
                                    width: line.leftWidth
                                    text: line.led(3)
                                }
                                // The parts at their widest, never shown
                                FigureLabel {
                                    id: transferWidest
                                    visible: false
                                    text: page.widestTransfer(row.size)
                                }
                                FigureLabel {
                                    id: percentWidest
                                    visible: false
                                    text: page.partSeparator + page.figures(page.percentText(100))
                                }
                                FigureLabel {
                                    id: speedWidest
                                    visible: false
                                    text: page.partSeparator + page.widestSpeed(row.size)
                                }
                            }
                        }
                    }
                    Controls.ProgressBar {
                        Layout.topMargin: Kirigami.Units.smallSpacing
                        objectName: "downloadProgress_" + row.itemId
                        Layout.fillWidth: true
                        // Every unfinished card keeps its bar, so a queued card that starts does not change its height
                        visible: row.active && row.recordState !== "error"
                        from: 0
                        to: 1
                        // An unknown size has no fraction to show
                        indeterminate: row.recordState === "fetching" && (row.size <= 0 || row.progress < 0)
                        value: Math.max(0, row.progress)
                    }
                }
                RowLayout {
                    Layout.alignment: Qt.AlignVCenter
                    spacing: Kirigami.Units.smallSpacing

                    RowButton {
                        objectName: "downloadPlay_" + row.itemId
                        readonly property string rowAction: row.downloaded ? "play"
                            : row.recordState === "paused" ? "resume"
                            : row.recordState === "error" ? "retry"
                            : row.cancellable ? "pause" : ""
                        visible: rowAction.length > 0
                        // The card's main action stands out from the others
                        flat: false
                        text: rowAction === "play" ? i18n("Play")
                            : rowAction === "resume" ? i18n("Resume")
                            : rowAction === "retry" ? i18n("Retry") : i18n("Pause")
                        icon.name: rowAction === "retry" ? "view-refresh" : rowAction === "pause" ? "media-playback-pause" : "media-playback-start"
                        Accessible.name: rowAction === "play" ? i18nc("@action:button %1 is the item", "Play %1", row.name)
                            : rowAction === "resume" ? i18nc("@action:button %1 is the item", "Resume %1", row.name)
                            : rowAction === "retry" ? i18nc("@action:button %1 is the item", "Retry %1", row.name)
                            : i18nc("@action:button %1 is the item", "Pause %1", row.name)
                        onClicked: {
                            switch (rowAction) {
                            case "play":
                                page.Window.window.playDownload(row.serverId, row.userId, row.itemId);
                                break;
                            case "pause":
                                page.pauseRow(row.serverId, row.userId, row.itemId);
                                break;
                            default:
                                page.resumeRow(row.serverId, row.userId, row.itemId);
                            }
                        }
                    }
                    RowButton {
                        objectName: "downloadExport_" + row.itemId
                        visible: row.downloaded
                        text: i18n("Export…")
                        icon.name: "document-export"
                        Accessible.name: i18nc("@action:button %1 is the item", "Export %1", row.name)
                        onClicked: {
                            exportDialog.serverId = row.serverId;
                            exportDialog.userId = row.userId;
                            exportDialog.itemId = row.itemId;
                            exportDialog.open();
                        }
                    }
                    RowButton {
                        objectName: "downloadCancel_" + row.itemId
                        visible: row.cancellable
                        text: i18n("Cancel Download")
                        icon.name: "process-stop"
                        Accessible.name: i18nc("@action:button %1 is the item", "Cancel Download of %1", row.name)
                        onClicked: page.cancelRow(row.serverId, row.userId, row.itemId)
                    }
                    RowButton {
                        objectName: "downloadDelete_" + row.itemId
                        visible: row.removable
                        text: i18n("Delete Download…")
                        icon.name: "edit-delete"
                        Accessible.name: i18nc("@action:button %1 is the item", "Delete Download of %1", row.name)
                        onClicked: page.askRemove(row.serverId, row.userId, row.itemId, row.name)
                    }
                }
            }
        }
    }

    ColumnLayout {
        id: content
        objectName: "downloadsList"
        spacing: 0

        // On the view, not in its content: the shadow stays under the toolbar while the cards scroll
        TopShadow {
            parent: page.flickable
            z: 1
            atStart: page.flickable.atYBeginning
        }

        // One box at a time, the first that applies: the conflicts, the storage warning, the permission note
        ColumnLayout {
            id: notices
            visible: (!page.downloads.canDownload && !page.connection.offline)
                     || page.downloads.storageFailed
                     || page.outboxConflicts.length > 0
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            Layout.bottomMargin: Kirigami.Units.largeSpacing
            Layout.leftMargin: page.sideMargin
            Layout.rightMargin: page.sideMargin
            spacing: Kirigami.Units.smallSpacing

            MessageBox {
                objectName: "downloadsOutboxConflicts"
                Layout.fillWidth: true
                visible: page.outboxConflicts.length > 0
                type: Kirigami.MessageType.Warning
                text: page.outboxConflicts.length === 1
                    ? i18n("%1 was played on another device without being marked as watched there. Keep the server’s state or mark it as watched here", page.outboxConflicts[0].name)
                    : i18n("Several downloads were played on another device without being marked as watched there. Keep the server’s state or mark them all as watched here")
                actions: [
                    Kirigami.Action {
                        text: i18n("Keep Server State")
                        icon.name: "document-save"
                        onTriggered: page.resolveConflicts(true)
                    },
                    Kirigami.Action {
                        text: i18n("Mark as Watched")
                        icon.name: "checkmark-symbolic"
                        onTriggered: page.resolveConflicts(false)
                    }
                ]
            }
            MessageBox {
                objectName: "downloadsStorageWarning"
                Layout.fillWidth: true
                visible: page.outboxConflicts.length === 0 && page.downloads.storageFailed
                type: Kirigami.MessageType.Warning
                text: i18n("The download list could not be saved. Downloads stay available for this session only")
            }
            MessageBox {
                objectName: "downloadsPermissionNote"
                Layout.fillWidth: true
                visible: page.outboxConflicts.length === 0 && !page.downloads.storageFailed && !page.downloads.canDownload && !page.connection.offline
                type: Kirigami.MessageType.Information
                text: i18n("This server does not allow downloads for this user. Downloaded items stay available on this device")
            }
        }

        // The heading's text and line start and end where the cards do
        Kirigami.ListSectionHeader {
            objectName: "downloadsSection_active"
            visible: activeGrid.count > 0
            Layout.fillWidth: true
            Layout.leftMargin: page.sideMargin
            Layout.rightMargin: page.sideMargin
            leftPadding: 0
            rightPadding: 0
            topPadding: page.sectionPadding
            text: i18n("Active Downloads")
        }
        DownloadGrid {
            id: activeGrid
            objectName: "downloadsActive"
            model: page.downloads.activeModel
            next: completedGrid
            Accessible.name: i18n("Active Downloads")
        }
        Kirigami.ListSectionHeader {
            objectName: "downloadsSection_completed"
            visible: completedGrid.count > 0
            Layout.fillWidth: true
            Layout.leftMargin: page.sideMargin
            Layout.rightMargin: page.sideMargin
            leftPadding: 0
            rightPadding: 0
            topPadding: page.sectionPadding
            text: i18n("Available on This Device")
        }
        DownloadGrid {
            id: completedGrid
            objectName: "downloadsCompleted"
            model: page.downloads.completedModel
            previous: activeGrid
            Accessible.name: i18n("Available on This Device")
        }
        // The last row of cards keeps the page margin above the footer
        Item {
            Layout.preferredHeight: Kirigami.Units.largeSpacing
        }

        Kirigami.PlaceholderMessage {
            FadeInOnShow {}
            parent: page.flickable
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: page.downloadsModel.count === 0 && (page.downloads.canDownload || page.connection.offline)
            icon.name: "folder-download"
            text: i18n("No downloads yet")
            explanation: i18n("Use Download on a movie or an episode to keep it on this device")
            helpfulAction: Kirigami.Action {
                text: i18n("Browse the Library")
                icon.name: "go-home"
                onTriggered: page.Window.window.goHome()
            }
        }
    }

    footer: Controls.ToolBar {
        objectName: "downloadsFooter"
        // A line over the whole bar, as the bars at the top have one under them
        background: Item {
            Kirigami.Separator {
                anchors {
                    left: parent.left
                    right: parent.right
                    top: parent.top
                }
                Accessible.ignored: true
            }
        }
        // The page margin on both sides, as the bars at the top have it
        leftPadding: Kirigami.Units.largeSpacing
        rightPadding: Kirigami.Units.largeSpacing

        contentItem: RowLayout {
            spacing: Kirigami.Units.largeSpacing

            Controls.Label {
                id: footerCount
                objectName: "downloadsFooterCount"
                Layout.fillWidth: true
                textFormat: Text.PlainText
                elide: Text.ElideRight
                text: page.downloadsModel.count > 0 ? i18np("%1 download", "%1 downloads", page.downloadsModel.count) : i18nc("@info status line under the list of downloads, with none", "No downloads")
            }
            Controls.Label {
                objectName: "downloadsFooterSpeed"
                visible: page.downloads.bytesPerSecond > 0
                textFormat: Text.PlainText
                color: Kirigami.Theme.disabledTextColor
                text: page.speedText(page.downloads.bytesPerSecond)
            }
            Controls.Label {
                visible: page.downloads.pendingSyncCount > 0
                textFormat: Text.PlainText
                color: Kirigami.Theme.disabledTextColor
                text: i18np("%1 item to sync", "%1 items to sync", page.downloads.pendingSyncCount)
            }
            Controls.Label {
                visible: page.downloadsModel.storedBytes > 0
                textFormat: Text.PlainText
                color: Kirigami.Theme.disabledTextColor
                text: i18nc("@info disk space used by the downloaded items", "%1 used", page.downloads.formattedSize(page.downloadsModel.storedBytes))
            }
            // Read again when a download is finished, added or removed, not at every step of the progress
            Controls.Label {
                objectName: "downloadsFooterFree"
                readonly property real free: {
                    page.downloadsModel.count;
                    page.downloadsModel.completedCount;
                    return page.downloads.freeBytes();
                }
                visible: free >= 0
                textFormat: Text.PlainText
                color: Kirigami.Theme.disabledTextColor
                text: i18nc("@info free disk space where the downloads are kept", "%1 free", page.downloads.formattedSize(free))
            }
        }
    }
}
