// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami
import org.kde.kirigamiaddons.delegates as Delegates
import org.kde.kirigamiaddons.formcard as FormCard

// The settings of this device and, while signed in, the preferences the user keeps on the Jellyfin server: a list of entries beside one content pane. The client settings apply at once; the User entry is a draft with its own Save bar. In a narrow window the list shows alone and an entry opens in place of it (Back closes the entry before it leaves Settings)
Kirigami.Page {
    id: page
    // Null in a window that is not Main
    readonly property var shell: Window.window
    objectName: "settingsPage"
    required property ClientSettings settings
    required property ConnectionController connection

    // The row toolbar is ToolBar everywhere (Main.qml): this page keeps its identity in the top bar instead
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None

    title: KI18n.i18n("Settings")
    padding: 0

    readonly property bool signedIn: connection.state === ConnectionController.Authenticated
    // The height of the bar at the bottom of the page: the mini player docks above it instead of over its buttons
    readonly property real miniPlayerClearance: saveBar.visible ? saveBar.height : 0
    // The server can deny downloads to this user: the entry and its settings disappear with the permission
    readonly property bool downloadsAvailable: signedIn && connection.downloads.canDownload
    // The warning of a volume above 100% shows while the setting is on, as soon as it changes
    property bool volumeBoost: settings.value("audio", "volume_boost") === true
    Connections {
        target: page.settings
        function onValueChanged(section, key) {
            if (section === "audio" && key === "volume_boost")
                page.volumeBoost = page.settings.value("audio", "volume_boost") === true;
        }
    }
    // What the profile's mpv.conf holds (`path`, `exists`, `applied`, `problems`), read again when the mpv Configuration entry shows and on Check Again
    property var mpvConfReport: ({ path: "", exists: false, applied: 0, problems: [] })
    // The first few problems, one line each, in plain words
    readonly property string mpvConfProblemText: {
        const lines = mpvConfReport.problems.slice(0, 5).map(problem => {
            if (problem.line === 0)
                return problem.kind === "tooLong" ? KI18n.i18n("The file is too large, nothing of it is read") : KI18n.i18n("The file cannot be read: it is not a regular file or cannot be opened");
            switch (problem.kind) {
            case "section":
                return KI18n.i18n("Line %1: profile sections are not supported, the lines from here on are ignored", problem.line);
            case "notAllowed":
                return KI18n.i18n("Line %1: the option %2 is not allowed", problem.line, problem.name);
            case "tooLong":
                return KI18n.i18n("Line %1: the line or the file is too long", problem.line);
            case "unknownOption":
                return KI18n.i18n("Line %1: mpv does not know the option %2", problem.line, problem.name);
            case "badValue":
                return KI18n.i18n("Line %1: mpv does not accept the value of %2", problem.line, problem.name);
            }
            return KI18n.i18n("Line %1: this is not an option line", problem.line);
        });
        const more = mpvConfReport.problems.length - lines.length;
        if (more > 0)
            lines.push(KI18n.i18np("and %1 more", "and %1 more", more));
        return [mpvConfReport.problems[0]?.line === 0 ? KI18n.i18n("mpv.conf is not used") : KI18n.i18n("These lines of mpv.conf are skipped, the others are valid")].concat(lines).join("\n");
    }
    function refreshMpvConf() {
        mpvConfReport = settings.mpvConfReport();
    }
    // The series with an automatic download rule; the revision is part of the expression so that it follows the rule store
    readonly property int ruleCount: downloadsAvailable && connection.downloads.rulesRevision >= 0 ? connection.downloads.seriesRules().length : 0
    readonly property var deviceEntries: [
        { section: "main", title: KI18n.i18n("General"), icon: "preferences-system-windows" },
        { section: "audio", title: KI18n.i18n("Audio"), icon: "audio-speakers" },
        { section: "video", title: KI18n.i18n("Video"), icon: "video-display" },
        { section: "subtitles", title: KI18n.i18n("Subtitles"), icon: "media-view-subtitles-symbolic" },
        { section: "library", title: KI18n.i18n("Library"), icon: "folder-videos" }
    ].concat(downloadsAvailable ? [{ section: "downloads", title: KI18n.i18n("Downloads"), icon: "folder-download-symbolic" }] : []).concat([
        { section: "other", title: KI18n.i18n("mpv Configuration"), icon: "preferences-other" }
    ])
    readonly property var accountEntries: signedIn ? [{ section: "user", title: KI18n.i18n("User"), icon: "preferences-desktop-user" }] : []
    readonly property var entries: deviceEntries.concat(accountEntries)
    property string activeSection: "main"
    // The User form holds dozens of rows and takes a moment to build: it starts a few frames after the entry is chosen, so the list, the heading and the spinner show the choice first (built asynchronously instead, it crashed in the tests, cause not found)
    property bool userFormReady: false
    onActiveSectionChanged: {
        if (activeSection === "other")
            refreshMpvConf();
        userFormReady = false;
        if (activeSection === "user")
            userFormDelay.restart();
    }
    Component.onCompleted: {
        if (activeSection === "user")
            userFormDelay.restart();
    }
    Timer {
        id: userFormDelay
        interval: 50
        onTriggered: page.userFormReady = page.activeSection === "user"
    }
    // Narrow windows only: the entry shows in place of the list
    property bool entryOpen: false
    // The list folds where the shell's wide mode ends (Main.qml owns the limit)
    readonly property bool narrow: width < (page.shell?.wideLimit ?? 0)
    readonly property var activeEntry: entries.find(entry => entry.section === activeSection) ?? entries[0]
    readonly property real contentMargin: Kirigami.Units.largeSpacing * 2
    // The Flickable the scroll view makes of its content
    readonly property var scroller: settingsView.contentItem
    // The form of the User entry while it is alive: one form at a time, whatever the width (the Loader is the same in both modes)
    readonly property var userFormItem: userForm.item
    // The shell reads this before it drops the page
    readonly property bool hasUnsavedChanges: userFormItem?.hasUnsavedChanges ?? false
    // The entry of the other list that holds the same kind of choice: the preferences on the server and the settings of this device overlap on audio, subtitles and libraries
    readonly property string twinText: {
        switch (activeSection) {
        case "audio":
            return KI18n.i18n("Audio language and tracks");
        case "subtitles":
            return KI18n.i18n("Subtitle language and mode");
        case "library":
            return KI18n.i18n("Libraries on Home and their order");
        }
        return "";
    }

    // Runs `proceed` at once, or once the user saved or discarded the draft of the User entry
    function askBeforeLeaving(proceed) {
        if (hasUnsavedChanges)
            userFormItem.askBeforeLeaving(proceed);
        else
            proceed();
    }

    // Leaving the User entry for another asks first; the entry already showing is not opened again
    function selectSection(section) {
        if (section === activeSection && entryOpen)
            return;
        const open = () => {
            activeSection = section;
            entryOpen = true;
            if (scroller)
                scroller.contentY = 0;
        };
        if (activeSection === "user" && section !== "user")
            askBeforeLeaving(open);
        else
            open();
    }

    function focusPrimary() {
        if (narrow && entryOpen) {
            if (activeSection === "user" && userFormItem)
                userFormItem.focusPrimary();
            else
                settingsView.forceActiveFocus(Qt.TabFocusReason);
            return;
        }
        entryRepeater.itemAt(entries.findIndex(entry => entry.section === activeSection))?.forceActiveFocus(Qt.TabFocusReason);
    }

    // Tab or an arrow through a long form scrolls the view to the row that takes the focus
    function revealFocus() {
        const target = page.shell?.activeFocusItem;
        for (let item = target; item; item = item.parent) {
            if (item === page) {
                Spatial.reveal(target);
                return;
            }
        }
    }

    onBackRequested: event => {
        if (narrow && entryOpen) {
            // The entry closes first, and with a draft it asks
            event.accepted = true;
            askBeforeLeaving(() => page.entryOpen = false);
            return;
        }
        if (!hasUnsavedChanges)
            return;
        event.accepted = true;
        askBeforeLeaving(() => page.shell.pageStack.goBack());
    }
    onEntryOpenChanged: {
        if (narrow)
            Qt.callLater(focusPrimary);
    }
    // The entry showing went: the session ended
    onEntriesChanged: {
        if (!entries.some(entry => entry.section === activeSection)) {
            activeSection = "main";
            entryOpen = false;
        }
    }

    Connections {
        target: page.shell
        function onActiveFocusItemChanged() {
            page.revealFocus();
        }
    }

    Component {
        id: entryDelegate

        Delegates.RoundedItemDelegate {
            id: entry

            required property var modelData

            objectName: "settingsCategory_" + modelData.section
            Layout.fillWidth: true
            text: modelData.title
            icon.name: modelData.icon
            checked: !page.narrow && page.activeSection === modelData.section
            onClicked: {
                // The keys follow the pointer: the row the page focused when it opened would keep its focus frame and look chosen too
                entry.forceActiveFocus(Qt.MouseFocusReason);
                page.selectSection(modelData.section);
            }
            Accessible.name: modelData.title
        }
    }

    Component {
        id: userFormComponent

        UserPreferencesForm {
            connection: page.connection
            onLinkRequested: section => page.selectSection(section)
        }
    }

    RowLayout {
        anchors.fill: parent
        spacing: 0

        Item {
            id: listPane
            objectName: "settingsEntryList"
            Layout.fillHeight: true
            Layout.fillWidth: page.narrow
            Layout.preferredWidth: Kirigami.Units.gridUnit * 13
            visible: !page.narrow || !page.entryOpen

            Kirigami.Theme.colorSet: Kirigami.Theme.View
            Kirigami.Theme.inherit: false

            Rectangle {
                anchors.fill: parent
                color: Kirigami.Theme.backgroundColor
            }

            Controls.ScrollView {
                anchors.fill: parent
                contentWidth: availableWidth

                ColumnLayout {
                    width: Math.max(0, parent.width)
                    spacing: 0

                    CornerStrip {}

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 0

                        // Signed out, the window has no bar and its menu button goes while Settings shows: the way back stands before the heading, for a pointer with no back button
                        PageBackButton {
                            objectName: "settingsBackButton"
                            Layout.leftMargin: Kirigami.Units.smallSpacing
                            visible: page.shell?.cornerMenu ?? false
                        }
                        // The page has no title bar: the list names itself, as System Settings does
                        Kirigami.ListSectionHeader {
                            objectName: "settingsListHeader"
                            Layout.fillWidth: true
                            // A heading, never a tab stop
                            focusPolicy: Qt.NoFocus
                            text: KI18n.i18nc("@title:group", "Settings")
                        }
                    }

                    Repeater {
                        id: entryRepeater
                        model: page.entries
                        delegate: entryDelegate
                    }
                }
            }
        }
        Kirigami.Separator {
            Layout.fillHeight: true
            visible: !page.narrow
        }
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !page.narrow || page.entryOpen
            spacing: 0

            // The way back to the list while an entry hides it, in the bar the other pages have: the window's header has the button otherwise, and it is hidden where the sidebar or the drawer's button shows
            PageToolbar {
                id: settingsBar
                Layout.fillWidth: true
                backShown: page.narrow && page.entryOpen && !(page.shell?.header?.visible ?? false)
            }

            Controls.ScrollView {
                id: settingsView
                objectName: "settingsContentView"
                Layout.fillWidth: true
                Layout.fillHeight: true
                contentWidth: availableWidth

                // Under the bar of a narrow page only: the shadow shows once the entry has scrolled
                TopShadow {
                    parent: settingsView
                    z: 1
                    visible: settingsBar.shown
                    atStart: page.scroller?.atYBeginning ?? true
                }

                // Another section fades in instead of standing there at once
                // On the GUI thread: a render-thread animator can leave a stale frame when its item is hidden mid-fade
                NumberAnimation {
                    id: sectionFade
                    property: "opacity"
                    target: settingsView
                    from: 0
                    to: 1
                    duration: Kirigami.Units.longDuration
                    easing.type: Easing.OutCubic
                }
                Connections {
                    target: page
                    function onActiveSectionChanged() {
                        sectionFade.restart();
                    }
                    function onEntryOpenChanged() {
                        if (page.entryOpen)
                            sectionFade.restart();
                    }
                }

                ColumnLayout {
                    // The room of the vertical scroll bar stays free while the bar hides, so the centred content keeps its place when the bar comes and goes (the bar takes the left side in a right-to-left layout)
                    readonly property var scrollBar: settingsView.Controls.ScrollBar.vertical
                    readonly property real scrollBarRoom: scrollBar && scrollBar.interactive && !scrollBar.visible ? scrollBar.width : 0
                    x: settingsView.mirrored ? scrollBarRoom : 0
                    width: settingsView.availableWidth - scrollBarRoom
                    spacing: Kirigami.Units.largeSpacing

                    Kirigami.Heading {
                        objectName: "settingsContentHeading"
                        Layout.fillWidth: true
                        Layout.maximumWidth: Kirigami.Units.gridUnit * 30
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: Kirigami.Units.largeSpacing * 2
                        Layout.leftMargin: page.contentMargin
                        Layout.rightMargin: page.contentMargin
                        level: 1
                        textFormat: Text.PlainText
                        text: page.activeEntry.title
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Layout.leftMargin: page.contentMargin
                        Layout.rightMargin: page.contentMargin
                        spacing: 0
                        visible: page.activeSection !== "user"

                        MessageBox {
                            objectName: "certificateErrorsWarning"
                            Layout.fillWidth: true
                            Layout.topMargin: Kirigami.Units.largeSpacing
                            Layout.bottomMargin: Kirigami.Units.largeSpacing
                            visible: page.activeSection === "main" && (page.settings.certificateErrorsIgnored ?? false)
                            type: Kirigami.MessageType.Warning
                            text: (page.settings.certificateErrorsIgnoredByCommandLine ?? false) ? KI18n.i18n("Certificate errors are ignored for this run (--ignore-certificate-errors): anyone on the network could read the password and the session") : KI18n.i18n("Certificate errors are ignored: anyone on the network could read the password and the session")
                        }

                        Repeater {
                            model: page.settings.sectionGroups(page.activeSection)
                            delegate: ColumnLayout {
                                id: group

                                required property string modelData
                                required property int index

                                Layout.fillWidth: true
                                spacing: 0

                                FormCard.FormHeader {
                                    visible: group.modelData.length > 0
                                    title: group.modelData
                                }
                                FormCard.FormCard {
                                    objectName: "settingsGroupCard_" + group.index
                                    Layout.fillWidth: true

                                    Repeater {
                                        model: page.settings.sectionModel(page.activeSection, group.modelData)
                                        delegate: SettingRow {
                                            groupTitle: group.modelData
                                            certificateErrorsForced: page.settings.certificateErrorsIgnoredByCommandLine
                                        }
                                    }
                                }
                                // Under the card that holds the switch (Output, the first of Audio), so the switch stays under the pointer when the box shows
                                MessageBox {
                                    // One name for the one box that can show: every group's card has its own
                                    objectName: group.index === 0 ? "volumeBoostWarning" : ""
                                    Layout.fillWidth: true
                                    Layout.topMargin: Kirigami.Units.largeSpacing
                                    visible: page.activeSection === "audio" && group.index === 0 && page.volumeBoost
                                    type: Kirigami.MessageType.Warning
                                    text: KI18n.i18n("A volume above 100% amplifies the sound beyond the source: it can distort, and it can be loud enough to harm your hearing or your speakers")
                                }
                            }
                        }
                        FormCard.FormHeader {
                            visible: confCard.visible
                            title: KI18n.i18nc("@title:group", "mpv.conf file")
                        }
                        FormCard.FormCard {
                            id: confCard
                            objectName: "settingsMpvConfCard"
                            Layout.fillWidth: true
                            visible: page.activeSection === "other"

                            FormCard.AbstractFormDelegate {
                                objectName: "settingsMpvConfStatus"
                                background: null
                                focusPolicy: Qt.NoFocus
                                contentItem: ColumnLayout {
                                    spacing: Kirigami.Units.smallSpacing

                                    Controls.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        text: !page.mpvConfReport.exists ? KI18n.i18n("There is no mpv.conf in the profile folder") : KI18n.i18np("%1 line of mpv.conf is valid", "%1 lines of mpv.conf are valid", page.mpvConfReport.applied)
                                    }
                                    Controls.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.WrapAnywhere
                                        textFormat: Text.PlainText
                                        color: Kirigami.Theme.disabledTextColor
                                        font: Kirigami.Theme.smallFont
                                        text: page.mpvConfReport.path
                                    }
                                    Controls.Label {
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        textFormat: Text.PlainText
                                        color: Kirigami.Theme.disabledTextColor
                                        font: Kirigami.Theme.smallFont
                                        text: KI18n.i18n("Kinefin’s settings override this file and Manual MPV Configuration overrides both; added or changed lines apply at the next playback, removed ones after a restart")
                                    }
                                }
                            }
                            FormCard.FormButtonDelegate {
                                objectName: "settingsMpvConfCheck"
                                text: KI18n.i18n("Check Again")
                                icon.name: "view-refresh"
                                onClicked: page.refreshMpvConf()
                            }
                        }
                        MessageBox {
                            objectName: "settingsMpvConfProblems"
                            Layout.fillWidth: true
                            Layout.topMargin: Kirigami.Units.largeSpacing
                            visible: confCard.visible && page.mpvConfReport.problems.length > 0
                            type: Kirigami.MessageType.Warning
                            text: page.mpvConfProblemText
                        }
                        FormCard.FormHeader {
                            visible: rulesCard.visible
                            title: KI18n.i18nc("@title:group", "Automatic downloads")
                        }
                        FormCard.FormCard {
                            id: rulesCard
                            objectName: "settingsRulesCard"
                            Layout.fillWidth: true
                            visible: page.downloadsAvailable && page.activeSection === "downloads"

                            FormCard.FormButtonDelegate {
                                objectName: "settingsLinkToRules"
                                text: KI18n.i18n("Automatic Downloads")
                                description: page.ruleCount === 0 ? KI18n.i18n("No series tracked") : KI18n.i18np("%1 series tracked", "%1 series tracked", page.ruleCount)
                                onClicked: page.shell.openDownloadRules()
                            }
                        }
                        FormCard.FormHeader {
                            visible: twinCard.visible
                            title: KI18n.i18nc("@title:group", "Jellyfin account")
                        }
                        FormCard.FormCard {
                            id: twinCard
                            objectName: "settingsTwinCard"
                            Layout.fillWidth: true
                            visible: page.signedIn && page.twinText.length > 0

                            FormCard.FormButtonDelegate {
                                objectName: "settingsLinkToUser_" + page.activeSection
                                text: page.twinText
                                description: KI18n.i18n("Stored on your Jellyfin server")
                                onClicked: page.selectSection("user")
                            }
                        }
                    }
                    Loader {
                        id: userForm
                        objectName: "userPreferencesLoader"
                        Layout.fillWidth: true
                        Layout.leftMargin: page.contentMargin
                        Layout.rightMargin: page.contentMargin
                        active: page.signedIn && page.activeSection === "user" && page.userFormReady
                        visible: active
                        sourceComponent: userFormComponent
                        // A narrow window opened the entry while the form was still coming: it takes the keys now
                        onLoaded: {
                            if (page.narrow && page.entryOpen && settingsView.activeFocus)
                                page.focusPrimary();
                        }
                    }
                    Kirigami.LoadingPlaceholder {
                        FadeInOnShow {}
                        objectName: "userPreferencesBuilding"
                        Layout.alignment: Qt.AlignHCenter
                        Layout.topMargin: Kirigami.Units.gridUnit * 2
                        visible: page.signedIn && page.activeSection === "user" && userForm.status !== Loader.Ready
                        text: KI18n.i18n("Loading…")
                    }
                    Item {
                        Layout.preferredHeight: Kirigami.Units.largeSpacing
                    }
                }
            }

            UserPreferencesSaveBar {
                id: saveBar
                objectName: "settingsSaveBar"
                Layout.fillWidth: true
                prefs: page.connection.userConfiguration
                visible: page.activeSection === "user" && page.userFormItem !== null && page.connection.userConfiguration.loaded
            }
        }
    }
}
