// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import org.kde.ki18n

// The menu of a library tile on Home, in jellyfin-web's order: what the library's page offers, for the library it was opened for. It shows no server text
Controls.Menu {
    id: menu
    objectName: "libraryMenu"

    required property ConnectionController connection
    property var shell: null
    // One entry of `ConnectionController::libraries`
    property var library: null
    // The page of the tile: the pages the menu opens go above it
    property Item fromPage: null

    readonly property LibraryActions libraryActions: LibraryActions {
        connection: menu.connection
        shell: menu.shell
        library: menu.library
        fromPage: menu.fromPage
    }

    // From the keys: below the tile, above it when there is no room below, never over it (the menu at the pointer opens with `popup` at its point)
    function openFor(tile: Item): void {
        placement.openFor(tile);
    }
    PopupPlacement { id: placement; popup: menu }

    Controls.MenuItem {
        objectName: "libraryMenuShuffle"
        text: KI18n.i18nc("@action:inmenu", "Shuffle")
        icon.name: "media-playlist-shuffle"
        visible: menu.libraryActions.canShuffle
        height: visible ? implicitHeight : 0
        enabled: menu.libraryActions.shuffleEnabled
        onTriggered: menu.libraryActions.shuffle()
    }
    Controls.MenuSeparator {
        visible: menu.libraryActions.canShuffle && (menu.libraryActions.canSelect || menu.libraryActions.canAddToPlaylist)
        height: visible ? implicitHeight : 0
    }
    Controls.MenuItem {
        objectName: "libraryMenuSelect"
        text: KI18n.i18nc("@action:inmenu", "Select Items")
        icon.name: "edit-select"
        visible: menu.libraryActions.canSelect
        height: visible ? implicitHeight : 0
        onTriggered: menu.libraryActions.select()
    }
    Controls.MenuItem {
        objectName: "libraryMenuAddToPlaylist"
        text: KI18n.i18nc("@action:inmenu", "Add to Playlist…")
        icon.name: "media-playlist-append"
        visible: menu.libraryActions.canAddToPlaylist
        height: visible ? implicitHeight : 0
        onTriggered: menu.libraryActions.addToPlaylist()
    }
    Controls.MenuSeparator {
        visible: (menu.libraryActions.canShuffle || menu.libraryActions.canSelect || menu.libraryActions.canAddToPlaylist) && menu.libraryActions.canEditImages
        height: visible ? implicitHeight : 0
    }
    Controls.MenuItem {
        objectName: "libraryMenuEditMetadata"
        text: KI18n.i18n("Edit Metadata…")
        icon.name: "document-properties"
        visible: menu.libraryActions.canEditMetadata
        height: visible ? implicitHeight : 0
        onTriggered: menu.libraryActions.editMetadata()
    }
    Controls.MenuItem {
        objectName: "libraryMenuEditImages"
        text: KI18n.i18n("Edit Images…")
        icon.name: "edit-image"
        visible: menu.libraryActions.canEditImages
        height: visible ? implicitHeight : 0
        onTriggered: menu.libraryActions.editImages()
    }
    Controls.MenuItem {
        objectName: "libraryMenuRefresh"
        text: KI18n.i18n("Refresh Metadata…")
        icon.name: "view-refresh"
        visible: menu.libraryActions.canRefresh
        height: visible ? implicitHeight : 0
        onTriggered: menu.libraryActions.refresh()
    }
}
