// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.components as Components
import org.kde.kirigamiaddons.formcard as FormCard

// The Profile entry of Settings: the signed-in user's picture and password on the server. A change applies at once, outside the draft of the User entry, and the fields keep no password after an answer
ColumnLayout {
    id: root
    objectName: "profileSettings"

    required property ConnectionController connection

    // The signed-in user among the saved ones, as the rail finds it: its `imageUrl` is built by JellyfinClient::userImageUrl and follows each new picture
    readonly property var currentUser: connection.users.find(user => user.id === connection.currentUserId) ?? null
    readonly property bool hasPicture: !!currentUser && currentUser.imageUrl.toString().length > 0
    // "upload" or "delete" while a picture write is on its way, else empty
    property string pictureWrite: ""
    property string pictureError: ""
    readonly property bool administrator: connection.currentUserIsAdministrator
    readonly property bool asksCurrent: connection.currentUserHasPassword
    readonly property bool mismatch: confirmField.text.length > 0 && confirmField.text !== newField.text
    // The server refuses an administrator without a password
    readonly property bool emptyForAdministrator: administrator && newField.text.length === 0 && (currentField.text.length > 0 || confirmField.text.length > 0)
    // The server takes an empty new password as no password at all
    readonly property bool removesPassword: !administrator && asksCurrent && currentField.text.length > 0 && newField.text.length === 0 && confirmField.text.length === 0
    readonly property bool canChange: !busy && newField.text === confirmField.text && (!asksCurrent || currentField.text.length > 0) && (!administrator || newField.text.length > 0) && (newField.text.length > 0 || currentField.text.length > 0)
    property bool busy: false
    property string resultText: ""
    property int resultType: Kirigami.MessageType.Positive

    function uploadPicture(file) {
        pictureError = "";
        if (connection.uploadUserImage(file))
            pictureWrite = "upload";
        else
            pictureError = i18n("Choose a JPEG, PNG or WebP image of at most 20 MiB");
    }

    function removePicture() {
        pictureError = "";
        if (connection.deleteUserImage())
            pictureWrite = "delete";
        else
            pictureError = i18n("The picture could not be removed");
    }

    function changePassword() {
        if (!canChange)
            return;
        resultText = "";
        busy = connection.changePassword(asksCurrent ? currentField.text : "", newField.text);
        if (!busy)
            failed(0);
    }

    function clearFields() {
        currentField.text = "";
        newField.text = "";
        confirmField.text = "";
    }

    function failed(status) {
        busy = false;
        clearFields();
        resultType = Kirigami.MessageType.Error;
        resultText = status === 403 ? i18n("The current password is wrong. Too many wrong attempts can disable the account") : i18n("The password could not be changed: check the connection to the server and try again");
    }

    spacing: 0

    Connections {
        target: root.connection
        function onPasswordChanged() {
            root.busy = false;
            root.clearFields();
            root.resultType = Kirigami.MessageType.Positive;
            root.resultText = i18n("Password changed. Other devices signed in as %1 have to sign in again", root.connection.currentUserName);
        }
        function onPasswordChangeFailed(status) {
            root.failed(status);
        }
        function onUserImageChanged() {
            root.pictureWrite = "";
        }
        function onUserImageChangeFailed() {
            root.pictureError = root.pictureWrite === "delete" ? i18n("The picture could not be removed") : i18n("The server did not accept the picture");
            root.pictureWrite = "";
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Picture")
    }
    FormCard.FormCard {
        Layout.fillWidth: true

        FormCard.AbstractFormDelegate {
            background: null
            focusPolicy: Qt.NoFocus
            contentItem: RowLayout {
                spacing: Kirigami.Units.largeSpacing

                Components.Avatar {
                    objectName: "profileAvatar"
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 4
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 4
                    // The entry names the user to a screen reader
                    Accessible.ignored: true
                    name: root.connection.currentUserName
                    // Only URLs built by JellyfinClient::userImageUrl belong here: a raw server string must never become a source
                    source: root.currentUser?.imageUrl ?? ""
                    // The image is decoded at the size it shows
                    sourceSize.width: width * Screen.devicePixelRatio
                    sourceSize.height: height * Screen.devicePixelRatio
                }
                Controls.BusyIndicator {
                    objectName: "profilePictureBusy"
                    visible: root.pictureWrite.length > 0
                    running: visible
                }
                Item {
                    Layout.fillWidth: true
                }
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "profileChoosePicture"
            text: i18n("Choose Picture…")
            icon.name: "document-open"
            enabled: root.pictureWrite.length === 0
            onClicked: pictureDialog.open()
        }
        FormCard.FormDelegateSeparator {
            visible: root.hasPicture
        }
        FormCard.FormButtonDelegate {
            objectName: "profileRemovePicture"
            text: i18n("Remove Picture…")
            icon.name: "edit-delete"
            visible: root.hasPicture
            enabled: root.pictureWrite.length === 0
            onClicked: removeDialog.open()
        }
    }
    MessageBox {
        objectName: "profilePictureError"
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: root.pictureError.length > 0
        type: Kirigami.MessageType.Error
        text: root.pictureError
    }

    FileDialog {
        id: pictureDialog
        objectName: "profilePictureFileDialog"
        title: i18nc("@title:window", "Choose Picture")
        nameFilters: [i18n("Images (*.jpg *.jpeg *.png *.webp)")]
        onAccepted: root.uploadPicture(selectedFile)
    }

    Kirigami.PromptDialog {
        id: removeDialog
        objectName: "removePictureDialog"

        title: i18nc("@title:window", "Remove Picture")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                objectName: "confirmRemovePicture"
                text: i18nc("@action:button", "Remove")
                icon.name: "edit-delete"
                onTriggered: {
                    removeDialog.close();
                    root.removePicture();
                }
            }
        ]

        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: i18n("Your picture is removed from the server and no Jellyfin app shows it any more")
        }
    }

    FormCard.FormHeader {
        title: i18nc("@title:group", "Password")
    }
    FormCard.FormCard {
        Layout.fillWidth: true

        FormCard.FormPasswordFieldDelegate {
            id: currentField
            objectName: "profileCurrentPassword"
            visible: root.asksCurrent
            enabled: !root.busy
            label: i18n("Current Password")
        }
        FormCard.FormDelegateSeparator {
            visible: root.asksCurrent
        }
        FormCard.FormPasswordFieldDelegate {
            id: newField
            objectName: "profileNewPassword"
            enabled: !root.busy
            label: i18n("New Password")
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormPasswordFieldDelegate {
            id: confirmField
            objectName: "profileConfirmPassword"
            enabled: !root.busy
            label: i18n("Confirm New Password")
            onAccepted: root.changePassword()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "profileChangePassword"
            text: i18n("Change Password")
            icon.name: "lock"
            enabled: root.canChange
            onClicked: root.changePassword()
        }
    }

    MessageBox {
        objectName: "profilePasswordWarning"
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: root.mismatch || root.emptyForAdministrator || root.removesPassword
        type: Kirigami.MessageType.Warning
        text: root.mismatch ? i18n("The new passwords do not match") : (root.emptyForAdministrator ? i18n("An administrator account needs a password") : i18n("Leaving the new password empty removes the password"))
    }
    MessageBox {
        objectName: "profilePasswordResult"
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: root.resultText.length > 0
        type: root.resultType
        text: root.resultText
    }
}
