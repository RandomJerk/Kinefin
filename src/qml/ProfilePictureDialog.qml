// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.ki18n
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.components as Components

// The picture of the signed-in user on the server, opened from the pencil of its tile on the users page. A change applies at once. Removing asks first, in a box of this dialog: a dialog never opens over a dialog. The dialog cannot be closed while a write is under way, so its outcome is never lost
Kirigami.Dialog {
    id: dialog
    objectName: "profilePictureDialogContent"

    required property ConnectionController connection

    // The signed-in user among the saved ones, as the picker finds it: its `imageUrl` is built by JellyfinClient::userImageUrl and follows each new picture
    readonly property var currentUser: connection.users.find(user => user.id === connection.currentUserId) ?? null
    readonly property bool hasPicture: !!currentUser && currentUser.imageUrl.toString().length > 0
    // "upload" or "delete" while a picture write is on its way, else empty
    property string pictureWrite: ""
    readonly property bool busy: pictureWrite.length > 0
    // Remove Picture… was chosen and its question is on screen
    property bool confirmingRemove: false
    // The question disables the two buttons: the keyboard goes to the question, and back to Remove Picture… after the answer
    onConfirmingRemoveChanged: {
        if (confirmingRemove)
            removeConfirm.forceActiveFocus(Qt.TabFocusReason);
        else if (removePictureButton.visible && opened)
            removePictureButton.forceActiveFocus(Qt.TabFocusReason);
    }
    property string pictureError: ""

    function uploadPicture(file) {
        pictureError = "";
        if (connection.uploadUserImage(file))
            pictureWrite = "upload";
        else
            pictureError = KI18n.i18n("Choose a JPEG, PNG, or WebP image of at most 20 MiB");
    }

    function removePicture() {
        confirmingRemove = false;
        pictureError = "";
        if (connection.deleteUserImage())
            pictureWrite = "delete";
        else
            pictureError = KI18n.i18n("The picture could not be removed");
    }

    title: KI18n.i18nc("@title:window", "Change Picture")
    preferredWidth: Kirigami.Units.gridUnit * 16
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    // The write in flight keeps the dialog open (Close and the title bar's button wait too): its outcome would reach nobody
    closePolicy: busy ? QQC2.Popup.NoAutoClose : QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnReleaseOutside
    standardButtons: Kirigami.Dialog.Close
    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: {
            if (!dialog.busy)
                dialog.close();
        }
    }

    // `pictureWrite` is not reset here: the dialog cannot close while a write is pending, and its outcome resets it
    onAboutToShow: {
        confirmingRemove = false;
        pictureError = "";
    }
    onBusyChanged: {
        const closeButton = standardButton(Kirigami.Dialog.Close);
        if (closeButton)
            closeButton.enabled = !busy;
    }

    Connections {
        target: dialog.connection
        function onUserImageChanged() {
            dialog.pictureWrite = "";
        }
        function onUserImageChangeFailed() {
            dialog.pictureError = dialog.pictureWrite === "delete" ? KI18n.i18n("The picture could not be removed") : KI18n.i18n("The server did not accept the picture");
            dialog.pictureWrite = "";
        }
    }

    FileDialog {
        id: pictureDialog
        objectName: "profilePictureFileDialog"
        title: KI18n.i18nc("@title:window", "Choose Picture")
        nameFilters: [KI18n.i18n("Images (*.jpg *.jpeg *.png *.webp)")]
        onAccepted: dialog.uploadPicture(selectedFile)
    }

    // The padding of a PromptDialog's content
    Kirigami.Padding {
        padding: Kirigami.Units.largeSpacing
        bottomPadding: (dialog.footer as T.Control)?.padding === 0 ? Kirigami.Units.largeSpacing : 0

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing

            // Room above and below the picture, which stands alone at the top
            Item {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Kirigami.Units.largeSpacing
                Layout.bottomMargin: Kirigami.Units.largeSpacing
                Layout.preferredWidth: Kirigami.Units.gridUnit * 6
                Layout.preferredHeight: Kirigami.Units.gridUnit * 6

                Components.Avatar {
                    objectName: "profileAvatar"
                    anchors.fill: parent
                    // The user name is server text, plain here
                    Accessible.name: dialog.connection.currentUserName
                    name: dialog.connection.currentUserName
                    // Only URLs built by JellyfinClient::userImageUrl belong here: a raw server string must never become a source
                    source: dialog.currentUser?.imageUrl ?? ""
                    // The image is decoded at the size it shows
                    sourceSize.width: width * Screen.devicePixelRatio
                    sourceSize.height: height * Screen.devicePixelRatio
                }
                // Over the picture while a write runs: the dialog keeps its height and the picture stays centred
                QQC2.BusyIndicator {
                    objectName: "profilePictureBusy"
                    anchors.centerIn: parent
                    visible: dialog.busy
                    running: visible
                    Accessible.name: dialog.pictureWrite === "delete" ? KI18n.i18n("Removing the picture…") : KI18n.i18n("Sending the picture…")
                }
            }
            // One under the other, across the dialog
            ColumnLayout {
                Layout.alignment: Qt.AlignHCenter
                spacing: Kirigami.Units.smallSpacing

                QQC2.Button {
                    objectName: "profileChoosePicture"
                    Layout.fillWidth: true
                    text: KI18n.i18n("Choose Picture…")
                    icon.name: "document-open"
                    enabled: !dialog.busy && !dialog.confirmingRemove
                    onClicked: pictureDialog.open()
                }
                QQC2.Button {
                    id: removePictureButton
                    objectName: "profileRemovePicture"
                    Layout.fillWidth: true
                    text: KI18n.i18n("Remove Picture…")
                    icon.name: "edit-delete"
                    visible: dialog.hasPicture
                    enabled: !dialog.busy && !dialog.confirmingRemove
                    onClicked: {
                        dialog.pictureError = "";
                        dialog.confirmingRemove = true;
                    }
                }
            }
            MessageBox {
                id: removeConfirm
                objectName: "profileRemoveConfirm"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: dialog.confirmingRemove
                type: Kirigami.MessageType.Warning
                text: KI18n.i18n("Remove your picture from the server? No Jellyfin app shows it any more")
                actions: [
                    Kirigami.Action {
                        objectName: "confirmRemovePicture"
                        text: KI18n.i18nc("@action:button", "Remove")
                        icon.name: "edit-delete"
                        onTriggered: dialog.removePicture()
                    },
                    Kirigami.Action {
                        objectName: "cancelRemovePicture"
                        text: KI18n.i18nc("@action:button", "Cancel")
                        icon.name: "dialog-cancel"
                        onTriggered: dialog.confirmingRemove = false
                    }
                ]
            }
            MessageBox {
                objectName: "profilePictureError"
                Layout.fillWidth: true
                visible: dialog.pictureError.length > 0
                type: Kirigami.MessageType.Error
                text: dialog.pictureError
            }
        }
    }
}
