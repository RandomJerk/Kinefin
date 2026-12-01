// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// Refresh Metadata… of an item, a library or the items of a selection (administrators only), with jellyfin-web's choices: what the server fetches again and whether it replaces the images it has. The window owns the one dialog, so the outcome of a refresh shows wherever the user went meanwhile
Kirigami.PromptDialog {
    id: dialog
    objectName: "refreshMetadataDialog"

    required property ConnectionController connection
    // The window: it shows the notifications
    required property var shell

    property string itemId: ""
    // The items of a selection, refreshed one after the other in place of `itemId`
    property var itemIds: []
    // A library refreshes every item in it, so it starts from the lightest choice
    property bool library: false
    property int mode: ConnectionController.RefreshMissing
    readonly property bool fullRefresh: mode !== ConnectionController.RefreshScan
    // The item of the refresh sent last, whose failure is told: the client sends one at a time
    property string requestedId: ""

    function openFor(targetId: string, isLibrary: bool): void {
        itemId = targetId;
        itemIds = [];
        library = isLibrary;
        select(isLibrary ? ConnectionController.RefreshScan : ConnectionController.RefreshMissing);
        replaceImagesBox.checked = false;
        replaceTrickplayBox.checked = false;
        open();
    }

    function openForItems(targetIds) {
        openFor("", false);
        itemIds = targetIds;
    }

    // The radio buttons are set here and not bound to `mode`: a click would break the binding
    function select(choice: int): void {
        mode = choice;
        scanButton.checked = choice === ConnectionController.RefreshScan;
        missingButton.checked = choice === ConnectionController.RefreshMissing;
        replaceAllButton.checked = choice === ConnectionController.RefreshReplaceAll;
    }

    function refresh(): void {
        // The batch tells its own outcome
        if (itemIds.length > 0) {
            if (!connection.refreshItems(itemIds, mode, fullRefresh && replaceImagesBox.checked, fullRefresh && replaceTrickplayBox.checked))
                shell.showPassiveNotification(i18n("Another change of several items is still on its way: try again when it ends"));
            close();
            return;
        }
        const sent = connection.refreshItem(itemId, mode, fullRefresh && replaceImagesBox.checked, fullRefresh && replaceTrickplayBox.checked);
        if (sent)
            requestedId = itemId;
        shell.showPassiveNotification(sent ? i18n("Metadata refresh requested") : i18n("Could not request a metadata refresh"));
        close();
    }

    title: i18nc("@title:window", "Refresh Metadata")
    preferredWidth: Kirigami.Units.gridUnit * 26
    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            objectName: "refreshMetadataConfirm"
            text: i18nc("@action:button", "Refresh")
            icon.name: "view-refresh"
            onTriggered: dialog.refresh()
        }
    ]

    onOpened: [scanButton, missingButton, replaceAllButton].find(button => button.checked)?.forceActiveFocus(Qt.PopupFocusReason)

    Controls.RadioButton {
        id: scanButton
        objectName: "refreshModeScan"
        text: i18nc("@option:radio", "Scan for new and updated files")
        onToggled: dialog.mode = ConnectionController.RefreshScan
    }
    Controls.RadioButton {
        id: missingButton
        objectName: "refreshModeMissing"
        text: i18nc("@option:radio", "Search for missing metadata")
        onToggled: dialog.mode = ConnectionController.RefreshMissing
    }
    Controls.RadioButton {
        id: replaceAllButton
        objectName: "refreshModeReplaceAll"
        text: i18nc("@option:radio", "Replace all metadata")
        onToggled: dialog.mode = ConnectionController.RefreshReplaceAll
    }
    // The server replaces images only in a full refresh
    Controls.CheckBox {
        id: replaceImagesBox
        objectName: "refreshReplaceImages"
        Layout.topMargin: Kirigami.Units.largeSpacing
        text: i18nc("@option:check", "Replace existing images")
        enabled: dialog.fullRefresh
    }
    Controls.CheckBox {
        id: replaceTrickplayBox
        objectName: "refreshReplaceTrickplay"
        text: i18nc("@option:check", "Replace existing trickplay images")
        enabled: dialog.fullRefresh
    }
    MessageBox {
        objectName: "refreshMetadataLibraryNote"
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: dialog.library
        type: Kirigami.MessageType.Information
        text: i18n("The server refreshes every item of the library: this can take a long time")
    }

    // The request was accepted when the notification said so: only a failure is told afterwards
    Connections {
        target: dialog.connection
        function onItemRefreshFinished(itemId, ok, status) {
            if (itemId !== dialog.requestedId)
                return;
            dialog.requestedId = "";
            if (!ok)
                dialog.shell.showPassiveNotification(i18n("The metadata refresh failed"));
        }
    }
}
