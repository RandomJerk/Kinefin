// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "api/JellyfinClient.h"
#include "models/ItemRowModel.h"

#include <QObject>
#include <QPointer>
#include <QSet>

#include <optional>
#include <vector>

namespace Kinefin {
// The video playlists of the signed-in user, sorted by name: at most ItemRowModel::MaxItems of them (`total` says how many the server holds). Read when the Playlists page or the Add to Playlist dialog asks, on its listing channel; the rows stay until the next read or the end of the session. Creates, adds, renames and deletes go through here, and the list is read again after each answer while a page shows it
class PlaylistsController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(Kinefin::ItemRowModel *list READ list CONSTANT)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(int total READ total NOTIFY statusChanged)
    // More playlists than the list holds
    Q_PROPERTY(bool capped READ capped NOTIFY statusChanged)
    // A create, add, rename or delete on its way
    Q_PROPERTY(bool writing READ writing NOTIFY writingChanged)
    // The longest name the server takes, in UTF-16 units for a text field (a code point is at least one)
    Q_PROPERTY(int maxNameLength READ maxNameLength CONSTANT)
    Q_PROPERTY(int maxAddIds READ maxAddIds CONSTANT)

  public:
    enum Status { Idle, Loading, Ready, Failed };
    Q_ENUM(Status)
    static constexpr int Channel = 5120;
    // The playlist an add reads first, to skip the items already there (copies of one item share one entry on the server, which breaks removing and moving them), in one request or, when its reply passes the response cap, page by page; after it the videos of a library that addLibrary lists. The reads of one add follow one another, so they share the channel
    static constexpr int CheckChannel = 5122;
    // The most ids one add takes: ten writes of MaxPlaylistWriteIds, and as many entries as the playlist page shows
    static constexpr int MaxAddIds = 1000;
    // The most entries of a playlist an add reads page by page, and the most pages it asks for (a server may answer a page with fewer entries than asked, down to MaxPlaylistPageSize on average): a playlist that passes either fails the add with addTooLarge
    static constexpr int MaxScanEntries = 300'000;
    static constexpr int MaxScanPages = MaxScanEntries / MaxPlaylistPageSize + 2;
    // The videos of a library are listed in pages of this size, in at most MaxLibraryPages pages: 30,000 videos. A library with more has the videos past its first 30,000 left out of every add, as the listing always starts at the first and skips the ones the playlist holds only as it goes; the add reports it as capped
    static constexpr int LibraryPageSize = 100;
    static constexpr int MaxLibraryPages = 300;

    explicit PlaylistsController(JellyfinClient *client, QObject *parent = nullptr);

    ItemRowModel *list() { return &m_list; }
    Status status() const { return m_status; }
    int total() const { return m_total; }
    bool capped() const
    {
        return m_total > m_list.count() && m_list.count() >= ItemRowModel::MaxItems;
    }

    // Reads the list again; the rows already shown stay until the answer. Until close() the list is also read after each rename or delete answer
    Q_INVOKABLE void reload();
    // A read in flight is dropped and the channel released; the rows stay
    Q_INVOKABLE void close();
    // The name of a listed playlist, empty when it is not listed
    Q_INVOKABLE QString nameOf(const QString &playlistId) const;
    // The name `name` stands for as a playlist name (normalizedPlaylistName), empty when it does not qualify
    Q_INVOKABLE QString validName(const QString &name) const;

    bool writing() const { return !m_writes.empty() || m_add.has_value(); }
    static int maxNameLength() { return MaxPlaylistNameChars; }
    static int maxAddIds() { return MaxAddIds; }
    // Sends the rename or the delete; false when refused (an invalid id or name, a write of the playlist already on its way, no session). The outcome comes as renamed or deleted, else as renameFailed or deleteFailed
    Q_INVOKABLE bool rename(const QString &playlistId, const QString &name);
    Q_INVOKABLE bool deletePlaylist(const QString &playlistId);
    // Makes a private video playlist holding `itemIds` (may be empty); false when refused (an invalid name or id, a create already on its way, no session). The outcome comes as created, else as createFailed
    Q_INVOKABLE bool create(const QString &name, const QStringList &itemIds);
    // Makes an empty private video playlist, as create() does, then adds the videos of the library to it with addLibrary(); the create's outcome comes first (created with no items, or createFailed), then the add's
    Q_INVOKABLE bool createWithLibrary(const QString &name, const QString &libraryId);
    // Makes an empty private video playlist, as create() does, then adds `itemIds` to it with add(), for more items than one create carries; the create's outcome comes first (created with no items, or createFailed), then the add's. Refused as add() refuses its ids
    Q_INVOKABLE bool createWithItems(const QString &name, const QStringList &itemIds);
    // Adds at the end of the playlist, in their order and each once, the items of `itemIds` it does not hold yet: the whole playlist is read first in one request (page by page, up to MaxScanEntries entries, when it is too large for one reply), then the rest goes in writes of at most MaxPlaylistWriteIds ids, one after the other. One add at a time; false when refused (no id, more than MaxAddIds, an invalid id, an add on its way, no session). The outcome comes as added (with the number of items sent) or alreadyInPlaylist when the playlist holds them all, else as addFailed, addTooLarge or addBusy, which leave the writes answered before them applied
    Q_INVOKABLE bool add(const QString &playlistId, const QStringList &itemIds);
    // Adds the videos of a library the way add() adds items: the playlist is read first, then the videos of the library are listed (every video under it, recursively, with no folder and no missing episode, by series, season, episode and name) in pages of LibraryPageSize, up to MaxLibraryPages pages, the ones the playlist holds left out, until MaxAddIds others are found; those go in writes. A library with more than that is added by running it again, which goes on past the videos the playlist holds, as far as the first LibraryPageSize * MaxLibraryPages videos of the library. Same refusals as add, and an invalid library id. The outcome comes as libraryAdded, else as addFailed, addTooLarge or addBusy with `library` set
    Q_INVOKABLE bool addLibrary(const QString &playlistId, const QString &libraryId);

