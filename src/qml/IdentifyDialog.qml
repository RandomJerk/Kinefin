// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// Identify: search the metadata providers of a movie, a series, a collection or a person by name, year or provider ID, and apply one match
Kirigami.Dialog {
    id: dialog
    objectName: "identifyDialog"

    required property ConnectionController connection
    required property string itemId
    // Movie, Series, BoxSet or Person
    required property string itemType
    required property string itemName
    property int itemYear: 0
    // The window shows the notifications
    required property var shell

    // A match was applied: the caller reads the item again
    signal matchApplied()

    // A collection or a person has no year to search by
    readonly property bool hasYear: itemType === "Movie" || itemType === "Series"
    // The rows of the provider box, each {text, value} with the provider's key as the value, from the server's editor choices once they arrive; the provider row shows only when there are some
    property var providerRows: []
    // An answer for this item is awaited: one still on its way from an earlier opening serves this one too
    property bool providersWanted: false
    readonly property string providerId: providerRows.length > 0 ? providerIdField.text.trim() : ""

    property var results: []
    property bool searching: false
    property string problem: ""
    property int problemType: Kirigami.MessageType.Error

    // One size in every state: the matches take the room the search leaves, and the dialog must not move while it searches or when the answer comes. The room the window leaves is a limit too, and the opening animation starts the dialog two grid units lower, so it must not reach the window edge while it moves
    readonly property real totalHeight: Math.min(Kirigami.Units.gridUnit * 28, absoluteMaximumHeight - Kirigami.Units.gridUnit * 4)
    readonly property real bodyHeight: Math.max(Kirigami.Units.gridUnit * 8, totalHeight - implicitHeaderHeight - implicitFooterHeight)

    title: KI18n.i18n("Identify")
    preferredWidth: Kirigami.Units.gridUnit * 30
    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            id: applyAction
            objectName: "identifyApply"
            text: KI18n.i18nc("@action:button", "Apply Match")
            icon.name: "dialog-ok-apply"
            enabled: list.currentIndex >= 0 && !dialog.searching
            onTriggered: dialog.applyResult(list.currentIndex)
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    function search() {
        if (searching)
            return;
        searching = true;
        problem = "";
        results = [];
        const ids = {};
        if (providerId.length > 0 && providerBox.currentIndex >= 0)
            ids[providerBox.currentValue] = providerId;
        if (!connection.remoteSearch(itemId, itemType, nameField.text, hasYear ? yearField.value : 0, ids)) {
            searching = false;
            problemType = Kirigami.MessageType.Error;
            problem = KI18n.i18n("The search could not be started: wait for the previous one or check the connection");
        }
    }

    // Return in the list hands the focus to the Apply button, which is what overwrites the item's metadata
    function focusApply() {
        const button = customFooterButton(applyAction);
        if (button?.enabled)
            button.forceActiveFocus(Qt.TabFocusReason);
    }

    function applyResult(index) {
        if (searching || index < 0 || index >= results.length)
            return;
        if (!connection.applyRemoteSearch(itemId, results[index]))
            shell.showPassiveNotification(KI18n.i18n("The match could not be applied: wait for the previous change or check the connection"));
    }

    // What a provider's id names, when it is not the kind of item being identified
    function kindName(type) {
        switch (type) {
        case "Movie":
            return KI18n.i18nc("@item kind of item a provider id names", "Movie");
        case "Series":
            return KI18n.i18nc("@item kind of item a provider id names", "Series");
        case "Season":
            return KI18n.i18nc("@item kind of item a provider id names", "Season");
        case "Episode":
            return KI18n.i18nc("@item kind of item a provider id names", "Episode");
        case "BoxSet":
            return KI18n.i18nc("@item kind of item a provider id names", "Collection");
        case "Person":
            return KI18n.i18nc("@item kind of item a provider id names", "Person");
        }
        return "";
    }

    onOpened: {
        nameField.text = itemName;
        yearField.value = hasYear ? itemYear : 0;
        providerIdField.text = "";
        providerRows = [];
        providersWanted = true;
        connection.fetchMetadataEditor(itemId);
        search();
    }

    Connections {
        target: dialog.connection
        function onRemoteSearchFinished(itemId, results) {
            if (!dialog.sameItem(itemId))
                return;
            dialog.searching = false;
            dialog.results = results;
            // No match is selected until the user picks one
            list.currentIndex = -1;
            if (results.length > 0)
                list.forceActiveFocus(Qt.PopupFocusReason);
            dialog.problemType = Kirigami.MessageType.Information;
            const byId = dialog.providerRows.length > 0;
            if (results.length > 0)
                dialog.problem = "";
            else if (dialog.hasYear)
                dialog.problem = byId ? KI18n.i18n("No matches: try another name, year or provider ID") : KI18n.i18n("No matches: try another name or year");
            else
                dialog.problem = byId ? KI18n.i18n("No matches: try another name or provider ID") : KI18n.i18n("No matches: try another name");
        }
        function onMetadataEditorReady(itemId, ratings, providers) {
            if (!dialog.providersWanted || !dialog.sameItem(itemId))
                return;
            dialog.providersWanted = false;
            dialog.providerRows = providers.map(provider => {
                const kind = provider.type !== dialog.itemType ? dialog.kindName(provider.type) : "";
                return {
                    text: kind.length > 0 ? KI18n.i18nc("@item:inlistbox %1 provider name, %2 kind of item it identifies", "%1 (%2)", provider.name, kind) : provider.name,
                    value: provider.key
                };
            });
        }
        function onMetadataEditorFailed(itemId, status) {
            if (dialog.sameItem(itemId))
                dialog.providersWanted = false;
        }
        function onRemoteSearchFailed(itemId, status) {
            if (!dialog.sameItem(itemId))
                return;
            dialog.searching = false;
            dialog.problemType = Kirigami.MessageType.Error;
            dialog.problem = KI18n.i18n("The search failed: check the server’s metadata providers and the connection");
        }
        function onRemoteSearchApplied(itemId) {
            if (!dialog.sameItem(itemId))
                return;
            dialog.matchApplied();
            dialog.close();
            dialog.shell.showPassiveNotification(KI18n.i18n("Metadata updated from the selected match"));
        }
        function onRemoteSearchApplyFailed(itemId, status) {
            if (!dialog.sameItem(itemId))
                return;
            dialog.shell.showPassiveNotification(KI18n.i18n("The match could not be applied: check the connection to the server and try again"));
        }
    }

    function sameItem(otherId) {
        return otherId.toLowerCase().replace(/-/g, "") === dialog.itemId.toLowerCase().replace(/-/g, "");
    }

    // The search on top, the matches in the room that is left
    Item {
        implicitHeight: dialog.bodyHeight

        ColumnLayout {
            anchors.fill: parent
            spacing: 0

            ColumnLayout {
                Layout.fillWidth: true
                Layout.margins: Kirigami.Units.largeSpacing * 2
                spacing: Kirigami.Units.largeSpacing

                GridLayout {
                    Layout.fillWidth: true
                    columns: 3
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        Layout.row: 0
                        Layout.column: 0
                        text: KI18n.i18nc("@label:textbox", "Name:")
                    }
                    Controls.Label {
                        Layout.row: 0
                        Layout.column: 1
                        visible: dialog.hasYear
                        text: KI18n.i18nc("@label:spinbox", "Year:")
                    }
                    Controls.TextField {
                        id: nameField
                        objectName: "identifyName"
                        Layout.row: 1
                        Layout.column: 0
                        Layout.fillWidth: true
                        maximumLength: 512
                        Accessible.name: KI18n.i18n("Name")
                        onAccepted: dialog.search()
                    }
                    Controls.SpinBox {
                        id: yearField
                        objectName: "identifyYear"
                        Layout.row: 1
                        Layout.column: 1
                        visible: dialog.hasYear
                        from: 0
                        to: 9999
                        Accessible.name: KI18n.i18n("Year")
                    }
                    Controls.Button {
                        objectName: "identifySearch"
                        Layout.row: 1
                        Layout.column: 2
                        text: KI18n.i18nc("@action:button", "Search")
                        icon.name: "edit-find"
                        enabled: !dialog.searching && (nameField.text.trim().length > 0 || dialog.providerId.length > 0)
                        onClicked: dialog.search()
                    }
                    Controls.Label {
                        Layout.row: 2
                        Layout.column: 0
                        Layout.columnSpan: 3
                        // Apart from the fields above, as each label stands over its own field
                        Layout.topMargin: Kirigami.Units.largeSpacing
                        visible: dialog.providerRows.length > 0
                        text: KI18n.i18nc("@label:textbox", "Provider ID:")
                    }
                    RowLayout {
                        objectName: "identifyProviderRow"
                        Layout.row: 3
                        Layout.column: 0
                        Layout.columnSpan: 3
                        Layout.fillWidth: true
                        visible: dialog.providerRows.length > 0
                        spacing: Kirigami.Units.largeSpacing

                        ChoiceBox {
                            id: providerBox
                            objectName: "identifyProvider"
                            // A long provider name never squeezes the id field out
                            Layout.preferredWidth: Kirigami.Units.gridUnit * 10
                            model: dialog.providerRows
                            textRole: "text"
                            valueRole: "value"
                            choicePrefix: "identifyProvider_"
                            Accessible.name: KI18n.i18n("Provider")
                        }
                        Controls.TextField {
                            id: providerIdField
                            objectName: "identifyProviderId"
                            Layout.fillWidth: true
                            maximumLength: 128
                            Accessible.name: KI18n.i18n("Provider ID")
                            onAccepted: dialog.search()
                        }
                    }
                }

                MessageBox {
                    objectName: "identifyProblem"
                    Layout.fillWidth: true
                    visible: dialog.problem.length > 0
                    type: dialog.problemType
                    text: dialog.problem
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true

                ListView {
                    id: list
                    objectName: "identifyResults"

                    // The room of the vertical scroll bar, so that it does not cover the end of a row
                    readonly property real barRoom: bar.size < 1 ? bar.implicitWidth : 0

                    anchors.fill: parent
                    visible: list.count > 0
                    clip: true
                    model: dialog.results
                    keyNavigationEnabled: true
                    activeFocusOnTab: true
                    currentIndex: -1
                    Accessible.role: Accessible.List
                    Accessible.name: KI18n.i18n("Matches")
                    Keys.onReturnPressed: dialog.focusApply()
                    Keys.onEnterPressed: dialog.focusApply()
                    Controls.ScrollBar.vertical: Controls.ScrollBar {
                        id: bar
                        policy: Controls.ScrollBar.AsNeeded
                    }

                    delegate: Controls.ItemDelegate {
                        id: row

                        required property int index
                        required property var modelData

                        objectName: "identifyRow_" + index
                        width: list.width - list.barRoom
                        focusPolicy: Qt.NoFocus
                        // The selected match stays marked while the focus is on Apply
                        highlighted: ListView.isCurrentItem
                        Accessible.name: row.modelData.name
                        onClicked: {
                            list.currentIndex = row.index;
                            list.forceActiveFocus(Qt.MouseFocusReason);
                        }

                        PlainToolTip {
                            visible: row.hovered && resultName.truncated
                            text: row.modelData.name
                        }

                        contentItem: RowLayout {
                            spacing: Kirigami.Units.largeSpacing

                            // The provider's artwork, when the server gave an https URL on a known provider domain
                            Rectangle {
                                Layout.preferredWidth: Kirigami.Units.gridUnit * 3
                                Layout.preferredHeight: Kirigami.Units.gridUnit * 4.5
                                color: Kirigami.Theme.alternateBackgroundColor
                                radius: Kirigami.Units.smallSpacing
                                border.width: 1
                                border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
                                clip: true

                                Image {
                                    id: resultPoster
                                    anchors.fill: parent
                                    asynchronous: true
                                    fillMode: Image.PreserveAspectCrop
                                    sourceSize.width: width * Screen.devicePixelRatio
                                    source: row.modelData.imageUrl
                                }
                                Kirigami.Icon {
                                    anchors.centerIn: parent
                                    visible: resultPoster.status !== Image.Ready
                                    width: Kirigami.Units.iconSizes.large
                                    height: width
                                    source: dialog.itemType === "Person" ? "user-identity" : "video-x-generic"
                                    opacity: 0.7
                                }
                            }

                            ColumnLayout {
                                spacing: 0

                                Controls.Label {
                                    id: resultName
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    maximumLineCount: 1
                                    textFormat: Text.PlainText
                                    text: row.modelData.name
                                }
                                Controls.Label {
                                    Layout.fillWidth: true
                                    elide: Text.ElideRight
                                    maximumLineCount: 1
                                    opacity: 0.7
                                    textFormat: Text.PlainText
                                    text: {
                                        const parts = [];
                                        if (row.modelData.year > 0)
                                            parts.push(String(row.modelData.year));
                                        if (row.modelData.provider.length > 0)
                                            parts.push(row.modelData.provider);
                                        return parts.join(" · ");
                                    }
                                }
                            }
                        }
                    }
                }

                Controls.BusyIndicator {
                    anchors.centerIn: parent
                    running: dialog.searching
                    visible: dialog.searching
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
            }
        }
    }
}
