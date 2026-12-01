// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PlaylistSharingModel.h"

#include "models/ItemSummary.h"

#include <QVariantMap>

#include <algorithm>

namespace Kinefin {
PlaylistSharingModel::PlaylistSharingModel(JellyfinClient *client, QObject *parent)
    : QObject(parent), m_client(client)
{
    if (!m_client)
        return;
    connect(m_client, &JellyfinClient::playlistReady, this,
            [this](const QString &playlistId, bool openAccess, const QVariantList &,
                   const QStringList &, int channel) {
                if (channel != Channel || !m_playlistPending
                    || !sameItemId(playlistId, m_playlistId))
                    return;
                m_playlistPending = false;
                m_openAccess = openAccess;
                settle();
            });
    connect(m_client, &JellyfinClient::playlistUsersReady, this,
            [this](const QString &playlistId, const QVariantList &shares, int channel) {
                if (channel != Channel || !m_rightsPending || !sameItemId(playlistId, m_playlistId))
                    return;
                m_rightsPending = false;
                m_rights = Rights::Owner;
                m_shares = shares;
                settle();
            });
    connect(m_client, &JellyfinClient::playlistUserReady, this,
            [this](const QString &playlistId, const QString &, bool canEdit, int channel) {
                if (channel != Channel || !m_rightsPending || !m_ownShareReading
                    || !sameItemId(playlistId, m_playlistId))
                    return;
                m_rightsPending = false;
                m_ownShareReading = false;
                m_rights = canEdit ? Rights::Editor : Rights::Viewer;
                m_shares.clear();
                settle();
            });
    connect(m_client, &JellyfinClient::usersReady, this,
            [this](const QVariantList &users, int channel) {
                if (channel != Channel || m_usersStatus != Loading)
                    return;
                m_users = users;
                m_usersStatus = Ready;
                Q_EMIT changed();
            });
    connect(m_client, &JellyfinClient::listingFailed, this,
            [this](const QString &family, int httpStatus, const QString &, int channel) {
                if (channel != Channel)
                    return;
                if (family == QLatin1String("Users")) {
                    if (m_usersStatus == Loading) {
                        m_usersStatus = Failed;
                        Q_EMIT changed();
                    }
                } else if (family == QLatin1String("Playlist")) {
                    if (m_playlistPending) {
                        m_playlistPending = false;
                        fail();
                    }
                } else if (family == QLatin1String("PlaylistUsers")) {
                    if (!m_rightsPending)
                        return;
                    // Not the owner: what the user's own share allows
                    m_ownShareReading =
                        (httpStatus == 403 || httpStatus == 401)
                        && m_client->fetchPlaylistUser(m_playlistId, m_client->userId(), Channel);
                    if (!m_ownShareReading) {
                        m_rightsPending = false;
                        fail();
                    }
                } else if (family == QLatin1String("PlaylistUser")) {
                    if (!m_rightsPending || !m_ownShareReading)
                        return;
                    m_rightsPending = false;
                    m_ownShareReading = false;
                    // No share of the user's own: a playlist open to every user, which it may only view
                    if (httpStatus == 403 || httpStatus == 404 || httpStatus == 401) {
                        m_rights = Rights::Viewer;
                        m_shares.clear();
                        settle();
                    } else {
                        fail();
                    }
                }
            });
    connect(m_client, &JellyfinClient::playlistWriteSucceeded, this,
            [this](JellyfinClient::PlaylistOp op, const QString &playlistId, const QString &) {
                onWriteEnded(op, playlistId, 0, true);
            });
    connect(m_client, &JellyfinClient::playlistWriteFailed, this,
            [this](JellyfinClient::PlaylistOp op, const QString &playlistId, int httpStatus) {
                onWriteEnded(op, playlistId, httpStatus, false);
            });
    // The client drops the reads and writes in flight with the session, with no answer
    connect(m_client, &JellyfinClient::credentialsCleared, this, [this] {
        reset();
        m_users.clear();
        m_usersStatus = Idle;
        Q_EMIT changed();
    });
}

void PlaylistSharingModel::reset()
{
    m_playlistId.clear();
    m_status = Idle;
    m_playlistPending = false;
    m_rightsPending = false;
    m_ownShareReading = false;
    m_rights = Rights::Unknown;
    m_openAccess = false;
    m_shares.clear();
    m_writing.reset();
    m_writeError = NoWriteError;
}

void PlaylistSharingModel::load(const QString &playlistId)
{
    if (!m_client || !isValidJellyfinId(playlistId))
        return;
    if (!sameItemId(playlistId, m_playlistId)) {
        reset();
        m_playlistId = playlistId;
    }
    m_status = Loading;
    m_ownShareReading = false;
    m_playlistPending = m_client->fetchPlaylist(m_playlistId, Channel);
    m_rightsPending = m_playlistPending && m_client->fetchPlaylistUsers(m_playlistId, Channel);
    if (!m_rightsPending) {
        m_playlistPending = false;
        fail();
        return;
    }
    Q_EMIT changed();
}

void PlaylistSharingModel::loadUsers()
{
    if (!m_client)
        return;
    m_usersStatus = m_client->fetchUsers(Channel) ? Loading : Failed;
    Q_EMIT changed();
}

void PlaylistSharingModel::settle()
{
    if (m_status == Loading && !m_playlistPending && !m_rightsPending)
        m_status = Ready;
    Q_EMIT changed();
}

void PlaylistSharingModel::fail()
{
    m_status = Failed;
    Q_EMIT changed();
}

bool PlaylistSharingModel::beginWrite(JellyfinClient::PlaylistOp op, bool sent)
{
    if (!sent)
        return false;
    m_writing = op;
    m_writeError = NoWriteError;
    Q_EMIT changed();
    return true;
}

bool PlaylistSharingModel::setPublic(bool open)
{
    if (!m_client || !owner() || writing())
        return false;
    return beginWrite(JellyfinClient::PlaylistOp::SetPublic,
                      m_client->setPlaylistPublic(m_playlistId, open));
}

bool PlaylistSharingModel::share(const QString &userId, bool canEdit)
{
    if (!m_client || !owner() || writing() || sameItemId(userId, m_client->userId()))
        return false;
    return beginWrite(JellyfinClient::PlaylistOp::Share,
                      m_client->sharePlaylist(m_playlistId, userId, canEdit));
}

bool PlaylistSharingModel::unshare(const QString &userId)
{
    if (!m_client || !owner() || writing())
        return false;
    return beginWrite(JellyfinClient::PlaylistOp::Unshare,
                      m_client->unsharePlaylist(m_playlistId, userId));
}

void PlaylistSharingModel::onWriteEnded(JellyfinClient::PlaylistOp op, const QString &playlistId,
                                        int httpStatus, bool ok)
{
    if (!m_writing || *m_writing != op || !sameItemId(playlistId, m_playlistId))
        return;
    m_writing.reset();
    if (!ok)
        m_writeError = httpStatus == 403 ? WriteForbidden : WriteFailed;
    load(m_playlistId);
}

void PlaylistSharingModel::close()
{
    if (m_client)
        m_client->releaseListingChannel(Channel);
    reset();
    if (m_usersStatus == Loading)
        m_usersStatus = Idle;
    Q_EMIT changed();
}

QString PlaylistSharingModel::nameOf(const QString &userId) const
{
    for (const QVariant &user : m_users) {
        const QVariantMap entry = user.toMap();
        if (sameItemId(entry.value(QStringLiteral("id")).toString(), userId))
            return entry.value(QStringLiteral("name")).toString();
    }
    return {};
}

QVariantList PlaylistSharingModel::shares() const
{
    QVariantList named;
    for (const QVariant &share : m_shares) {
        QVariantMap entry = share.toMap();
        entry.insert(QStringLiteral("name"),
                     nameOf(entry.value(QStringLiteral("userId")).toString()));
        named.append(entry);
    }
    return named;
}

QVariantList PlaylistSharingModel::candidates() const
{
    if (!m_client || !owner())
        return {};
    QVariantList found;
    for (const QVariant &user : m_users) {
        const QVariantMap entry = user.toMap();
        const QString id = entry.value(QStringLiteral("id")).toString();
        const bool shared = std::any_of(m_shares.cbegin(), m_shares.cend(), [&](const QVariant &s) {
            return sameItemId(s.toMap().value(QStringLiteral("userId")).toString(), id);
        });
        if (shared || sameItemId(id, m_client->userId()))
            continue;
        found.append(QVariantMap{{QStringLiteral("userId"), id},
                                 {QStringLiteral("name"), entry.value(QStringLiteral("name"))}});
    }
    std::sort(found.begin(), found.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap()
                   .value(QStringLiteral("name"))
                   .toString()
                   .localeAwareCompare(b.toMap().value(QStringLiteral("name")).toString())
               < 0;
    });
    return found;
}
} // namespace Kinefin
