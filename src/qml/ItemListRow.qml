// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// One item of a library list: a small image, the name with its year or season and episode counts, the watched state and the card menu. The list around it is the one tab stop: the row takes the highlight from `ListView.isCurrentItem && ListView.view.activeFocus`
Controls.ItemDelegate {
    id: row
    objectName: "listRow_" + itemId
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    // A placeholder row has nothing to open and does not answer the pointer or the keys
    enabled: loaded
    // The focus ring waits for a user move in a view that starts with a current row (the library lists)
    property bool focusVisible: true

    required property int index
    required property string itemId
    required property string name
    required property int year
    required property url imageUrl
    required property bool played
    // The saved position in ticks, 0 without one: the Undo of Mark as Watched puts it back
    required property real resumeTicks
    required property int unplayedCount
    required property real playedPercentage
    required property bool favorite
    required property bool loaded
    required property string type
    required property string seriesId
    required property real rating
    required property int seasonCount
    required property int episodeCount
    required property real seriesProgress
    required property string seriesName
    required property int seasonNumber
    required property int episodeNumber
    // The Select mode of a library list: a check box at the start of the row shows whether the item is in the selection, and a click on the row or on the box is the owner's to toggle it
    property bool selectable: false
    property bool inSelection: false

    readonly property string countsLine: seasonCount > 0 && episodeCount > 0 ? KI18n.i18nc("seasons and episodes of a series", "%1 · %2", KI18n.i18np("%1 season", "%1 seasons", seasonCount), KI18n.i18np("%1 episode", "%1 episodes", episodeCount)) : ""
    // An episode is named by its title: the series and the numbers are its second line
    readonly property string episodeLine: {
        if (type !== "Episode" || episodeNumber < 0)
            return "";
        const label = EpisodeLabel.label(seasonNumber, episodeNumber);
        return seriesName.length > 0 ? KI18n.i18nc("series name and episode label", "%1 · %2", seriesName, label) : label;
    }
    // What a screen reader says for the episode line: "S1:E3" would be spelled out
    readonly property string episodeSpoken: {
        if (episodeLine.length === 0)
            return "";
        const label = EpisodeLabel.spoken(seasonNumber, episodeNumber);
        return seriesName.length > 0 ? KI18n.i18nc("series name and episode label", "%1 · %2", seriesName, label) : label;
    }
    readonly property string secondLine: countsLine.length > 0 ? countsLine : (episodeLine.length > 0 ? episodeLine : (year > 0 ? String(year) : ""))
    // The watched share, 0 to 1: a series counts its episodes, anything else its playback position
    readonly property real progress: seriesProgress >= 0 ? seriesProgress : playedPercentage / 100
    readonly property bool inProgress: loaded && progress > 0 && progress < 1
    // A rewatch stopped halfway is in progress, not watched, as on its card
    readonly property bool watched: played && !(resumeTicks > 0)
    readonly property string description: {
        if (!loaded)
            return "";
        const parts = [];
        if (watched)
            parts.push(KI18n.i18nc("state of an item", "Played"));
        if (favorite)
            parts.push(KI18n.i18n("Favorite"));
        if (rating > 0)
            parts.push(KI18n.i18n("Rated %1 out of 10", Number(rating).toLocaleString(Qt.locale(), "f", 1)));
        if (!played && unplayedCount > 0)
            parts.push(KI18n.i18np("%1 unplayed item", "%1 unplayed items", unplayedCount));
        if (inProgress)
            parts.push(KI18n.i18np("%1 percent watched", "%1 percent watched", Math.round(progress * 100)));
        return parts.join(", ");
    }

    // Opens the card menu of the window: at the given point of the row, below it when none; from the row's menu button when one is given, below the button and never over it
    function openMenu(x, y, button) {
        if (button)
            shell?.openCardMenuFrom(button, row, itemId, type, seriesId, -1, favorite, played);
        else
            shell?.openCardMenu(row, itemId, type, seriesId, x ?? 0, y ?? row.height, -1, favorite, played);
    }

    // A click makes this row the current one and gives its list the focus, so the focus comes back to this row after Back
    function makeCurrent() {
        const view = ListView.view;
        if (!view)
            return;
        view.currentIndex = row.index;
        view.forceActiveFocus(Qt.MouseFocusReason);
    }

    onPressed: makeCurrent()

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => {
            row.makeCurrent();
            row.openMenu(eventPoint.position.x, eventPoint.position.y);
        }
    }

    padding: Kirigami.Units.smallSpacing
    Accessible.ignored: !loaded
    Accessible.checkable: selectable
    Accessible.checked: selectable && inSelection
    Accessible.name: countsLine.length > 0 ? name + ", " + countsLine : (episodeSpoken.length > 0 ? name + ", " + episodeSpoken : (year > 0 ? name + " (" + year + ")" : name))
    Accessible.description: description

    // The row paints its own background, so the style's alternating rows do not apply: the list sets `Kirigami.StyleHints.useAlternateBackgroundColor` and the odd rows take the theme's alternate colour here
    readonly property bool alternate: Kirigami.StyleHints.useAlternateBackgroundColor && index % 2 === 1

    background: Rectangle {
        readonly property bool ring: (row.highlighted || (row.visualFocus && row.focusVisible)) && (row.shell?.keyboardDriven ?? true)
        color: row.hovered ? Qt.alpha(Kirigami.Theme.highlightColor, 0.15) : (row.alternate ? Kirigami.Theme.alternateBackgroundColor : "transparent")
        radius: Kirigami.Units.cornerRadius
        border.width: ring ? 2 : 0
        border.color: Kirigami.Theme.highlightColor
    }

    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing

        Controls.CheckBox {
            objectName: "listRowSelect"
            visible: row.selectable && row.loaded
            focusPolicy: Qt.NoFocus
            checked: row.inSelection
            Accessible.name: KI18n.i18nc("@action:button %1 is an item name", "Select %1", row.name)
            // The row's click toggles the selection; the box then shows what the list holds
            onToggled: {
                row.clicked();
                checked = Qt.binding(() => row.inSelection);
            }
        }

        Rectangle {
            Layout.preferredWidth: Kirigami.Units.gridUnit * 3
            Layout.preferredHeight: Kirigami.Units.gridUnit * 4.5
            // The other of the two background colours on an alternate row, or the placeholder would melt into it
            color: row.alternate ? Kirigami.Theme.backgroundColor : Kirigami.Theme.alternateBackgroundColor
            radius: Kirigami.Units.cornerRadius
            clip: true

            Kirigami.Icon {
                anchors.centerIn: parent
                width: Kirigami.Units.iconSizes.medium
                height: width
                source: "video-x-generic"
                visible: thumb.opacity < 1
            }

            Image {
                id: thumb
                anchors.fill: parent
                // The image fades in once loaded, over the fallback icon
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
                asynchronous: true
                fillMode: Image.PreserveAspectFit
                sourceSize.width: width * Screen.devicePixelRatio
                // Only URLs built by JellyfinClient::imageUrl belong here: a raw server string must never become a source
                source: row.loaded ? row.imageUrl : ""
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0

            // Item names come from the server: plain text only
            Controls.Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                maximumLineCount: 1
                textFormat: Text.PlainText
                text: row.loaded ? row.name : ""
            }

            Controls.Label {
                Layout.fillWidth: true
                elide: Text.ElideRight
                maximumLineCount: 1
                opacity: 0.7
                textFormat: Text.PlainText
                text: row.loaded ? row.secondLine : ""
            }

            Rectangle {
                objectName: "listRowProgress"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                Layout.preferredHeight: Math.max(2, Kirigami.Units.smallSpacing / 2)
                visible: row.inProgress
                color: row.alternate ? Kirigami.Theme.backgroundColor : Kirigami.Theme.alternateBackgroundColor

                Rectangle {
                    height: parent.height
                    width: parent.width * row.progress
                    color: Kirigami.Theme.highlightColor
                }
            }
        }

        Kirigami.Icon {
            objectName: "listRowFavorite"
            Layout.preferredWidth: Kirigami.Units.iconSizes.small
            Layout.preferredHeight: Kirigami.Units.iconSizes.small
            visible: row.loaded && row.favorite
            source: "emblem-favorite"
        }

        Controls.Label {
            objectName: "listRowRating"
            visible: row.loaded && row.rating > 0
            opacity: 0.7
            textFormat: Text.PlainText
            text: row.rating.toLocaleString(Qt.locale(), "f", 1)
        }

        Kirigami.Icon {
            objectName: "listRowPlayed"
            Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
            Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
            visible: row.loaded && row.watched
            source: "checkmark-symbolic"
        }

        Controls.Label {
            objectName: "listRowUnplayed"
            visible: row.loaded && !row.played && row.unplayedCount > 0
            font.bold: true
            textFormat: Text.PlainText
            text: String(row.unplayedCount)
        }

        // The pointer and keyboard ways to the menu are the right click and the Menu key: this button is for the pointer alone
        Controls.ToolButton {
            id: listRowMenuButton
            objectName: "listRowMenuButton"
            focusPolicy: Qt.NoFocus
            visible: row.loaded
            display: Controls.AbstractButton.IconOnly
            icon.name: "overflow-menu"
            text: KI18n.i18n("More Actions")
            // The tooltip keeps the short text: a screen reader hears which item the button belongs to
            Accessible.name: KI18n.i18n("More Actions for %1", row.name)
            Controls.ToolTip.text: text
            Controls.ToolTip.visible: hovered
            Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
            onClicked: row.openMenu(0, 0, listRowMenuButton)
        }
    }
}