  Q_SIGNALS:
    void statusChanged();
    void writingChanged();
    // `name` is the name sent, as normalizedPlaylistName made it
    void renamed(const QString &playlistId, const QString &name);
    void deleted(const QString &playlistId);
    // `forbidden`: the server refused the user (403), the playlist is someone else's
    void renameFailed(const QString &playlistId, bool forbidden);
    void deleteFailed(const QString &playlistId, bool forbidden);
    // `withItems`: the create carried items
    void created(const QString &playlistId, bool withItems);
    void createFailed(bool forbidden);
    void added(const QString &playlistId, int count);
    void alreadyInPlaylist(const QString &playlistId);
    // The outcome of addLibrary in place of added and alreadyInPlaylist: `count` videos sent (none when the playlist held every one), `listed` the videos of the library that were looked at, those the playlist held included (none: it holds no video), `capped` when it holds more than were looked at and the others were left out
    void libraryAdded(const QString &playlistId, int count, int listed, bool capped);
    // `library`: the add of addLibrary
    void addFailed(const QString &playlistId, bool forbidden, bool library);
    // The playlist holds more than MaxScanEntries entries (or more pages than MaxScanPages), too many to read for the duplicate check: nothing was added
    void addTooLarge(const QString &playlistId, bool library);
    // The client refused a write of the add after the read: another write of the playlist (an edit of its rows) is on its way
    void addBusy(const QString &playlistId, bool library);

  private:
    struct Write {
        JellyfinClient::PlaylistOp op;
        QString playlistId;
        QString name;
        bool withItems = false;
        // The library a createWithLibrary adds once the playlist exists, or the items of createWithItems
        QString libraryId{};
        QStringList addIds{};
    };
    // The add on its way: until the playlist is read, the ids asked for, each once; then the ones it does not hold. `sent` of them went in the writes answered, `sending` in the one on its way. `present` are the ids the playlist holds, from its one read or, when that passes the reply cap, from its entries read page by page (`scanning`: `scanned` entries so far, in `scanPages` pages). An add of a library lists its videos once the playlist is read: `listedNext` is where the next page starts, `looked` the ids of the videos looked at, and `itemIds` the ones of them the playlist does not hold
    struct Add {
        QString playlistId;
        QStringList itemIds{};
        bool reading = true;
        qsizetype sent = 0;
        qsizetype sending = 0;
        QString libraryId{};
        bool listing = false;
        int listedNext = 0;
        int pages = 0;
        QSet<QString> present{};
        QSet<QString> looked{};
        bool capped = false;
        bool scanning = false;
        int scanned = 0;
        int scanPages = 0;
    };
    void setStatus(Status status);
    // The write of `op` on `playlistId` (any create for a create) this controller sent, taken off the list; empty when it sent none
    std::optional<Write> takeWrite(JellyfinClient::PlaylistOp op, const QString &playlistId);
    bool requestLibraryPage();
    void onLibraryPage(const QJsonArray &items, int total);
    bool readPlaylist();
    void onPlaylistRead(const QStringList &entries);
    // The one read of the playlist passed the reply cap: its entries are read page by page instead
    void scanPlaylist();
    bool requestScanPage();
    void onScanPage(const QJsonArray &items, int total);
    // The ids the playlist holds are in `present`: lists the library or sends the writes
    void continueAdd();
    void sendAddWrite();
    void onAddWritten();
    // Ends the add and returns it; the list is read again when a write was sent and a page shows it
    Add finishAdd();
    // The outcomes that end the add: added, alreadyInPlaylist or libraryAdded; addFailed; addTooLarge; addBusy
    void succeedAdd();
    void failAdd(int httpStatus, bool tooLarge = false);
    void refuseAdd();
    void updateWriting();

    QPointer<JellyfinClient> m_client;
    ItemRowModel m_list;
    // The answer the rows show: the same answer again keeps them (and the grid's place) as they are
    QJsonArray m_shown;
    Status m_status = Idle;
    int m_total = 0;
    std::vector<Write> m_writes;
    std::optional<Add> m_add;
    bool m_wasWriting = false;
    // A page shows the list: between reload() and close()
    bool m_open = false;
};
} // namespace Kinefin
