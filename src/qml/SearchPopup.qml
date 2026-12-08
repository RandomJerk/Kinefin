// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The search of the libraries, in a popup near the top of the window: the field above the results in five groups (movies, series, episodes, collections, people). The shell opens it (Ctrl+F, the rail's Search entry, the Search row of the Compact drawer); a title opens its details page and a person their page, above the page in front, and the popup closes. While a new term is searched the previous results stay, and a thin progress bar under the field shows only for a slow search
Controls.Popup {
    id: popup
    objectName: "searchPopup"

    required property ConnectionController connection

    // A result was chosen: the shell opens its details page
    signal itemChosen(string itemId)
    // A person was chosen: the shell opens the person page
    signal personChosen(string personId, string personName)
    // The control that had the keyboard before the popup opened is gone: the shell gives the keyboard to the page in front
    signal focusLost

    readonly property int searchState: connection.search.state
    readonly property bool searching: searchState === SearchModel.Searching
    // The groups show only while there is something to show or wait for: a stale group never outlives an empty or too short term
    readonly property bool groupsVisible: searching || searchState === SearchModel.Results
    // A search shorter than this shows no progress bar
    readonly property int slowSearchMs: 300
    property bool slowSearch: false
    // The state the placeholder shows: the one the last finished search left, so that a new term makes it neither blink nor jump
    property int settledState: SearchModel.Empty
    readonly property int placeholderState: searching ? settledState : searchState
    readonly property bool placeholderShown: placeholderState === SearchModel.Empty || placeholderState === SearchModel.TooShort || placeholderState === SearchModel.NoResults
    readonly property real maximumHeight: parent ? parent.height * 0.8 : 0
    // The height of the empty states, which every state keeps at least, so that the popup does not resize at each keystroke
    readonly property real minimumBodyHeight: Kirigami.Units.gridUnit * 18
    // The room of the results and their scroll bar around the content
    readonly property real bodyMargin: Kirigami.Units.gridUnit
    // The rail keeps the leading edge: the popup stands in the area of the page, never over the entries
    readonly property var shell: parent?.Window.window
    readonly property real railWidth: shell?.sidebarWidth ?? 0
    readonly property real areaWidth: Math.max(0, (parent?.width ?? 0) - railWidth)
    // The area starts after the rail, which is on the right in a mirrored layout
    readonly property real areaStart: Application.layoutDirection === Qt.RightToLeft ? 0 : railWidth
    // The room kept on each side of the popup, centred in the area: wider than the scroll bar the page under it shows at its trailing edge (the leading one when mirrored), so that the popup never touches it
    readonly property real sideMargin: Kirigami.Units.gridUnit * 2

    // The control that had the keyboard when the popup opened, which gets it back when the popup closes without a choice
    property Item focusBefore: null
    // A result closed the popup: the page it opens takes the keyboard
    property bool chosen: false

    function focusSearchField() {
        field.forceActiveFocus();
        field.selectAll();
    }

    // Down from the field goes to the first row that has cards
    function focusFirstResults() {
        for (let i = 0; i < resultRows.count; ++i) {
            if (focusRow(resultRows.itemAt(i)))
                return;
        }
    }

    // The row is the delegate of the repeater, which has no type to name
    function focusRow(row): bool {
        if (!row?.visible || !row.hasCards)
            return false;
        row.cards.focusList(Qt.TabFocusReason);
        return true;
    }

    function choose(itemId: string): void {
        chosen = true;
        close();
        itemChosen(itemId);
    }

    function choosePerson(personId: string, personName: string): void {
        chosen = true;
        close();
        personChosen(personId, personName);
    }

    parent: Controls.Overlay.overlay
    modal: true
    focus: true
    closePolicy: Controls.Popup.CloseOnEscape | Controls.Popup.CloseOnPressOutside
    // The border takes one pixel of the popup, the content the rest
    padding: 1
    width: Math.max(0, Math.min(areaWidth - sideMargin * 2, Kirigami.Units.gridUnit * 52))
    height: Math.min(implicitHeight, maximumHeight)
    x: areaStart + Math.round((areaWidth - width) / 2)
    y: Math.round((parent?.height ?? 0) * 0.1)


    onSearchingChanged: {
        if (!searching)
            slowSearch = false;
    }
    onSearchStateChanged: {
        if (!searching)
            settledState = searchState;
    }
    Component.onCompleted: settledState = searchState
    onAboutToShow: {
        const win = parent ? parent.Window.window : null;
        focusBefore = win ? win.activeFocusItem : null;
    }
    onOpened: focusSearchField()
    onClosed: {
        const target = focusBefore;
        focusBefore = null;
        // A chosen result opened its page while the popup was still closing, too early for that page to take the keyboard: it takes it now
        if (chosen) {
            chosen = false;
            focusLost();
            return;
        }
        if (target?.visible && target.enabled && target.Window.window)
            target.forceActiveFocus(Qt.TabFocusReason);
        else
            focusLost();
    }

    // The page under the popup dims, and the shadow sets the popup off from it
    Controls.Overlay.modal: Rectangle {
        color: Qt.rgba(0, 0, 0, 0.35)
    }
    background: Kirigami.ShadowedRectangle {
        color: Kirigami.Theme.backgroundColor
        radius: Kirigami.Units.cornerRadius
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.3)
        shadow.size: Kirigami.Units.gridUnit * 1.5
        shadow.yOffset: Kirigami.Units.smallSpacing
        shadow.color: Qt.rgba(0, 0, 0, 0.5)
    }

    contentItem: ColumnLayout {
        // A popup has no Accessible attached property: its content names it
        Accessible.role: Accessible.Dialog
        Accessible.name: KI18n.i18n("Search")
        spacing: 0

        // The session ends under an open popup: it closes with it
        Connections {
            target: popup.connection
            function onStateChanged() {
                if (popup.connection.state !== ConnectionController.Authenticated)
                    popup.close();
            }
        }

        // The progress bar shows only once a search has lasted `slowSearchMs`
        Timer {
            interval: popup.slowSearchMs
            running: popup.searching && popup.visible
            onTriggered: popup.slowSearch = true
        }

        Kirigami.SearchField {
            id: field
            objectName: "searchField"
            Layout.fillWidth: true
            Layout.margins: Kirigami.Units.gridUnit
            focus: true
            // The shell owns Ctrl+F: the field's own sequence would make it ambiguous
            focusSequences: []
            maximumLength: 128
            autoAccept: false
            placeholderText: KI18n.i18nc("@info:placeholder", "Search")

            // The field is the source of truth while it holds the focus, and follows the term of the search
            onTextChanged: {
                if (text !== popup.connection.search.term)
                    popup.connection.search.term = text;
            }
            onAccepted: popup.connection.search.searchNow()
            Keys.onDownPressed: popup.focusFirstResults()
            Component.onCompleted: text = popup.connection.search.term
        }

        Connections {
            target: popup.connection.search
            function onTermChanged() {
                if (field.text !== popup.connection.search.term)
                    field.text = popup.connection.search.term;
            }
        }

        // The line under the field: the progress bar of a slow search takes its place
        Item {
            Layout.fillWidth: true
            Layout.preferredHeight: Kirigami.Units.smallSpacing
            clip: true

            Kirigami.Separator {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                visible: !progress.visible
                Accessible.ignored: true
            }

            Controls.ProgressBar {
                id: progress
                objectName: "searchProgress"
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                padding: 0
                indeterminate: true
                visible: popup.slowSearch && popup.searching
                Accessible.name: KI18n.i18n("Loading…")
            }
        }

        Flickable {
            id: results
            objectName: "searchResults"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.preferredHeight: Math.max(column.implicitHeight + popup.bodyMargin * 2, popup.minimumBodyHeight)
            contentWidth: width
            contentHeight: column.implicitHeight + popup.bodyMargin * 2
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            Controls.ScrollBar.vertical: Controls.ScrollBar {}

            ColumnLayout {
                id: column
                x: popup.bodyMargin
                y: popup.bodyMargin
                width: results.width - popup.bodyMargin * 2
                spacing: Kirigami.Units.gridUnit

                MessageBox {
                    visible: popup.searchState === SearchModel.AllFailed
                    type: Kirigami.MessageType.Error
                    text: KI18n.i18n("Could not load these results: check the connection to the server and try again")
                    actions: [
                        Kirigami.Action {
                            text: KI18n.i18n("Retry")
                            icon.name: "view-refresh"
                            onTriggered: popup.connection.search.searchNow()
                        }
                    ]
                }

                Item {
                    Layout.fillWidth: true
                    Layout.preferredHeight: popup.minimumBodyHeight - popup.bodyMargin * 2
                    visible: popup.placeholderShown

                    Kirigami.PlaceholderMessage {
                        FadeInOnShow {}
                        anchors.centerIn: parent
                        width: parent.width - Kirigami.Units.largeSpacing * 4
                        text: {
                            switch (popup.placeholderState) {
                            case SearchModel.TooShort:
                                return KI18n.i18n("Keep typing");
                            case SearchModel.NoResults:
                                return KI18n.i18n("No results");
                            default:
                                return KI18n.i18n("Search your libraries");
                            }
                        }
                        explanation: {
                            switch (popup.placeholderState) {
                            case SearchModel.TooShort:
                                return KI18n.i18np("Type at least %1 character", "Type at least %1 characters", popup.connection.search.minTermLength);
                            case SearchModel.NoResults:
                                return KI18n.i18n("Nothing in your libraries matches");
                            default:
                                return KI18n.i18n("Type the name of a movie, series, episode, or person");
                            }
                        }
                        icon.name: popup.placeholderState === SearchModel.NoResults ? "edit-none" : "system-search"
                    }
                }

                Repeater {
                    id: resultRows
                    model: popup.connection.search
                    delegate: ColumnLayout {
                        id: row
                        objectName: "searchGroup_" + index

                        required property int index
                        required property int kind
                        required property int status
                        required property var items
                        required property bool landscape

                        readonly property bool hasCards: items.count > 0
                        readonly property Item cards: cardRow
                        readonly property bool people: kind === SearchModel.People
                        // The poster ratios match MediaCard: the height is the poster plus the two text lines, or the one line of a person's name
                        readonly property real cardWidth: Kirigami.Units.gridUnit * (landscape ? 14 : 8)
                        readonly property real cardHeight: Math.round((cardWidth - Kirigami.Units.smallSpacing * 2) * (landscape ? 9 / 16 : 3 / 2)) + Kirigami.Units.gridUnit * (people ? 2 : 3.5)
                        readonly property string title: {
                            switch (kind) {
                            case SearchModel.Movies:
                                return KI18n.i18n("Movies");
                            case SearchModel.Series:
                                return KI18n.i18n("Series");
                            case SearchModel.Episodes:
                                return KI18n.i18n("Episodes");
                            case SearchModel.Collections:
                                return KI18n.i18n("Collections");
                            default:
                                return KI18n.i18n("People");
                            }
                        }

                        Layout.fillWidth: true
                        // A group still loading shows its previous cards, or nothing: no title and no spinner flash while a term is typed
                        visible: (hasCards || status === SearchModel.Failed) && popup.groupsVisible
                        spacing: Kirigami.Units.smallSpacing

                        Kirigami.Heading {
                            Layout.fillWidth: true
                            level: 2
                            textFormat: Text.PlainText
                            elide: Text.ElideRight
                            Accessible.role: Accessible.Heading
                            text: row.title
                        }

                        MessageBox {
                            visible: row.status === SearchModel.Failed
                            type: Kirigami.MessageType.Error
                            text: KI18n.i18n("Could not load these results: check the connection to the server and try again")
                            actions: [
                                Kirigami.Action {
                                    text: KI18n.i18n("Retry")
                                    icon.name: "view-refresh"
                                    onTriggered: popup.connection.search.retry(row.index)
                                }
                            ]
                        }

                        CardRow {
                            id: cardRow
                            visible: row.hasCards
                            listObjectName: "searchRow_" + row.index
                            model: row.items
                            cardHeight: row.cardHeight
                            accessibleName: row.title
                            pageFlickable: results
                            delegate: row.people ? personCard : mediaCard
                        }

                        Component {
                            id: mediaCard

                            MediaCard {
                                required property int seasonNumber
                                required property int episodeNumber
                                required property string episodeTitle

                                width: row.cardWidth
                                height: row.cardHeight
                                // The list is the one tab stop of its row
                                focusPolicy: Qt.NoFocus
                                landscape: row.landscape
                                loaded: true
                                highlighted: ListView.isCurrentItem && ListView.view.activeFocus
                                onClicked: popup.choose(itemId)
                                subtitle: {
                                    if (episodeNumber >= 0) {
                                        const label = EpisodeLabel.label(seasonNumber, episodeNumber);
                                        return episodeTitle.length > 0 ? KI18n.i18nc("episode label and episode title", "%1 — %2", label, episodeTitle) : label;
                                    }
                                    return year > 0 ? String(year) : "";
                                }
                                spokenSubtitle: {
                                    if (episodeNumber >= 0) {
                                        const label = EpisodeLabel.spoken(seasonNumber, episodeNumber);
                                        return episodeTitle.length > 0 ? KI18n.i18nc("episode label and episode title", "%1 — %2", label, episodeTitle) : label;
                                    }
                                    return year > 0 ? String(year) : "";
                                }
                            }
                        }

                        // A person: the photo and the name, as on the cast cards of a details page; no card menu, since a person has nothing to play or mark
                        Component {
                            id: personCard

                            Controls.ItemDelegate {
                                id: person
                                objectName: "personCard_" + itemId

                                required property string itemId
                                required property string name
                                required property url imageUrl

                                width: row.cardWidth
                                height: row.cardHeight
                                // The list is the one tab stop of its row
                                focusPolicy: Qt.NoFocus
                                highlighted: ListView.isCurrentItem && ListView.view.activeFocus
                                padding: Kirigami.Units.smallSpacing
                                Accessible.name: name
                                onClicked: popup.choosePerson(itemId, name)

                                contentItem: ColumnLayout {
                                    spacing: 0

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.fillHeight: true
                                        Layout.preferredHeight: width * 3 / 2
                                        Layout.bottomMargin: Kirigami.Units.smallSpacing
                                        radius: Kirigami.Units.cornerRadius
                                        color: Kirigami.Theme.alternateBackgroundColor

                                        Kirigami.Icon {
                                            anchors.centerIn: parent
                                            width: Kirigami.Units.iconSizes.huge
                                            height: width
                                            source: "user-identity"
                                            visible: photo.status !== Image.Ready
                                        }

                                        Kirigami.ShadowedImage {
                                            id: photo
                                            anchors.fill: parent
                                            radius: parent.radius
                                            asynchronous: true
                                            fillMode: Image.PreserveAspectCrop
                                            sourceSize.width: width * Screen.devicePixelRatio
                                            // Only URLs built by JellyfinClient::imageUrl belong here
                                            source: person.imageUrl
                                            Accessible.ignored: true
                                        }
                                    }

                                    // The name comes from the server: plain text only
                                    Controls.Label {
                                        Layout.fillWidth: true
                                        elide: Text.ElideRight
                                        maximumLineCount: 1
                                        textFormat: Text.PlainText
                                        text: person.name
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }
}
