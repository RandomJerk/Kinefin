// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The whole Continue Watching list, the "Show All" page of the Home row
Kirigami.ScrollablePage {
    id: page
    objectName: "resumeItemsPage"

    // The darker View background on every page: a page without a list (a plain flickable) would get the lighter Window one, and the sections would not match
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    required property ConnectionController connection

    readonly property ResumeItemsModel model: connection.resumeItems
    // The window shell counts the pages: the list closes with the last one
    required property var shell

    Component.onDestruction: shell?.resumePageGone?.()

    title: KI18n.i18n("Continue Watching")
    // The row of the page carries the way back and the name, as on the Movies and Shows tabs
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    // Without Kirigami's title row the page names itself to a screen reader
    Accessible.role: Accessible.Pane
    Accessible.name: title

    // The grid takes the keys as soon as the page shows
    function focusPrimary() {
        grid.forceActiveFocus(Qt.TabFocusReason);
    }

    header: ColumnLayout {
        spacing: 0

        PageToolbar {
            Layout.fillWidth: true
            backShown: true
            title: page.title
        }

        MessageBox {
            Layout.margins: Kirigami.Units.largeSpacing
            visible: page.model.status === ResumeItemsModel.Failed
            type: Kirigami.MessageType.Error
            text: KI18n.i18n("Could not load this list: check the connection to the server and try again")
            actions: [
                Kirigami.Action {
                    text: KI18n.i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: page.model.retry()
                }
            ]
        }

        MessageBox {
            Layout.margins: Kirigami.Units.largeSpacing
            visible: page.model.pageError && page.model.status !== ResumeItemsModel.Failed
            type: Kirigami.MessageType.Warning
            text: KI18n.i18n("Some items could not be loaded")
            actions: [
                Kirigami.Action {
                    text: KI18n.i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: page.model.retry()
                }
            ]
        }
    }

    GridView {
        id: grid
        readonly property MediaCard currentCard: currentItem as MediaCard
        // What scrolls under the page row fades into it instead of being cut by its edge
        TopShadow {
            parent: grid
            z: 1
            atStart: grid.atYBeginning
        }
        objectName: "resumeItemsGrid"
        // The page margin under the bar, as at its sides: the rows scroll up to its line, but open clear of it
        topMargin: PageMetrics.margin

        // Wide tiles of about fourteen grid units, like the Home row
        readonly property real usableWidth: Math.max(0, width - leftMargin)
        readonly property int columns: Math.max(1, Math.floor(usableWidth / (Kirigami.Units.gridUnit * 14)))

        model: page.model
        // The page margin on the left, as the library grid has it: the cards do not touch the edge
        leftMargin: PageMetrics.margin
        cellWidth: Math.floor(usableWidth / columns)
        // A 16:9 image inside the tile margins, then the name and the second line
        cellHeight: Math.round((cellWidth - Kirigami.Units.largeSpacing - Kirigami.Units.smallSpacing * 2) * 9 / 16) + Kirigami.Units.gridUnit * 3.5 + Kirigami.Units.largeSpacing
        activeFocusOnTab: true
        keyNavigationEnabled: true
        currentIndex: 0
        Accessible.role: Accessible.List
        Accessible.name: page.title

        // The tiles are not tab stops: the grid is, and it opens the current item
        function openCurrent() {
            if (grid.currentCard?.enabled)
                page.shell.openItem(grid.currentCard.itemId, page);
        }
        Keys.onReturnPressed: openCurrent()
        Keys.onEnterPressed: openCurrent()
        Keys.onSpacePressed: openCurrent()
        Keys.onMenuPressed: if (grid.currentCard?.enabled) grid.currentCard.openMenu(0, grid.currentCard.height)
        Keys.onPressed: event => {
            if (event.modifiers === Qt.ShiftModifier && event.key === Qt.Key_F10 && grid.currentCard?.enabled) {
                grid.currentCard.openMenu(0, grid.currentCard.height);
                event.accepted = true;
            }
        }

        Kirigami.LoadingPlaceholder {
            FadeInOnShow {}
            anchors.centerIn: parent
            visible: page.model.status === ResumeItemsModel.Loading && grid.count === 0
            text: KI18n.i18n("Loading…")
        }

        Kirigami.PlaceholderMessage {
            FadeInOnShow {}
            anchors.centerIn: parent
            width: parent.width - Kirigami.Units.gridUnit * 4
            visible: page.model.status === ResumeItemsModel.Ready && page.model.totalCount === 0
            icon.name: "media-playback-start"
            text: KI18n.i18n("Nothing to continue watching")
            explanation: KI18n.i18n("Items you have started watching show up here")
        }

        delegate: MediaCard {
            required property int seasonNumber
            required property int episodeNumber
            required property string episodeTitle

            width: grid.cellWidth - Kirigami.Units.largeSpacing
            height: grid.cellHeight - Kirigami.Units.largeSpacing
            // The grid is the one tab stop, the arrow keys move inside it
            focusPolicy: Qt.NoFocus
            landscape: true
            highlighted: GridView.isCurrentItem && grid.activeFocus
            onClicked: page.shell.openItem(itemId, page)
            subtitle: {
                if (episodeNumber >= 0) {
                    const label = EpisodeLabel.label(seasonNumber, episodeNumber);
                    return episodeTitle.length > 0 ? KI18n.i18nc("episode label and episode title", "%1 — %2", label, episodeTitle) : label;
                }
                return year > 0 ? String(year) : "";
            }
            spokenSubtitle: {
                if (episodeNumber >= 0) {
                    const label = EpisodeLabel.spoken(seasonNumber, episodeNumber);
                    return episodeTitle.length > 0 ? KI18n.i18nc("episode label and episode title", "%1 — %2", label, episodeTitle) : label;
                }
                return year > 0 ? String(year) : "";
            }
        }
    }
}
