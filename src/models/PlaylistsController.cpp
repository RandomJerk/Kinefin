// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PlaylistsController.h"

#include "models/ItemSummary.h"

#include <QJsonArray>
#include <QJsonObject>
#include <QSet>

#include <algorithm>

namespace Kinefin {
namespace {
// The spelling two ids of one item share: a GUID is written dashed or dashless, in either case
QString idKey(const QString &id)
{
    return QString(id).remove(QLatin1Char('-')).toLower();
}

// The ids in their order, each once whatever its spelling
QStringList uniqueIds(const QStringList &ids)
{
    QStringList unique;
    QSet<QString> seen;
    for (const QString &id : ids) {
        const QString key = idKey(id);
        if (!seen.contains(key)) {
            seen.insert(key);
            unique.append(id);
        }
    }
    return unique;
}
} // namespace

PlaylistsController::PlaylistsController(JellyfinClient *client, QObject *parent)
    : QObject(parent), m_client(client), m_list(client, false, this)
{
    if (!m_client)
        return;
    connect(m_client, &JellyfinClient::itemsReady, this,
            [this](const QJsonArray &items, int total, int channel) {
                if (channel == CheckChannel && m_add && m_add->listing) {
                    onLibraryPage(items, total);
                    return;
                }
                if (channel != Channel || m_status != Loading)
                    return;
                if (items != m_shown) {
                    m_shown = items;
                    m_list.setItems(items);
                }
                m_total = std::max(total, m_list.count());
                setStatus(Ready);
            });
    connect(m_client, &JellyfinClient::listingFailed, this,
            [this](const QString &, int httpStatus, const QString &reason, int channel) {
                if (channel == Channel && m_status == Loading) {
                    setStatus(Failed);
                } else if (channel == CheckChannel && m_add
                           && (m_add->listing || m_add->reading || m_add->scanning)) {
                    if (m_add->reading && reason == PlaylistTooLargeReason)
                        scanPlaylist();
                    else
                        failAdd(httpStatus);
                }
            });
    connect(m_client, &JellyfinClient::playlistEntriesReady, this,
            [this](const QJsonArray &items, int total, int channel) {
                if (channel == CheckChannel && m_add && m_add->scanning)
                    onScanPage(items, total);
            });
    connect(m_client, &JellyfinClient::playlistReady, this,
            [this](const QString &playlistId, bool, const QVariantList &,
                   const QStringList &itemIds, int channel) {
                if (channel == CheckChannel && m_add && m_add->reading
                    && sameItemId(playlistId, m_add->playlistId))
                    onPlaylistRead(itemIds);
            });
    connect(
        m_client, &JellyfinClient::playlistWriteSucceeded, this,
        [this](JellyfinClient::PlaylistOp op, const QString &playlistId, const QString &createdId) {
            if (op == JellyfinClient::PlaylistOp::Add) {
                if (m_add && m_add->sending > 0 && sameItemId(playlistId, m_add->playlistId))
                    onAddWritten();
                return;
            }
            const std::optional<Write> write = takeWrite(op, playlistId);
            if (!write)
                return;
            if (m_open)
                reload();
            switch (op) {
            case JellyfinClient::PlaylistOp::Rename:
                Q_EMIT renamed(write->playlistId, write->name);
                break;
            case JellyfinClient::PlaylistOp::Delete:
                Q_EMIT deleted(write->playlistId);
                break;
            case JellyfinClient::PlaylistOp::Create:
                Q_EMIT created(createdId, write->withItems);
                if (!write->libraryId.isEmpty() && !addLibrary(createdId, write->libraryId))
                    Q_EMIT addBusy(createdId, true);
                else if (!write->addIds.isEmpty() && !add(createdId, write->addIds))
                    Q_EMIT addBusy(createdId, false);
                break;
            default:
                break;
            }
        });
    connect(m_client, &JellyfinClient::playlistWriteFailed, this,
            [this](JellyfinClient::PlaylistOp op, const QString &playlistId, int httpStatus) {
                const bool forbidden = httpStatus == 403;
                if (op == JellyfinClient::PlaylistOp::Add) {
                    if (m_add && m_add->sending > 0 && sameItemId(playlistId, m_add->playlistId))
                        failAdd(httpStatus);
                    return;
                }
                const std::optional<Write> write = takeWrite(op, playlistId);
                if (!write)
                    return;
                // A failure may still have been applied (a transport error): the list shows what the server holds
                if (m_open)
                    reload();
                switch (op) {
                case JellyfinClient::PlaylistOp::Rename:
                    Q_EMIT renameFailed(write->playlistId, forbidden);
                    break;
                case JellyfinClient::PlaylistOp::Delete:
                    Q_EMIT deleteFailed(write->playlistId, forbidden);
                    break;
                case JellyfinClient::PlaylistOp::Create:
                    Q_EMIT createFailed(forbidden);
                    break;
                default:
                    break;
                }
            });
    // The client drops the writes and reads in flight with the session, with no answer
    connect(m_client, &JellyfinClient::credentialsCleared, this, [this] {
        m_shown = {};
        m_list.setItems({});
        m_total = 0;
        m_writes.clear();
        m_add.reset();
        updateWriting();
        setStatus(Idle);
    });
}

void PlaylistsController::reload()
{
    // Video playlists only while music is out of scope; the server sorts them by name
    ItemQuery query;
    query.includeItemTypes = QStringLiteral("Playlist");
    query.mediaTypes = QStringLiteral("Video");
    query.recursive = true;
    query.sortBy = QStringLiteral("SortName");
    query.limit = ItemRowModel::MaxItems;
    query.cardImages = true;
    m_open = true;
    if (!m_client || !m_client->fetchItems(query, Channel)) {
        setStatus(Failed);
        return;
    }
    setStatus(Loading);
}

void PlaylistsController::close()
{
    m_open = false;
    if (m_status != Loading)
        return;
    if (m_client)
        m_client->releaseListingChannel(Channel);
    setStatus(Idle);
}

QString PlaylistsController::nameOf(const QString &playlistId) const
{
    for (int row = 0; row < m_list.count(); ++row) {
        const QModelIndex index = m_list.index(row);
        if (sameItemId(index.data(ItemRowModel::ItemIdRole).toString(), playlistId))
            return index.data(ItemRowModel::NameRole).toString();
    }
    return {};
}

QString PlaylistsController::validName(const QString &name) const
{
    return normalizedPlaylistName(name);
}

bool PlaylistsController::rename(const QString &playlistId, const QString &name)
{
    const QString normalized = normalizedPlaylistName(name);
    if (!m_client || !m_client->renamePlaylist(playlistId, normalized))
        return false;
    m_writes.push_back({JellyfinClient::PlaylistOp::Rename, playlistId, normalized});
    updateWriting();
    return true;
}

bool PlaylistsController::deletePlaylist(const QString &playlistId)
{
    if (!m_client || !m_client->deletePlaylist(playlistId))
        return false;
    m_writes.push_back({JellyfinClient::PlaylistOp::Delete, playlistId, {}});
    updateWriting();
    return true;
}

bool PlaylistsController::create(const QString &name, const QStringList &itemIds)
{
    const QString normalized = normalizedPlaylistName(name);
    if (!m_client || !m_client->createPlaylist(normalized, itemIds))
        return false;
    m_writes.push_back({JellyfinClient::PlaylistOp::Create, {}, normalized, !itemIds.isEmpty()});
    updateWriting();
    return true;
}

bool PlaylistsController::createWithLibrary(const QString &name, const QString &libraryId)
{
    if (!isValidJellyfinId(libraryId) || !create(name, {}))
        return false;
    m_writes.back().libraryId = libraryId;
    return true;
}

bool PlaylistsController::createWithItems(const QString &name, const QStringList &itemIds)
{
    if (itemIds.isEmpty() || itemIds.size() > MaxAddIds
        || !std::all_of(itemIds.cbegin(), itemIds.cend(),
                        [](const QString &id) { return isValidJellyfinId(id); })
        || !create(name, {}))
        return false;
    m_writes.back().addIds = itemIds;
    return true;
}

bool PlaylistsController::add(const QString &playlistId, const QStringList &itemIds)
{
    if (m_add || !m_client || !m_client->isAuthenticated() || !isValidJellyfinId(playlistId)
        || itemIds.isEmpty() || itemIds.size() > MaxAddIds
        || !std::all_of(itemIds.cbegin(), itemIds.cend(),
                        [](const QString &id) { return isValidJellyfinId(id); }))
        return false;
    m_add = Add{playlistId, uniqueIds(itemIds)};
    if (!readPlaylist()) {
        m_add.reset();
        return false;
    }
    updateWriting();
    return true;
}

bool PlaylistsController::addLibrary(const QString &playlistId, const QString &libraryId)
{
    if (m_add || !m_client || !m_client->isAuthenticated() || !isValidJellyfinId(playlistId)
        || !isValidJellyfinId(libraryId))
        return false;
    m_add = Add{playlistId};
    m_add->libraryId = libraryId;
    if (!readPlaylist()) {
        m_add.reset();
        return false;
    }
    updateWriting();
    return true;
}

bool PlaylistsController::requestLibraryPage()
{
    // jellyfin-web's query for the videos of a library (the client adds isMissing=false), asking for no field: only the ids are read
    ItemQuery query;
    query.parentId = m_add->libraryId;
    query.mediaTypes = QStringLiteral("Video");
    query.filters = QStringLiteral("IsNotFolder");
    query.recursive = true;
    // A stable order for the pages, the episodes of a series together and in order
    query.sortBy = QStringLiteral("SeriesSortName,ParentIndexNumber,IndexNumber,SortName");
    query.startIndex = m_add->listedNext;
    query.limit = LibraryPageSize;
    return m_client->fetchItems(query, CheckChannel);
}

void PlaylistsController::onLibraryPage(const QJsonArray &items, int total)
{
    Add &add = *m_add;
    ++add.pages;
    add.listedNext += int(items.size());
    bool dropped = false;
    for (const QJsonValue &item : items) {
        const QString id = item.toObject().value(QLatin1String("Id")).toString();
        if (!isValidJellyfinId(id))
            continue;
        const QString key = idKey(id);
        // A video the server lists twice
        if (add.looked.contains(key))
            continue;
        // The page holds videos past the cap
        if (add.itemIds.size() >= MaxAddIds) {
            dropped = true;
            break;
        }
        add.looked.insert(key);
        if (!add.present.contains(key))
            add.itemIds.append(id);
    }
    const bool more = add.listedNext < total;
    if (more && !items.isEmpty() && add.itemIds.size() < MaxAddIds && add.pages < MaxLibraryPages) {
        if (!requestLibraryPage())
            failAdd(0);
        return;
    }
    add.listing = false;
    add.capped = more || dropped;
    if (add.itemIds.isEmpty())
        return succeedAdd();
    sendAddWrite();
}

bool PlaylistsController::readPlaylist()
{
    return m_client->fetchPlaylist(m_add->playlistId, CheckChannel);
}

void PlaylistsController::onPlaylistRead(const QStringList &entries)
{
    for (const QString &id : entries)
        m_add->present.insert(idKey(id));
    m_add->reading = false;
    continueAdd();
}

void PlaylistsController::scanPlaylist()
{
    m_add->reading = false;
    m_add->scanning = true;
    if (!requestScanPage())
        failAdd(0);
}

bool PlaylistsController::requestScanPage()
{
    // Only the ids are read: the reply of a page stays far under the response cap
    return m_client->fetchPlaylistEntries(m_add->playlistId, m_add->scanned, MaxPlaylistIdPageSize,
                                          CheckChannel, true);
}

void PlaylistsController::onScanPage(const QJsonArray &items, int total)
{
    Add &add = *m_add;
    ++add.scanPages;
    add.scanned += int(items.size());
    // The count of the server bounds the read, and so does what it sends: nothing is kept past the bound
    if (total > MaxScanEntries || add.scanned > MaxScanEntries || add.scanPages > MaxScanPages)
        return failAdd(0, true);
    for (const QJsonValue &item : items) {
        const QString id = item.toObject().value(QLatin1String("Id")).toString();
        if (isValidJellyfinId(id))
            add.present.insert(idKey(id));
    }
    if (add.scanned >= total) {
        add.scanning = false;
        return continueAdd();
    }
    // A page with no entry before the count is reached: the server contradicts itself
    if (items.isEmpty() || !requestScanPage())
        failAdd(0);
}

void PlaylistsController::continueAdd()
{
    // The videos of a library the playlist holds are left out as the library is listed, so that the cap counts the others
    if (!m_add->libraryId.isEmpty()) {
        m_add->listing = true;
        if (!requestLibraryPage())
            failAdd(0);
        return;
    }
    m_add->itemIds.removeIf(
        [this](const QString &id) { return m_add->present.contains(idKey(id)); });
    if (m_add->itemIds.isEmpty())
        return succeedAdd();
    sendAddWrite();
}

void PlaylistsController::sendAddWrite()
{
    const QStringList ids = m_add->itemIds.mid(m_add->sent, MaxPlaylistWriteIds);
    if (!m_client->addToPlaylist(m_add->playlistId, ids))
        return refuseAdd();
    m_add->sending = ids.size();
}

void PlaylistsController::onAddWritten()
{
    m_add->sent += m_add->sending;
    m_add->sending = 0;
    if (m_add->sent < m_add->itemIds.size())
        return sendAddWrite();
    succeedAdd();
}

PlaylistsController::Add PlaylistsController::finishAdd()
{
    const Add add = *m_add;
    m_add.reset();
    updateWriting();
    if ((add.sent > 0 || add.sending > 0) && m_open)
        reload();
    return add;
}

void PlaylistsController::succeedAdd()
{
    const Add add = finishAdd();
    const int count = int(add.sent);
    if (!add.libraryId.isEmpty())
        Q_EMIT libraryAdded(add.playlistId, count, int(add.looked.size()), add.capped);
    else if (count > 0)
        Q_EMIT added(add.playlistId, count);
    else
        Q_EMIT alreadyInPlaylist(add.playlistId);
}

void PlaylistsController::failAdd(int httpStatus, bool tooLarge)
{
    const Add add = finishAdd();
    if (tooLarge)
        Q_EMIT addTooLarge(add.playlistId, !add.libraryId.isEmpty());
    else
        Q_EMIT addFailed(add.playlistId, httpStatus == 403, !add.libraryId.isEmpty());
}

void PlaylistsController::refuseAdd()
{
    const Add add = finishAdd();
    Q_EMIT addBusy(add.playlistId, !add.libraryId.isEmpty());
}

void PlaylistsController::updateWriting()
{
    const bool now = writing();
    if (now == m_wasWriting)
        return;
    m_wasWriting = now;
    Q_EMIT writingChanged();
}

std::optional<PlaylistsController::Write>
PlaylistsController::takeWrite(JellyfinClient::PlaylistOp op, const QString &playlistId)
{
    const auto found = std::find_if(m_writes.begin(), m_writes.end(), [&](const Write &write) {
        return write.op == op
               && (op == JellyfinClient::PlaylistOp::Create
                   || sameItemId(write.playlistId, playlistId));
    });
    if (found == m_writes.end())
        return std::nullopt;
    Write write = std::move(*found);
    m_writes.erase(found);
    updateWriting();
    return write;
}

void PlaylistsController::setStatus(Status status)
{
    m_status = status;
    Q_EMIT statusChanged();
}
} // namespace Kinefin
