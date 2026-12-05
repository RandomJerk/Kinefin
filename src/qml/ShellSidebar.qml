// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.components as Components

// The item lives in the root item of the window, beside the content item, not in it: the header is painted above the content item, and only a sibling can paint over the header's leading cell
Item {
    id: root
    objectName: "shellSidebar"

    // Up and Down on the page never hop into the rail beside it (the spatial navigation reads this): Left and Right reach it
    readonly property bool spatialSideRegion: true

    // The shell window: the current section, the modes and the geometry of the window
    required property Main shell
    // The sections: their actions and the order they are shown in
    required property ShellNavigation navigation
    // The bar of the window, null while it is not a ShellHeader
    readonly property ShellHeader headerBar: shell.header as ShellHeader

    // Wide enough for the longest label in the rail's own font, never less than 4.5 grid units: the label of an entry is elided only if a translation still does not fit, and never wraps. The window's Compact limit reads it in both forms of the rail, so the rail and the drawer never trade places as the rail's width changes
    readonly property real labelledWidth: Math.max(Kirigami.Units.gridUnit * 4.5, Math.ceil(Math.max(sidebarEntries.widestLabel, searchEntry.labelWidth, queueEntry.labelWidth, remoteEntry.labelWidth, syncPlayEntry.labelWidth, menuEntry.labelWidth)) + Kirigami.Units.smallSpacing * 3 + 1)
    // The side of an entry of the compact rail, a square
    readonly property real compactSide: Kirigami.Units.gridUnit * 2
    // A window too short for the labels has the compact rail: icons alone, their names in the tooltips
    readonly property bool compact: railColumn.height < labelledHeight
    // The set height of an entry over its label in the rail (the icon, the label's line and the paddings) and of the avatar entry, which has no label: the entries take these, so the rail knows them while the compact form shows
    readonly property real labelledEntryHeight: Math.ceil(Kirigami.Units.iconSizes.smallMedium + Kirigami.Units.smallSpacing / 2 + smallFontMetrics.height + Kirigami.Units.smallSpacing * 2)
    readonly property real labelledAvatarHeight: Math.ceil(Kirigami.Units.iconSizes.medium + Kirigami.Units.smallSpacing * 2)
    // The height the rail's column takes with the labels and every entry a session can show, worked out rather than read from the layout, which holds the compact form while that is in use: the libraries and SyncPlay arrive after the session opens, and the rail keeps its form then, so only the height of the window decides it. Search and the menu, the sections, the queue, Remote, SyncPlay, the user, the two dividers, the gap before the foot and the spacing between them all
    readonly property real labelledHeight: {
        const entries = 2 + navigation.entries.length + 3;
        const dividers = 2;
        const dividerHeight = searchDivider.implicitHeight + searchDivider.Layout.topMargin + searchDivider.Layout.bottomMargin;
        return entries * labelledEntryHeight + labelledAvatarHeight + dividers * dividerHeight + (entries + 1 + dividers) * railColumn.spacing;
    }
    // The SyncPlay entry shows in a session where SyncPlay is offered or a group is joined
    readonly property bool syncPlayShown: navigation.signedIn && ((headerBar?.syncPlayOffered ?? false) || groupJoined)
    // A square entry between the margins of the entries and the line on the trailing edge
    readonly property real compactWidth: compactSide + Kirigami.Units.smallSpacing * 2 + 1
    readonly property real railWidth: compact ? compactWidth : labelledWidth
    readonly property real drawerWidth: Kirigami.Units.gridUnit * 13
    // The room the page row leaves on the leading side: none in a Compact window and while there is nothing to choose from (signed out, on the user picker of a session, while a new session opens). It never animates: a resize of the page row ends the slide of a tab switch
    readonly property real inlineWidth: navigation.navigable && !shell.compactHeader ? railWidth : 0
    // The rail shows: the header's rules, and not the rail's width, which follows the compact form
    readonly property bool shown: navigation.navigable && !shell.compactHeader && !shell.startupVisible && shell.headerOpacity > 0
    // A Compact window with sections to choose from has the modal drawer
    readonly property bool drawerAllowed: shell.compactHeader && navigation.navigable
    readonly property bool drawerOpen: navigationDrawer.visible
    readonly property bool mirrored: Application.layoutDirection === Qt.RightToLeft
    // Downloads that are not finished (queued, running, paused, waiting or failed), as the Active Downloads list of the page counts them
    readonly property int activeDownloads: navigation.connection.downloads.model.activeCount
    // What the header's main menu hangs from while the rail shows
    readonly property Item menuButton: menuEntry
    // Watching together, null when the application gives none; while a group is joined the SyncPlay entry opens its menu
    readonly property var syncPlay: shell.syncPlay ?? null
    readonly property bool groupJoined: navigation.signedIn && shell.groupJoined
    // The signed-in user, as the header finds it among the saved users: the avatar entry shows it
    readonly property var currentUser: headerBar?.currentUser ?? null

    // The rail is in sight: under the start-up cover and the player page it changes form at once, since nobody would see a motion
    readonly property bool navigationShowing: navigation.navigable && !shell.startupVisible && !shell.playbackPageShowing
    // A change of form moves only the paint of the rail and follows the global animation speed: at zero it happens at once
    readonly property bool formAnimated: navigationShowing && Kirigami.Units.longDuration > 0
    // The painted width of the rail minus the width of its form, which glides to 0 at rest
    property real widthLag: 0
    // The window became Compact and the rail is still sliding out to the leading edge
    property bool leaving: false
    // The corner button fades in while the rail slides out
    property real cornerOpacity: 1
    // The rail is in motion between its forms
    readonly property bool formChanging: glideMotion.running || slideInMotion.running || slideOutMotion.running

    // The drawer closed without a choice: the keyboard goes back to the button that opened it
    signal drawerDismissed
    // The rail slid out with the keyboard in it: the corner button takes it
    signal focusReleased

    function openDrawer() {
        if (drawerAllowed)
            navigationDrawer.open();
    }

    // The count a section shows in its badge
    function badgeOf(section) {
        return section === "downloads" ? activeDownloads : 0;
    }

    // The name a screen reader and the tooltip give a section: the count is part of it, since the badge is not read on its own
    function entryName(section, text, badge) {
        if (section === "downloads" && badge > 0)
            return KI18n.i18ncp("@info accessible name of the Downloads section, %1 is how many downloads are queued or running", "Downloads, %1 active", "Downloads, %1 active", badge);
        return text;
    }

    // Up and Down move between the entries of a list that show, as in a list
    function stepFocus(buttons, from, step) {
        for (let i = buttons.indexOf(from) + step; i >= 0 && i < buttons.length; i += step) {
            if (buttons[i].visible && buttons[i].enabled) {
                buttons[i].forceActiveFocus(Qt.TabFocusReason);
                return;
            }
        }
    }

    // Every entry of the rail, top to bottom
    function railButtons() {
        return [searchEntry].concat(sidebarEntries.buttons(), [queueEntry, remoteEntry, syncPlayEntry, menuEntry, userEntry]);
    }

    // The rows of the drawer, the same entries in the same order as the rail
    function drawerButtons() {
        return [drawerSearch].concat(drawerEntries.buttons(), [drawerQueue, drawerRemote, drawerSyncPlay, drawerMenu, drawerUser]);
    }

    // A row of the open drawer that went away (the group was left) cannot keep the keyboard: the row above takes it
    function releaseHiddenRow(row) {
        if (!row.visible && row.activeFocus && navigationDrawer.visible)
            stepFocus(drawerButtons(), row, -1);
    }

    // The queue is a dialog of the header, over the page in front
    function openQueue() {
        headerBar?.openQueue();
    }

    // The main menu is the header's: it opens beside the Menu entry, or under the floating button in a Compact window
    function openMainMenu() {
        headerBar?.openMainMenu();
    }

    // SyncPlay opens its dialog, or while a group is joined the menu of the group beside the entry
    function openSyncPlay(entry) {
        if (groupJoined)
            shell.openGroupMenu(entry);
        else
            headerBar?.openSyncPlay();
    }

    onDrawerAllowedChanged: {
        if (!drawerAllowed)
            navigationDrawer.close();
    }

    // The entries lay out in the new form at once and fade in while the painted edge glides from the width it had, which a motion in progress leaves where it is
    onCompactChanged: {
        if (!formAnimated || !(shown || leaving)) {
            finishFormMotion();
            return;
        }
        const painted = (compact ? labelledWidth : compactWidth) + widthLag;
        widthLag = painted - (compact ? compactWidth : labelledWidth);
        glideMotion.restart();
    }
    onNavigationShowingChanged: finishFormMotion()

    // The rail slides out to the leading edge in a Compact window and in from it again; a rail still leaving comes back from where it is
    function followCompactHeader() {
        if (!formAnimated) {
            finishFormMotion();
            return;
        }
        const away = (mirrored ? 1 : -1) * panel.width;
        if (shell.compactHeader) {
            const hadFocus = holdsFocus();
            slideInMotion.stop();
            leaving = true;
            cornerOpacity = 0;
            slideOutStep.to = away;
            slideOutMotion.restart();
            if (hadFocus)
                Qt.callLater(() => root.focusReleased());
        } else {
            slideOutMotion.stop();
            if (!leaving)
                railShift.x = away;
            leaving = false;
            cornerOpacity = 1;
            slideInMotion.restart();
        }
    }

    // Every motion ends at once with the rail whole and in place: stop and explicit values, not complete, which can leave a group counted as running
    function finishFormMotion() {
        glideMotion.stop();
        slideInMotion.stop();
        slideOutMotion.stop();
        widthLag = 0;
        railColumn.opacity = 1;
        railShift.x = 0;
        leaving = false;
        cornerOpacity = 1;
    }

    // The keyboard is in the rail
    function holdsFocus() {
        for (let item = shell.activeFocusItem; item; item = item.parent) {
            if (item === root)
                return true;
        }
        return false;
    }

    Connections {
        target: root.shell

        function onCompactHeaderChanged() {
            root.followCompactHeader();
        }
    }

    ParallelAnimation {
        id: glideMotion

        NumberAnimation {
            target: root
            property: "widthLag"
            to: 0
            duration: Kirigami.Units.longDuration
            easing.type: Easing.InOutCubic
        }
        NumberAnimation {
            target: railColumn
            property: "opacity"
            from: 0
            to: 1
            duration: Kirigami.Units.longDuration
            easing.type: Easing.InOutCubic
        }
    }

    NumberAnimation {
        id: slideInMotion
        target: railShift
        property: "x"
        to: 0
        duration: Kirigami.Units.longDuration
        easing.type: Easing.OutCubic
    }

    ParallelAnimation {
        id: slideOutMotion

        NumberAnimation {
            id: slideOutStep
            target: railShift
            property: "x"
            duration: Kirigami.Units.longDuration
            easing.type: Easing.InCubic
        }
        NumberAnimation {
            target: root
            property: "cornerOpacity"
            to: 1
            duration: Kirigami.Units.longDuration
            easing.type: Easing.InCubic
        }

        onFinished: {
            root.leaving = false;
            railShift.x = 0;
        }
    }

    // Beside the content item, above the header: both sit at z 1 with the header later, so a child of the content item can never paint over it, whatever its own z. Stacked before the content item it also comes before the pages in the Tab chain, which follows the order of the siblings
    parent: shell.contentItem.parent
    // Above the page row (z 1): a page pushed over another one leaves the first one drawn past the row's left edge, over this area
    z: 2
    x: mirrored ? (parent?.width ?? 0) - width : 0
    y: 0
    width: inlineWidth
    height: parent?.height ?? 0
    // The header's own rules: hidden under the start-up cover, faded and inert while the player page is in front; once faded out it is hidden too, since a disabled item still blocks the hover of the player's bar under it. A rail sliding out of a Compact window shows meanwhile, inert and unread
    visible: shown || leaving
    opacity: shell.headerOpacity
    enabled: !shell.playbackPageShowing && !leaving
    Accessible.ignored: shell.playbackPageShowing || leaving

    // A count, on the corner of an icon in the rail or at the end of a row in the drawer
    component CountBadge: Rectangle {
        id: badge

        property int count
        property string overflowText: KI18n.i18nc("@label more than 99 downloads in the badge of the sidebar", "99+")

        implicitHeight: Math.round(Kirigami.Units.gridUnit * 0.9)
        implicitWidth: Math.max(implicitHeight, badgeLabel.implicitWidth + Kirigami.Units.smallSpacing)
        radius: implicitHeight / 2
        color: Kirigami.Theme.highlightColor
        Accessible.ignored: true

        QQC2.Label {
            id: badgeLabel
            anchors.centerIn: parent
            font.pixelSize: Math.round(parent.height * 0.7)
            color: Kirigami.Theme.highlightedTextColor
            textFormat: Text.PlainText
            text: badge.count > 99 ? badge.overflowText : Number(badge.count).toLocaleString(Qt.locale(), "f", 0)
        }
    }

    // The line height of the rail's labels, part of the set height of an entry
    FontMetrics {
        id: smallFontMetrics
        font: Kirigami.Theme.smallFont
    }

    // One entry: the icon over a small label in the rail, the icon alone in a square in the compact rail, a row in the drawer; the current section is marked, and a count sits on the icon's corner
    component RailEntry: Kirigami.NavigationTabButton {
        id: tab

        // The name for the screen reader and the tooltip, which may say more than the label
        property string entryLabel: text
        property string iconName
        // The label beside the icon, as a row of the drawer; else under it
        property bool labelled: false
        // An entry of the compact rail: no label, a square
        readonly property bool compact: !labelled && root.compact
        // The section it opens is the one showing: only a mark, while `checked` is the selection a screen reader reads
        property bool current: false
        // A menu of the entry is open
        property bool opened: false
        property int badgeCount: 0
        property string overflowText: KI18n.i18nc("@label more than 99 downloads in the badge of the sidebar", "99+")
        // A dot on the icon's corner, for a state that the accessible name says in words
        property bool dot: false
        property string dotObjectName
        // The icon shows less while the state is told in words
        property real iconOpacity: 1
        // A line of small text under the label of a row of the drawer: the state that the rail leaves to its tooltip
        property string stateText
        property string labelObjectName
        property string stateObjectName
        // The row opens a menu: the drawer ends it with an arrow
        property bool opensMenu: false
        property string chevronObjectName
        // The avatar of a user in the place of the icon
        property bool withAvatar: false
        property string avatarName
        property var avatarSource: ""
        property string badgeObjectName
        property string rowBadgeObjectName
        property string indicatorObjectName
        property int accessibleRole: Accessible.PageTab
        readonly property bool marked: checked || current
        // The tint and the bar mark the current entry, and its label and icon keep the text colour as in Kirigami's own tab buttons: the highlight colour on that tint is too faint to read (1.9:1 with Breeze Light)
        readonly property color foreground: Kirigami.Theme.textColor
        // The icon over the label of the rail; the compact rail has its icons and the avatar at one size, which leaves the mark of the current entry its room
        property real railIconSize: Kirigami.Units.iconSizes.smallMedium
        readonly property real iconSize: labelled || compact ? Kirigami.Units.iconSizes.smallMedium : railIconSize
        // Over its label in the rail the entry has the height the rail counts with; the avatar entry has no label
        readonly property real labelledHeight: text.length > 0 ? root.labelledEntryHeight : root.labelledAvatarHeight
        // The rail uses the theme's small font, the rows of the drawer the default one
        readonly property font labelFont: labelled ? Kirigami.Theme.defaultFont : Kirigami.Theme.smallFont
        readonly property real labelWidth: labelMetrics.advanceWidth

        icon.name: iconName
        // A plain binding: the button is no member of a tab group and a click does not toggle it
        checkable: false
        // Not checkable, so the screen reader learns the current section from the selection
        Accessible.role: accessibleRole
        Accessible.selected: checked
        Accessible.name: entryLabel
        Keys.onReturnPressed: animateClick()
        Keys.onEnterPressed: animateClick()
        // A touch has no hover: a press held on an entry names it in the tooltip until the finger lifts, and chooses nothing
        property bool held: false
        onPressAndHold: held = true
        onReleased: held = false
        onCanceled: held = false

        TextMetrics {
            id: labelMetrics
            font: Kirigami.Theme.smallFont
            text: tab.text
        }

        // The rail shows the tooltip only where it hides something: the name of an entry without a label (the compact rail, the avatar), a label cut short, a count or the group's state; elsewhere the label is enough (the accessible name keeps the longer one), and the drawer shows it all. The text can hold server text (a group name): plain. It follows the pointer and the keyboard focus, and stands beside the entry so that it never covers the next one
        readonly property bool railTipNeeded: compact || text.length === 0 || entryText.truncated || badgeCount > 0 || stateText.length > 0
        PlainToolTip {
            text: tab.entryLabel
            visible: !tab.labelled && tab.railTipNeeded && (tab.hovered || tab.visualFocus || tab.held) && !tab.opened
            x: tab.mirrored ? -width - Kirigami.Units.smallSpacing : tab.width + Kirigami.Units.smallSpacing
            y: Math.round((tab.height - height) / 2)
        }

        // The entries never give up their height: the window is never shorter than the compact rail or the drawer
        Layout.minimumHeight: implicitHeight
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.smallSpacing
        Layout.rightMargin: Kirigami.Units.smallSpacing

        leftPadding: labelled ? Kirigami.Units.largeSpacing : Kirigami.Units.smallSpacing / 2
        rightPadding: labelled ? Kirigami.Units.largeSpacing : Kirigami.Units.smallSpacing / 2
        // A row of the drawer keeps its height with a second line under the label, so it pads less
        topPadding: labelled ? Kirigami.Units.smallSpacing / 2 : Kirigami.Units.smallSpacing
        bottomPadding: topPadding
        leftInset: 0
        rightInset: 0
        topInset: 0
        bottomInset: 0
        spacing: Kirigami.Units.smallSpacing
        implicitWidth: compact ? root.compactSide : implicitContentWidth + leftPadding + rightPadding
        implicitHeight: labelled ? Math.round(Kirigami.Units.gridUnit * 2.2) : compact ? root.compactSide : labelledHeight

        contentItem: GridLayout {
            // Icon, label, badge and arrow side by side in the drawer; the icon over the label in the rail, where the badge sits on the icon
            columns: tab.labelled ? 4 : 1
            rowSpacing: Kirigami.Units.smallSpacing / 2
            columnSpacing: Kirigami.Units.largeSpacing

            Item {
                Layout.alignment: tab.labelled ? Qt.AlignVCenter | Qt.AlignLeft : Qt.AlignHCenter
                Layout.preferredWidth: tab.iconSize
                Layout.preferredHeight: tab.iconSize

                Kirigami.Icon {
                    anchors.fill: parent
                    visible: !tab.withAvatar
                    opacity: tab.iconOpacity
                    source: tab.icon.name
                    color: tab.foreground
                }
                Loader {
                    anchors.fill: parent
                    active: tab.withAvatar

                    sourceComponent: Components.Avatar {
                        objectName: tab.objectName + "Avatar"
                        anchors.fill: parent
                        name: tab.avatarName
                        // Only URLs built by JellyfinClient::userImageUrl belong here: a raw server string must never become a source
                        source: tab.avatarSource
                        sourceSize.width: width * Screen.devicePixelRatio
                        sourceSize.height: height * Screen.devicePixelRatio
                        Accessible.ignored: true
                    }
                }
                CountBadge {
                    objectName: tab.badgeObjectName
                    visible: !tab.labelled && tab.badgeCount > 0
                    count: tab.badgeCount
                    overflowText: tab.overflowText
                    x: parent.width - Math.round(width * 0.6)
                    y: -Math.round(height * 0.4)
                }
                Rectangle {
                    objectName: tab.dotObjectName
                    visible: tab.dot
                    x: parent.width - width / 2
                    width: Kirigami.Units.smallSpacing * 2
                    height: width
                    radius: width / 2
                    color: Kirigami.Theme.neutralTextColor
                    Accessible.ignored: true
                }
            }
            // The compact rail and the avatar entry of the rail have no label: no empty line under the icon, nor the spacing of one, so the icon stays in the middle of its entry
            ColumnLayout {
                visible: tab.labelled || (tab.text.length > 0 && !tab.compact)
                spacing: 0
                Layout.fillWidth: true

                QQC2.Label {
                    id: entryText
                    objectName: tab.labelObjectName
                    text: tab.text
                    color: tab.foreground
                    font: tab.labelFont
                    textFormat: Text.PlainText
                    wrapMode: Text.NoWrap
                    elide: Text.ElideRight
                    horizontalAlignment: tab.labelled ? Text.AlignLeft : Text.AlignHCenter
                    Layout.fillWidth: true
                }
                QQC2.Label {
                    objectName: tab.stateObjectName
                    visible: tab.labelled && tab.stateText.length > 0
                    text: tab.stateText
                    color: tab.foreground
                    font: Kirigami.Theme.smallFont
                    textFormat: Text.PlainText
                    wrapMode: Text.NoWrap
                    elide: Text.ElideRight
                    Layout.fillWidth: true
                }
            }
            CountBadge {
                objectName: tab.rowBadgeObjectName
                visible: tab.labelled && tab.badgeCount > 0
                count: tab.badgeCount
                overflowText: tab.overflowText
                Layout.alignment: Qt.AlignVCenter
            }
            Kirigami.Icon {
                objectName: tab.chevronObjectName
                visible: tab.labelled && tab.opensMenu
                source: root.mirrored ? "go-previous-symbolic" : "go-next-symbolic"
                color: tab.foreground
                Layout.alignment: Qt.AlignVCenter
                Layout.preferredWidth: Kirigami.Units.iconSizes.small
                Layout.preferredHeight: Kirigami.Units.iconSizes.small
                Accessible.ignored: true
            }
        }

        // The same geometry in every state: hover, focus and the current mark only add paint
        background: Item {
            Rectangle {
                anchors.fill: parent
                radius: Kirigami.Units.cornerRadius
                color: tab.down || tab.opened ? Qt.alpha(Kirigami.Theme.highlightColor, 0.3)
                    : tab.marked ? Qt.alpha(Kirigami.Theme.highlightColor, 0.18)
                    : tab.hovered ? Qt.alpha(Kirigami.Theme.highlightColor, 0.12) : "transparent"
                border.width: tab.visualFocus ? 1 : 0
                border.color: Kirigami.Theme.highlightColor
            }
            Rectangle {
                objectName: tab.indicatorObjectName
                visible: tab.marked
                anchors.left: parent.left
                anchors.verticalCenter: parent.verticalCenter
                width: Math.max(2, Math.round(Kirigami.Units.smallSpacing * 0.75))
                height: Math.round(parent.height * 0.6)
                radius: width / 2
                // Tinted with the text colour, in RGB (ColorUtils mixes in HSV, where a grey text turns the hue): the plain highlight is 2.2:1 on Breeze Light's window, under the 3:1 of a cue that tells the state, and 55 % keeps 3:1 on Breeze Light's tint even with a white accent
                color: Qt.tint(Kirigami.Theme.highlightColor, Qt.alpha(Kirigami.Theme.textColor, 0.55))
            }
        }
    }

    // The line between two groups of the rail: under Search and before the personal group; in the drawer, before Search
    component GroupDivider: Kirigami.Separator {
        Layout.fillWidth: true
        Layout.leftMargin: Kirigami.Units.largeSpacing
        Layout.rightMargin: Kirigami.Units.largeSpacing
        Layout.topMargin: Kirigami.Units.smallSpacing
        Layout.bottomMargin: Kirigami.Units.smallSpacing
    }

    component SearchEntry: RailEntry {
        text: KI18n.i18nc("@action:button", "Search")
        iconName: "search"
        current: root.shell.currentSection === "search"
        accessibleRole: Accessible.Button
    }

    component QueueEntry: RailEntry {
        readonly property int queued: root.navigation.signedIn ? root.shell.connection.queue.count : 0

        visible: root.navigation.signedIn
        text: KI18n.i18nc("@action:button", "Queue")
        // Not the icon of the Playlists tab, which would read as the same entry
        iconName: "media-track-queue-amarok"
        entryLabel: queued > 0 ? KI18n.i18ncp("@info:tooltip the queue button and how many items the queue holds", "Queue, %1 item", "Queue, %1 items", queued) : text
        badgeCount: queued
        overflowText: KI18n.i18nc("@label more than 99 items in the queue badge", "99+")
        opened: root.headerBar?.queueOpened ?? false
        accessibleRole: Accessible.Button
    }

    // The remote control of the user's other sessions, a dialog of the header
    component RemoteEntry: RailEntry {
        visible: root.navigation.signedIn
        // The rail has room for a short label only; the drawer names it whole
        text: labelled ? entryLabel : KI18n.i18nc("@action:button short label under the icon of the Remote Sessions button", "Remote")
        entryLabel: KI18n.i18nc("@action:inmenu", "Remote Sessions")
        iconName: "input-tvremote"
        accessibleRole: Accessible.Button
    }

    // Watching together: the dialog, or while a group is joined the menu of the group, with whether the playback keeps in step with it and whether it waits for someone; both belong to the header
    component SyncPlayEntry: RailEntry {
        readonly property var syncPlay: root.syncPlay
        readonly property bool joined: root.groupJoined
        // The name of the group is server text: a plain text tooltip, and the accessible name says the same
        readonly property string summary: {
            if (!joined)
                return "";
            const name = syncPlay.groupName.length > 0 ? syncPlay.groupName : KI18n.i18n("Unnamed group");
            const parts = [KI18n.i18ncp("@info:tooltip %2 is the name of the group", "SyncPlay group %2: %1 person", "SyncPlay group %2: %1 people", syncPlay.participants.length, name)];
            if (stateText.length > 0)
                parts.push(stateText);
            return parts.join(" · ");
        }

        visible: root.syncPlayShown
        text: KI18n.i18nc("@action:button Watching together with other users, the server's feature name", "SyncPlay")
        iconName: "system-users-symbolic"
        entryLabel: joined ? summary : text
        opened: joined && root.shell.groupMenuOpened
        // Not following or waiting: the drawer row says it under its label, the rail in its tooltip
        stateText: {
            if (!joined)
                return "";
            if (!syncPlay.following)
                return KI18n.i18nc("@info:tooltip the playback does not keep in step with the group", "Not following");
            if (syncPlay.waiting)
                return KI18n.i18nc("@info:tooltip the group waits for someone", "Waiting for others");
            return "";
        }
        // Not following is the state to see: the icon dims, the label does not
        iconOpacity: joined && !syncPlay.following ? 0.55 : 1
        // The group waits for someone: the words say it too
        dot: joined && syncPlay.following && syncPlay.waiting
        opensMenu: joined
        accessibleRole: joined ? Accessible.ButtonMenu : Accessible.Button
    }

    // The header's main menu hangs from it; it marks where the menu's entries lead while one of them shows
    component MenuEntry: RailEntry {
        text: labelled ? entryLabel : KI18n.i18nc("@action:button short label under the icon of the main menu button", "Menu")
        entryLabel: KI18n.i18nc("@action:button", "Main Menu")
        // The drawer opens from the hamburger of the Compact window: its row shows the overflow icon, as the other menu buttons outside the rail do
        iconName: labelled ? "view-more-symbolic" : "application-menu"
        current: root.shell.currentSection === "settings"
        opened: root.headerBar?.mainMenuOpened ?? false
        opensMenu: true
        accessibleRole: Accessible.ButtonMenu
    }

    // The users of the server, the signed-in one marked: in the rail the avatar alone, larger than an icon as it has no label; the row of the drawer names the user
    component UserEntry: RailEntry {
        readonly property string switchLabel: KI18n.i18nc("@action:button Opens the users of this server", "Switch User")

        visible: root.navigation.signedIn
        // The user name is server text: the labels and the tooltip are plain text
        text: labelled ? (root.currentUser?.name ?? switchLabel) : ""
        entryLabel: root.currentUser ? KI18n.i18nc("@info:tooltip %1 is a user name", "Switch User, signed in as %1", root.currentUser.name) : switchLabel
        // The row of the drawer says under the name where it leads
        stateText: labelled && root.currentUser ? switchLabel : ""
        iconName: "system-switch-user"
        withAvatar: root.navigation.signedIn
        avatarName: root.currentUser?.name ?? ""
        // Only URLs built by JellyfinClient::userImageUrl belong here: a raw server string must never become a source
        avatarSource: root.currentUser?.imageUrl ?? ""
        railIconSize: Kirigami.Units.iconSizes.medium
        accessibleRole: Accessible.Button
    }

    // The sections, as the rail or as the rows of the drawer; the divider stands before the personal group
    component Entries: ColumnLayout {
        id: list

        // The label beside the icon, as the drawer shows it; else under it, as the rail does
        property bool labelled: false
        // Tells the objectNames of the sidebar's entries from the modal drawer's
        property string namePrefix: "sidebar"
        readonly property var leading: root.navigation.entries.filter(entry => entry.group !== "personal")
        readonly property var personal: root.navigation.entries.filter(entry => entry.group === "personal")
        // The width of the longest label of the rail, whether its entry shows or not
        readonly property real widestLabel: {
            let widest = 0;
            for (const repeater of [leadingRepeater, personalRepeater]) {
                for (let i = 0; i < repeater.count; ++i)
                    widest = Math.max(widest, repeater.itemAt(i)?.labelWidth ?? 0);
            }
            return widest;
        }

        // A section was chosen with the pointer or the keyboard
        signal chosen
        // Up or Down on an entry: the owner of the list decides which entry is next
        signal moveRequested(var from, int step)

        function buttons() {
            const all = [];
            for (const repeater of [leadingRepeater, personalRepeater]) {
                for (let i = 0; i < repeater.count; ++i)
                    all.push(repeater.itemAt(i));
            }
            return all;
        }

        // The keyboard goes to the current section, or to the first one that shows
        function focusCurrent() {
            const all = buttons().filter(button => button.visible && button.enabled);
            (all.find(button => button.checked) ?? all[0])?.forceActiveFocus(Qt.TabFocusReason);
        }

        // As focusCurrent, but an entry outside the sections that marks the page in front (the queue, the users, the menu's Settings) is the current one too
        function focusMarked(others) {
            const marked = others.find(entry => entry.visible && entry.enabled && entry.marked);
            if (marked)
                marked.forceActiveFocus(Qt.TabFocusReason);
            else
                focusCurrent();
        }

        spacing: Kirigami.Units.smallSpacing / 2
        // The entries report the page tab role: this column is the list they belong to
        Accessible.role: Accessible.PageTabList

        Repeater {
            id: leadingRepeater
            model: list.leading
            delegate: entryDelegate
        }

        GroupDivider {
            objectName: list.namePrefix + "Divider"
            visible: root.navigation.groupsDivided
        }

        Repeater {
            id: personalRepeater
            model: list.personal
            delegate: entryDelegate
        }

        Component {
            id: entryDelegate

            RailEntry {
                id: entry

                required property var modelData

                readonly property Kirigami.Action entryAction: modelData.action
                readonly property string section: modelData.section

                objectName: list.namePrefix + "Entry_" + section
                badgeObjectName: list.namePrefix + "Badge_" + section
                rowBadgeObjectName: list.namePrefix + "RowBadge_" + section
                indicatorObjectName: list.namePrefix + "Indicator"
                labelled: list.labelled
                text: entryAction.text
                iconName: entryAction.icon.name
                badgeCount: root.badgeOf(section)
                entryLabel: root.entryName(section, entryAction.text, badgeCount)
                visible: entryAction.visible
                enabled: entryAction.enabled
                checked: root.shell.currentSection === section
                onClicked: {
                    entryAction.trigger();
                    list.chosen();
                }
                Keys.onUpPressed: list.moveRequested(entry, -1)
                Keys.onDownPressed: list.moveRequested(entry, 1)
            }
        }
    }

    // What paints and moves: the width of the form plus the lag of the gliding edge, clipped while it glides; the item's own width stays that of the form, which the page row follows
    Rectangle {
        id: panel
        objectName: "shellSidebarPanel"
        x: root.mirrored ? root.width - width : 0
        width: root.railWidth + root.widthLag
        height: root.height
        clip: glideMotion.running
        color: Kirigami.Theme.backgroundColor
        transform: Translate {
            id: railShift
        }

        Kirigami.Separator {
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.right: parent.right
            Accessible.ignored: true
        }

        ColumnLayout {
            id: railColumn
            // Laid out at the width of its form and pinned to the window edge, so the entries never stretch or elide while the painted edge glides
            x: root.mirrored ? parent.width - root.railWidth : 0
            // Less the line on the trailing edge
            width: root.railWidth - 1
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.topMargin: Kirigami.Units.smallSpacing
            anchors.bottomMargin: Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.smallSpacing / 2

            SearchEntry {
                id: searchEntry
                objectName: "sidebarSearch"
                onClicked: root.shell.openSearch()
                Keys.onUpPressed: root.stepFocus(root.railButtons(), searchEntry, -1)
                Keys.onDownPressed: root.stepFocus(root.railButtons(), searchEntry, 1)
            }

            // Search is no section: the line sets it apart from Home and the others
            GroupDivider {
                id: searchDivider
                objectName: "sidebarSearchDivider"
            }

            Entries {
                id: sidebarEntries
                Layout.fillWidth: true
                onMoveRequested: (from, step) => root.stepFocus(root.railButtons(), from, step)
            }

            // The room the window leaves between the sections and the foot
            Item {
                Layout.fillHeight: true
            }

            // The queue, the remote sessions, SyncPlay, the main menu and the user, at the foot of the rail
            ColumnLayout {
                id: bottomGroup
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing / 2

                QueueEntry {
                    id: queueEntry
                    objectName: "queueButton"
                    badgeObjectName: "queueCountBadge"
                    onClicked: root.openQueue()
                    Keys.onUpPressed: root.stepFocus(root.railButtons(), queueEntry, -1)
                    Keys.onDownPressed: root.stepFocus(root.railButtons(), queueEntry, 1)
                }

                RemoteEntry {
                    id: remoteEntry
                    objectName: "remoteSessionsButton"
                    onClicked: root.headerBar?.openRemoteSessions()
                    Keys.onUpPressed: root.stepFocus(root.railButtons(), remoteEntry, -1)
                    Keys.onDownPressed: root.stepFocus(root.railButtons(), remoteEntry, 1)
                }

                SyncPlayEntry {
                    id: syncPlayEntry
                    objectName: "syncPlayButton"
                    dotObjectName: "syncPlayWaitingBadge"
                    onClicked: root.openSyncPlay(syncPlayEntry)
                    Keys.onUpPressed: root.stepFocus(root.railButtons(), syncPlayEntry, -1)
                    Keys.onDownPressed: root.stepFocus(root.railButtons(), syncPlayEntry, 1)
                }

                MenuEntry {
                    id: menuEntry
                    objectName: "sidebarMenuButton"
                    onClicked: root.openMainMenu()
                    Keys.onUpPressed: root.stepFocus(root.railButtons(), menuEntry, -1)
                    Keys.onDownPressed: root.stepFocus(root.railButtons(), menuEntry, 1)
                }

                UserEntry {
                    id: userEntry
                    objectName: "sidebarUserButton"
                    onClicked: root.shell.openUsers()
                    Keys.onUpPressed: root.stepFocus(root.railButtons(), userEntry, -1)
                    Keys.onDownPressed: root.stepFocus(root.railButtons(), userEntry, 1)
                }
            }
        }
    }

    // What the rail holds, as rows with the labels beside the icons, for a Compact window: it opens from the floating button of the window or with a swipe from its edge, closes on Escape, on a click outside and on a choice; the modal blocks the window's shortcuts while it is open
    QQC2.Drawer {
        id: navigationDrawer
        objectName: "navigationDrawer"

        // Set by a choice, which hands the keyboard to the page it opens rather than back to the button
        property bool chosen: false
        // What a row that opens a popup of its own runs once the drawer has gone: over the fading drawer the popup would lose the keyboard to it
        property var afterClose: null

        // A section was chosen: the page it opened takes the keyboard
        function choose() {
            chosen = true;
            close();
        }

        // The keyboard goes back to the button that opened the drawer, then `action` opens its popup; a drawer already gone runs it at once
        function closeThen(action) {
            if (!visible) {
                Qt.callLater(action);
                return;
            }
            afterClose = action;
            close();
        }

        parent: QQC2.Overlay.overlay
        edge: Qt.LeftEdge
        modal: true
        focus: true
        // The swipe from the window edge opens it in a Compact window (the default margin), and not while the rail shows, where there is no drawer to open, nor over the player, which hides the corner button too
        Binding on dragMargin {
            when: !root.drawerAllowed || root.shell.playbackPageShowing
            value: 0
        }
        width: Math.min(root.drawerWidth, root.shell.width - Kirigami.Units.gridUnit * 2)
        height: parent ? parent.height : root.shell.height
        // The rail's own margins at the top and the foot
        topPadding: Kirigami.Units.smallSpacing
        bottomPadding: Kirigami.Units.smallSpacing

        onAboutToShow: chosen = false
        onAboutToHide: root.headerBar?.dismissDrawerMenu()
        onOpened: drawerEntries.focusMarked([drawerSearch, drawerQueue, drawerRemote, drawerSyncPlay, drawerMenu, drawerUser])
        onClosed: {
            const next = afterClose;
            afterClose = null;
            if (chosen)
                Qt.callLater(root.shell.focusCurrentPage);
            else
                root.drawerDismissed();
            if (next)
                Qt.callLater(next);
        }

        background: Rectangle {
            color: Kirigami.Theme.backgroundColor

            Kirigami.Separator {
                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
            }
        }

        // The rail's entries in the rail's order, with the labels beside the icons
        contentItem: ColumnLayout {
            spacing: Kirigami.Units.smallSpacing / 2

            SearchEntry {
                id: drawerSearch
                objectName: "drawerSearch"
                labelled: true
                onClicked: navigationDrawer.closeThen(() => root.shell.openSearch())
                Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerSearch, -1)
                Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerSearch, 1)
            }

            GroupDivider {
                objectName: "drawerSearchDivider"
            }

            Entries {
                id: drawerEntries
                Layout.fillWidth: true
                labelled: true
                namePrefix: "drawer"
                onMoveRequested: (from, step) => root.stepFocus(root.drawerButtons(), from, step)
                onChosen: navigationDrawer.choose()
            }

            Item {
                Layout.fillHeight: true
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing / 2

                // The dialog opens once the drawer has gone
                QueueEntry {
                    id: drawerQueue
                    objectName: "drawerQueue"
                    rowBadgeObjectName: "drawerQueueBadge"
                    labelled: true
                    onClicked: navigationDrawer.closeThen(() => root.openQueue())
                    Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerQueue, -1)
                    Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerQueue, 1)
                }

                // A dialog opens once the drawer has gone
                RemoteEntry {
                    id: drawerRemote
                    objectName: "drawerRemoteSessions"
                    labelled: true
                    onClicked: navigationDrawer.closeThen(() => root.headerBar?.openRemoteSessions())
                    Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerRemote, -1)
                    Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerRemote, 1)
                }

                // The dialog opens once the drawer has gone; the menu of a joined group hangs from the row, and the drawer stays open under it
                SyncPlayEntry {
                    id: drawerSyncPlay
                    objectName: "drawerSyncPlay"
                    dotObjectName: "drawerSyncPlayWaitingBadge"
                    labelObjectName: "drawerSyncPlayLabel"
                    stateObjectName: "drawerSyncPlayState"
                    chevronObjectName: "drawerSyncPlayChevron"
                    labelled: true
                    onClicked: drawerSyncPlay.joined ? root.shell.openGroupMenu(drawerSyncPlay) : navigationDrawer.closeThen(() => root.headerBar?.openSyncPlay())
                    // The menu that closes after Leave Group may hand the keyboard back to a row that has already gone
                    onVisibleChanged: root.releaseHiddenRow(drawerSyncPlay)
                    onActiveFocusChanged: root.releaseHiddenRow(drawerSyncPlay)
                    Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerSyncPlay, -1)
                    Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerSyncPlay, 1)
                }

                // The main menu is the header's: it hangs beside the row with the drawer open under it, and a choice runs once the drawer has gone
                MenuEntry {
                    id: drawerMenu
                    objectName: "drawerMenu"
                    chevronObjectName: "drawerMenuChevron"
                    labelled: true
                    onClicked: root.headerBar?.openMainMenuFromDrawer(drawerMenu, choice => navigationDrawer.closeThen(choice))
                    Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerMenu, -1)
                    Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerMenu, 1)
                }

                UserEntry {
                    id: drawerUser
                    objectName: "drawerUser"
                    labelled: true
                    onClicked: {
                        navigationDrawer.choose();
                        root.shell.openUsers();
                    }
                    Keys.onUpPressed: root.stepFocus(root.drawerButtons(), drawerUser, -1)
                    Keys.onDownPressed: root.stepFocus(root.drawerButtons(), drawerUser, 1)
                }
            }
        }
    }
}
