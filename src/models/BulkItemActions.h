// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "api/JellyfinClient.h"

#include <QObject>
#include <QPointer>
#include <QStringList>

#include <optional>

namespace Kinefin {
// The actions on the items of a selection (the Select mode of the library lists), one batch at a time. The watched state, the favorite flag and a metadata refresh go item by item through the client's own writes, each sent once the answer for the one before came; the items go into a collection in writes of at most MaxPlaylistWriteIds ids, and a new collection is created holding the first of them. A batch ends with `finished`, which counts the items the server confirmed and the others; when the session ends it stops with no outcome, and the writes it sent stay as the server took them
class BulkItemActions final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)

  public:
    enum Action {
        MarkWatched,
        MarkUnwatched,
        AddFavorite,
        RemoveFavorite,
        Refresh,
        AddToCollection
    };
    Q_ENUM(Action)
    // The most items one batch takes: the selection's cap
    static constexpr int MaxItems = 500;

    explicit BulkItemActions(JellyfinClient *client, QObject *parent = nullptr);

    bool busy() const { return m_batch.has_value(); }

    // Each returns false, sending nothing, while a batch is on its way, without a session, and for no ids, more than MaxItems or an invalid id; an id given twice is acted on once. The collection writes are also refused without canManageCollections(), for an invalid collection id and for a name normalizedPlaylistName() refuses
    Q_INVOKABLE bool setPlayed(const QStringList &itemIds, bool played);
    Q_INVOKABLE bool setFavorite(const QStringList &itemIds, bool favorite);
    Q_INVOKABLE bool addToCollection(const QString &collectionId, const QStringList &itemIds);
    // `name` as JellyfinClient::createCollection takes it
    Q_INVOKABLE bool createCollection(const QString &name, const QStringList &itemIds);
    // Administrators only, as JellyfinClient::refreshItem; a refresh of another item still on its way counts that item as failed
    bool refresh(const QStringList &itemIds, JellyfinClient::RefreshMode mode, bool replaceImages,
                 bool regenerateTrickplay);

  Q_SIGNALS:
    void busyChanged();
    // `succeeded` items the server confirmed, `failed` the others (refused, not answered, or never sent once a new collection could not be created); `forbidden` when the server refused one with 403
    void finished(Kinefin::BulkItemActions::Action action, int succeeded, int failed,
                  bool forbidden);

  private:
    struct Batch {
        Action action = MarkWatched;
        QStringList pending;
        // The write on its way: one item, or one chunk of a collection
        QStringList sending;
        QString collectionId;
        // A new collection: its name until it exists
        QString name;
        JellyfinClient::RefreshMode mode = JellyfinClient::RefreshMode::Missing;
        bool replaceImages = false;
        bool regenerateTrickplay = false;
        int succeeded = 0;
        int failed = 0;
        bool forbidden = false;
    };
    bool start(Batch batch, const QStringList &itemIds);
    void sendNext();
    bool sendOne();
    // The answer for the write on its way
    void onAnswer(bool ok, int httpStatus);
    bool isSending(const QString &itemId) const;

    QPointer<JellyfinClient> m_client;
    std::optional<Batch> m_batch;
};
} // namespace Kinefin
