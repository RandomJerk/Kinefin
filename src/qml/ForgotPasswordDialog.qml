// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// Forgot Password… of the sign-in page, every step in this one dialog: the user name, then the PIN the server wrote into a file on its computer, then what the reset did. The path of the file and the names of the users reset are server text and show as plain text; an address in place of the path is never opened (the client turns it into "ask the administrator")
Kirigami.Dialog {
    id: dialog
    objectName: "forgotPasswordDialog"

    required property ConnectionController connection

    // "name", "pin", "contact" (ask the administrator), "network" (only from the server's network) or "done"
    property string step: "name"
    // The name the PIN was asked for
    property string userName: ""
    property string pinFile: ""
    property var expires: null
    // The users the PIN reset as they are shown, and as the server spells them, which the sign-in sends
    property var resetUsers: []
    property var resetLoginNames: []
    property string errorText: ""
    property bool busy: false
    readonly property bool finished: step === "contact" || step === "network" || step === "done"
    readonly property bool expiresKnown: !!expires && !isNaN(expires.getTime())
    // The name as the sign-in page shows it when it is the known account's, which tells two users of the same name apart; `userName` is what the server was asked
    readonly property string shownUserName: connection.loginNameFixed && userName === connection.loginUserName ? connection.loginDisplayName : userName

    // The reset of one user is done: the page signs in with the PIN, which is that user's password now
    signal signInRequested(string name, string pin)

    function openFor(name: string): void {
        step = "name";
        nameField.text = name;
        pinField.text = "";
        pinFile = "";
        expires = null;
        resetUsers = [];
        resetLoginNames = [];
        errorText = "";
        busy = false;
        open();
    }

    function requestPin(): void {
        const name = nameField.text;
        if (name.trim().length === 0 || busy)
            return;
        errorText = "";
        userName = name;
        busy = connection.requestPasswordReset(name);
        if (!busy)
            errorText = KI18n.i18n("The server did not answer the request: check the connection to the server and try again");
    }

    function redeem(): void {
        if (pinField.text.trim().length === 0 || busy)
            return;
        errorText = "";
        busy = connection.redeemPasswordResetPin(pinField.text);
        if (!busy)
            errorText = KI18n.i18n("The password could not be reset: try again");
    }

    function signIn(): void {
        const name = resetLoginNames[0];
        const pin = pinField.text.trim();
        close();
        signInRequested(name, pin);
    }

    title: KI18n.i18nc("@title:window", "Forgot Password")
    preferredWidth: Kirigami.Units.gridUnit * 26
    standardButtons: finished ? Kirigami.Dialog.Close : Kirigami.Dialog.Cancel
    padding: 0
    customFooterActions: [
        Kirigami.Action {
            objectName: "forgotPasswordRequestPin"
            text: KI18n.i18nc("@action:button", "Request PIN")
            visible: dialog.step === "name"
            enabled: !dialog.busy && nameField.text.trim().length > 0
            onTriggered: dialog.requestPin()
        },
        Kirigami.Action {
            objectName: "forgotPasswordReset"
            text: KI18n.i18nc("@action:button", "Reset Password")
            visible: dialog.step === "pin"
            enabled: !dialog.busy && pinField.text.trim().length > 0
            onTriggered: dialog.redeem()
        },
        Kirigami.Action {
            objectName: "forgotPasswordSignIn"
            text: KI18n.i18n("Sign In")
            icon.name: "user-identity"
            visible: dialog.step === "done" && dialog.resetUsers.length === 1
            onTriggered: dialog.signIn()
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    onOpened: nameField.forceActiveFocus(Qt.PopupFocusReason)
    // The PIN is a password: it does not stay in the dialog
    onClosed: pinField.text = ""

    Connections {
        target: dialog.connection
        function onPasswordResetStarted(action, file, expiry) {
            dialog.busy = false;
            if (action === "PinCode") {
                dialog.pinFile = file;
                dialog.expires = expiry;
                dialog.step = "pin";
                pinField.forceActiveFocus(Qt.OtherFocusReason);
            } else {
                dialog.step = action === "InNetworkRequired" ? "network" : "contact";
            }
        }
        function onPasswordResetStartFailed() {
            dialog.busy = false;
            dialog.errorText = KI18n.i18n("The server did not answer the request: check the connection to the server and try again");
        }
        function onPasswordResetPinRedeemed(users, loginNames) {
            dialog.busy = false;
            dialog.resetUsers = users;
            dialog.resetLoginNames = loginNames;
            dialog.step = "done";
        }
        function onPasswordResetPinFailed(status) {
            dialog.busy = false;
            dialog.errorText = status === 404 ? KI18n.i18n("The PIN is wrong or has expired") : KI18n.i18n("The password could not be reset: try again");
        }
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.largeSpacing * 2
            spacing: Kirigami.Units.largeSpacing

            MessageBox {
                objectName: "forgotPasswordError"
                Layout.fillWidth: true
                visible: dialog.errorText.length > 0
                type: Kirigami.MessageType.Error
                text: dialog.errorText
            }

            // The name
            Controls.Label {
                Layout.fillWidth: true
                visible: dialog.step === "name"
                wrapMode: Text.Wrap
                text: KI18n.i18n("Kinefin asks the server for a reset PIN. The server writes it into a file on the server computer, and only when this device is on the same network as the server")
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.step === "name"
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: KI18n.i18n("Username:")
                }
                Controls.TextField {
                    id: nameField
                    objectName: "forgotPasswordUserField"
                    Layout.fillWidth: true
                    enabled: !dialog.busy
                    Accessible.name: KI18n.i18n("Username")
                    onAccepted: dialog.requestPin()
                }
            }

            // The PIN
            Controls.Label {
                objectName: "forgotPasswordPinFileText"
                Layout.fillWidth: true
                visible: dialog.step === "pin"
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: KI18n.i18n("If %1 has an account on this server, the PIN is in this file on the server computer:", dialog.shownUserName)
            }
            Kirigami.SelectableLabel {
                objectName: "forgotPasswordPinFile"
                Layout.fillWidth: true
                visible: dialog.step === "pin"
                wrapMode: TextEdit.WrapAnywhere
                textFormat: TextEdit.PlainText
                text: dialog.pinFile
            }
            Controls.Label {
                objectName: "forgotPasswordExpiry"
                Layout.fillWidth: true
                visible: dialog.step === "pin" && dialog.expiresKnown
                wrapMode: Text.Wrap
                text: dialog.expiresKnown ? KI18n.i18n("The PIN is valid until %1", dialog.expires.toLocaleTimeString(Qt.locale(), Locale.ShortFormat)) : ""
            }
            ColumnLayout {
                Layout.fillWidth: true
                visible: dialog.step === "pin"
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: KI18n.i18n("PIN:")
                }
                Kirigami.PasswordField {
                    id: pinField
                    objectName: "forgotPasswordPinField"
                    Layout.fillWidth: true
                    enabled: !dialog.busy
                    Accessible.name: KI18n.i18n("PIN")
                    onAccepted: dialog.redeem()
                }
            }

            // What the reset did, or what to do instead
            MessageBox {
                objectName: "forgotPasswordResult"
                Layout.fillWidth: true
                visible: dialog.finished
                type: dialog.step === "done" ? Kirigami.MessageType.Positive : Kirigami.MessageType.Information
                text: {
                    switch (dialog.step) {
                    case "contact":
                        return KI18n.i18n("Ask the administrator of the server to reset your password");
                    case "network":
                        return KI18n.i18n("Try again from a device on the same network as the server");
                    case "done":
                        return dialog.resetUsers.length === 1 ? KI18n.i18n("The password of %1 is now the PIN. Sign in with it, then choose a new password with Change Password… in the menu of your tile, if the server allows it", dialog.resetUsers[0]) : KI18n.i18n("The password of these users is now the PIN: %1. Sign in with it, then choose a new password with Change Password… in the menu of your tile, if the server allows it", dialog.resetUsers.join(", "));
                    }
                    return "";
                }
            }

            Controls.BusyIndicator {
                Layout.alignment: Qt.AlignHCenter
                visible: dialog.busy
                running: dialog.busy
            }
        }
    }
}
