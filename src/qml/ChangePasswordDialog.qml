// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The password of the signed-in user on the server, opened from the menu of its tile on the users page. After a change the controller signs this account out of the device and asks for the new password, so the fields keep nothing and the owner says so in a notification, from the controller's signal: the dialog cannot be closed while the request is under way, and its outcome reaches the owner whatever the state of the dialog
Kirigami.Dialog {
    id: dialog
    objectName: "changePasswordDialogContent"

    required property ConnectionController connection

    readonly property bool administrator: connection.currentUserIsAdministrator
    readonly property bool asksCurrent: connection.currentUserHasPassword
    readonly property bool mismatch: confirmField.text.length > 0 && confirmField.text !== newField.text
    // The server refuses an administrator without a password
    readonly property bool emptyForAdministrator: administrator && newField.text.length === 0 && (currentField.text.length > 0 || confirmField.text.length > 0)
    // The server takes an empty new password as no password at all
    readonly property bool removesPassword: !administrator && asksCurrent && currentField.text.length > 0 && newField.text.length === 0 && confirmField.text.length === 0
    readonly property bool canChange: !busy && newField.text === confirmField.text && (!asksCurrent || currentField.text.length > 0) && (!administrator || newField.text.length > 0) && (newField.text.length > 0 || currentField.text.length > 0)
    property bool busy: false
    property string errorText: ""

    function change() {
        if (!canChange)
            return;
        errorText = "";
        busy = connection.changePassword(asksCurrent ? currentField.text : "", newField.text);
        if (!busy)
            fail(0);
    }

    // A field also hides its text again, so that the next password is not typed in the clear
    function clearFields() {
        for (const field of [currentField, newField, confirmField]) {
            field.text = "";
            field.showPassword = false;
        }
    }

    function focusFirstField() {
        (asksCurrent ? currentField : newField).forceActiveFocus(Qt.PopupFocusReason);
    }

    function fail(status) {
        busy = false;
        clearFields();
        errorText = status === 403 ? KI18n.i18n("The current password is wrong. Too many wrong attempts can disable the account") : KI18n.i18n("The password could not be changed: check the connection to the server and try again");
        // The fields were disabled while the request ran, and a disabled field gives up the focus
        if (opened)
            focusFirstField();
    }

    title: asksCurrent ? KI18n.i18nc("@title:window", "Change Password") : KI18n.i18nc("@title:window", "Set Password")
    preferredWidth: Kirigami.Units.gridUnit * 24
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    // The request in flight keeps the dialog open (Cancel and the title bar's button wait too): its outcome would reach nobody
    closePolicy: busy ? QQC2.Popup.NoAutoClose : QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnReleaseOutside
    standardButtons: Kirigami.Dialog.Cancel
    // The action stays open on a refusal: only a changed password closes the dialog (onPasswordChanged)
    customFooterActions: [
        Kirigami.Action {
            objectName: "profileChangePassword"
            text: dialog.asksCurrent ? KI18n.i18nc("@action:button", "Change Password") : KI18n.i18nc("@action:button", "Set Password")
            icon.name: "lock"
            enabled: dialog.canChange
            onTriggered: dialog.change()
        }
    ]
    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: {
            if (!dialog.busy)
                dialog.close();
        }
    }

    // `busy` is not reset here: the dialog cannot close while a request is pending, and its outcome resets it
    onAboutToShow: {
        clearFields();
        errorText = "";
    }
    onBusyChanged: {
        const cancel = standardButton(Kirigami.Dialog.Cancel);
        if (cancel)
            cancel.enabled = !busy;
    }
    // No password stays in a field once the dialog is gone
    onClosed: clearFields()
    onOpened: focusFirstField()

    Connections {
        target: dialog.connection
        function onPasswordChanged() {
            dialog.busy = false;
            dialog.close();
        }
        function onPasswordChangeFailed(status) {
            dialog.fail(status);
        }
    }

    // The padding of a PromptDialog's content
    Kirigami.Padding {
        padding: Kirigami.Units.largeSpacing
        bottomPadding: (dialog.footer as T.Control)?.padding === 0 ? Kirigami.Units.largeSpacing : 0

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing

            QQC2.Label {
                Layout.fillWidth: true
                visible: dialog.asksCurrent
                text: KI18n.i18nc("@label:textbox", "Current password:")
            }
            Kirigami.PasswordField {
                id: currentField
                objectName: "profileCurrentPassword"
                Layout.fillWidth: true
                visible: dialog.asksCurrent
                enabled: !dialog.busy
                Accessible.name: KI18n.i18n("Current password")
                onAccepted: newField.forceActiveFocus(Qt.TabFocusReason)
                // A refusal is about what was sent: typing again clears it
                onTextEdited: dialog.errorText = ""
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                text: KI18n.i18nc("@label:textbox", "New password:")
            }
            Kirigami.PasswordField {
                id: newField
                objectName: "profileNewPassword"
                Layout.fillWidth: true
                enabled: !dialog.busy
                Accessible.name: KI18n.i18n("New password")
                onAccepted: confirmField.forceActiveFocus(Qt.TabFocusReason)
                // A refusal is about what was sent: typing again clears it
                onTextEdited: dialog.errorText = ""
            }
            QQC2.Label {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.smallSpacing
                text: KI18n.i18nc("@label:textbox", "Confirm new password:")
            }
            Kirigami.PasswordField {
                id: confirmField
                objectName: "profileConfirmPassword"
                Layout.fillWidth: true
                enabled: !dialog.busy
                Accessible.name: KI18n.i18n("Confirm new password")
                onAccepted: dialog.change()
                // A refusal is about what was sent: typing again clears it
                onTextEdited: dialog.errorText = ""
            }
            QQC2.BusyIndicator {
                objectName: "profilePasswordBusy"
                Layout.alignment: Qt.AlignHCenter
                visible: dialog.busy
                running: visible
                Accessible.name: KI18n.i18n("Changing the password…")
            }
            MessageBox {
                objectName: "profilePasswordWarning"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: dialog.mismatch || dialog.emptyForAdministrator || dialog.removesPassword
                type: Kirigami.MessageType.Warning
                text: dialog.mismatch ? KI18n.i18n("The new passwords do not match") : (dialog.emptyForAdministrator ? KI18n.i18n("An administrator account needs a password") : KI18n.i18n("Leaving the new password empty removes the password"))
            }
            MessageBox {
                objectName: "profilePasswordResult"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: dialog.errorText.length > 0
                type: Kirigami.MessageType.Error
                text: dialog.errorText
            }
            MessageBox {
                objectName: "profilePasswordSignOut"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                type: Kirigami.MessageType.Information
                text: KI18n.i18n("After the change this device signs you out and asks for the new password. Other devices have to sign in again")
            }
        }
    }
}
