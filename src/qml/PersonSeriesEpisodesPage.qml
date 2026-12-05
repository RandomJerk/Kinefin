// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The episodes one person has in one series, by season: opened from a series card of the person page. The list is the one the person's model filled for the series
Kirigami.ScrollablePage {
    id: page
    objectName: "personSeriesEpisodesPage"

    // The darker View background on every page, as the person page has it
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    required property ConnectionController connection
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    required property string seriesName
    required property string personName

    readonly property PersonEpisodesModel model: connection.personItems.seriesEpisodes
    readonly property real margin: PageMetrics.margin
    readonly property real listColumnWidth: Math.min(Math.max(0, list.width - margin * 2), page.shell?.readingWidth ?? Infinity)

    // Server text: the page row shows it as plain text
    title: KI18n.i18nc("page title: a series and a person in it", "%1 · %2", seriesName, personName)
    // The row of the page carries the way back and the name, as on the person page
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    // Without Kirigami's title row the page names itself to a screen reader
    Accessible.role: Accessible.Pane
    Accessible.name: title

    // The list takes the keys as soon as the page shows
    function focusPrimary() {
        list.forceActiveFocus(Qt.TabFocusReason);
    }

    // Season 0 is the specials, a season without a number comes last
    function seasonTitle(season) {
        if (season > 0)
            return KI18n.i18n("Season %1", season);
        return season === 0 ? KI18n.i18n("Specials") : KI18n.i18n("Season");
    }

    header: PageToolbar {
        backShown: true
        title: page.title
    }

    // One row of the episode list
    component EpisodeSlot: Item {
        id: episodeSlot

        required property string itemId
        required property string name
        required property int seasonNumber
        required property int episodeNumber
        required property int episodeNumberEnd
        required property int runtimeMinutes
        required property string overview
        required property url imageUrl
        required property bool played
        required property real playedPercentage
        required property bool favorite
        required property bool virtualItem
        required property bool unaired
        required property bool loaded
        readonly property alias episode: episodeRow

        width: list.width
        height: episodeRow.height

        EpisodeRow {
            id: episodeRow
            x: (episodeSlot.width - width) / 2
            width: page.listColumnWidth
            // The list is the one tab stop, the arrow keys move inside it
            focusPolicy: Qt.NoFocus
            highlighted: episodeSlot.ListView.isCurrentItem && list.activeFocus
            itemId: episodeSlot.itemId
            name: episodeSlot.name
            seasonNumber: episodeSlot.seasonNumber
            episodeNumber: episodeSlot.episodeNumber
            episodeNumberEnd: episodeSlot.episodeNumberEnd
            runtimeMinutes: episodeSlot.runtimeMinutes
            overview: episodeSlot.overview
            imageUrl: episodeSlot.imageUrl
            played: episodeSlot.played
            playedPercentage: episodeSlot.playedPercentage
            favorite: episodeSlot.favorite
            virtualItem: episodeSlot.virtualItem
            unaired: episodeSlot.unaired
            loaded: episodeSlot.loaded
            onClicked: page.shell.openItem(itemId, page)
        }
    }

    ListView {
        id: list
        // What scrolls under the page row fades into it instead of being cut by its edge
        TopShadow {
            parent: list
            z: 1
            atStart: list.atYBeginning
        }
        objectName: "personSeriesEpisodesList"
        // The season heading holds the room under the bar, as on the Downloads page: the style's own padding of a heading would double it
        topMargin: 0
        bottomMargin: page.margin

        model: page.model
        activeFocusOnTab: true
        keyNavigationEnabled: true
        currentIndex: 0
        Accessible.role: Accessible.List
        Accessible.name: page.title

        // The rows are not tab stops: the list is, and it opens the current episode
        function openCurrent() {
            const row = (list.currentItem as EpisodeSlot)?.episode;
            if (row?.enabled)
                page.shell.openItem(row.itemId, page);
        }
        Keys.onReturnPressed: openCurrent()
        Keys.onEnterPressed: openCurrent()
        Keys.onSpacePressed: openCurrent()

        section.property: "seasonNumber"
        section.delegate: Item {
            id: sectionSlot

            required property string section

            width: list.width
            height: sectionHeader.implicitHeight

            Kirigami.ListSectionHeader {
                id: sectionHeader
                objectName: "personSeason_" + sectionSlot.section
                x: (list.width - page.listColumnWidth) / 2
                width: page.listColumnWidth
                topPadding: page.margin
                text: page.seasonTitle(Number(sectionSlot.section))
            }
        }

        // A slot as wide as the list centres the row in it: the list resets the x of a delegate it lays out, so only the first row kept a centring of its own
        delegate: EpisodeSlot {}
    }
}
