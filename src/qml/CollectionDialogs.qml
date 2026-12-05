// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The collection dialogs of the window: the Add to Collection picker, the name of a new collection holding the items, and the confirmation of Remove from Collection…: one item goes through the connection's own calls, which tell their outcome here, and the items of a selection through its batch, which tells its own
Item {
    id: root

    required property ConnectionController connection
    // The window: it shows the notifications
    required property var shell

    readonly property bool anyOpen: nameDialog.visible || addDialog.visible || removeDialog.visible

    // `itemName` fills the name of a new collection, empty for a selection
    function addTo(itemIds, itemName) {
        if (anyOpen)
            return;
        addDialog.itemIds = itemIds;
        addDialog.itemName = itemName;
        addDialog.open();
    }

    function confirmRemove(itemId, collectionId) {
        if (anyOpen)
            return;
        removeDialog.itemId = itemId;
        removeDialog.collectionId = collectionId;
        removeDialog.open();
    }

    function openNameDialog(itemIds, itemName) {
        nameDialog.itemIds = itemIds;
        nameField.text = itemName;
        nameDialog.open();
    }

    Kirigami.PromptDialog {
        id: nameDialog
        objectName: "collectionNameDialog"

        property var itemIds: []
        readonly property string newName: nameField.text.trim()
        readonly property bool acceptable: newName.length > 0

        function accept() {
            if (!acceptable)
                return;
            if (itemIds.length > 1) {
                if (!root.connection.bulk.createCollection(newName, itemIds)) {
                    root.shell.showPassiveNotification(KI18n.i18n("Another change of several items is still on its way: try again when it ends"));
                    return;
                }
            } else if (!root.connection.createCollection(newName, itemIds[0] ?? "")) {
                root.shell.showPassiveNotification(KI18n.i18n("The collection could not be created: wait for the changes on their way and try again"));
                return;
            }
            close();
        }

        title: KI18n.i18nc("@title:window", "New Collection")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: KI18n.i18nc("@action:button", "Create")
                icon.name: "list-add"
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
            objectName: "collectionNameField"
            Layout.fillWidth: true
            maximumLength: 128
            Accessible.name: KI18n.i18nc("@label:textbox", "Name")
            onAccepted: nameDialog.accept()
        }
        MessageBox {
            objectName: "collectionNameInvalid"
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            visible: nameField.text.length > 0 && nameDialog.newName.length === 0
            type: Kirigami.MessageType.Warning
            text: KI18n.i18n("The name needs at least one visible character")
        }
    }

    Kirigami.PromptDialog {
        id: removeDialog
        objectName: "removeFromCollectionDialog"

        property string itemId: ""
        property string collectionId: ""

        title: KI18n.i18n("Remove from Collection")
        subtitle: KI18n.i18n("Remove this item from the collection? It stays in the library")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                objectName: "removeFromCollectionConfirm"
                text: KI18n.i18nc("@action:button", "Remove")
                icon.name: "edit-delete-remove"
                onTriggered: {
                    removeDialog.close();
                    if (!root.connection.removeFromCollection(removeDialog.collectionId, [removeDialog.itemId]))
                        root.shell.showPassiveNotification(KI18n.i18n("The item could not be removed from the collection: wait for the changes on their way and try again"));
                }
            }
        ]
    }

    AddToCollectionDialog {
        id: addDialog
        connection: root.connection
        shell: root.shell
        maximumWidth: Math.min(Kirigami.Units.gridUnit * 26, root.shell.width - Kirigami.Units.largeSpacing * 2)
        onNewCollectionRequested: (itemIds, itemName) => root.openNameDialog(itemIds, itemName)
    }

    Connections {
        target: root.connection
        function onCollectionCreated(collectionId, name) {
            root.shell.showPassiveNotification(KI18n.i18n("Added to the new collection"));
        }
        function onCollectionCreateFailed(status) {
            if (status === 403)
                root.shell.showPassiveNotification(KI18n.i18n("The server did not allow the creation of collections"));
            else
                root.shell.showPassiveNotification(KI18n.i18n("The collection could not be created: check the connection to the server and try again"));
        }
        function onCollectionItemsAdded(collectionId, itemIds) {
            root.shell.showPassiveNotification(KI18n.i18n("Added to the collection"));
        }
        function onCollectionItemsAddFailed(collectionId, itemIds, status) {
            if (status === 403)
                root.shell.showPassiveNotification(KI18n.i18n("The server did not allow changes to collections"));
            else
                root.shell.showPassiveNotification(KI18n.i18n("The item could not be added to the collection: check the connection to the server and try again"));
        }
        function onCollectionItemsRemoved(collectionId, itemIds) {
            root.shell.showPassiveNotification(KI18n.i18n("Removed from the collection"));
        }
        function onCollectionItemsRemoveFailed(collectionId, itemIds, status) {
            if (status === 403)
                root.shell.showPassiveNotification(KI18n.i18n("The server did not allow changes to collections"));
            else
                root.shell.showPassiveNotification(KI18n.i18n("The item could not be removed from the collection: check the connection to the server and try again"));
        }
    }
}
