// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The foot of a library list in the Select mode: how many items are selected, Select All, the actions that suit every item of the selection (one that does not suit an item of it is hidden; all wait for a selection and for the change of several items on its way) and the way out of the mode. It shows no server text
Controls.ToolBar {
    id: bar
    objectName: "selectionBar"

    required property ConnectionController connection
    required property LibraryItemsModel list
    // The window: it opens the pickers and the Refresh Metadata dialog and shows the notifications
    required property var shell

    signal exitRequested
    // Select All left items out at the selection's cap
    signal selectionCapped

    readonly property int count: list ? list.selectedCount : 0
    readonly property var types: list ? list.selectedTypes : []
    readonly property bool ready: count > 0 && !connection.bulk.busy
    // The most items Group Versions joins: MaxMergeVersions of the client, which refuses more; the notification of the action names it
    readonly property int maxVersions: 8
    readonly property bool groupable: count >= 2 && count <= maxVersions
    // A Group Versions sent from this bar has no answer yet: its success ends the Select mode and reads the list again
    property bool grouping: false

    // Whether every item of the selection is of one of `kinds`
    function allOf(kinds) {
        return types.every(type => kinds.indexOf(type) >= 0);
    }
    // A batch refused at once: another one is on its way
    function run(sent) {
        if (!sent)
            shell.showPassiveNotification(KI18n.i18n("Another change of several items is still on its way: try again when it ends"));
    }

    position: Controls.ToolBar.Footer

    RowLayout {
        anchors.fill: parent
        spacing: Kirigami.Units.largeSpacing

        Controls.Label {
            objectName: "selectionCount"
            Layout.leftMargin: Kirigami.Units.largeSpacing
            textFormat: Text.PlainText
            text: bar.count > 0 ? KI18n.i18np("%1 item selected", "%1 items selected", bar.count) : KI18n.i18n("No items selected")
        }

        Kirigami.ActionToolBar {
            objectName: "selectionToolbar"
            Layout.fillWidth: true
            alignment: Qt.AlignRight

            actions: [
                Kirigami.Action {
                    objectName: "selectionSelectAll"
                    text: KI18n.i18nc("@action:intoolbar", "Select All")
                    icon.name: "edit-select-all"
                    enabled: !bar.connection.bulk.busy
                    onTriggered: {
                        if (!bar.list.selectAll())
                            bar.selectionCapped();
                    }
                },
                // The kinds the card menu adds to a playlist: a folder would bring its own copies of the videos
                Kirigami.Action {
                    objectName: "selectionAddToPlaylist"
                    text: KI18n.i18nc("@action:inmenu", "Add to Playlist…")
                    icon.name: "media-playlist-append"
                    visible: bar.allOf(["Movie", "Episode", "Video"])
                    enabled: bar.ready && !bar.connection.playlists.writing
                    onTriggered: bar.shell.addSelectionToPlaylist(bar.list.selectedIds())
                },
                Kirigami.Action {
                    objectName: "selectionAddToCollection"
                    text: KI18n.i18nc("@action:inmenu", "Add to Collection…")
                    icon.name: "folder-new"
                    visible: bar.connection.currentUserCanManageCollections && bar.allOf(["Movie", "Series"])
                    enabled: bar.ready
                    onTriggered: bar.shell.addSelectionToCollection(bar.list.selectedIds())
                },
                Kirigami.Action {
                    objectName: "selectionMarkWatched"
                    text: KI18n.i18n("Mark as Watched")
                    icon.name: "checkmark-symbolic"
                    visible: bar.allOf(["Movie", "Episode", "Video", "Series", "Season"])
                    enabled: bar.ready
                    onTriggered: bar.run(bar.connection.bulk.setPlayed(bar.list.selectedIds(), true))
                },
                Kirigami.Action {
                    objectName: "selectionMarkUnwatched"
                    text: KI18n.i18n("Mark as Unwatched")
                    icon.name: "view-hidden"
                    visible: bar.allOf(["Movie", "Episode", "Video", "Series", "Season"])
                    enabled: bar.ready
                    onTriggered: bar.run(bar.connection.bulk.setPlayed(bar.list.selectedIds(), false))
                },
                Kirigami.Action {
                    objectName: "selectionAddFavorites"
                    text: KI18n.i18n("Add to Favorites")
                    icon.name: "non-starred-symbolic"
                    visible: bar.allOf(["Movie", "Series", "Season", "Episode", "BoxSet", "Video"])
                    enabled: bar.ready
                    onTriggered: bar.run(bar.connection.bulk.setFavorite(bar.list.selectedIds(), true))
                },
                Kirigami.Action {
                    objectName: "selectionRemoveFavorites"
                    text: KI18n.i18n("Remove from Favorites")
                    icon.name: "starred-symbolic"
                    visible: bar.allOf(["Movie", "Series", "Season", "Episode", "BoxSet", "Video"])
                    enabled: bar.ready
                    onTriggered: bar.run(bar.connection.bulk.setFavorite(bar.list.selectedIds(), false))
                },
                Kirigami.Action {
                    objectName: "selectionRefresh"
                    text: KI18n.i18n("Refresh Metadata…")
                    icon.name: "view-refresh"
                    visible: bar.connection.currentUserIsAdministrator
                    enabled: bar.ready
                    onTriggered: bar.shell.refreshSelection(bar.list.selectedIds())
                },
                // Items of one kind that has versions: a movie does not become a version of an episode. A count out of range leaves it enabled to say the range, which a disabled button could not show
                Kirigami.Action {
                    objectName: "selectionGroupVersions"
                    text: KI18n.i18n("Group Versions…")
                    icon.name: "object-group"
                    visible: bar.connection.currentUserIsAdministrator && bar.types.length === 1
                             && ["Movie", "Episode", "Video"].indexOf(bar.types[0]) >= 0
                    enabled: bar.ready && !bar.grouping
                    onTriggered: {
                        if (bar.groupable)
                            groupVersionsDialog.open();
                        else
                            bar.shell.showPassiveNotification(KI18n.i18n("Select between 2 and 8 items to group them as versions"));
                    }
                }
            ]
        }

        Controls.ToolButton {
            objectName: "selectionExit"
            Layout.rightMargin: Kirigami.Units.largeSpacing
            text: KI18n.i18nc("@action:button", "Exit Selection Mode")
            icon.name: "window-close"
            onClicked: bar.exitRequested()
        }
    }

    // The window tells the outcome wherever the user went meanwhile; the bar ends the Select mode after a success
    Connections {
        target: bar.connection
        function onVersionsMerged(itemIds) {
            if (!bar.grouping)
                return;
            bar.grouping = false;
            bar.list?.reload();
            bar.exitRequested();
        }
        function onVersionsMergeFailed(itemIds, status) {
            bar.grouping = false;
        }
        // A session that ends drops the write without an answer
        function onStateChanged() {
            bar.grouping = false;
        }
    }

    Kirigami.PromptDialog {
        id: groupVersionsDialog
        objectName: "groupVersionsDialog"

        // The selection as the dialog opened: what Group joins
        property var itemIds: []

        function confirm() {
            close();
            if (bar.connection.mergeVersions(itemIds))
                bar.grouping = true;
            else
                bar.shell.showPassiveNotification(KI18n.i18n("The versions could not be grouped: wait for the changes on their way and try again"));
        }

        title: KI18n.i18n("Group Versions")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                objectName: "groupVersionsConfirm"
                text: KI18n.i18nc("@action:button", "Group")
                icon.name: "object-group"
                onTriggered: groupVersionsDialog.confirm()
            }
        ]
        onAboutToShow: itemIds = bar.list ? bar.list.selectedIds() : []

        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: KI18n.i18np("Group the selected item into one item with several versions? Split Versions on its page separates them again", "Group the %1 selected items into one item with several versions? Split Versions on its page separates them again", groupVersionsDialog.itemIds.length)
        }
    }
}
