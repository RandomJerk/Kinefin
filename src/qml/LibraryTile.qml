// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The tile of a library on Home: its image, which Jellyfin draws the library's name into, so the name shows as text only while there is no image (and in the tooltip). A type the app cannot browse yet stays disabled and says so. Home gives the width
Kirigami.AbstractCard {
    id: tile

    // One entry of `ConnectionController::libraries`: `id`, `name`, `collectionType`, `imageUrl`, `browsable` and `tab` carry server metadata, rendered as plain text
    required property var library

    objectName: "libraryCard_" + library.id
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    enabled: library.browsable
    showClickFeedback: true
    Accessible.name: library.name
    Accessible.description: library.browsable ? "" : KI18n.i18n("Not supported yet")

    // Opens the library menu of the window: at the given point of the tile, below the tile when none is given
    function openMenu(x, y) {
        if (x === undefined)
            shell?.openLibraryMenuFrom(tile, library);
        else
            shell?.openLibraryMenu(tile, library, x, y);
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => tile.openMenu(eventPoint.position.x, eventPoint.position.y)
    }

    // A press held on a touch screen opens the menu as a right click does, and its lift opens nothing; handlers see the press before the tile, which tells a touch from a mouse. A connected pressAndHold makes the button drop the click of every held press, so a held mouse press clicks here when it ends on the tile
    property bool touchPress: false
    property bool mouseHeld: false
    PointHandler {
        acceptedDevices: PointerDevice.TouchScreen
        onActiveChanged: if (active) tile.touchPress = true
    }
    onPressAndHold: {
        if (touchPress)
            openMenu(pressX, pressY);
        else
            mouseHeld = true;
    }
    onReleased: {
        touchPress = false;
        if (mouseHeld) {
            mouseHeld = false;
            tile.clicked();
        }
    }
    onCanceled: {
        touchPress = false;
        mouseHeld = false;
    }

    // The library name is server text: the tooltip shows it as plain text
    PlainToolTip {
        // Not over the menu button, which shows its own
        visible: ((tile.hovered && !menuButton.hovered) || tile.visualFocus) && image.status === Image.Ready
        text: tile.library.name
    }

    // The focus ring the keyboard and the pad show: the style's own highlight fills the card, which would hide the image
    background: Rectangle {
        readonly property bool ring: tile.visualFocus && (tile.shell?.keyboardDriven ?? true)
        color: tile.pressed ? Qt.alpha(Kirigami.Theme.highlightColor, 0.3) : (tile.hovered ? Qt.alpha(Kirigami.Theme.highlightColor, 0.15) : "transparent")
        radius: Kirigami.Units.cornerRadius
        border.width: ring ? 2 : 0
        border.color: Kirigami.Theme.highlightColor
    }

    contentItem: ColumnLayout {
        spacing: Kirigami.Units.smallSpacing
        Rectangle {
            Layout.fillWidth: true
            Layout.preferredHeight: width * 9 / 16
            color: Kirigami.Theme.alternateBackgroundColor
            clip: true

            ColumnLayout {
                anchors.centerIn: parent
                width: Math.max(0, parent.width - Kirigami.Units.largeSpacing * 2)
                visible: image.status !== Image.Ready
                spacing: Kirigami.Units.smallSpacing

                Kirigami.Icon {
                    Layout.alignment: Qt.AlignHCenter
                    implicitWidth: Kirigami.Units.iconSizes.large
                    implicitHeight: implicitWidth
                    source: "folder-video"
                }
                Controls.Label {
                    objectName: "libraryTileName"
                    Layout.fillWidth: true
                    // Not while the image loads: the name would flash on every tile that has one
                    visible: image.status === Image.Null || image.status === Image.Error
                    horizontalAlignment: Text.AlignHCenter
                    // Library names come from the server: plain text only
                    textFormat: Text.PlainText
                    elide: Text.ElideRight
                    text: tile.library.name
                }
            }

            Image {
                id: image
                anchors.fill: parent
                opacity: status === Image.Ready ? 1 : 0
                Behavior on opacity {
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
                asynchronous: true
                fillMode: Image.PreserveAspectCrop
                sourceSize.width: width * Screen.devicePixelRatio
                // Only URLs built by JellyfinClient::imageUrl belong here: the image fetcher allows nothing else, but a raw server string must never become a source
                source: tile.library.imageUrl
            }

            // The image covers a border drawn on this rectangle: the contour is a transparent overlay on top
            Rectangle {
                anchors.fill: parent
                color: "transparent"
                border.width: 1
                border.color: Qt.alpha(Kirigami.Theme.textColor, 0.3)
                Accessible.ignored: true
            }

            // The same button as the media cards', in the image's corner: the pointer way to the menu the right click and the Menu key open
            Controls.ToolButton {
                id: menuButton
                objectName: "libraryTileMenuButton"
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.smallSpacing
                width: Kirigami.Units.iconSizes.small + Kirigami.Units.smallSpacing * 2
                height: width
                focusPolicy: Qt.NoFocus
                padding: 0
                leftPadding: 0
                rightPadding: 0
                topPadding: 0
                bottomPadding: 0
                // Only where the menu has entries: the same rule as LibraryActions.hasEntries, which leaves the Playlists tile of a user who is not an administrator without a menu
                visible: tile.library.browsable && (tile.library.collectionType !== "playlists" || (tile.shell?.connection?.currentUserIsAdministrator ?? false))
                display: Controls.AbstractButton.IconOnly
                // The image can be any colour: a plate of the window colour keeps the dots readable
                background: Rectangle {
                    radius: Kirigami.Units.cornerRadius
                    color: Qt.alpha(Kirigami.Theme.backgroundColor, menuButton.pressed ? 1 : (menuButton.hovered ? 0.95 : 0.75))
                }
                // As in MediaCard: the glyph is the content, since the desktop style paints a button's own icon off centre at this size
                contentItem: Item {
                    Kirigami.Icon {
                        x: Math.round((parent.width - width) / 2)
                        y: Math.round((parent.height - height) / 2)
                        width: Kirigami.Units.iconSizes.small
                        height: Kirigami.Units.iconSizes.small
                        source: "overflow-menu"
                    }
                }
                Accessible.name: KI18n.i18n("More Actions for %1", tile.library.name)
                Controls.ToolTip.text: KI18n.i18n("More Actions")
                Controls.ToolTip.visible: hovered
                Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                onClicked: tile.shell?.openLibraryMenuFrom(menuButton, tile.library)
            }
        }

        Controls.Label {
            objectName: "libraryTileDescription"
            Layout.fillWidth: true
            visible: !tile.library.browsable
            opacity: 0.7
            textFormat: Text.PlainText
            text: KI18n.i18n("Not supported yet")
        }
    }
}
