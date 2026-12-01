// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.formcard as FormCard

// The Quick Connect entry of Settings: the code another device shows signs that device in as the signed-in user, at once and with no confirmation, as in jellyfin-web
ColumnLayout {
    id: root
    objectName: "quickConnectSettings"

    required property ConnectionController connection

    // The spaces a user types between the groups of the code do not count
    readonly property string code: codeField.text.replace(/\s/g, "")
    readonly property bool codeValid: /^[0-9]{6,16}$/.test(code)
    property bool busy: false
    property string resultText: ""
    property int resultType: Kirigami.MessageType.Positive

    function authorize() {
        if (!codeValid || busy)
            return;
        resultText = "";
        busy = connection.authorizeQuickConnect(code);
        if (!busy)
            fail(0);
    }

    function fail(status) {
        busy = false;
        resultType = Kirigami.MessageType.Error;
        switch (status) {
        case 401:
            resultText = i18n("Quick Connect is off on this server");
            break;
        case 403:
            resultText = i18n("The server does not allow this");
            break;
        case 404:
            resultText = i18n("This code is unknown or has expired");
            break;
        case 500:
            resultText = i18n("The code could not be authorized: it may have been used already");
            break;
        default:
            resultText = i18n("The code could not be authorized: check the connection to the server and try again");
        }
    }

    spacing: 0

    Connections {
        target: root.connection
        function onQuickConnectAuthorized() {
            root.busy = false;
            codeField.text = "";
            root.resultType = Kirigami.MessageType.Positive;
            root.resultText = i18n("The device is signed in as %1", root.connection.currentUserName);
        }
        function onQuickConnectAuthorizeFailed(status) {
            root.fail(status);
        }
    }

    FormCard.FormCard {
        Layout.fillWidth: true

        FormCard.AbstractFormDelegate {
            background: null
            focusPolicy: Qt.NoFocus
            contentItem: Controls.Label {
                objectName: "quickConnectExplanation"
                wrapMode: Text.Wrap
                // The user name is server text
                textFormat: Text.PlainText
                text: i18n("Enter the code another device shows on its Quick Connect screen to sign that device in as %1", root.connection.currentUserName)
            }
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormTextFieldDelegate {
            id: codeField
            objectName: "quickConnectCodeField"
            label: i18n("Code")
            inputMethodHints: Qt.ImhDigitsOnly
            enabled: !root.busy
            onAccepted: root.authorize()
        }
        FormCard.FormDelegateSeparator {}
        FormCard.FormButtonDelegate {
            objectName: "quickConnectAuthorizeButton"
            text: i18nc("@action:button Signs in the device that shows the Quick Connect code", "Authorize")
            icon.name: "smartphone"
            enabled: root.codeValid && !root.busy
            onClicked: root.authorize()
        }
    }

    MessageBox {
        objectName: "quickConnectResult"
        Layout.fillWidth: true
        Layout.topMargin: Kirigami.Units.largeSpacing
        visible: root.resultText.length > 0
        type: root.resultType
        text: root.resultText
    }
}
