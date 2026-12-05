// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The metadata fields Kinefin edits: name, overview, year, official rating (picked from the server's list once it arrives) and genres, and only the overview of a library. Only the changed fields are sent
Kirigami.Dialog {
    id: dialog
    objectName: "editMetadataDialog"

    required property ConnectionController connection
    required property ItemDetailsModel details
    // The window shows the notifications
    required property var shell

    // The write is acknowledged by the page's Connections (the window's for a library), which reload the item and notify; the dialog closes only once the server answers
    property bool saving: false

    // The window's dialog for a library, which offers only the overview: a library has no year, rating or genres, and its name is the server's library setting, so a name posted to its item may not outlive the next scan of the library (not verified)
    property bool library: false

    // The rows of the rating box once the server's ratings arrive: None, the server's names in its order, and the item's own rating when the list lacks it. Until then, and when they cannot be read, the rating is a text field
    property var ratingRows: []
    property bool ratingsLoaded: false
    // An answer for this item is awaited: one still on its way from an earlier opening serves this one too
    property bool ratingsWanted: false
    readonly property string ratingValue: !ratingsLoaded ? ratingField.text.trim() : ratingChoice.currentIndex >= 0 ? String(ratingChoice.currentValue) : details.officialRating

    readonly property string newName: nameField.text.trim()
    readonly property var newGenres: genresField.text.split(",").map(value => value.trim()).filter(value => value.length > 0)
    readonly property bool genresChanged: !library && newGenres.join("\u0000") !== details.genres.join("\u0000")
    // The same limits the client enforces: a field over them would be refused without telling why
    readonly property bool overviewValid: overviewField.text.length <= 16384
    readonly property bool genresValid: library || (newGenres.length <= 20
                                                    && newGenres.every(value => value.length <= 128))
    readonly property bool changed: overviewField.text !== details.overview
                                    || !library && (newName !== details.name
                                                    || yearField.value !== details.year
                                                    || ratingValue !== details.officialRating
                                                    || genresChanged)
    readonly property bool acceptable: (library || newName.length > 0) && changed && overviewValid
                                       && genresValid

    // One size in every state: the overview takes the room the other fields leave, and the dialog must not move when a warning shows. The room the window leaves is a limit too, and the opening animation starts the dialog two grid units lower, so it must not reach the window edge while it moves
    readonly property real totalHeight: Math.min(Kirigami.Units.gridUnit * 28, absoluteMaximumHeight - Kirigami.Units.gridUnit * 4)
    readonly property real bodyHeight: Math.max(Kirigami.Units.gridUnit * 8, totalHeight - implicitHeaderHeight - implicitFooterHeight)

    title: KI18n.i18n("Edit Metadata")
    preferredWidth: Kirigami.Units.gridUnit * 30
    standardButtons: Kirigami.Dialog.Cancel
    customFooterActions: [
        Kirigami.Action {
            objectName: "editMetadataSave"
            text: KI18n.i18n("Save")
            icon.name: "document-save"
            enabled: dialog.acceptable && !dialog.saving
            onTriggered: dialog.save()
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    function sameItem(itemId) {
        return itemId.toLowerCase().replace(/-/g, "") === dialog.details.itemId.toLowerCase().replace(/-/g, "");
    }

    Connections {
        target: dialog.connection
        function onItemUpdated(itemId) {
            if (!dialog.sameItem(itemId))
                return;
            dialog.saving = false;
            dialog.close();
        }
        function onItemUpdateFailed(itemId, status) {
            if (dialog.sameItem(itemId))
                dialog.saving = false;
        }
        function onMetadataEditorReady(itemId, ratings, providers) {
            if (!dialog.ratingsWanted || !dialog.sameItem(itemId))
                return;
            dialog.ratingsWanted = false;
            const current = dialog.details.officialRating;
            // A rating typed while the list loaded stays in the field
            if (ratings.length === 0 || ratingField.text.trim() !== current)
                return;
            const rows = [{ text: KI18n.i18nc("@item:inlistbox no official rating", "None"), value: "" }];
            for (const name of ratings)
                rows.push({ text: name, value: name });
            if (current.length > 0 && ratings.indexOf(current) < 0)
                rows.push({ text: current, value: current });
            dialog.ratingRows = rows;
            ratingChoice.currentIndex = Math.max(0, rows.findIndex(row => row.value === current));
            // The field hides: its keyboard focus goes to the box that takes its place
            const hadFocus = ratingField.activeFocus;
            dialog.ratingsLoaded = true;
            if (hadFocus)
                ratingChoice.forceActiveFocus(Qt.OtherFocusReason);
        }
        function onMetadataEditorFailed(itemId, status) {
            if (dialog.sameItem(itemId))
                dialog.ratingsWanted = false;
        }
    }

    function save() {
        if (!acceptable || saving)
            return;
        const fields = {};
        if (overviewField.text !== details.overview)
            fields.Overview = overviewField.text;
        if (!library) {
            if (newName !== details.name)
                fields.Name = newName;
            if (yearField.value !== details.year)
                fields.ProductionYear = yearField.value;
            if (ratingValue !== details.officialRating)
                fields.OfficialRating = ratingValue;
            if (genresChanged)
                fields.Genres = newGenres;
        }
        if (!connection.updateItem(details.itemId, fields)) {
            shell.showPassiveNotification(KI18n.i18n("The metadata could not be saved: wait for the changes on their way and try again"));
            return;
        }
        saving = true;
    }

    onAboutToShow: {
        saving = false;
        nameField.text = details.name;
        overviewField.text = details.overview;
        yearField.value = details.year;
        ratingField.text = details.officialRating;
        genresField.text = details.genres.join(", ");
        ratingsLoaded = false;
        ratingRows = [];
        // A library has no rating to pick
        ratingsWanted = !library;
        if (ratingsWanted)
            connection.fetchMetadataEditor(details.itemId);
    }

    Item {
        implicitHeight: dialog.bodyHeight

        ColumnLayout {
            anchors {
                fill: parent
                margins: Kirigami.Units.largeSpacing * 2
            }
            spacing: Kirigami.Units.largeSpacing

            ColumnLayout {
                Layout.fillWidth: true
                visible: !dialog.library
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: KI18n.i18nc("@label:textbox", "Name:")
                }
                Controls.TextField {
                    id: nameField
                    objectName: "editMetadataName"
                    Layout.fillWidth: true
                    maximumLength: 512
                    Accessible.name: KI18n.i18n("Name")
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                Layout.fillHeight: true
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: KI18n.i18nc("@label:textbox", "Overview:")
                }
                // The text scrolls inside the box: a long overview neither moves the fields under it nor resizes the dialog
                Controls.ScrollView {
                    objectName: "editMetadataOverviewBox"
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.preferredHeight: Kirigami.Units.gridUnit * 4
                    Layout.minimumHeight: Kirigami.Units.gridUnit * 4

                    Controls.TextArea {
                        id: overviewField
                        objectName: "editMetadataOverview"
                        wrapMode: Text.Wrap
                        Accessible.name: KI18n.i18n("Overview")
                        // Tab leaves the field instead of typing a tab: for a library, which shows no other field, along the focus chain of the dialog
                        Keys.priority: Keys.BeforeItem
                        Keys.onTabPressed: (dialog.library ? overviewField.nextItemInFocusChain(true) : yearField)?.forceActiveFocus(Qt.TabFocusReason)
                        Keys.onBacktabPressed: (dialog.library ? overviewField.nextItemInFocusChain(false) : nameField)?.forceActiveFocus(Qt.BacktabFocusReason)
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                visible: !dialog.library
                spacing: Kirigami.Units.largeSpacing

                ColumnLayout {
                    Layout.alignment: Qt.AlignTop
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: KI18n.i18nc("@label:spinbox", "Year:")
                    }
                    Controls.SpinBox {
                        id: yearField
                        objectName: "editMetadataYear"
                        from: 0
                        to: 9999
                        Accessible.name: KI18n.i18n("Year")
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignTop
                    spacing: Kirigami.Units.smallSpacing

                    Controls.Label {
                        text: KI18n.i18nc("@label:textbox", "Official rating:")
                    }
                    Controls.TextField {
                        id: ratingField
                        objectName: "editMetadataRating"
                        Layout.fillWidth: true
                        visible: !dialog.ratingsLoaded
                        maximumLength: 64
                        Accessible.name: KI18n.i18n("Official rating")
                    }
                    ChoiceBox {
                        id: ratingChoice
                        objectName: "editMetadataRatingChoice"
                        Layout.fillWidth: true
                        visible: dialog.ratingsLoaded
                        model: dialog.ratingRows
                        textRole: "text"
                        valueRole: "value"
                        choicePrefix: "editMetadataRatingChoice_"
                        Accessible.name: KI18n.i18n("Official rating")
                    }
                }
            }

            ColumnLayout {
                Layout.fillWidth: true
                visible: !dialog.library
                spacing: Kirigami.Units.smallSpacing

                Controls.Label {
                    text: KI18n.i18nc("@label:textbox", "Genres:")
                }
                Controls.TextField {
                    id: genresField
                    objectName: "editMetadataGenres"
                    Layout.fillWidth: true
                    placeholderText: KI18n.i18n("Drama, Thriller")
                    Accessible.name: KI18n.i18n("Genres")
                }
            }

            // One box at a time: the overview first
            MessageBox {
                objectName: "editMetadataInvalid"
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                visible: !dialog.overviewValid || !dialog.genresValid
                type: Kirigami.MessageType.Warning
                text: !dialog.overviewValid ? KI18n.i18n("The overview is limited to 16384 characters") : KI18n.i18n("Use at most 20 genres, each of 128 characters at most")
            }
        }
    }
}
