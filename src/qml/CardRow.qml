// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Templates as T
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// A horizontal row of cards that scrolls sideways and leaves the vertical wheel to the page: the delegate sets its own width and takes the highlight from `ListView.isCurrentItem && ListView.view.activeFocus`
Item {
    id: root

    required property var model
    required property Component delegate
    // The height of the cards, which is the height of the row
    required property real cardHeight
    required property string accessibleName
    // The flickable of the page the row sits in, which receives the vertical wheel
    required property Flickable pageFlickable
    // The object name of the inner list, for the tests
    property string listObjectName: ""
    // A page that builds its rows lazily moves between them itself: Up and Down then emit the signals below instead of moving the focus
    property bool externalVerticalNavigation: false
    // The room left before the first and after the last card: zero in a page that pads its content, Kirigami.Units.largeSpacing where the row sits against the window edge, so the focus frame is never cut
    property real edgeMargin: 0

    signal upRequested
    signal downRequested

    // The cards the model holds: most item models count them, the people of a details page are a plain list; -1 for a model that does not say, whose list is built at once
    readonly property int itemCount: model ? (model.count ?? model.length ?? -1) : 0
    // The list comes once the model has cards, and stays: built asynchronously, its visible cards arrive a few per frame (a view created in an asynchronous incubation creates its delegates the same way), where cards reaching a list that already exists would build them all in one frame
    property bool listKept: false
    onItemCountChanged: {
        if (itemCount !== 0)
            listKept = true;
    }
    Component.onCompleted: listKept = listKept || itemCount !== 0
    readonly property ListView list: loader.item as ListView

    Layout.fillWidth: true
    implicitHeight: cardHeight

    function focusList(reason) {
        if (list) {
            list.forceActiveFocus(reason);
            Spatial.reveal(root);
            return;
        }
        // A row without cards has no list coming: nothing waits for it
        if (itemCount === 0)
            return;
        focusPending = true;
        pendingReason = reason ?? Qt.OtherFocusReason;
        focusBefore = Window.activeFocusItem;
    }

    // Asked before the list exists: the list takes the keys when it comes, unless the user took the focus out of the row's page meanwhile (Kirigami moves it inside the page by itself)
    property bool focusPending: false
    property int pendingReason: Qt.OtherFocusReason
    property var focusBefore: null

    // The page this row is on, which says whether it is the current one of its stack
    function pageOf(item: var): var {
        while (item && item.isCurrentPage === undefined)
            item = item.parent;
        return item;
    }

    function focusLeftPage() {
        const focused = Window.activeFocusItem;
        if (!focused || focused === focusBefore)
            return false;
        const page = pageOf(root.parent);
        for (let item = focused; item; item = item.parent) {
            if (item === page)
                return false;
        }
        return true;
    }

    onListChanged: {
        if (!list)
            return;
        if (focusPending && !focusLeftPage())
            list.forceActiveFocus(pendingReason);
        focusPending = false;
        focusBefore = null;
    }

    // The focus frame of a card reaches a little past it, and the list clips: the list keeps that room inside it at both ends and reaches out by as much, so the cards stay where they were
    readonly property real frameRoom: Kirigami.Units.smallSpacing
    // A raised card (MediaCard) grows above and below the row as well: the clip reaches out by that much, the list does not, so nothing moves and the strips take no clicks from what lies above or below
    readonly property real raiseRoom: PageMetrics.cardRaiseRoom(root.cardHeight)

    Item {
        id: clipFrame
        objectName: "cardRowClip"

        anchors.fill: parent
        anchors.leftMargin: -root.frameRoom
        anchors.rightMargin: -root.frameRoom
        anchors.topMargin: -root.raiseRoom
        anchors.bottomMargin: -root.raiseRoom
        clip: true

        Loader {
            id: loader

            anchors.fill: parent
            anchors.topMargin: root.raiseRoom
            anchors.bottomMargin: root.raiseRoom
            asynchronous: true
            active: root.listKept

            sourceComponent: ListView {
                id: cards
                objectName: root.listObjectName

                anchors.fill: parent
                orientation: ListView.Horizontal
                // The gap between two cards, the same as the grids
                spacing: Kirigami.Units.largeSpacing
                leftMargin: root.edgeMargin + root.frameRoom
                rightMargin: root.edgeMargin + root.frameRoom
                // The frame around the list clips, with the room a raised card needs
                clip: false
                boundsBehavior: Flickable.StopAtBounds
                // A drag or a flick takes the row over from the arrows
                onMovementStarted: pageScroll.stop()
                activeFocusOnTab: true
                keyNavigationEnabled: true
                currentIndex: 0
                model: root.model
                delegate: root.delegate
                Accessible.role: Accessible.List
                Accessible.name: root.accessibleName

                // Up and Down leave the row for whatever lies above or below it on the screen (a button of the row's header, the next row, a library tile, the header tabs); a held key does not leave, and with nothing that way the key stays unaccepted
                Keys.onUpPressed: event => {
                    if (root.externalVerticalNavigation) {
                        root.upRequested();
                        event.accepted = true;
                    } else {
                        event.accepted = event.isAutoRepeat || Spatial.move(cards, Qt.Key_Up);
                    }
                }
                Keys.onDownPressed: event => {
                    if (root.externalVerticalNavigation) {
                        root.downRequested();
                        event.accepted = true;
                    } else {
                        event.accepted = event.isAutoRepeat || Spatial.move(cards, Qt.Key_Down);
                    }
                }

                // The cards are not tab stops: the list is, and it activates the current card
                function activateCurrent() {
                    const card = cards.currentItem as T.AbstractButton;
                    if (card?.enabled)
                        card.clicked();
                }
                Keys.onReturnPressed: activateCurrent()
                Keys.onEnterPressed: activateCurrent()
                Keys.onSpacePressed: activateCurrent()
                // Only the media cards have a menu: the people cards of a details page have no openMenu
                Keys.onMenuPressed: {
                    const card = cards.currentItem as MediaCard;
                    card?.openMenu(0, card.height);
                }
                Keys.onPressed: event => {
                    const card = cards.currentItem as MediaCard;
                    if (event.modifiers === Qt.ShiftModifier && event.key === Qt.Key_F10 && card) {
                        card.openMenu(0, card.height);
                        event.accepted = true;
                    }
                }

            }
        }
    }

    // A horizontal list swallows the vertical wheel without using it: this layer above it takes the vertical deltas for the page and leaves the horizontal ones to the list below
    Item {
        anchors.fill: parent
        z: 2

        WheelHandler {
            orientation: Qt.Vertical
            onWheel: event => {
                const flick = root.pageFlickable;
                const step = event.pixelDelta.y !== 0 ? event.pixelDelta.y : event.angleDelta.y / 120 * Kirigami.Units.gridUnit * 4;
                flick.contentY = Math.max(flick.originY, Math.min(flick.originY + flick.contentHeight - flick.height, flick.contentY - step));
            }
        }
    }

    // The row has no scroll bar: an arrow at each end moves it by about a view, shown while there is more that way (the wheel, a touchpad and touch scroll it as well)
    function scrollBy(direction) {
        if (!list)
            return;
        const start = list.originX - list.leftMargin;
        const end = Math.max(start, list.originX + list.contentWidth + list.rightMargin - list.width);
        const step = Math.max(list.width - Kirigami.Units.gridUnit * 4, list.width / 2);
        // A click during the motion adds its step to where the motion is going
        const base = pageScroll.running ? pageScroll.to : list.contentX;
        list.cancelFlick();
        pageScroll.to = Math.max(start, Math.min(end, base + direction * step));
        pageScroll.restart();
    }

    NumberAnimation {
        id: pageScroll
        target: root.list
        property: "contentX"
        duration: Kirigami.Units.longDuration
        easing.type: Easing.OutCubic
    }

    // The pointer over the row shows its arrows: the keyboard and touch scroll it themselves, and a strip shown all the time would cover the card the keys reach at an end
    HoverHandler {
        id: rowHover
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
    }

    // An end of the row with more cards that way: the whole strip, as high as the row, is the button, a large arrow over a fade into the window colour
    component RowArrow: Controls.AbstractButton {
        id: arrow

        // The start of the row (left) or its end (right): the fade is solid on the row's edge
        property bool leading: true
        // More cards that way
        property bool more: false

        z: 3
        opacity: rowHover.hovered && more ? 1 : 0
        visible: opacity > 0
        anchors.top: parent.top
        anchors.bottom: parent.bottom
        width: Kirigami.Units.gridUnit * 2.5
        // The arrow keys move inside the list, which is the row's one tab stop
        focusPolicy: Qt.NoFocus
        hoverEnabled: true
        // No tooltip: the chevron says it all, and a popup over the next card hides it
        display: Controls.AbstractButton.IconOnly

        background: Rectangle {
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop {
                    position: 0
                    color: arrow.leading ? Kirigami.Theme.backgroundColor : Qt.alpha(Kirigami.Theme.backgroundColor, 0)
                }
                GradientStop {
                    position: 1
                    color: arrow.leading ? Qt.alpha(Kirigami.Theme.backgroundColor, 0) : Kirigami.Theme.backgroundColor
                }
            }
        }
        contentItem: Item {
            Kirigami.Icon {
                anchors.centerIn: parent
                width: Kirigami.Units.iconSizes.medium
                height: width
                source: arrow.icon.name
                opacity: arrow.hovered || arrow.pressed ? 1 : 0.7
            }
        }

        Behavior on opacity {
            NumberAnimation {
                duration: Kirigami.Units.shortDuration
            }
        }
    }

    RowArrow {
        objectName: "cardRowPrevious"
        // Over the room the list keeps for the focus frame as well
        anchors.left: clipFrame.left
        leading: true
        more: root.list !== null && !root.list.atXBeginning
        icon.name: "go-previous"
        text: KI18n.i18nc("@action:button scroll a row of cards", "Previous")
        // A page holds several rows: the row's name tells the arrows apart
        Accessible.name: KI18n.i18nc("@action:button %1 is the name of a row of cards", "Previous in %1", root.accessibleName)
        onClicked: root.scrollBy(-1)
    }

    RowArrow {
        objectName: "cardRowNext"
        anchors.right: clipFrame.right
        leading: false
        more: root.list !== null && !root.list.atXEnd
        icon.name: "go-next"
        text: KI18n.i18nc("@action:button scroll a row of cards", "Next")
        Accessible.name: KI18n.i18nc("@action:button %1 is the name of a row of cards", "Next in %1", root.accessibleName)
        onClicked: root.scrollBy(1)
    }
}
