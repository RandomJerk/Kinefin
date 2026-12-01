// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick

// What one library offers, shared by the menu of its Home tile, the toolbar of its page and the Playlists page, which each show the entries in their own way: who may use each one and what it does. An entry the user cannot use is hidden, not disabled; with no library (a tab showing all its libraries) only the entries over the whole type stay
QtObject {
    required property ConnectionController connection
    // The window shell: it plays, and opens the pages above `fromPage`
    property var shell: null
    // One entry of `ConnectionController::libraries`, or null for every library of `scopeType`
    property var library: null
    // "movies" or "tvshows" on the page of a tab, empty elsewhere
    property string scopeType: ""
    property Item fromPage: null

    readonly property string collectionType: library ? library.collectionType : scopeType
    // The server's Playlists view holds no videos of its own: it offers only its picture
    readonly property bool canShuffle: ["movies", "tvshows", "boxsets"].indexOf(collectionType) >= 0
    // As Play on a playlist page: not while the queue is busy, could not be read back or is being replaced
    readonly property bool shuffleEnabled: !connection.queue.busy && !connection.queue.restoreFailed && !!shell?.player && !shell.playlistWaiting && !shell.remotePlayWaiting
    // The page of the library opens in the Select mode
    readonly property bool canSelect: canShuffle
    // The videos of one library go into a playlist
    readonly property bool canAddToPlaylist: !!library && canShuffle
    // The picture its Home tile shows
    readonly property bool canEditImages: !!library && connection.currentUserIsAdministrator
    // The libraries of videos: the playlists view offers only its picture
    readonly property bool canRefresh: canEditImages && canShuffle
    readonly property bool canEditMetadata: canRefresh
    // A host with no entry to show offers no menu
    readonly property bool hasEntries: canShuffle || canEditImages

    function shuffle() {
        if (canShuffle)
            shell?.shuffleLibrary(library ? library.id : "", collectionType);
    }

    function select() {
        if (canSelect && library)
            shell?.selectInLibrary(library);
    }

    function addToPlaylist() {
        if (canAddToPlaylist)
            shell?.addLibraryToPlaylist(library.id);
    }

    function editMetadata() {
        if (canEditMetadata)
            shell?.editLibraryMetadata(library.id);
    }

    function editImages() {
        if (canEditImages)
            shell?.openEditImages(library.id, library.name, fromPage, ["Primary"]);
    }

    function refresh() {
        if (canRefresh)
            shell?.refreshMetadata(library.id, true);
    }
}
