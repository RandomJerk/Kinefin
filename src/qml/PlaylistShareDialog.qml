// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The owner's sharing of one playlist: whether every user of the server may view it, the users it is shared with and whether each may change it, and a user to share it with. Each change goes to the server at once and the dialog shows what the server answers; user names come from the server and show as plain text
Kirigami.Dialog {
    id: dialog
    objectName: "playlistShareDialog"

    required property PlaylistSharingModel sharing

    readonly property bool busy: sharing.writing || sharing.status === PlaylistSharingModel.Loading

    title: KI18n.i18nc("@title:window", "Share Playlist")
    preferredWidth: Kirigami.Units.gridUnit * 26
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    standardButtons: Kirigami.Dialog.Close
    padding: 0

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    onAboutToShow: sharing.loadUsers()
    onOpened: publicBox.forceActiveFocus(Qt.PopupFocusReason)

    // A click flips a switch at once: once the change is answered (or refused) the switch shows what the server holds again
    Connections {
        target: dialog.sharing
        function onChanged() {
            if (!dialog.sharing.writing)
                publicBox.checked = Qt.binding(() => dialog.sharing.openAccess);
        }
    }

    ColumnLayout {
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.largeSpacing * 2
            spacing: Kirigami.Units.largeSpacing

            MessageBox {
                objectName: "playlistShareLoadFailed"
                Layout.fillWidth: true
                visible: dialog.sharing.status === PlaylistSharingModel.Failed
                type: Kirigami.MessageType.Error
                text: KI18n.i18n("Could not load the sharing of this playlist")
                actions: [
                    Kirigami.Action {
                        text: KI18n.i18n("Retry")
                        icon.name: "view-refresh"
                        onTriggered: dialog.sharing.load(dialog.sharing.playlistId)
                    }
                ]
            }
            MessageBox {
                objectName: "playlistShareUsersFailed"
                Layout.fillWidth: true
                visible: dialog.sharing.usersStatus === PlaylistSharingModel.Failed
                type: Kirigami.MessageType.Error
                text: KI18n.i18n("Could not load the users of the server")
                actions: [
                    Kirigami.Action {
                        text: KI18n.i18n("Retry")
                        icon.name: "view-refresh"
                        onTriggered: dialog.sharing.loadUsers()
                    }
                ]
            }
            MessageBox {
                objectName: "playlistShareWriteFailed"
                Layout.fillWidth: true
                visible: dialog.sharing.writeError !== PlaylistSharingModel.NoWriteError
                type: Kirigami.MessageType.Warning
                text: dialog.sharing.writeError === PlaylistSharingModel.WriteForbidden ? KI18n.i18n("The server did not allow this change") : KI18n.i18n("The change could not be saved: check the connection to the server and try again")
            }

            // Switches: the change applies at once, with no OK to wait for (the new share's Can edit waits for Share)
            Controls.Switch {
                id: publicBox
                objectName: "playlistSharePublic"
                Layout.fillWidth: true
                text: KI18n.i18nc("@option:check", "Every user of the server can view this playlist")
                checked: dialog.sharing.openAccess
                enabled: !dialog.busy
                onToggled: {
                    if (!dialog.sharing.setPublic(checked))
                        checked = Qt.binding(() => dialog.sharing.openAccess);
                }
            }

            Kirigami.Heading {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                level: 4
                text: KI18n.i18nc("@title:group", "Shared With")
            }

            Controls.Label {
                objectName: "playlistShareNone"
                Layout.fillWidth: true
                visible: dialog.sharing.status === PlaylistSharingModel.Ready && dialog.sharing.shares.length === 0
                opacity: 0.7
                wrapMode: Text.Wrap
                text: KI18n.i18n("Not shared with anyone")
            }

            Repeater {
                model: dialog.sharing.shares

                delegate: RowLayout {
                    id: shareRow

                    required property int index
                    required property var modelData
                    readonly property string shownName: modelData.name.length > 0 ? modelData.name : KI18n.i18n("Unknown user")

                    objectName: "playlistShareRow_" + index
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.largeSpacing

                    Controls.Label {
                        id: shareName
                        Layout.fillWidth: true
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        textFormat: Text.PlainText
                        text: shareRow.shownName

                        PlainToolTip {
                            visible: shareNameHover.hovered && shareName.truncated
                            text: shareRow.shownName
                        }
                        HoverHandler {
                            id: shareNameHover
                        }
                    }
                    Controls.Switch {
                        objectName: "playlistShareCanEdit_" + shareRow.index
                        text: KI18n.i18nc("@option:check", "Can edit")
                        Accessible.name: KI18n.i18nc("@option:check %1 is a user name", "%1 can edit", shareRow.shownName)
                        checked: shareRow.modelData.canEdit
                        enabled: !dialog.busy
                        onToggled: {
                            if (!dialog.sharing.share(shareRow.modelData.userId, checked))
                                checked = Qt.binding(() => shareRow.modelData.canEdit);
                        }
                    }
                    Controls.Button {
                        objectName: "playlistShareStop_" + shareRow.index
                        text: KI18n.i18nc("@action:button", "Stop Sharing")
                        icon.name: "list-remove-user"
                        enabled: !dialog.busy
                        Accessible.name: KI18n.i18nc("@action:button %1 is a user name", "Stop Sharing with %1", shareRow.shownName)
                        onClicked: dialog.sharing.unshare(shareRow.modelData.userId)
                    }
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
            }

            Controls.Label {
                objectName: "playlistShareNoCandidates"
                Layout.fillWidth: true
                visible: dialog.sharing.usersStatus === PlaylistSharingModel.Ready && dialog.sharing.candidates.length === 0
                opacity: 0.7
                wrapMode: Text.Wrap
                text: KI18n.i18n("No other users on this server")
            }

            RowLayout {
                Layout.fillWidth: true
                visible: dialog.sharing.candidates.length > 0
                spacing: Kirigami.Units.largeSpacing

                ChoiceBox {
                    id: userBox
                    objectName: "playlistShareUser"
                    Layout.fillWidth: true
                    // A long name never pushes the buttons out of the dialog
                    Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                    model: dialog.sharing.candidates
                    textRole: "name"
                    valueRole: "userId"
                    choicePrefix: "playlistShareUser_"
                    enabled: !dialog.busy
                    Accessible.name: KI18n.i18nc("@label:listbox", "User")
                }
                Controls.CheckBox {
                    id: newCanEdit
                    objectName: "playlistShareNewCanEdit"
                    text: KI18n.i18nc("@option:check", "Can edit")
                    enabled: !dialog.busy
                }
                Controls.Button {
                    objectName: "playlistShareAdd"
                    text: KI18n.i18nc("@action:button", "Share")
                    icon.name: "document-share"
                    enabled: !dialog.busy && userBox.currentIndex >= 0
                    onClicked: {
                        if (dialog.sharing.share(userBox.currentValue, newCanEdit.checked))
                            newCanEdit.checked = false;
                    }
                }
            }
        }
    }
}
