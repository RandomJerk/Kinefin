// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "BulkItemActions.h"

#include "models/ItemSummary.h"

#include <algorithm>
#include <utility>

namespace Kinefin {
BulkItemActions::BulkItemActions(JellyfinClient *client, QObject *parent)
    : QObject(parent), m_client(client)
{
    if (!m_client)
        return;
    // The client keeps one write per item, per collection and one refresh and one create at a time: while the batch's write is on its way, an answer for its item or collection is that write's
    const auto playedAnswer = [this](const QString &itemId, bool ok, int status) {
        if (m_batch && (m_batch->action == MarkWatched || m_batch->action == MarkUnwatched)
            && isSending(itemId))
            onAnswer(ok, status);
    };
    connect(m_client, &JellyfinClient::itemPlayedUpdated, this,
            [playedAnswer](const QString &itemId, bool) { playedAnswer(itemId, true, 0); });
    connect(m_client, &JellyfinClient::itemPlayedUpdateFailed, this,
            [playedAnswer](const QString &itemId, bool, int status) {
                playedAnswer(itemId, false, status);
            });
    const auto favoriteAnswer = [this](const QString &itemId, bool ok, int status) {
        if (m_batch && (m_batch->action == AddFavorite || m_batch->action == RemoveFavorite)
            && isSending(itemId))
            onAnswer(ok, status);
    };
    connect(m_client, &JellyfinClient::itemFavoriteUpdated, this,
            [favoriteAnswer](const QString &itemId, bool) { favoriteAnswer(itemId, true, 0); });
    connect(m_client, &JellyfinClient::itemFavoriteUpdateFailed, this,
            [favoriteAnswer](const QString &itemId, bool, int status) {
                favoriteAnswer(itemId, false, status);
            });
    connect(m_client, &JellyfinClient::itemRefreshFinished, this,
            [this](const QString &itemId, bool ok, int status) {
                if (m_batch && m_batch->action == Refresh && isSending(itemId))
                    onAnswer(ok, status);
            });
    const auto addAnswer = [this](const QString &collectionId, bool ok, int status) {
        if (m_batch && m_batch->action == AddToCollection && m_batch->name.isEmpty()
            && !m_batch->sending.isEmpty() && sameItemId(collectionId, m_batch->collectionId))
            onAnswer(ok, status);
    };
    connect(m_client, &JellyfinClient::collectionItemsAdded, this,
            [addAnswer](const QString &collectionId, const QStringList &) {
                addAnswer(collectionId, true, 0);
            });
    connect(m_client, &JellyfinClient::collectionItemsAddFailed, this,
            [addAnswer](const QString &collectionId, const QStringList &, int status) {
                addAnswer(collectionId, false, status);
            });
    connect(m_client, &JellyfinClient::collectionCreated, this,
            [this](const QString &collectionId, const QString &) {
                if (!m_batch || m_batch->name.isEmpty() || m_batch->sending.isEmpty())
                    return;
                m_batch->collectionId = collectionId;
                m_batch->name.clear();
                onAnswer(true, 0);
            });
    connect(m_client, &JellyfinClient::collectionCreateFailed, this, [this](int status) {
        if (!m_batch || m_batch->name.isEmpty() || m_batch->sending.isEmpty())
            return;
        // Without the collection the other items have nowhere to go
        m_batch->failed += int(m_batch->pending.size());
        m_batch->pending.clear();
        onAnswer(false, status);
    });
    // The client drops the writes in flight with the session, with no answer
    connect(m_client, &JellyfinClient::credentialsCleared, this, [this] {
        if (!m_batch)
            return;
        m_batch.reset();
        Q_EMIT busyChanged();
    });
}

bool BulkItemActions::setPlayed(const QStringList &itemIds, bool played)
{
    Batch batch;
    batch.action = played ? MarkWatched : MarkUnwatched;
    return start(std::move(batch), itemIds);
}

bool BulkItemActions::setFavorite(const QStringList &itemIds, bool favorite)
{
    Batch batch;
    batch.action = favorite ? AddFavorite : RemoveFavorite;
    return start(std::move(batch), itemIds);
}

bool BulkItemActions::addToCollection(const QString &collectionId, const QStringList &itemIds)
{
    if (!m_client || !m_client->canManageCollections() || !isValidJellyfinId(collectionId))
        return false;
    Batch batch;
    batch.action = AddToCollection;
    batch.collectionId = collectionId;
    return start(std::move(batch), itemIds);
}

bool BulkItemActions::createCollection(const QString &name, const QStringList &itemIds)
{
    const QString normalized = normalizedPlaylistName(name);
    if (!m_client || !m_client->canManageCollections() || normalized.isEmpty())
        return false;
    Batch batch;
    batch.action = AddToCollection;
    batch.name = normalized;
    return start(std::move(batch), itemIds);
}

bool BulkItemActions::refresh(const QStringList &itemIds, JellyfinClient::RefreshMode mode,
                              bool replaceImages, bool regenerateTrickplay)
{
    if (!m_client || !m_client->isAdministrator())
        return false;
    Batch batch;
    batch.action = Refresh;
    batch.mode = mode;
    batch.replaceImages = replaceImages;
    batch.regenerateTrickplay = regenerateTrickplay;
    return start(std::move(batch), itemIds);
}

bool BulkItemActions::start(Batch batch, const QStringList &itemIds)
{
    if (m_batch || !m_client || !m_client->isAuthenticated() || itemIds.isEmpty()
        || itemIds.size() > MaxItems)
        return false;
    for (const QString &id : itemIds) {
        if (!isValidJellyfinId(id))
            return false;
        if (std::none_of(batch.pending.cbegin(), batch.pending.cend(),
                         [&id](const QString &kept) { return sameItemId(kept, id); }))
            batch.pending.append(id);
    }
    m_batch = std::move(batch);
    Q_EMIT busyChanged();
    sendNext();
    return true;
}

bool BulkItemActions::sendOne()
{
    Batch &batch = *m_batch;
    if (batch.action == AddToCollection) {
        batch.sending = batch.pending.mid(0, MaxPlaylistWriteIds);
        batch.pending.remove(0, batch.sending.size());
        return batch.name.isEmpty() ? m_client->addToCollection(batch.collectionId, batch.sending)
                                    : m_client->createCollection(batch.name, batch.sending);
    }
    batch.sending = {batch.pending.takeFirst()};
    const QString &itemId = batch.sending.constFirst();
    switch (batch.action) {
    case MarkWatched:
    case MarkUnwatched:
        return m_client->setItemPlayed(itemId, batch.action == MarkWatched);
    case AddFavorite:
    case RemoveFavorite:
        return m_client->setItemFavorite(itemId, batch.action == AddFavorite);
    case Refresh:
        return m_client->refreshItem(itemId, batch.mode, batch.replaceImages,
                                     batch.regenerateTrickplay);
    case AddToCollection:
        break;
    }
    return false;
}

void BulkItemActions::sendNext()
{
    while (m_batch && !m_batch->pending.isEmpty()) {
        if (sendOne())
            return;
        // Refused without a request: a write of that item or collection from elsewhere is on its way, or the session is going
        m_batch->failed += int(m_batch->sending.size());
        m_batch->sending.clear();
        if (!m_batch->name.isEmpty()) {
            m_batch->failed += int(m_batch->pending.size());
            m_batch->pending.clear();
        }
    }
    if (!m_batch || !m_batch->sending.isEmpty())
        return;
    const Batch done = *m_batch;
    m_batch.reset();
    Q_EMIT busyChanged();
    Q_EMIT finished(done.action, done.succeeded, done.failed, done.forbidden);
}

void BulkItemActions::onAnswer(bool ok, int httpStatus)
{
    const int count = int(m_batch->sending.size());
    m_batch->sending.clear();
    if (ok) {
        m_batch->succeeded += count;
    } else {
        m_batch->failed += count;
        m_batch->forbidden = m_batch->forbidden || httpStatus == 403;
    }
    sendNext();
}

bool BulkItemActions::isSending(const QString &itemId) const
{
    return m_batch && m_batch->sending.size() == 1
           && sameItemId(m_batch->sending.constFirst(), itemId);
}
} // namespace Kinefin
