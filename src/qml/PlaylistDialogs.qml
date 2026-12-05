// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The dialogs of the playlists, one set for the window: the name of a new or renamed playlist, the delete question and the Add to Playlist picker (the card menu, the details page, the library menus and the playlist pages open them). The answers come back through PlaylistsController; neither the dialogs nor the notifications quote a playlist name
Item {
    id: root

    required property ConnectionController connection
    // The window: it shows the notifications
    required property var shell

    readonly property PlaylistsController playlists: connection.playlists
    // A second request while one dialog is open (F2 again) would reset what it holds
    readonly property bool anyOpen: nameDialog.visible || deleteDialog.visible || addDialog.visible
    // The picker opened last was for the items of a selection: the outcome of the add counts them (one add goes at a time)
    property bool addingSelection: false

    // `name` fills the field, empty when the caller does not know it
    function rename(playlistId, name) {
        if (!anyOpen)
            openNameDialog(false, playlistId, name ?? "", [], "");
    }

    // A new playlist holding `itemIds` (an empty list for an empty playlist)
    function create(itemIds) {
        if (!anyOpen)
            openNameDialog(true, "", "", itemIds, "");
    }

    function askDelete(playlistId) {
        if (anyOpen)
            return;
        deleteDialog.playlistId = playlistId;
        deleteDialog.open();
    }

    // The picker of the playlist `itemId` goes into, or with `library` set the videos of the library `itemId`
    function addTo(itemId, library) {
        if (anyOpen)
            return;
        addDialog.itemId = itemId;
        addDialog.itemIds = [];
        addDialog.library = library;
        addingSelection = false;
        addDialog.open();
    }

    // The picker of the playlist the items of a selection go into
    function addItems(itemIds) {
        if (anyOpen)
            return;
        addDialog.itemId = "";
        addDialog.itemIds = itemIds;
        addDialog.library = false;
        addingSelection = true;
        addDialog.open();
    }

    // `libraryId`: a new playlist the videos of that library go into once it exists
    function openNameDialog(creating, playlistId, name, itemIds, libraryId) {
        nameDialog.creating = creating;
        nameDialog.playlistId = playlistId;
        nameDialog.originalName = name;
        nameDialog.itemIds = itemIds;
        nameDialog.libraryId = libraryId;
        nameField.text = name;
        nameDialog.open();
    }

    Kirigami.PromptDialog {
        id: nameDialog
        objectName: "playlistNameDialog"

        // A new playlist, else a rename of `playlistId`
        property bool creating: false
        property string playlistId: ""
        property string originalName: ""
        property var itemIds: []
        property string libraryId: ""
        readonly property string newName: root.playlists.validName(nameField.text)
        readonly property bool acceptable: newName.length > 0 && (creating || newName !== originalName) && !root.playlists.writing

        function accept() {
            if (!acceptable)
                return;
            close();
            // Refused at once: a write of the playlist is already on its way, or the session is gone. Several items go in after the create, which carries at most one write's worth
            if (creating && !(libraryId.length > 0 ? root.playlists.createWithLibrary(nameField.text, libraryId) : itemIds.length > 1 ? root.playlists.createWithItems(nameField.text, itemIds) : root.playlists.create(nameField.text, itemIds)))
                root.shell.showPassiveNotification(KI18n.i18n("The playlist could not be created: wait for the changes on their way and try again"));
            else if (!creating && !root.playlists.rename(playlistId, nameField.text))
                root.shell.showPassiveNotification(KI18n.i18n("The playlist could not be renamed: wait for the changes on their way and try again"));
        }

        title: creating ? KI18n.i18nc("@title:window", "New Playlist") : KI18n.i18nc("@title:window", "Rename Playlist")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: nameDialog.creating ? KI18n.i18nc("@action:button", "Create") : KI18n.i18nc("@action:button", "Rename")
                icon.name: nameDialog.creating ? "list-add" : "edit-rename"
                enabled: nameDialog.acceptable
                onTriggered: nameDialog.accept()
            }
        ]
        onOpened: {
            nameField.forceActiveFocus(Qt.PopupFocusReason);
            nameField.selectAll();
        }

        Controls.Label {
            Layout.fillWidth: true
            text: KI18n.i18nc("@label:textbox", "Name:")
        }
        // Server text in an editable field: a TextField shows it as plain text
        Controls.TextField {
            id: nameField
            objectName: "playlistNameField"
            Layout.fillWidth: true
            maximumLength: root.playlists.maxNameLength
            Accessible.name: KI18n.i18nc("@label:textbox", "Name")
            onAccepted: nameDialog.accept()
        }
        // Text that is only spaces or invisible characters
        MessageBox {
            objectName: "playlistNameInvalid"
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            visible: nameField.text.length > 0 && nameDialog.newName.length === 0
            type: Kirigami.MessageType.Warning
            text: KI18n.i18n("The name needs at least one visible character")
        }
    }

    Kirigami.PromptDialog {
        id: deleteDialog
        objectName: "deletePlaylistDialog"

        property string playlistId: ""

        function confirm() {
            close();
            if (!root.playlists.deletePlaylist(playlistId))
                root.shell.showPassiveNotification(KI18n.i18n("The playlist could not be deleted: wait for the changes on their way and try again"));
        }

        title: KI18n.i18nc("@title:window", "Delete Playlist")
        subtitle: KI18n.i18n("Delete this playlist from the server? The videos in it stay in the library")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: KI18n.i18nc("@action:button", "Delete")
                icon.name: "edit-delete"
                enabled: !root.playlists.writing
                onTriggered: deleteDialog.confirm()
            }
        ]
    }

    AddToPlaylistDialog {
        id: addDialog
        connection: root.connection
        shell: root.shell
        maximumWidth: Math.min(Kirigami.Units.gridUnit * 26, root.shell.width - Kirigami.Units.largeSpacing * 2)
        // The picker gives way to the name of the new playlist, which then holds the item or the items of a selection, or the videos of the library once it exists
        onNewPlaylistRequested: (itemId, library) => root.openNameDialog(true, "", "", library ? [] : (addDialog.itemIds.length > 0 ? addDialog.itemIds : [itemId]), library ? itemId : "")
    }

    Connections {
        target: root.playlists
        function onRenameFailed(playlistId, forbidden) {
            root.shell.showPassiveNotification(forbidden ? KI18n.i18n("Missing permission to change this playlist") : KI18n.i18n("The playlist could not be renamed: check the connection to the server and try again"));
        }
        function onDeleteFailed(playlistId, forbidden) {
            root.shell.showPassiveNotification(forbidden ? KI18n.i18n("Missing permission to delete this playlist") : KI18n.i18n("The playlist could not be deleted: check the connection to the server and try again"));
        }
        // An empty playlist shows up in the list; one made from an item has no other sign of it
        function onCreated(playlistId, withItems) {
            if (withItems)
                root.shell.showPassiveNotification(KI18n.i18n("Added to the new playlist"));
        }
        function onCreateFailed(forbidden) {
            root.shell.showPassiveNotification(forbidden ? KI18n.i18n("Missing permission to create playlists") : KI18n.i18n("The playlist could not be created: check the connection to the server and try again"));
        }
        function onAdded(playlistId, count) {
            if (root.addingSelection)
                root.shell.showPassiveNotification(KI18n.i18np("Added %1 item to the playlist", "Added %1 items to the playlist", count));
            else
                root.shell.showPassiveNotification(KI18n.i18n("Added to the playlist"));
        }
        function onAlreadyInPlaylist(playlistId) {
            root.shell.showPassiveNotification(root.addingSelection ? KI18n.i18n("Every selected item is already in the playlist") : KI18n.i18n("Already in the playlist"));
        }
        function onLibraryAdded(playlistId, count, listed, capped) {
            if (listed === 0)
                root.shell.showPassiveNotification(KI18n.i18n("The library holds no videos to add"));
            else if (capped)
                root.shell.showPassiveNotification(KI18n.i18np("The playlist holds the first video of the library: the others were not added", "The playlist holds the first %1 videos of the library: the others were not added", listed));
            else if (count === 0)
                root.shell.showPassiveNotification(KI18n.i18n("The playlist already holds every video of the library"));
            else
                root.shell.showPassiveNotification(KI18n.i18np("%1 video of the library was added to the playlist", "%1 videos of the library were added to the playlist", count));
        }
        function onAddBusy(playlistId, library) {
            if (library)
                root.shell.showPassiveNotification(KI18n.i18n("The library could not be added to the playlist: wait for the changes on their way and try again"));
            else if (root.addingSelection)
                root.shell.showPassiveNotification(KI18n.i18n("The selected items could not be added to the playlist: wait for the changes on their way and try again"));
            else
                root.shell.showPassiveNotification(KI18n.i18n("The video could not be added to the playlist: wait for the changes on their way and try again"));
        }
        function onAddTooLarge(playlistId, library) {
            root.shell.showPassiveNotification(KI18n.i18n("This playlist is too large to check for duplicates, so nothing was added"));
        }
        function onAddFailed(playlistId, forbidden, library) {
            if (forbidden)
                root.shell.showPassiveNotification(KI18n.i18n("Missing permission to change this playlist"));
            else if (library)
                root.shell.showPassiveNotification(KI18n.i18n("The library could not be added to the playlist: check the connection to the server and try again"));
            else if (root.addingSelection)
                root.shell.showPassiveNotification(KI18n.i18n("The selected items could not be added to the playlist: check the connection to the server and try again"));
            else
                root.shell.showPassiveNotification(KI18n.i18n("The video could not be added to the playlist: check the connection to the server and try again"));
        }
    }
}
