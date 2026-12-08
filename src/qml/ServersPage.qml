// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

Kirigami.ScrollablePage {
    id: page
    // Null in a window that is not Main
    readonly property var shell: Window.window
    objectName: "serversPage"

    // The darker View background on every page: a page without a list (a plain flickable) would get the lighter Window one, and the pages would not match
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false
    // The lone menu button stands in the top corner over the page: the content starts below it
    topPadding: Kirigami.Units.gridUnit * 2

    required property ConnectionController connection

    // The row toolbar is ToolBar everywhere (Main.qml): the pre-signin screens keep their identity in the top bar instead
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    readonly property bool busy: connection.state === ConnectionController.Connecting
    readonly property bool confirming: connection.state === ConnectionController.ConfirmInsecure
    readonly property bool splitLayout: width >= Kirigami.Units.gridUnit * 40
    // Keep entry controls usable even when the page spans a very wide monitor.
    readonly property real maxContentWidth: Kirigami.Units.gridUnit * 82
    // The typed address as [scheme://]host[:port][/path], null when it is not one (credentials, spaces, a query or fragment, an empty port, a dot segment, a scheme other than http or https or a second one in the path); two colons or more in the host is a literal IPv6 host, which takes brackets, one is a host with its port
    readonly property var formParts: {
        const text = hostField.text.trim();
        const match = /^(?:([A-Za-z][A-Za-z0-9+.-]*):\/\/)?([^\/]*)(\/.*)?$/.exec(text);
        if (!text || !match || /[\s@?#\\]/.test(text))
            return null;
        const scheme = (match[1] ?? "").toLowerCase();
        const host = match[2];
        const path = (match[3] ?? "").replace(/\/+$/, "");
        if (!host || /^(\[.*\]|[^:]+):$/.test(host) || (scheme && scheme !== "http" && scheme !== "https") || path.includes("://")
                || decodedPath(path).split("/").some(segment => segment === "." || segment === ".."))
            return null;
        return {
            scheme: scheme,
            host: (host.match(/:/g) ?? []).length >= 2 && !host.startsWith("[") ? "[" + host + "]" : host,
            path: path
        };
    }
    // The path as the server reads it, so that an encoded dot segment or slash counts; one that does not decode is kept as typed
    function decodedPath(path) {
        try {
            return decodeURIComponent(path);
        } catch (error) {
            return path;
        }
    }
    // A port typed in the address and in the port field too
    readonly property bool formPortTwice: !!formParts && portField.text.trim().length > 0 && /^(\[[^\]]*\]|[^:\[\]]+):\d*$/.test(formParts.host)
    // The port field: empty (automatic) or a number from 1 to 65535
    readonly property bool formPortValid: {
        const port = portField.text.trim();
        return port.length === 0 || (/^\d+$/.test(port) && parseInt(port, 10) >= 1 && parseInt(port, 10) <= 65535);
    }
    // The address with the port field between the host and the path; without a scheme the core tries HTTPS, then HTTP, with one it takes that endpoint only. Empty when the address or the port is not valid
    readonly property string formAddress: {
        if (!formParts || !formPortValid || formPortTwice)
            return "";
        const port = portField.text.trim();
        return (formParts.scheme ? formParts.scheme + "://" : "") + formParts.host
            + (port.length === 0 ? "" : ":" + parseInt(port, 10)) + formParts.path;
    }
    // The connection's error stays after a failed connect: one message box at a time, and the live check of the address is the one the user can act on, so it takes the place of the stale error. The insecure-connection dialog comes from a connect that may not have used the form, so the address problem waits for it
    readonly property bool addressProblemShown: !confirming && ((hostField.text.trim().length > 0 && !formParts && !typingAddress) || !formPortValid || formPortTwice)
    // A scheme or a port being typed is no mistake yet: the box would flash at every key until the rest comes
    readonly property bool typingAddress: /^https?:\/{0,2}$|:$/i.test(hostField.text.trim())
    readonly property var newServerStatus: connection.serverReachability[formAddress] ?? ({})

    title: KI18n.i18n("Servers")

    // The keyboard starts in the address field: what a fresh visitor fills in first. While the connection is being made or its warning is up, the field is not the control the user needs
    function focusPrimary() {
        if (!page.busy && !page.confirming)
            hostField.forceActiveFocus(Qt.TabFocusReason);
    }

    // A server is tested only when its Test button asks, and the answer is a passive notification naming the address; the address is the user's own input, still kept from being read as markup
    Connections {
        target: page.connection
        function onServerTested(address, reachable, message) {
            const window = page.shell;
            if (!window)
                return;
            // A form address that answered is named in the message already, with the endpoint that answered
            const named = reachable && !address.includes("://");
            // A failure stays longer: its message says what to check
            window.showPassiveNotification(named ? window.plainNotificationText(message) : KI18n.i18nc("@info %1 is a server address, %2 the result of its test", "%1: %2", window.plainNotificationText(address), window.plainNotificationText(message)), reachable ? "short" : "long");
        }
    }

    // Test, which shows a spinner in place of its label while its test runs: it keeps the size of its label (the desktop style paints the label in its background, so the text and the icon go and a twin keeps the size), and the buttons beside it never move
    component TestButton: Controls.Button {
        id: testButton
        property bool testing: false
        property string address
        text: testing ? "" : KI18n.i18n("Test")
        icon.name: testing ? "" : "network-server"
        Layout.preferredWidth: labelled.implicitWidth
        Layout.preferredHeight: labelled.implicitHeight
        Accessible.name: KI18n.i18n("Test")
        Accessible.description: testing ? KI18n.i18nc("@info %1 is a server address", "Testing %1…", address) : ""
        // The button with its label, never shown
        Controls.Button {
            id: labelled
            visible: false
            text: KI18n.i18n("Test")
            icon.name: "network-server"
        }
        Controls.BusyIndicator {
            objectName: testButton.objectName + "Busy"
            anchors.centerIn: parent
            height: Math.max(Kirigami.Units.iconSizes.small, testButton.availableHeight)
            width: height
            running: testButton.testing
            visible: running
            Accessible.ignored: true
        }
    }

    // Whether the connection under way came from the form without a scheme: an HTTP server it reached is a fallback the user did not type, so the warning names its address
    property bool automaticScheme: false

    function connectAddress(url, tryFallback) {
        if (!url || busy || confirming)
            return;
        automaticScheme = tryFallback && !url.includes("://");
        if (tryFallback)
            connection.connectToWithFallback(url);
        else
            connection.connectTo(url);
        page.shell?.showConnectCover();
    }

    Kirigami.PromptDialog {
        id: removeDialog
        property string serverId
        property string host
        title: KI18n.i18n("Remove Server")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: KI18n.i18n("Remove")
                icon.name: "edit-delete-remove"
                onTriggered: {
                    page.connection.removeServer(removeDialog.serverId);
                    removeDialog.close();
                }
            }
        ]

        // The subtitle would render the address as rich text: it goes into a plain-text label
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: KI18n.i18n("Remove %1 from the saved servers? You will have to sign in again to use it", removeDialog.host)
        }
    }

    // The shell drops the connect cover as soon as the state is ConfirmInsecure, so the dialog opens at once
    readonly property bool asking: confirming
    onAskingChanged: {
        if (asking)
            insecureDialog.open();
        else
            insecureDialog.close();
    }
    Component.onCompleted: {
        if (asking)
            insecureDialog.open();
    }

    Kirigami.PromptDialog {
        id: insecureDialog
        objectName: "insecureDialog"
        title: KI18n.i18nc("@title:window", "Connect Without Encryption")
        preferredWidth: Kirigami.Units.gridUnit * 26
        maximumWidth: Math.min(Kirigami.Units.gridUnit * 28, page.width - Kirigami.Units.largeSpacing * 2)
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: KI18n.i18n("Continue Anyway")
                icon.name: "security-low"
                onTriggered: page.connection.confirmInsecureHttp()
            }
        ]
        // Cancel, Esc and a click outside end up here while the question is open; a confirmation has left the state by the time the dialog closes
        onClosed: {
            if (page.confirming)
                page.connection.cancel();
        }

        // The subtitle would render the address as rich text: it goes into a plain-text label
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: page.automaticScheme
                  ? KI18n.i18nc("@info %1 is the HTTP address that answered", "The server answered at %1, which does not use HTTPS: your username, password, and session would travel unencrypted", page.connection.serverUrl)
                  : KI18n.i18nc("@info %1 is the server's HTTP address", "%1 does not use HTTPS: your username, password, and session would travel unencrypted", page.connection.serverUrl)
        }
    }

    ColumnLayout {
        // Side by side, the columns and the line between them reach the bottom of the page
        height: page.splitLayout ? Math.max(implicitHeight, page.flickable.height - page.topPadding - page.bottomPadding) : implicitHeight
        spacing: Kirigami.Units.largeSpacing * 2

        MessageBox {
            Layout.fillWidth: true
            visible: page.connection.errorText.length > 0 && !page.addressProblemShown
            type: Kirigami.MessageType.Error
            text: page.connection.errorText
        }
        Controls.Button {
            Layout.fillWidth: true
            visible: page.connection.offlineAvailable
            text: KI18n.i18n("Work Offline")
            icon.name: "network-disconnect"
            onClicked: page.connection.workOffline()
        }

        GridLayout {
            Layout.fillWidth: true
            Layout.fillHeight: page.splitLayout
            Layout.maximumWidth: page.maxContentWidth
            Layout.alignment: Qt.AlignHCenter
            columns: page.splitLayout ? 3 : 1
            columnSpacing: Kirigami.Units.largeSpacing * 2
            rowSpacing: Kirigami.Units.largeSpacing * 2

            // The heading sits above the card, as the saved servers' heading does above theirs
            ColumnLayout {
                objectName: "addServerColumn"
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: page.splitLayout ? Math.min(page.width, page.maxContentWidth) * 0.54
                                                       : Math.max(0, Math.min(page.width - Kirigami.Units.largeSpacing * 2, page.maxContentWidth))
                spacing: Kirigami.Units.largeSpacing
                Kirigami.Heading { level: 2; text: KI18n.i18n("Add a Server") }
                Kirigami.AbstractCard {
                    id: addCard
                    objectName: "addServerCard"
                    Layout.fillWidth: true
                    contentItem: ColumnLayout {
                        spacing: Kirigami.Units.largeSpacing
                        GridLayout {
                            Layout.fillWidth: true
                            // A label before each field; on a medium desktop, the add-server card is only ~half the window, so the port goes under the address
                            columns: page.splitLayout && page.width >= Kirigami.Units.gridUnit * 44 ? 4 : 2
                            columnSpacing: Kirigami.Units.smallSpacing
                            rowSpacing: Kirigami.Units.smallSpacing
                            enabled: !page.busy && !page.confirming
                            Controls.Label {
                                text: KI18n.i18nc("@label:textbox", "Address:")
                            }
                            Controls.TextField {
                                id: hostField
                                objectName: "serverHostField"
                                Layout.fillWidth: true
                                Layout.minimumWidth: Kirigami.Units.gridUnit * 7
                                placeholderText: KI18n.i18nc("@info:placeholder an example server address", "jellyfin.example.org")
                                inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoPredictiveText
                                Accessible.name: KI18n.i18n("Address")
                                onAccepted: page.connectAddress(page.formAddress, true)
                            }
                            Controls.Label {
                                text: KI18n.i18nc("@label:textbox", "Port:")
                            }
                            Controls.TextField {
                                id: portField
                                objectName: "serverPortField"
                                Layout.preferredWidth: Kirigami.Units.gridUnit * 6
                                placeholderText: KI18n.i18nc("@info:placeholder the port field left empty", "Automatic")
                                validator: IntValidator { bottom: 1; top: 65535 }
                                inputMethodHints: Qt.ImhDigitsOnly
                                Accessible.name: KI18n.i18n("Port")
                                onAccepted: page.connectAddress(page.formAddress, true)
                            }
                        }
                        Controls.Label {
                            Layout.fillWidth: true
                            text: KI18n.i18n("Without https:// or http://, HTTPS is tried before HTTP, and an empty port tries 443 and 8920, then 8096 and 80")
                            wrapMode: Text.Wrap
                            font.pointSize: Kirigami.Theme.smallFont.pointSize
                            opacity: 0.75
                        }
                        // What is wrong with the typed address, rather than a Connect that only turns grey
                        MessageBox {
                            objectName: "serverAddressProblem"
                            Layout.fillWidth: true
                            visible: page.addressProblemShown
                            type: Kirigami.MessageType.Warning
                            text: !page.formPortValid ? KI18n.i18n("Enter a port from 1 to 65535, or leave it empty")
                                : page.formPortTwice ? KI18n.i18n("Enter the port in the address or in the port field, not in both")
                                : KI18n.i18nc("@info %1 and %2 example addresses", "Enter an address such as %1 or %2, without a user name, a query (?), or a fragment (#)", "jellyfin.example.org", "https://example.org/jellyfin")
                        }
                        RowLayout {
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.smallSpacing
                            TestButton {
                                id: testNewServer
                                objectName: "testNewServerButton"
                                testing: !!page.newServerStatus.testing
                                address: page.formAddress
                                enabled: page.formAddress.length > 0 && !testing && !page.busy && !page.confirming
                                onClicked: page.connection.testServer(page.formAddress, true)
                            }
                            Controls.Button {
                                id: connectNewServer
                                objectName: "connectNewServerButton"
                                Layout.fillWidth: true
                                text: KI18n.i18n("Connect")
                                icon.name: "network-connect"
                                enabled: page.formAddress.length > 0 && !page.busy && !page.confirming
                                onClicked: page.connectAddress(page.formAddress, true)
                            }
                        }
                        RowLayout {
                            visible: page.busy
                            FadeInOnShow {}
                            Controls.BusyIndicator { running: page.busy }
                            Controls.Label { text: KI18n.i18n("Connecting…") }
                            Controls.Button {
                                text: KI18n.i18n("Cancel")
                                onClicked: page.connection.cancel()
                            }
                        }
                    }
                }
            }

            Kirigami.Separator {
                objectName: "serversColumnSeparator"
                Layout.fillWidth: !page.splitLayout
                Layout.fillHeight: page.splitLayout
            }

            ColumnLayout {
                objectName: "savedServersColumn"
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignTop
                Layout.preferredWidth: page.splitLayout ? Math.min(page.width, page.maxContentWidth) * 0.42
                                                       : Math.max(0, Math.min(page.width - Kirigami.Units.largeSpacing * 2, page.maxContentWidth))
                spacing: Kirigami.Units.largeSpacing
                Kirigami.Heading { level: 2; text: KI18n.i18n("Saved Servers") }
                Kirigami.PlaceholderMessage {
                    FadeInOnShow {}
                    Layout.fillWidth: true
                    visible: page.connection.servers.length === 0
                    text: KI18n.i18n("No servers yet")
                    icon.name: "network-server"
                }
                Repeater {
                    model: page.connection.servers
                    delegate: Kirigami.AbstractCard {
                        id: saved
                        required property var modelData
                        readonly property var status: page.connection.serverReachability[modelData.url] ?? ({})
                        // The answer of the last test that ended: a test under way changes nothing, and Connect turns off only once one has found no server
                        property bool lastTestFailed: false
                        // What that test said, which stays on the card while Connect is off
                        property string failureText
                        function noteTest() {
                            if (status.testing !== false)
                                return;
                            lastTestFailed = !status.reachable;
                            failureText = lastTestFailed ? (status.message ?? "") : "";
                        }
                        onStatusChanged: noteTest()
                        Component.onCompleted: noteTest()
                        objectName: "savedServerEntry"
                        Layout.fillWidth: true
                        contentItem: ColumnLayout {
                            spacing: Kirigami.Units.smallSpacing
                            Controls.Label {
                                Layout.fillWidth: true
                                text: saved.modelData.url
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                            }
                            RowLayout {
                                Layout.fillWidth: true
                                spacing: Kirigami.Units.smallSpacing
                                enabled: !page.busy && !page.confirming
                                Controls.Button {
                                    objectName: "connectSavedServerButton"
                                    text: KI18n.i18n("Connect")
                                    icon.name: "network-connect"
                                    Layout.fillWidth: true
                                    enabled: !saved.lastTestFailed
                                    Accessible.name: KI18n.i18nc("@action:button %1 is a server address", "Connect to %1", saved.modelData.url)
                                    Accessible.description: saved.lastTestFailed ? saved.failureText : ""
                                    onClicked: page.connectAddress(saved.modelData.url, false)
                                }
                                TestButton {
                                    objectName: "testSavedServerButton"
                                    testing: !!saved.status.testing
                                    address: saved.modelData.url
                                    Accessible.name: KI18n.i18nc("@action:button %1 is a server address", "Test %1", saved.modelData.url)
                                    enabled: !testing
                                    onClicked: page.connection.testServer(saved.modelData.url)
                                }
                                Controls.Button {
                                    // The word of the confirmation it opens
                                    text: KI18n.i18n("Remove…")
                                    icon.name: "edit-delete-remove"
                                    Accessible.name: KI18n.i18n("Remove server %1", saved.modelData.url)
                                    onClicked: {
                                        removeDialog.serverId = saved.modelData.serverId;
                                        removeDialog.host = saved.modelData.url;
                                        removeDialog.open();
                                    }
                                }
                            }
                            // Why Connect is off, as long as it is: what the last test of this server said
                            MessageBox {
                                objectName: "savedServerTestFailure"
                                Layout.fillWidth: true
                                Layout.topMargin: Kirigami.Units.largeSpacing
                                visible: saved.lastTestFailed
                                type: Kirigami.MessageType.Warning
                                text: saved.failureText
                            }
                        }
                    }
                }
            }
        }
    }
}
