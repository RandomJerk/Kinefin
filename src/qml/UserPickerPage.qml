// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// Who is watching: one tile per user saved for the server, an Add User button under them and, at the foot of the page, the server's address with Switch Server. A user without a stored session, or set to ask for the password, shows a lock and leads to the sign-in page. Signed out it is the page of the picker state; in a session it is what the avatar of the sidebar or the drawer opens: it takes the whole window with the signed-in user marked and has no way back: it ends by choosing a user (the signed-in one goes back to Home, another one switches), Add User, Switch Server or signing the signed-in user out. The tile of the signed-in user also changes its picture (the pencil, which Up or Tab reaches from the tile) and its password (Change Password…), which a change of the password ends by signing it out
Kirigami.ScrollablePage {
    id: page
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    objectName: "userPickerPage"

    // The darker View background on every page: a page without a list (a plain flickable) would get the lighter Window one, and the pages would not match
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false
    // The lone menu button stands in the top corner over the page, signed out and in a session alike: the content starts below it
    topPadding: Kirigami.Units.gridUnit * 2

    required property ConnectionController connection
    // A session that opens on this page (the user was just chosen) is not the session of a picker opened from the avatar: the tiles keep the layout they had, with no caption
    readonly property bool inSession: connection.state === ConnectionController.Authenticated && !(page.shell?.sessionOpening ?? false)
    readonly property string signedInId: inSession ? connection.currentUserId : ""
    // A chosen user is on its way in (the server is reached, then the session lists its libraries): the page says so and takes no other choice meanwhile, as the sign-in page does
    readonly property bool opening: connection.state === ConnectionController.Connecting || (page.shell?.sessionOpening ?? false)

    // The row toolbar is ToolBar everywhere (Main.qml): the pre-signin screens keep their identity in the top bar instead
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    title: KI18n.i18nc("@title", "Who is watching?")

    // The tiles take the keys as soon as the page shows
    function focusPrimary() {
        (grid.count > 0 ? grid : addUser).forceActiveFocus(Qt.TabFocusReason);
    }

    // The menu of a tile (a right click, the Menu key or the button of the tile): it opens at a point of the tile, or from the button when one is given. `ConnectionController::users` entries (`id`, `name`, `imageUrl`, `remembered`, `askPassword`) carry server metadata, rendered as plain text
    function openUserMenu(tile, x, y, button) {
        const user = page.connection.users[tile.index];
        userMenu.userId = user.id;
        userMenu.userName = user.name;
        // Only a stored session, or the live one of the signed-in user, has something to sign out
        userMenu.canSignOut = user.remembered || user.id === page.signedInId;
        // Picture and password are those of the signed-in user, when the server lets it change them
        userMenu.canEditProfile = user.id === page.signedInId && page.connection.currentUserCanEditProfile;
        askPasswordItem.checked = user.askPassword;
        if (button)
            userMenuPlacement.openFor(button);
        else
            userMenu.popup(tile, x, y);
    }

    function indexOfUser(userId) {
        return page.connection.users.findIndex(entry => entry.id === userId);
    }

    // An entry of the tile menu whose icon stands in the column of the Ask for Password check box: with `icon.name` the style would add a column of icons after the one it keeps for the check box, and the icons would not line up with it
    component CheckColumnItem: Controls.MenuItem {
        id: columnItem

        property string iconName

        // The style's own row, with the icon in the place of its check box column
        contentItem: RowLayout {
            Item {
                readonly property real iconSize: Kirigami.Settings.hasTransientTouchInput ? Kirigami.Units.iconSizes.smallMedium : Kirigami.Units.iconSizes.small

                Layout.preferredWidth: columnItem.indicator ? columnItem.indicator.width : iconSize
                Layout.preferredHeight: iconSize

                Kirigami.Icon {
                    objectName: columnItem.objectName + "Icon"
                    anchors.centerIn: parent
                    width: parent.iconSize
                    height: width
                    source: columnItem.iconName
                    selected: columnItem.pressed
                }
            }
            Controls.Label {
                objectName: columnItem.objectName + "Label"
                Layout.fillWidth: true
                Layout.alignment: Qt.AlignVCenter
                // The desktop style fills the mnemonic's label; another style leaves it empty
                text: columnItem.Kirigami.MnemonicData.richTextLabel || columnItem.text
                font: columnItem.font
                color: columnItem.pressed ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                elide: Text.ElideRight
                horizontalAlignment: Text.AlignLeft
                verticalAlignment: Text.AlignVCenter
            }
            Item {
                Layout.preferredWidth: Kirigami.Units.smallSpacing
            }
        }
    }

    // The button's menu goes below the button, above it when there is no room below; the pointer's and the keyboard's open at their point
    PopupPlacement { id: userMenuPlacement; popup: userMenu }
    Controls.Menu {
        id: userMenu
        objectName: "userMenu"

        // The user the menu was opened for: the list may be rebuilt while it is open
        property string userId
        property string userName
        property bool canSignOut
        property bool canEditProfile

        CheckColumnItem {
            objectName: "userMenuSignOut"
            visible: userMenu.canSignOut
            text: KI18n.i18nc("@action:inmenu", "Sign Out…")
            iconName: "system-log-out"
            onTriggered: {
                signOutDialog.userId = userMenu.userId;
                signOutDialog.userName = userMenu.userName;
                signOutDialog.open();
            }
        }
        CheckColumnItem {
            objectName: "userMenuChangePassword"
            visible: userMenu.canEditProfile
            // An account without a password sets one
            text: page.connection.currentUserHasPassword ? KI18n.i18nc("@action:inmenu", "Change Password…") : KI18n.i18nc("@action:inmenu", "Set Password…")
            iconName: "lock"
            onTriggered: passwordDialog.open()
        }
        Controls.MenuItem {
            id: askPasswordItem
            objectName: "userMenuAskPassword"
            text: KI18n.i18nc("@action:inmenu", "Ask for Password")
            checkable: true
            onTriggered: {
                const userId = userMenu.userId;
                page.connection.setUserAskPassword(userId, checked);
                // The tiles are rebuilt by the change: the current one stays on the same user
                Qt.callLater(() => {
                    const index = page.indexOfUser(userId);
                    if (index >= 0)
                        grid.moveTo(index);
                    page.focusPrimary();
                });
            }
        }
        Controls.MenuSeparator {}
        CheckColumnItem {
            objectName: "userMenuRemove"
            text: KI18n.i18nc("@action:inmenu", "Remove User…")
            iconName: "edit-delete-remove"
            onTriggered: {
                removeDialog.userId = userMenu.userId;
                removeDialog.userName = userMenu.userName;
                removeDialog.open();
            }
        }
    }

    ProfilePictureDialog {
        id: pictureDialog
        objectName: "profilePictureDialog"

        connection: page.connection
        onClosed: page.focusPrimary()
    }

    ChangePasswordDialog {
        id: passwordDialog
        objectName: "changePasswordDialog"

        connection: page.connection
        onClosed: page.focusPrimary()
    }

    // The controller signs the account out of this device right after the change and this page goes with the session: the notification says what happens next, and comes from here so that it shows whatever the state of the dialog
    Connections {
        target: page.connection
        function onPasswordChanged() {
            page.shell?.showPassiveNotification(KI18n.i18n("Password changed. Sign in with the new password"), "long");
        }
    }

    // Signing out keeps the tile: the token and the saved queue go, and the user is asked for the password next time
    Kirigami.PromptDialog {
        id: signOutDialog
        objectName: "signOutDialog"

        property string userId
        property string userName

        title: KI18n.i18nc("@title:window", "Sign Out")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                objectName: "confirmSignOut"
                text: KI18n.i18nc("@action:button", "Sign Out")
                icon.name: "system-log-out"
                onTriggered: {
                    signOutDialog.close();
                    page.connection.signOutUser(signOutDialog.userId);
                }
            }
        ]
        onClosed: page.focusPrimary()

        // The subtitle would render the user name as rich text: the name goes into a plain-text label
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: KI18n.i18nc("@info %1 is a user name", "Sign out %1? Saved credentials and the local queue will be removed. The server account stays unchanged.", signOutDialog.userName)
        }
    }

    Kirigami.PromptDialog {
        id: removeDialog
        objectName: "removeUserDialog"

        property string userId
        property string userName

        title: KI18n.i18nc("@title:window", "Remove User")
        standardButtons: Kirigami.Dialog.Cancel
        customFooterActions: [
            Kirigami.Action {
                text: KI18n.i18nc("@action:button", "Remove")
                icon.name: "edit-delete-remove"
                onTriggered: {
                    page.connection.removeUser(removeDialog.userId);
                    removeDialog.close();
                }
            }
        ]
        onClosed: page.focusPrimary()

        // The subtitle would render the user name as rich text: the name goes into a plain-text label
        Controls.Label {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: KI18n.i18nc("@info %1 is a user name", "Remove %1 and the saved queue from this system? The account on the server is not changed", removeDialog.userName)
        }
    }

    ColumnLayout {
        spacing: 0

        Kirigami.Heading {
            Layout.fillWidth: true
            Layout.bottomMargin: Kirigami.Units.gridUnit
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.Wrap
            level: 1
            text: page.title
        }

        // The tiles are one tab stop with the arrow keys inside; the row is as wide as its columns, centred, and wraps when the page is narrower
        Item {
            id: grid
            objectName: "userPickerGrid"
            enabled: !page.opening

            readonly property real gap: Kirigami.Units.largeSpacing
            readonly property real cellWidth: Kirigami.Units.gridUnit * 9 + gap
            readonly property int count: tiles.count
            readonly property bool rtl: Application.layoutDirection === Qt.RightToLeft
            // As many columns as fit, down to one, and never more than there are tiles
            readonly property int columns: Math.max(1, Math.min(count, Math.floor((width + gap) / cellWidth)))
            property int currentIndex: 0
            property UserTile currentItem: null

            function refreshCurrent() {
                currentItem = tiles.itemAt(currentIndex) as UserTile;
            }

            function moveTo(index) {
                currentIndex = index;
                refreshCurrent();
                if (currentItem)
                    Spatial.reveal(currentItem);
            }

            Layout.fillWidth: true
            Layout.preferredHeight: flow.implicitHeight
            // Without users the page has Add User only, and there is no tab stop
            visible: count > 0
            activeFocusOnTab: true
            Accessible.role: Accessible.List
            Accessible.name: page.title
            onCurrentIndexChanged: refreshCurrent()

            // The keys act on the current tile
            Keys.onReturnPressed: currentItem?.clicked()
            Keys.onEnterPressed: currentItem?.clicked()
            Keys.onSpacePressed: currentItem?.clicked()
            Keys.onMenuPressed: if (currentItem) page.openUserMenu(currentItem, 0, currentItem.height)
            // Tab goes to the signed-in tile's pencil before Add User
            Keys.onTabPressed: event => {
                event.accepted = currentItem?.focusPencil() ?? false;
            }
            Keys.onPressed: event => {
                // The keys of the pencil, which has the keyboard inside a tile, bubble here: they move nothing
                if (!activeFocus) {
                    event.accepted = false;
                    return;
                }
                const last = count - 1;
                const row = Math.floor(currentIndex / columns);
                const lastRow = Math.floor(last / columns);
                let handled = last >= 0;
                switch (event.key) {
                case Qt.Key_Left:
                    moveTo(rtl ? Math.min(last, currentIndex + 1) : Math.max(0, currentIndex - 1));
                    break;
                case Qt.Key_Right:
                    moveTo(rtl ? Math.max(0, currentIndex - 1) : Math.min(last, currentIndex + 1));
                    break;
                case Qt.Key_Home:
                    moveTo(0);
                    break;
                case Qt.Key_End:
                    moveTo(last);
                    break;
                case Qt.Key_Up:
                    // From the first row the signed-in tile's pencil comes first, above it
                    if (row > 0)
                        moveTo(currentIndex - columns);
                    else
                        handled = (currentItem?.focusPencil() ?? false) || Spatial.move(grid, Qt.Key_Up);
                    break;
                case Qt.Key_Down:
                    // The last row leads to Add User
                    if (row < lastRow)
                        moveTo(Math.min(last, currentIndex + columns));
                    else
                        addUser.forceActiveFocus(Qt.TabFocusReason);
                    break;
                case Qt.Key_F10:
                    handled = event.modifiers === Qt.ShiftModifier && currentItem !== null;
                    if (handled)
                        page.openUserMenu(currentItem, 0, currentItem.height);
                    break;
                default:
                    handled = false;
                }
                event.accepted = handled;
            }

            Flow {
                id: flow
                anchors.horizontalCenter: parent.horizontalCenter
                width: grid.columns * grid.cellWidth - grid.gap
                spacing: grid.gap

                Repeater {
                    id: tiles
                    model: page.connection.users
                    onItemAdded: Qt.callLater(grid.refreshCurrent)
                    onItemRemoved: Qt.callLater(grid.refreshCurrent)

                    delegate: UserTile {
                        id: tile

                        required property int index
                        required property var modelData

                        objectName: "userTile_" + modelData.id
                        name: modelData.name
                        imageUrl: modelData.imageUrl
                        // No stored session, or a password wanted every time
                        locked: !modelData.remembered || modelData.askPassword
                        showMenu: true
                        showEditPicture: modelData.id === page.signedInId && page.connection.currentUserCanEditProfile
                        highlighted: grid.currentIndex === index && grid.activeFocus
                        // In a session every tile keeps the line that marks the signed-in user, so the avatars stay the same size
                        captionShown: page.inSession
                        caption: modelData.id === page.signedInId ? KI18n.i18nc("@info under the name of the user of the session", "Signed in") : ""

                        onPressed: {
                            grid.currentIndex = tile.index;
                            grid.forceActiveFocus(Qt.MouseFocusReason);
                        }
                        // The signed-in user goes back to Home: the session goes on
                        onClicked: modelData.id === page.signedInId ? page.shell.closeUsers() : page.connection.chooseUser(modelData.id)
                        onEditPictureRequested: {
                            grid.currentIndex = tile.index;
                            pictureDialog.open();
                        }
                        onPencilLeft: grid.forceActiveFocus(Qt.BacktabFocusReason)
                        onPencilTabbed: addUser.forceActiveFocus(Qt.TabFocusReason)
                        onMenuRequested: (x, y, button) => {
                            grid.currentIndex = tile.index;
                            grid.forceActiveFocus(Qt.MouseFocusReason);
                            page.openUserMenu(tile, x, y, button);
                        }
                    }
                }
            }
        }

        Controls.Button {
            id: addUser
            objectName: "userAddButton"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.largeSpacing
            text: KI18n.i18nc("@action:button", "Add User")
            icon.name: "list-add-user"
            enabled: !page.opening
            onClicked: page.connection.addUser()
            Keys.onReturnPressed: clicked()
            Keys.onEnterPressed: clicked()
            Keys.onUpPressed: event => {
                event.accepted = grid.count > 0;
                if (event.accepted)
                    grid.forceActiveFocus(Qt.BacktabFocusReason);
            }
            Keys.onDownPressed: switchServer.forceActiveFocus(Qt.TabFocusReason)
        }

        Controls.BusyIndicator {
            objectName: "userPickerBusy"
            Layout.alignment: Qt.AlignHCenter
            Layout.topMargin: Kirigami.Units.largeSpacing
            Accessible.name: KI18n.i18n("Connecting…")
            FadeInOnShow {}
            visible: page.opening
            running: page.opening
        }
    }

    // The server and the way to another one, at the foot of the page as far from the bottom as the heading is from the top, and above the mini player while one is docked; the tiles scroll above it in a short window
    footer: Item {
        implicitHeight: serverRow.implicitHeight + page.topPadding + (page.shell?.miniPlayerSpace ?? 0)

        // A row of its own width, centred, never wider than the page's content; whole pixels, so that a fraction never elides the address
        RowLayout {
            id: serverRow
            anchors.top: parent.top
            anchors.horizontalCenter: parent.horizontalCenter
            width: Math.min(Math.ceil(implicitWidth), parent.width - page.leftPadding - page.rightPadding)
            spacing: Kirigami.Units.largeSpacing

            // The server address is server text: plain, and whole in its tooltip when the row has to cut it
            Controls.Label {
                id: serverLabel
                objectName: "userPickerServer"
                Layout.fillWidth: true
                Layout.maximumWidth: Math.ceil(implicitWidth)
                elide: Text.ElideMiddle
                textFormat: Text.PlainText
                color: Kirigami.Theme.disabledTextColor
                text: page.connection.serverUrl

                HoverHandler { id: serverHover }
                PlainToolTip {
                    visible: serverLabel.truncated && serverHover.hovered
                    text: serverLabel.text
                }
            }
            Controls.Button {
                id: switchServer
                objectName: "userSwitchServerButton"
                text: KI18n.i18nc("@action:button Goes back to the list of servers", "Switch Server")
                icon.name: "network-server"
                onClicked: page.connection.cancel()
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
                Keys.onUpPressed: addUser.forceActiveFocus(Qt.BacktabFocusReason)
            }
        }
    }
}
