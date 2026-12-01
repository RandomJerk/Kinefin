// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page
    objectName: "libraryPage"

    // The darker View background on every page: a page without a list (a plain flickable) would get the lighter Window one, and the sections would not match
    Kirigami.Theme.colorSet: Kirigami.Theme.View
    Kirigami.Theme.inherit: false

    required property LibraryItemsModel model
    required property ConnectionController connection
    // The name comes from the server: the page title renders it as plain text
    property string libraryName: ""
    // "movies" or "tvshows" for the page of a tab (its title is the tab name), empty for a library opened from a tile
    property string tabType: ""
    // The libraries the tab can list (`id` and `name` of each): the selector shows from two
    readonly property var libraries: tabType === "movies" ? connection.movieLibraries : tabType === "tvshows" ? connection.showLibraries : []
    // The modes of the window: Compact has no rail, and this page's own field filters the list there; Wide is where the toolbar shows its labels
    readonly property bool compactShell: Window.window ? Window.window.compactHeader : false
    readonly property bool wideShell: Window.window ? Window.window.wideHeader : true

    // The sub-tabs exist for the page of a tab only: `subtab` is the id of the one showing ("main" for the tile page)
    readonly property bool hasSubtabs: tabType !== ""
    readonly property LibrarySubtabController subtabs: connection.subtabs
    readonly property string subtab: hasSubtabs ? subtabs.current : "main"
    // The list the toolbar, the filters and the view act on: the model of the tab for the main sub-tab, the list of the sub-tab for Favorites, Collections, Episodes and a network's series, nothing for the others
    readonly property LibraryItemsModel listModel: subtab === "main" ? model : subtabs.list
    // Whether the Genres sub-tab is on: the rails are its, and the toolbar action that opens them as a page of their own makes way
    readonly property bool genresSubtab: hasSubtabs && subtabs.available.indexOf("genres") >= 0

    // The library the library actions act on: the page's own, the tab's only one or the one chosen in the selector; none for All libraries
    readonly property var targetLibrary: {
        if (tabType === "")
            return connection.libraries.find(entry => entry.id === model.libraryId) ?? null;
        if (libraries.length === 1)
            return libraries[0];
        return libraries.find(entry => entry.id === model.libraryId) ?? null;
    }
    readonly property LibraryActions libraryActions: LibraryActions {
        connection: page.connection
        shell: page.Window.window
        library: page.targetLibrary
        scopeType: page.tabType
        fromPage: page
    }

    // The Select mode of the list in view: a click, Return or Space puts an item in the selection or takes it out, the bar at the foot acts on the selection, and Esc or Exit Selection Mode leaves it. A list that gives way to another one (a sub-tab) ends it
    property bool selecting: false
    function startSelecting() {
        if (listModel === null && hasSubtabs)
            subtabs.select("main");
        if (listModel === null)
            return;
        listModel.clearSelection();
        selecting = true;
    }
    function stopSelecting() {
        selecting = false;
        listContent.heldModel?.clearSelection();
    }
    function showSelectionCap() {
        Window.window?.showPassiveNotification(i18np("At most %1 item can be selected", "At most %1 items can be selected", listContent.heldModel.maxSelection));
    }
    Shortcut {
        sequences: ["Escape"]
        enabled: page.selecting && page.isCurrentPage
        onActivated: page.stopSelecting()
    }

    footer: SelectionBar {
        visible: page.selecting
        connection: page.connection
        list: listContent.heldModel
        shell: page.Window.window
        onExitRequested: page.stopSelecting()
        onSelectionCapped: page.showSelectionCap()
    }

    title: tabType === "movies" ? i18n("Movies") : tabType === "tvshows" ? i18n("Shows") : libraryName
    padding: 0
    // No title row: the page of a tab is named by the tab, a library opened from a tile by its own row (the way back and the name), and the title stays for the accessible name
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    Accessible.role: Accessible.Pane
    Accessible.name: title

    // Whether the page shows all it has at once: the toolbar lays its buttons out only once every one is built, the list comes a few frames after its first page (a list still loading shows its spinner); the shell fades a new tab in once this holds
    readonly property bool contentReady: (!toolbarRow.visible || toolbar.implicitHeight > 0) && (listModel === null || (listContent.item?.settled ?? false))

    // The scroll position and the current tile, for the tab to come back as it was left
    function viewPosition() {
        return listContent.item ? listContent.item.viewPosition() : { currentIndex: 0, contentY: 0 };
    }

    // Applied once the view has rows: the tab may still be loading its first page
    function restoreViewPosition(position) {
        listContent.item?.restoreViewPosition(position);
    }

    // The view takes the keys as soon as the page shows
    function focusPrimary() {
        if (listContent.item)
            listContent.item.focusView();
        else if (otherContent.item?.openCurrent)
            otherContent.item.forceActiveFocus(Qt.TabFocusReason);
    }

    // Retry of what failed, keeping the selection: the main list asks again itself, a sub-tab through the controller
    function retryList() {
        if (subtab === "main")
            model.retry();
        else
            subtabs.retry();
    }

    // What the main menu's Refresh calls while this page is in front: the list or the sub-tab showing is asked for again
    function refreshPage() {
        if (subtab === "main")
            model.reload();
        else
            subtabs.reload();
    }

    // Show All of a genre rail: the main list, from that genre alone (one edit that replaces every filter section and drops a pending saved tag or rating)
    function showGenre(genreId) {
        model.replaceFilters({ genreIds: [genreId] });
        if (hasSubtabs)
            subtabs.select("main");
    }

    function subtabTitle(id) {
        switch (id) {
        case "suggestions":
            return i18nc("@title:tab sub-tab of Movies and TV Shows", "Suggestions");
        case "favorites":
            return i18nc("@title:tab sub-tab of Movies and TV Shows", "Favorites");
        case "collections":
            return i18nc("@title:tab sub-tab of Movies and TV Shows", "Collections");
        case "genres":
            return i18nc("@title:tab sub-tab of Movies and TV Shows", "Genres");
        case "upcoming":
            return i18nc("@title:tab sub-tab of TV Shows", "Upcoming");
        case "networks":
            return i18nc("@title:tab sub-tab of TV Shows", "Networks");
        case "episodes":
            return i18nc("@title:tab sub-tab of TV Shows", "Episodes");
        }
        return title;
    }

    // What the placeholder of an empty list says
    readonly property string emptyText: {
        switch (subtab) {
        case "favorites":
            return tabType === "tvshows" ? i18n("No TV show is marked as a favorite yet") : i18n("No movie is marked as a favorite yet");
        case "collections":
            return i18n("There are no collections yet");
        case "episodes":
            return i18n("There are no episodes yet");
        case "networks":
            return i18n("This network has no series");
        }
        switch (tabType) {
        case "movies":
            return i18n("There are no movies yet");
        case "tvshows":
            return i18n("There are no TV shows yet");
        }
        return i18n("This library has no items yet");
    }

    // The data of the sub-tab that is no list of the model: suggestions, upcoming episodes, networks. Genres load their own rails
    readonly property bool flatSubtab: hasSubtabs && listModel === null && subtab !== "genres"
    readonly property string flatEmptyText: {
        switch (subtab) {
        case "upcoming":
            return i18n("No episode is about to air");
        case "networks":
            return i18n("There are no networks");
        }
        return i18n("There are no suggestions yet");
    }

    // The way back from a network's series, and the count of episodes the server reported
    readonly property bool networkBackShown: hasSubtabs && subtab === "networks" && subtabs.networkId !== ""
    readonly property bool episodeCountShown: hasSubtabs && subtab === "episodes" && subtabs.episodeCount >= 0

    // A checkable action whose check mark always follows `current`: a click toggles the check first, then the binding is restored
    component ChoiceAction: Kirigami.Action {
        id: choice
        property bool current: false
        signal chosen

        checkable: true
        checked: current
        onTriggered: {
            chosen();
            checked = Qt.binding(() => choice.current);
        }
    }

    // One sort key of the menu: shown only when the list's scope offers it
    component SortAction: ChoiceAction {
        property string token
        property var list: null

        objectName: "sortKey_" + token
        visible: list !== null && list.sortKeys.indexOf(token) >= 0
        current: list !== null && list.sortBy === token
        onChosen: list.sortBy = token
    }

    // One image type of the view options menu
    component ImageAction: ChoiceAction {
        property string token
        property var list: null

        objectName: "imageType_" + token
        current: list !== null && list.imageType === token
        onChosen: list.imageType = token
    }

    // One sub-tab as a checkable entry of the toolbar, shown while the settings turn it on: the entry that is checked leads back to the main list
    component SubtabAction: ChoiceAction {
        property string subtabId

        objectName: "subtab_" + subtabId
        text: page.subtabTitle(subtabId)
        tooltip: text
        visible: page.hasSubtabs && page.subtabs.available.indexOf(subtabId) >= 0
        current: page.subtab === subtabId
        onChosen: page.subtabs.select(current ? "main" : subtabId)
    }

    FilterDialog {
        id: filterDialog

        // Only one list is open at a time: the dialog follows it, and the chips of the page read from it. A page without a list has none to filter
        list: page.listModel ?? page.model
        connection: page.connection
        favoritesFixed: page.subtab === "favorites"
    }

    // Disabled while the list shows its first row; the grid then takes the keys, which the button would lose as it turns itself off
    Kirigami.Action {
        id: returnToTopAction
        objectName: "returnToTopAction"
        text: i18n("Return to Top")
        icon.name: "go-top"
        enabled: !(listContent.item?.atStart ?? true)
        onTriggered: {
            listContent.item?.returnToTop();
            listContent.item?.focusView();
        }
    }

    onListModelChanged: {
        if (selecting)
            stopSelecting();
        if (listModel !== null)
            listContent.heldModel = listModel;
    }

    // A sub-tab was chosen while a search is typed in the Compact field: the search is the main list's
    Connections {
        target: page.model
        function onSearchTermChanged() {
            if (page.hasSubtabs && page.subtab !== "main" && page.model.searchTerm.length > 0)
                page.subtabs.select("main");
        }
    }

    // Everything in the page body, in the order of the Tab stops: the toolbar row (library, sub-tabs first), the Compact search field, chips, then the list
    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The sub-tabs the settings turn on (the main list is none of them), then Shuffle, filters, sort, view and view options, and Select Items, Add to Playlist… and the library's edits in the overflow menu; what does not fit goes into the overflow menu too, and below the Wide mode the buttons are icons with tooltips. A sub-tab without a list of the model leaves the sub-tab entries and Shuffle alone in the toolbar
        RowLayout {
            id: toolbarRow

            Layout.fillWidth: true
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            // The height of the row of PageToolbar: the bars of the pages look alike
            Layout.preferredHeight: Math.max(toolbarRow.implicitHeight, Kirigami.Units.gridUnit * 2.5)
            visible: page.listModel !== null || page.hasSubtabs || page.tabType === ""
            spacing: Kirigami.Units.mediumSpacing

            // The navigation button floats over the start of the row in a Compact window, as over the row of PageToolbar
            Item {
                visible: PageMetrics.cornerNavigation
                Layout.preferredWidth: PageMetrics.cornerButton
            }

            // A library opened from a Home tile sits above Home: its way back and its name lead the row, as PageToolbar does on the other pages
            PageBackButton {
                visible: page.tabType === ""
            }

            PageTitle {
                objectName: "libraryNameLabel"
                visible: page.tabType === "" && text.length > 0
                text: page.libraryName
            }

            // The library of the type, while there is more than one: built only then, as a wide window with one library, the usual case, would pay its creation on every push
            Loader {
                active: page.tabType !== "" && page.libraries.length > 1
                visible: active
                // A long library name never pushes the toolbar out
                Layout.maximumWidth: Kirigami.Units.gridUnit * 16

                sourceComponent: ChoiceBox {
                    id: selector
                    objectName: "librarySelector"

                    // "*" is no Jellyfin id: openType takes any id that is not a library of the type as All
                    readonly property var entries: [{ id: "*", name: i18n("All libraries") }].concat(page.libraries)
                    function scopeIndex() {
                        const index = entries.findIndex(entry => entry.id === page.model.libraryId);
                        return index < 0 ? 0 : index;
                    }

                    model: entries
                    textRole: "name"
                    currentIndex: scopeIndex()
                    Accessible.name: i18nc("@label:listbox", "Library")
                    onActivated: index => {
                        page.connection.openType(page.tabType, entries[index].id);
                        currentIndex = Qt.binding(() => selector.scopeIndex());
                    }
                }
            }

            // The toolbar is the page's top row: the way back from a network's series sits in it, not on a row of its own
            Controls.ToolButton {
                objectName: "networkBackButton"
                flat: false
                visible: page.networkBackShown
                icon.name: "go-previous"
                text: i18n("All Networks")
                onClicked: page.subtabs.closeNetwork()
            }

            // The network open, so the series below are not anonymous: server text, plain only
            Controls.Label {
                id: networkNameLabel
                objectName: "networkNameLabel"
                Layout.maximumWidth: Kirigami.Units.gridUnit * 12
                visible: page.networkBackShown && text.length > 0
                elide: Text.ElideRight
                font.weight: Font.DemiBold
                textFormat: Text.PlainText
                text: page.subtabs?.networkName ?? ""

                HoverHandler {
                    id: networkNameHover
                }

                // A long name is cut: the whole one shows under the pointer, as plain text
                PlainToolTip {
                    visible: networkNameLabel.truncated && networkNameHover.hovered
                    text: networkNameLabel.text
                }
            }

            Kirigami.ActionToolBar {
                id: toolbar
                objectName: "libraryToolbar"

                Layout.fillWidth: true
                // Framed buttons, as the bar of PageToolbar has them; the sub-tab entries show their checked state
                flat: false
                display: page.wideShell ? Controls.AbstractButton.TextBesideIcon : Controls.AbstractButton.IconOnly

                actions: [
                    SubtabAction {
                        subtabId: "suggestions"
                        icon.name: "starred-symbolic"
                    },
                    SubtabAction {
                        subtabId: "favorites"
                        icon.name: "bookmarks"
                    },
                    SubtabAction {
                        subtabId: "collections"
                        icon.name: "view-catalog"
                    },
                    SubtabAction {
                        subtabId: "upcoming"
                        icon.name: "view-calendar-upcoming-events"
                    },
                    SubtabAction {
                        subtabId: "genres"
                        icon.name: "tag"
                    },
                    SubtabAction {
                        subtabId: "networks"
                        icon.name: "globe"
                    },
                    SubtabAction {
                        subtabId: "episodes"
                        icon.name: "format-list-ordered"
                    },
                    Kirigami.Action {
                        separator: true
                        visible: page.hasSubtabs && page.subtabs.available.length > 1 && (page.listModel !== null || page.libraryActions.canShuffle)
                    },
                    // Over the whole library, so on every sub-tab
                    Kirigami.Action {
                        objectName: "libraryShuffleAction"
                        text: i18nc("@action:intoolbar", "Shuffle")
                        tooltip: page.libraryActions.library ? i18nc("@info:tooltip", "Play random videos from this library") : page.libraryActions.collectionType === "tvshows" ? i18nc("@info:tooltip", "Play random episodes from every library") : i18nc("@info:tooltip", "Play random movies from every library")
                        icon.name: "media-playlist-shuffle"
                        visible: page.libraryActions.canShuffle
                        enabled: page.libraryActions.shuffleEnabled
                        onTriggered: page.libraryActions.shuffle()
                    },
                    Kirigami.Action {
                        objectName: "filtersAction"
                        text: i18n("Filters…")
                        tooltip: text
                        icon.name: "view-filter"
                        visible: page.listModel !== null
                        onTriggered: filterDialog.open()
                    },
                    Kirigami.Action {
                        objectName: "sortAction"
                        text: i18n("Sort")
                        tooltip: text
                        icon.name: "view-sort"
                        visible: page.listModel !== null

                        SortAction {
                            token: "SortName"
                            list: page.listModel
                            text: i18n("Name")
                        }
                        SortAction {
                            token: "AiredEpisodeOrder"
                            list: page.listModel
                            text: i18n("Episode Order")
                        }
                        SortAction {
                            token: "Random"
                            list: page.listModel
                            text: i18n("Random")
                        }
                        SortAction {
                            token: "CommunityRating"
                            list: page.listModel
                            text: i18n("Community Rating")
                        }
                        SortAction {
                            token: "CriticRating"
                            list: page.listModel
                            text: i18n("Critic Rating")
                        }
                        SortAction {
                            token: "DateCreated"
                            list: page.listModel
                            text: i18n("Date Added")
                        }
                        SortAction {
                            token: "DateLastContentAdded"
                            list: page.listModel
                            text: i18n("Date Episode Added")
                        }
                        SortAction {
                            token: "DatePlayed"
                            list: page.listModel
                            text: i18n("Date Played")
                        }
                        SortAction {
                            token: "SeriesDatePlayed"
                            list: page.listModel
                            text: i18n("Date Played")
                        }
                        SortAction {
                            token: "OfficialRating"
                            list: page.listModel
                            text: i18n("Parental Rating")
                        }
                        SortAction {
                            token: "PlayCount"
                            list: page.listModel
                            text: i18n("Play Count")
                        }
                        SortAction {
                            token: "PremiereDate"
                            list: page.listModel
                            text: i18n("Release Date")
                        }
                        SortAction {
                            token: "Runtime"
                            list: page.listModel
                            text: i18n("Runtime")
                        }
                        Kirigami.Action {
                            separator: true
                        }
                        // The direction of a random order means nothing
                        ChoiceAction {
                            objectName: "sortAscending"
                            text: i18n("Ascending Order")
                            enabled: page.listModel !== null && !page.listModel.random
                            current: page.listModel !== null && !page.listModel.descending
                            onChosen: page.listModel.descending = false
                        }
                        ChoiceAction {
                            objectName: "sortDescending"
                            text: i18n("Descending Order")
                            enabled: page.listModel !== null && !page.listModel.random
                            current: page.listModel !== null && page.listModel.descending
                            onChosen: page.listModel.descending = true
                        }
                    },
                    Kirigami.Action {
                        objectName: "reshuffleAction"
                        text: i18n("Reshuffle")
                        tooltip: text
                        icon.name: "randomize"
                        visible: page.listModel !== null && page.listModel.random
                        onTriggered: page.listModel.reshuffle()
                    },
                    Kirigami.Action {
                        objectName: "viewOptionsAction"
                        text: i18n("View Options")
                        tooltip: text
                        icon.name: "configure"
                        visible: page.listModel !== null

                        ChoiceAction {
                            objectName: "viewModeGridAction"
                            text: i18n("Grid View")
                            current: page.listModel !== null && page.listModel.viewMode !== "list"
                            onChosen: if (page.listModel) page.listModel.viewMode = "grid"
                        }
                        ChoiceAction {
                            objectName: "viewModeListAction"
                            text: i18n("List View")
                            current: page.listModel !== null && page.listModel.viewMode === "list"
                            onChosen: if (page.listModel) page.listModel.viewMode = "list"
                        }
                        Kirigami.Action {
                            separator: true
                        }
                        ImageAction {
                            token: "Primary"
                            list: page.listModel
                            text: i18nc("@item:inmenu type of image shown on the cards", "Poster")
                        }
                        ImageAction {
                            token: "Banner"
                            list: page.listModel
                            text: i18nc("@item:inmenu type of image shown on the cards", "Banner")
                        }
                        ImageAction {
                            token: "Disc"
                            list: page.listModel
                            text: i18nc("@item:inmenu type of image shown on the cards", "Disc")
                        }
                        ImageAction {
                            token: "Logo"
                            list: page.listModel
                            text: i18nc("@item:inmenu type of image shown on the cards", "Logo")
                        }
                        ImageAction {
                            token: "Thumb"
                            list: page.listModel
                            text: i18nc("@item:inmenu type of image shown on the cards", "Thumbnail")
                        }
                        Kirigami.Action {
                            separator: true
                        }
                        ChoiceAction {
                            objectName: "showTitleAction"
                            text: i18n("Show Title")
                            current: page.listModel !== null && page.listModel.showTitle
                            onChosen: page.listModel.showTitle = !page.listModel.showTitle
                        }
                        ChoiceAction {
                            objectName: "showYearAction"
                            text: i18n("Show Year")
                            current: page.listModel !== null && page.listModel.showYear
                            onChosen: page.listModel.showYear = !page.listModel.showYear
                        }
                        ChoiceAction {
                            objectName: "cardLayoutAction"
                            text: i18n("Card Layout")
                            current: page.listModel !== null && page.listModel.cardLayout
                            onChosen: page.listModel.cardLayout = !page.listModel.cardLayout
                        }
                    },
                    Kirigami.Action {
                        objectName: "browseGenresAction"
                        text: i18n("Browse by Genre")
                        tooltip: text
                        icon.name: "tag"
                        visible: page.listModel !== null && page.subtab === "main" && !page.genresSubtab && page.listModel.filterOptions.available
                        onTriggered: page.Window.window.openGenres(page)
                    },
                    // The list in view, of a library or of the whole tab
                    Kirigami.Action {
                        objectName: "librarySelectAction"
                        displayHint: Kirigami.DisplayHint.AlwaysHide
                        text: i18nc("@action:inmenu", "Select Items")
                        icon.name: "edit-select"
                        visible: page.listModel !== null
                        enabled: !page.selecting
                        onTriggered: page.startSelecting()
                    },
                    Kirigami.Action {
                        objectName: "libraryAddToPlaylistAction"
                        displayHint: Kirigami.DisplayHint.AlwaysHide
                        text: i18nc("@action:inmenu", "Add to Playlist…")
                        icon.name: "media-playlist-append"
                        visible: page.libraryActions.canAddToPlaylist
                        onTriggered: page.libraryActions.addToPlaylist()
                    },
                    // The edits of the library on the server, in the overflow menu as on a details page: jellyfin-web's library toolbar has none
                    Kirigami.Action {
                        objectName: "libraryEditMenuAction"
                        displayHint: Kirigami.DisplayHint.AlwaysHide
                        text: i18nc("@action:inmenu submenu of the library menu", "Edit")
                        icon.name: "document-edit"
                        visible: page.libraryActions.canEditMetadata || page.libraryActions.canEditImages || page.libraryActions.canRefresh

                        Kirigami.Action {
                            objectName: "libraryEditMetadataAction"
                            text: i18n("Edit Metadata…")
                            icon.name: "document-properties"
                            visible: page.libraryActions.canEditMetadata
                            onTriggered: page.libraryActions.editMetadata()
                        }
                        Kirigami.Action {
                            objectName: "libraryEditImagesAction"
                            text: i18n("Edit Images…")
                            icon.name: "edit-image"
                            visible: page.libraryActions.canEditImages
                            onTriggered: page.libraryActions.editImages()
                        }
                        Kirigami.Action {
                            objectName: "libraryRefreshAction"
                            text: i18n("Refresh Metadata…")
                            icon.name: "view-refresh"
                            visible: page.libraryActions.canRefresh
                            onTriggered: page.libraryActions.refresh()
                        }
                    }
                ]
            }

            Controls.Label {
                objectName: "episodeCountLabel"
                visible: page.episodeCountShown
                opacity: 0.7
                textFormat: Text.PlainText
                text: i18np("%1 episode", "%1 episodes", page.subtabs.episodeCount)
            }

            // At the right end, apart from the controls of the view, and never in the toolbar's overflow menu. A narrowing window takes its label first, before the toolbar's: it keeps it only while every action of the toolbar has its own too. The toolbar and the button share the width the row leaves them, whatever the button shows, so the choice never swings back
            Controls.ToolButton {
                id: returnToTopButton
                objectName: "returnToTopButton"
                flat: false
                // Apart from the controls of the view also once the toolbar folds into its menu
                Layout.leftMargin: Kirigami.Units.largeSpacing
                visible: page.listModel !== null
                action: returnToTopAction
                // Worked out after each layout pass, not bound: the button's own width is part of the sum
                property bool labelFits: true
                function updateLabelFits() {
                    labelFits = toolbar.width + width >= toolbar.maximumContentWidth + labelledReturnToTop.implicitWidth - 0.5;
                }
                onWidthChanged: Qt.callLater(updateLabelFits)
                Connections {
                    target: toolbar
                    function onWidthChanged() { Qt.callLater(returnToTopButton.updateLabelFits); }
                    function onMaximumContentWidthChanged() { Qt.callLater(returnToTopButton.updateLabelFits); }
                }
                Connections {
                    target: labelledReturnToTop
                    function onImplicitWidthChanged() { Qt.callLater(returnToTopButton.updateLabelFits); }
                }
                display: page.wideShell && labelFits ? Controls.AbstractButton.TextBesideIcon : Controls.AbstractButton.IconOnly
                Controls.ToolTip.text: text
                Controls.ToolTip.visible: (hovered || visualFocus) && display === Controls.AbstractButton.IconOnly
                Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
            }
            // The button with its label, never shown: only the style can say how wide that is
            Controls.ToolButton {
                id: labelledReturnToTop
                visible: false
                flat: false
                text: returnToTopAction.text
                icon.name: returnToTopAction.icon.name
                display: Controls.AbstractButton.TextBesideIcon
            }
        }

        // A line under the whole bar, as under the bar of PageToolbar
        Kirigami.Separator {
            objectName: "libraryToolbarSeparator"
            Layout.fillWidth: true
            // Over the last pixel of the row, where PageToolbar has it: the bars of the pages have the same height
            Layout.topMargin: -height
            visible: toolbarRow.visible
            Accessible.ignored: true
        }

        // A Compact window has no rail with the search entry of the global search: the tab's own field, which filters its list, sits under the toolbar, built only then
        Loader {
            id: searchRow

            Layout.fillWidth: true
            Layout.maximumWidth: Kirigami.Units.gridUnit * 30
            Layout.leftMargin: Kirigami.Units.largeSpacing
            Layout.rightMargin: Kirigami.Units.largeSpacing
            Layout.topMargin: Kirigami.Units.smallSpacing
            Layout.bottomMargin: Kirigami.Units.smallSpacing
            active: page.tabType !== "" && page.compactShell
            visible: active

            sourceComponent: Kirigami.SearchField {
                id: tabSearch
                objectName: "librarySearchField"

                // The shell owns Ctrl+F: the field's own sequence would make it ambiguous
                focusSequences: []
                maximumLength: 128
                autoAccept: false
                placeholderText: page.tabType === "movies" ? i18nc("@info:placeholder", "Search in Movies") : i18nc("@info:placeholder", "Search in Shows")

                // The field is the source of truth while it holds the focus, and follows the term of the list
                onTextChanged: {
                    if (text !== page.model.searchTerm)
                        page.model.searchTerm = text;
                }
                Keys.onDownPressed: page.focusPrimary()
                Component.onCompleted: text = page.model.searchTerm

                Connections {
                    target: page.model
                    function onSearchTermChanged() {
                        if (tabSearch.text !== page.model.searchTerm)
                            tabSearch.text = page.model.searchTerm;
                    }
                }
            }
        }

        // The filters of the list as chips with a remove button each, and Clear Filters for all of them (not the search, the sort or the library)
        FilterChips {
            dialog: filterDialog
            list: page.listModel
        }

        MessageBox {
            id: libraryFailedBox
            objectName: "libraryFailedBox"
            Layout.margins: Kirigami.Units.largeSpacing
            visible: page.listModel !== null && page.listModel.status === LibraryItemsModel.Failed
            type: Kirigami.MessageType.Error
            readonly property bool tooLong: page.listModel !== null && page.listModel.queryTooLong
            text: tooLong ? i18n("The filters and search are too long for the server: clear the filters or shorten the search") : i18n("Could not load this library: check the connection to the server and try again")
            actions: [
                Kirigami.Action {
                    visible: !libraryFailedBox.tooLong
                    text: i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: page.retryList()
                },
                Kirigami.Action {
                    objectName: "libraryFailedClearFilters"
                    visible: libraryFailedBox.tooLong
                    text: i18n("Clear Filters")
                    icon.name: "edit-clear-all"
                    onTriggered: page.listModel.clearFilters()
                }
            ]
        }

        MessageBox {
            Layout.fillWidth: true
            Layout.topMargin: Kirigami.Units.largeSpacing
            visible: page.listModel !== null && page.listModel.pageError && page.listModel.status !== LibraryItemsModel.Failed
            type: Kirigami.MessageType.Warning
            text: i18n("Some items could not be loaded")
            actions: [
                Kirigami.Action {
                    text: i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: page.retryList()
                }
            ]
        }

        MessageBox {
            objectName: "subtabFailedBox"
            Layout.margins: Kirigami.Units.largeSpacing
            visible: page.flatSubtab && page.subtabs.status === LibrarySubtabController.Failed
            type: Kirigami.MessageType.Error
            text: i18n("Could not load this section: check the connection to the server and try again")
            actions: [
                Kirigami.Action {
                    text: i18n("Retry")
                    icon.name: "view-refresh"
                    onTriggered: page.subtabs.retry()
                }
            ]
        }

        // What the list sub-tabs and the others show
        Item {
            id: contentArea

            Layout.fillWidth: true
            Layout.fillHeight: true

            // Another sub-tab or a network's series fade in instead of standing there at once
            // On the GUI thread: a render-thread animator can leave a stale frame when its item is hidden mid-fade
            NumberAnimation {
                id: contentFade
                property: "opacity"
                target: contentArea
                from: 0
                to: 1
                duration: Kirigami.Units.longDuration
                easing.type: Easing.OutCubic
            }
            // A network opened or left keeps the Networks sub-tab: the controller's own change covers both
            Connections {
                target: page.subtabs
                enabled: page.hasSubtabs
                function onCurrentChanged() {
                    contentFade.restart();
                }
            }

            // The list of the main sub-tab and of the list sub-tabs: the grid or the list of items
            Loader {
                id: listContent
                objectName: "listContent"

                // The last list there was: the content never sees the null of a sub-tab that has no list while it goes away
                property LibraryItemsModel heldModel: page.model

                anchors.fill: parent
                active: page.listModel !== null

                sourceComponent: LibraryContent {
                    listModel: listContent.heldModel
                    ownerPage: page
                    selecting: page.selecting
                    onSelectionCapped: page.showSelectionCap()
                    accessibleName: page.title
                    emptyText: page.emptyText
                    canClear: filterDialog.chips.length > 0 || listContent.heldModel.searchTerm.length > 0 || listContent.heldModel.resolvingFacets
                    onClearRequested: {
                        listContent.heldModel.clearFilters();
                        listContent.heldModel.searchTerm = "";
                    }
                    // A model of another list shows from its first item
                    onListModelChanged: {
                        if (ready)
                            Qt.callLater(scrollToStart);
                    }
                }
            }

            // The sub-tabs that are no list of the model
            Loader {
                id: otherContent
                objectName: "otherContent"

                anchors.fill: parent
                active: page.hasSubtabs && page.listModel === null
                sourceComponent: {
                    switch (page.subtab) {
                    case "suggestions":
                        return page.tabType === "movies" ? recommendationsComponent : suggestionsComponent;
                    case "genres":
                        return genresComponent;
                    case "upcoming":
                        return upcomingComponent;
                    case "networks":
                        return networksComponent;
                    }
                    return null;
                }
            }

            Kirigami.LoadingPlaceholder {
                FadeInOnShow {}
                objectName: "subtabLoading"
                anchors.centerIn: parent
                visible: page.flatSubtab && page.subtabs.status === LibrarySubtabController.Loading
                text: i18n("Loading…")
            }

            Kirigami.PlaceholderMessage {
                FadeInOnShow {}
                objectName: "subtabEmpty"
                anchors.centerIn: parent
                width: parent.width - Kirigami.Units.gridUnit * 4
                visible: page.flatSubtab && page.subtabs.empty
                icon.name: "folder-video"
                text: i18n("No items")
                explanation: page.flatEmptyText
            }
        }
    }

    Component {
        id: recommendationsComponent

        Controls.ScrollView {
            ListView {
                id: rows
                objectName: "recommendationRows"

                model: page.subtabs.recommendations
                spacing: Kirigami.Units.largeSpacing
                clip: true
                boundsBehavior: Flickable.StopAtBounds
                Accessible.role: Accessible.List
                Accessible.name: page.title

                delegate: ColumnLayout {
                    id: rail
                    objectName: "recommendationRow_" + index

                    required property int index
                    required property int kind
                    required property string baselineName
                    required property var items

                    // The poster ratios match MediaCard: the height is the poster plus the two text lines
                    readonly property real cardWidth: Kirigami.Units.gridUnit * 8
                    readonly property real cardHeight: Math.round((cardWidth - Kirigami.Units.smallSpacing * 2) * 3 / 2) + Kirigami.Units.gridUnit * 3.5
                    // The wording stays translatable, the name of the film, director or actor is the server's
                    readonly property string title: {
                        switch (kind) {
                        case RecommendationRowsModel.SimilarToRecentlyPlayed:
                            return i18n("Because you watched %1", baselineName);
                        case RecommendationRowsModel.SimilarToLikedItem:
                            return i18n("Because you liked %1", baselineName);
                        case RecommendationRowsModel.HasDirectorFromRecentlyPlayed:
                            return i18n("Because you watched movies directed by %1", baselineName);
                        case RecommendationRowsModel.HasActorFromRecentlyPlayed:
                            return i18n("Because you watched movies with %1", baselineName);
                        case RecommendationRowsModel.HasLikedDirector:
                            return i18n("Because you like movies directed by %1", baselineName);
                        case RecommendationRowsModel.HasLikedActor:
                            return i18n("Because you like movies with %1", baselineName);
                        }
                        return i18n("Suggested for you");
                    }

                    width: ListView.view ? ListView.view.width : implicitWidth
                    spacing: Kirigami.Units.smallSpacing

                    Kirigami.Heading {
                        Layout.fillWidth: true
                        Layout.leftMargin: Kirigami.Units.largeSpacing
                        level: 2
                        // The names come from the server: plain text only
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        Accessible.role: Accessible.Heading
                        text: rail.title
                    }

                    CardRow {
                        listObjectName: "recommendationRowList_" + rail.index
                        model: rail.items
                        cardHeight: rail.cardHeight
                        edgeMargin: Kirigami.Units.largeSpacing
                        accessibleName: rail.title
                        pageFlickable: rows

                        delegate: MediaCard {
                            width: rail.cardWidth
                            height: rail.cardHeight
                            // The list is the one tab stop of its row
                            focusPolicy: Qt.NoFocus
                            loaded: true
                            highlighted: ListView.isCurrentItem && ListView.view.activeFocus
                            onClicked: page.Window.window.openItem(itemId, page)
                        }
                    }
                }
            }
        }
    }

    Component {
        id: suggestionsComponent

        ItemRowGrid {
            objectName: "suggestionsGrid"

            model: page.subtabs.suggestions
            accessibleName: page.title
            onActivated: itemId => page.Window.window.openItem(itemId, page)
        }
    }

    Component {
        id: upcomingComponent

        ItemRowGrid {
            objectName: "upcomingGrid"

            model: page.subtabs.upcoming
            landscape: true
            accessibleName: page.title
            onActivated: itemId => page.Window.window.openItem(itemId, page)
        }
    }

    Component {
        id: networksComponent

        ItemRowGrid {
            objectName: "networksGrid"

            model: page.subtabs.networks
            landscape: true
            hasMenu: false
            accessibleName: page.title
            onActivated: itemId => page.subtabs.selectNetwork(itemId)
        }
    }

    Component {
        id: genresComponent

        Controls.ScrollView {
            GenreRailsView {
                connection: page.connection
                ownerPage: page
                accessibleName: page.title
                onShowAllRequested: genreId => page.showGenre(genreId)
            }
        }
    }
}
