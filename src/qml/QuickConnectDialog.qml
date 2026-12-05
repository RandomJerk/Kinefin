// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.ki18n
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.components as Components

// The Quick Connect entry of the main menu: the code another device shows signs that device in as the signed-in user, at once and with no confirmation, as in jellyfin-web. A refused code stays in the dialog as a box, an authorized one closes it and the owner says so in a notification, from the controller's signal. The dialog cannot be closed while the request is under way, so its outcome is never lost
Kirigami.Dialog {
    id: dialog
    objectName: "quickConnectDialogContent"

    required property ConnectionController connection
    // The record of the signed-in user (its imageUrl), from the header
    property var user: null

    // The spaces a user types between the groups of the code do not count
    readonly property string code: codeField.text.replace(/\s/g, "")
    readonly property bool codeValid: /^[0-9]{6,16}$/.test(code)
    property bool busy: false
    property string errorText: ""

    function authorize() {
        if (!codeValid || busy)
            return;
        errorText = "";
        busy = connection.authorizeQuickConnect(code);
        if (!busy)
            fail(0);
    }

    function fail(status) {
        busy = false;
        switch (status) {
        case 401:
            errorText = KI18n.i18n("Quick Connect is off on this server");
            break;
        case 403:
            errorText = KI18n.i18n("The server does not allow this");
            break;
        case 404:
            errorText = KI18n.i18n("This code is unknown or has expired");
            break;
        case 500:
            errorText = KI18n.i18n("The code could not be authorized: it may have been used already");
            break;
        default:
            errorText = KI18n.i18n("The code could not be authorized: check the connection to the server and try again");
        }
        // The field was disabled while the request ran, and a disabled field gives up the focus
        if (opened)
            codeField.forceActiveFocus(Qt.PopupFocusReason);
    }

    title: KI18n.i18nc("@title:window", "Quick Connect")
    preferredWidth: Kirigami.Units.gridUnit * 20
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    // The request in flight keeps the dialog open (Cancel and the title bar's button wait too): its outcome would reach nobody
    closePolicy: busy ? QQC2.Popup.NoAutoClose : QQC2.Popup.CloseOnEscape | QQC2.Popup.CloseOnReleaseOutside
    standardButtons: Kirigami.Dialog.Cancel
    // The action stays open on a refused code: only an authorized one closes the dialog (onQuickConnectAuthorized)
    customFooterActions: [
        Kirigami.Action {
            objectName: "quickConnectAuthorizeButton"
            text: KI18n.i18nc("@action:button Signs in the device that shows the Quick Connect code", "Authorize")
            icon.name: "smartphone"
            enabled: dialog.codeValid && !dialog.busy
            onTriggered: dialog.authorize()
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
        codeField.text = "";
        errorText = "";
    }
    onBusyChanged: {
        const cancel = standardButton(Kirigami.Dialog.Cancel);
        if (cancel)
            cancel.enabled = !busy;
    }
    // The code signs a device in as the user: it does not stay in the field
    onClosed: codeField.text = ""
    onOpened: codeField.forceActiveFocus(Qt.PopupFocusReason)

    Connections {
        target: dialog.connection
        function onQuickConnectAuthorized() {
            dialog.busy = false;
            dialog.close();
        }
        function onQuickConnectAuthorizeFailed(status) {
            dialog.fail(status);
        }
        // A session that ends aborts the request with no outcome (the owner closes the dialog)
        function onStateChanged() {
            if (dialog.connection.state !== ConnectionController.Authenticated)
                dialog.busy = false;
        }
    }

    // The padding of a PromptDialog's content
    Kirigami.Padding {
        padding: Kirigami.Units.largeSpacing
        bottomPadding: (dialog.footer as T.Control)?.padding === 0 ? Kirigami.Units.largeSpacing : 0

        contentItem: ColumnLayout {
            spacing: Kirigami.Units.largeSpacing

            // Whom the other device is signed in as comes first, with the picture of the rail
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.largeSpacing

                Components.Avatar {
                    objectName: "quickConnectAvatar"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.large
                    Layout.preferredHeight: Kirigami.Units.iconSizes.large
                    Accessible.ignored: true
                    name: dialog.connection.currentUserName
                    // Only URLs built by JellyfinClient::userImageUrl belong here: a raw server string must never become a source
                    source: dialog.user?.imageUrl ?? ""
                    sourceSize.width: width * Screen.devicePixelRatio
                    sourceSize.height: height * Screen.devicePixelRatio
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0

                    // The user name is server text
                    Kirigami.Heading {
                        objectName: "quickConnectUserName"
                        Layout.fillWidth: true
                        level: 2
                        elide: Text.ElideRight
                        textFormat: Text.PlainText
                        text: dialog.connection.currentUserName
                    }
                    QQC2.Label {
                        objectName: "quickConnectExplanation"
                        Layout.fillWidth: true
                        // Wraps within the dialog's width instead of widening it to one line
                        Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                        wrapMode: Text.Wrap
                        text: KI18n.i18n("Enter the code that the other device shows to sign it in as this user")
                    }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                QQC2.TextField {
                    id: codeField
                    objectName: "quickConnectCodeField"
                    Layout.fillWidth: true
                    inputMethodHints: Qt.ImhDigitsOnly
                    enabled: !dialog.busy
                    Accessible.name: KI18n.i18nc("@label:textbox", "Code")
                    placeholderText: KI18n.i18nc("@info:placeholder", "Enter code")
                    onAccepted: dialog.authorize()
                }
                // Beside the field while the request runs, so the dialog keeps its height; at rest the field reaches the edge as the buttons do
                QQC2.BusyIndicator {
                    objectName: "quickConnectBusy"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                    Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
                    visible: dialog.busy
                    running: visible
                    Accessible.name: KI18n.i18n("Authorizing…")
                }
            }
            MessageBox {
                objectName: "quickConnectResult"
                Layout.fillWidth: true
                visible: dialog.errorText.length > 0
                type: Kirigami.MessageType.Error
                text: dialog.errorText
            }
        }
    }
}
