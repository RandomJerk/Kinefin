// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The keyboard shortcuts, in an overlay: each key in a small box, the action next to it
Kirigami.Dialog {
    id: dialog

    // The tab actions of the shell: Ctrl+N is the position among the visible tabs, so the rows follow the same list
    property var tabActions: []
    // The SDL3 gamepads of the shell; null in shell tests and when SDL is off
    property var gamepad: null
    readonly property var tabRows: tabActions.filter(action => action.visible).map((action, index) => ["Ctrl+" + (index + 1), action.text])
    readonly property var faceLabels: gamepad && gamepad.connectedCount > 0 ? gamepad.faceLabels : ["A", "B", "X", "Y"]

    readonly property var rows: [
        ["Ctrl+Q", KI18n.i18nc("@item:intable shortcut action", "Quit Kinefin")],
        ["Escape", KI18n.i18nc("@item:intable shortcut action", "Go Back")],
        ["Alt+Left", KI18n.i18nc("@item:intable shortcut action", "Go Back")],
        ["Ctrl+F", KI18n.i18nc("@item:intable shortcut action", "Search")],
        ["/", KI18n.i18nc("@item:intable shortcut action", "Search")],
        ["Ctrl+R", KI18n.i18nc("@item:intable shortcut action", "Refresh")],
        ...dialog.tabRows,
        ["Ctrl+PgUp", KI18n.i18nc("@item:intable shortcut action", "Previous Tab")],
        ["Ctrl+PgDown", KI18n.i18nc("@item:intable shortcut action", "Next Tab")],
        ["Ctrl+[", KI18n.i18nc("@item:intable shortcut action", "Previous Tab")],
        ["Ctrl+]", KI18n.i18nc("@item:intable shortcut action", "Next Tab")],
        ["Ctrl+Shift+Tab", KI18n.i18nc("@item:intable shortcut action", "Previous Tab")],
        ["Ctrl+Tab", KI18n.i18nc("@item:intable shortcut action", "Next Tab")],
        ["Menu", KI18n.i18nc("@item:intable shortcut action", "Open Item Menu")],
        ["Shift+F10", KI18n.i18nc("@item:intable shortcut action", "Open Item Menu")],
        ["Ctrl+Z", KI18n.i18nc("@item:intable shortcut action", "Undo Last Queue Change")],
        ["Ctrl+Up", KI18n.i18nc("@item:intable shortcut action", "Move Queue or Playlist Item Up")],
        ["Ctrl+Down", KI18n.i18nc("@item:intable shortcut action", "Move Queue or Playlist Item Down")],
        ["Delete", KI18n.i18nc("@item:intable shortcut action", "Remove Queue or Playlist Item")],
        ["F2", KI18n.i18nc("@item:intable shortcut action", "Rename Playlist")],
        ["Ctrl+S", KI18n.i18nc("@item:intable shortcut action", "Save User Preferences")],
        ["Ctrl+,", KI18n.i18nc("@item:intable shortcut action", "Settings")],
        ["Ctrl+Shift+P", KI18n.i18nc("@item:intable shortcut action", "Expand Player")],
        ["Ctrl+Shift+/", KI18n.i18nc("@item:intable shortcut action", "Show Keyboard Shortcuts")]
    ]
    // The keys of the player page (PlayerPage.qml)
    readonly property var playerRows: [
        ["Space", KI18n.i18nc("@item:intable shortcut action", "Play or Pause")],
        ["M", KI18n.i18nc("@item:intable shortcut action", "Mute or Unmute")],
        ["+", KI18n.i18nc("@item:intable shortcut action", "Volume Up")],
        ["-", KI18n.i18nc("@item:intable shortcut action", "Volume Down")],
        ["F", KI18n.i18nc("@item:intable shortcut action", "Toggle Full Screen")],
        ["F11", KI18n.i18nc("@item:intable shortcut action", "Toggle Full Screen")],
        ["Escape", KI18n.i18nc("@item:intable shortcut action", "Cancel Up Next, Leave Full Screen, or Go Back")],
        ["Return", KI18n.i18nc("@item:intable shortcut action", "Play the Up Next Item Now")],
        ["Left", KI18n.i18nc("@item:intable shortcut action", "Skip Back 10 Seconds")],
        ["Right", KI18n.i18nc("@item:intable shortcut action", "Skip Forward 10 Seconds")],
        ["Down", KI18n.i18nc("@item:intable shortcut action", "Skip Back 1 Minute")],
        ["Up", KI18n.i18nc("@item:intable shortcut action", "Skip Forward 1 Minute")],
        ["PgDown", KI18n.i18nc("@item:intable shortcut action", "Previous Chapter")],
        ["PgUp", KI18n.i18nc("@item:intable shortcut action", "Next Chapter")],
        ["Ctrl+-", KI18n.i18nc("@item:intable shortcut action", "Audio Earlier by 0.1 Second")],
        ["Ctrl++", KI18n.i18nc("@item:intable shortcut action", "Audio Later by 0.1 Second")],
        ["Ctrl+0", KI18n.i18nc("@item:intable shortcut action", "Reset the Audio Delay")],
        ["Z", KI18n.i18nc("@item:intable shortcut action", "Subtitles Earlier by 0.1 Second")],
        ["X", KI18n.i18nc("@item:intable shortcut action", "Subtitles Later by 0.1 Second")],
        ["Shift+Z", KI18n.i18nc("@item:intable shortcut action", "Subtitles Earlier by 0.5 Second")],
        ["Shift+X", KI18n.i18nc("@item:intable shortcut action", "Subtitles Later by 0.5 Second")],
        ["I", KI18n.i18nc("@item:intable shortcut action", "Set the Clip Start")],
        ["O", KI18n.i18nc("@item:intable shortcut action", "Set the Clip End")],
        ["L", KI18n.i18nc("@item:intable shortcut action", "Loop the Marked Part")],
        [".", KI18n.i18nc("@item:intable shortcut action", "Step One Frame Forward")],
        [",", KI18n.i18nc("@item:intable shortcut action", "Step One Frame Back")],
        ["Shift+I", KI18n.i18nc("@item:intable shortcut action", "Show or Hide Playback Info")]
    ]
    // The pad's labels are its own (A, B, X, Y or Cross, Circle, Square, Triangle); the dialog shows these groups only while a pad is connected
    readonly property var gamepadRows: [
        [KI18n.i18nc("@item:intable game controller button", "D-pad"), KI18n.i18nc("@item:intable game controller control", "Move the Focus")],
        [KI18n.i18nc("@item:intable game controller button", "Left Stick"), KI18n.i18nc("@item:intable game controller control", "Scroll")],
        [faceLabels[0], KI18n.i18nc("@item:intable game controller control", "Open or Activate")],
        [faceLabels[1], KI18n.i18nc("@item:intable shortcut action", "Go Back")],
        [faceLabels[2], KI18n.i18nc("@item:intable shortcut action", "Open Item Menu")],
        [faceLabels[3], KI18n.i18nc("@item:intable shortcut action", "Play or Pause")],
        [KI18n.i18nc("@item:intable game controller button", "Start"), KI18n.i18nc("@item:intable game controller control", "Open the Main Menu")],
        [KI18n.i18nc("@item:intable game controller button", "Select"), KI18n.i18nc("@item:intable shortcut action", "Expand Player")],
        [KI18n.i18nc("@item:intable game controller button", "Shoulder Buttons"), KI18n.i18nc("@item:intable game controller control", "Previous or Next Tab")],
        [KI18n.i18nc("@item:intable game controller button", "Triggers"), KI18n.i18nc("@item:intable game controller control", "Previous or Next Chapter")],
        [KI18n.i18nc("@item:intable game controller button", "Right Stick"), KI18n.i18nc("@item:intable shortcut action", "Volume Up or Down")]
    ]
    readonly property var gamepadPlayerRows: [
        [KI18n.i18nc("@item:intable game controller button", "D-pad or Left Stick"), KI18n.i18nc("@item:intable game controller control", "Skip 10 Seconds or 1 Minute")],
        [faceLabels[0], KI18n.i18nc("@item:intable game controller control", "Play or Pause, or Start Up Next")],
        [faceLabels[1], KI18n.i18nc("@item:intable shortcut action", "Cancel Up Next, Leave Full Screen, or Go Back")],
        [faceLabels[2], KI18n.i18nc("@item:intable shortcut action", "Open the Player Menu")],
        [faceLabels[3], KI18n.i18nc("@item:intable shortcut action", "Play or Pause")],
        [KI18n.i18nc("@item:intable game controller button", "Start"), KI18n.i18nc("@item:intable shortcut action", "Toggle Full Screen")],
        [KI18n.i18nc("@item:intable game controller button", "Select"), KI18n.i18nc("@item:intable shortcut action", "Expand Player")],
        [KI18n.i18nc("@item:intable game controller button", "Shoulder Buttons"), KI18n.i18nc("@item:intable game controller control", "Previous or Next Item")],
        [KI18n.i18nc("@item:intable game controller button", "Triggers"), KI18n.i18nc("@item:intable game controller control", "Previous or Next Chapter")],
        [KI18n.i18nc("@item:intable game controller button", "Right Stick"), KI18n.i18nc("@item:intable shortcut action", "Volume Up or Down")]
    ]

    // The keys of a combination and the "+" between them; a "+" on its own or at the end ("Ctrl++") is a key
    function keyParts(keys) {
        const names = keys === "+" ? ["+"] : keys.endsWith("++") ? keys.slice(0, -2).split("+").concat(["+"]) : keys.split("+");
        const parts = [];
        names.forEach((name, i) => {
            if (i > 0) {
                parts.push({ text: "+", separator: true });
            }
            parts.push({ text: name, separator: false });
        });
        return parts;
    }

    // The room around the content
    readonly property real contentMargin: Kirigami.Units.largeSpacing * 2

    title: KI18n.i18n("Keyboard Shortcuts")
    standardButtons: Kirigami.Dialog.NoButton
    footer: null
    preferredWidth: Kirigami.Units.gridUnit * 24
    // Room above and below for the opening animation, which starts the dialog two grid units lower: the dialog must not reach the window edge while it moves, or Qt reports a binding loop on y. A taller content scrolls
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    // The dialog only sizes itself from an Item's implicitHeight; a layout alone gives a collapsed dialog
    Item {
        implicitHeight: column.implicitHeight + dialog.contentMargin * 2

        ColumnLayout {
            id: column

            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                leftMargin: dialog.contentMargin
                rightMargin: dialog.contentMargin
                topMargin: dialog.contentMargin
            }
            spacing: Kirigami.Units.largeSpacing

            Kirigami.Heading {
                level: 4
                text: KI18n.i18nc("@title:group keyboard shortcuts", "General")
            }
            Repeater {
                model: dialog.rows
                delegate: shortcutRow
            }
            Kirigami.Heading {
                level: 4
                Layout.topMargin: Kirigami.Units.largeSpacing
                text: KI18n.i18nc("@title:group keyboard shortcuts", "Player")
            }
            Repeater {
                model: dialog.playerRows
                delegate: shortcutRow
            }
            Kirigami.Heading {
                level: 4
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: dialog.gamepad && dialog.gamepad.connectedCount > 0
                text: KI18n.i18nc("@title:group game controller buttons", "Game Controller")
            }
            Repeater {
                model: dialog.gamepad && dialog.gamepad.connectedCount > 0 ? dialog.gamepadRows : []
                delegate: shortcutRow
            }
            Kirigami.Heading {
                level: 4
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: dialog.gamepad && dialog.gamepad.connectedCount > 0
                text: KI18n.i18nc("@title:group game controller buttons", "Game Controller in the Player")
            }
            Repeater {
                model: dialog.gamepad && dialog.gamepad.connectedCount > 0 ? dialog.gamepadPlayerRows : []
                delegate: shortcutRow
            }
        }

        Component {
            id: shortcutRow

            RowLayout {
                id: row

                required property var modelData

                spacing: Kirigami.Units.largeSpacing * 2
                Layout.fillWidth: true

                RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    // One width for all the rows, so the keys end on the same line and descriptions start on the same line
                    Layout.minimumWidth: Kirigami.Units.gridUnit * 12
                    Layout.maximumWidth: Kirigami.Units.gridUnit * 12
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 12
                    Layout.alignment: Qt.AlignVCenter

                    // The parts sit left-aligned at a constant gap; the spacer takes the rest of the fixed column, so the descriptions start at one x
                    Repeater {
                        model: dialog.keyParts(row.modelData[0])
                        delegate: Rectangle {
                            id: key
                            objectName: "shortcutsKeyPart"

                            required property var modelData
                            readonly property bool plus: modelData.separator

                            radius: Kirigami.Units.cornerRadius
                            color: plus ? "transparent" : Qt.alpha(Kirigami.Theme.textColor, 0.06)
                            border.width: plus ? 0 : 1
                            border.color: Qt.alpha(Kirigami.Theme.textColor, 0.25)
                            implicitWidth: plus ? label.implicitWidth : Math.max(label.implicitWidth + Kirigami.Units.largeSpacing * 2, implicitHeight)
                            implicitHeight: label.implicitHeight + Kirigami.Units.smallSpacing * 2

                            QQC2.Label {
                                id: label

                                anchors.centerIn: parent
                                text: key.modelData.text
                                opacity: key.plus ? 0.7 : 1
                            }
                        }
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }
                QQC2.Label {
                    objectName: "shortcutsDescription"
                    text: row.modelData[1]
                    wrapMode: Text.Wrap
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                }
            }
        }
    }
}
