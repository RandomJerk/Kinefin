// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "api/JellyfinClient.h"

#include <QObject>
#include <QPointer>
#include <QVariantList>

#include <optional>

namespace Kinefin {
// What the signed-in user may do with one playlist, and its sharing for the Share dialog, on a listing channel of its own. load() reads the playlist (`OpenAccess`) and asks who it is shared with, which the server answers to the owner only; after a 403 or a 401 there (a 401 also starts a check of the session, which ends it when `/Users/Me` refuses the token too) it reads the user's own share for its `CanEdit`, and a user without a share (401, 403 or 404) may only view the playlist. While the rights are not known `owner` and `readOnly` are both false, so the page behaves as for an owner and the server refuses what it must. The owner's changes go to the server at once, one at a time, and the playlist is read again after each, a failed one too (a transport error may still have been applied). One consumer at a time: a load of another playlist forgets the previous one
class PlaylistSharingModel final : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString playlistId READ playlistId NOTIFY changed)
    Q_PROPERTY(Status status READ status NOTIFY changed)
    Q_PROPERTY(bool owner READ owner NOTIFY changed)
    Q_PROPERTY(bool readOnly READ readOnly NOTIFY changed)
    // Every user of the server may view the playlist
    Q_PROPERTY(bool openAccess READ openAccess NOTIFY changed)
    // The owner's shares, each {userId, name, canEdit}; `name` is empty until loadUsers() answered, and for a user the server no longer lists
    Q_PROPERTY(QVariantList shares READ shares NOTIFY changed)
    // The users the owner may still share with, each {userId, name}, by name: the server's enabled users without the owner and those already shared with
    Q_PROPERTY(QVariantList candidates READ candidates NOTIFY changed)
    Q_PROPERTY(Status usersStatus READ usersStatus NOTIFY changed)
    // A change on its way to the server, and why the last one failed (until the next change or another playlist)
    Q_PROPERTY(bool writing READ writing NOTIFY changed)
    Q_PROPERTY(WriteError writeError READ writeError NOTIFY changed)

  public:
    enum Status { Idle, Loading, Ready, Failed };
    Q_ENUM(Status)
    enum WriteError { NoWriteError, WriteForbidden, WriteFailed };
    Q_ENUM(WriteError)
    static constexpr int Channel = 5124;

    explicit PlaylistSharingModel(JellyfinClient *client, QObject *parent = nullptr);

    QString playlistId() const { return m_playlistId; }
    Status status() const { return m_status; }
    bool owner() const { return m_rights == Rights::Owner; }
    bool readOnly() const { return m_rights == Rights::Viewer; }
    bool openAccess() const { return m_openAccess; }
    QVariantList shares() const;
    QVariantList candidates() const;
    Status usersStatus() const { return m_usersStatus; }
    bool writing() const { return m_writing.has_value(); }
    WriteError writeError() const { return m_writeError; }

    // Reads the rights and the sharing of the playlist; the rights already known for it stay until the answer
    Q_INVOKABLE void load(const QString &playlistId);
    // Reads the server's users, for the names of the shares and the candidates
    Q_INVOKABLE void loadUsers();
    // The owner's changes: false, with nothing sent, unless the user owns the playlist and no change is on its way (or when the client refuses it)
    Q_INVOKABLE bool setPublic(bool open);
    Q_INVOKABLE bool share(const QString &userId, bool canEdit);
    Q_INVOKABLE bool unshare(const QString &userId);
    // Drops the reads in flight, releases the channel and forgets the playlist
    Q_INVOKABLE void close();

  Q_SIGNALS:
    void changed();

  private:
    enum class Rights { Unknown, Owner, Editor, Viewer };
    void reset();
    // Ready once the playlist and the rights have both answered
    void settle();
    void fail();
    bool beginWrite(JellyfinClient::PlaylistOp op, bool sent);
    void onWriteEnded(JellyfinClient::PlaylistOp op, const QString &playlistId, int httpStatus,
                      bool ok);
    QString nameOf(const QString &userId) const;

    QPointer<JellyfinClient> m_client;
    QString m_playlistId;
    Status m_status = Idle;
    bool m_playlistPending = false;
    bool m_rightsPending = false;
    // The read of the user's own share of this playlist is on its way: a failure of that family carries no playlist id, and one of the previous playlist may still arrive
    bool m_ownShareReading = false;
    Rights m_rights = Rights::Unknown;
    bool m_openAccess = false;
    // {userId, canEdit}, as the server listed them to the owner
    QVariantList m_shares;
    // {id, name}, as fetchUsers keeps them
    QVariantList m_users;
    Status m_usersStatus = Idle;
    std::optional<JellyfinClient::PlaylistOp> m_writing;
    WriteError m_writeError = NoWriteError;
};
} // namespace Kinefin
