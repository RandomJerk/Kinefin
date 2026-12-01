// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "SessionTargetsModel.h"

#include "api/DisplayName.h"
#include "models/ItemSummary.h"
#include "models/RemoteSessionsModel.h"

#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <utility>

namespace Kinefin {

SessionTargetsModel::SessionTargetsModel(JellyfinClient *client, QObject *parent)
    : QAbstractListModel(parent), m_client(client)
{
    if (!m_client)
        return;
    connect(m_client, &JellyfinClient::sessionsReady, this, &SessionTargetsModel::onSessionsReady);
    connect(m_client, &JellyfinClient::listingFailed, this, &SessionTargetsModel::onListingFailed);
    connect(m_client, &JellyfinClient::sessionPlaySucceeded, this,
            [this](const QString &id) { onPlayFinished(id, true); });
    connect(m_client, &JellyfinClient::sessionPlayFailed, this,
            [this](const QString &id, int) { onPlayFinished(id, false); });
    // A 401, a disconnect, a server switch and a sign-out all end with this signal
    connect(m_client, &JellyfinClient::credentialsCleared, this, [this] {
        m_pending.clear();
        clear();
    });
}

SessionTargetsModel::~SessionTargetsModel()
{
    if (m_client)
        m_client->releaseListingChannel(Channel);
}

void SessionTargetsModel::reload()
{
    setStatus(Loading);
    if (!m_client || !m_client->fetchSessions(true, Channel)) {
        setRows({});
        setStatus(Failed);
    }
}

void SessionTargetsModel::clear()
{
    if (m_client && m_status == Loading)
        m_client->releaseListingChannel(Channel);
    setRows({});
    setStatus(Idle);
}

bool SessionTargetsModel::play(const QString &sessionId, const QString &itemId, qint64 startTicks,
                               const QString &mediaSourceId, int audioStreamIndex,
                               int subtitleStreamIndex)
{
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&sessionId](const Target &row) { return row.id == sessionId; });
    if (it == m_rows.cend() || !m_client
        || !m_client->sendSessionPlay(sessionId, itemId, startTicks, mediaSourceId,
                                      audioStreamIndex, subtitleStreamIndex))
        return false;
    m_pending.insert(sessionId, it->device);
    return true;
}

void SessionTargetsModel::onSessionsReady(const QJsonArray &sessions, int channel)
{
    if (channel != Channel || m_status != Loading)
        return;
    const QString ownDevice = m_client ? m_client->deviceId() : QString();
    const QString ownUser = m_client ? m_client->userId() : QString();
    std::vector<Target> rows;
    QStringList userIds;
    QSet<QString> ids;
    for (const QJsonValue &value : sessions) {
        if (int(rows.size()) >= MaxTargets)
            break;
        const QJsonObject session = value.toObject();
        const QString id = session.value(QStringLiteral("Id")).toString();
        if (!isValidJellyfinId(id) || ids.contains(id.toLower()))
            continue;
        const QString deviceId = session.value(QStringLiteral("DeviceId")).toString();
        const QJsonArray media = session.value(QStringLiteral("PlayableMediaTypes")).toArray();
        // This very client is no target, and a session that takes no commands or plays no video cannot start a movie
        if (deviceId.compare(ownDevice, Qt::CaseInsensitive) == 0
            || !session.value(QStringLiteral("SupportsRemoteControl")).toBool()
            || !media.contains(QJsonValue(QStringLiteral("Video"))))
            continue;
        ids.insert(id.toLower());
        Target target;
        target.id = id;
        target.device = RemoteSessionsModel::plainLine(session.value(QStringLiteral("DeviceName")));
        target.client = RemoteSessionsModel::plainLine(session.value(QStringLiteral("Client")));
        target.user = RemoteSessionsModel::userLine(session.value(QStringLiteral("UserName")));
        target.kind = RemoteSessionsModel::deviceKind(target.client, target.device);
        const QString userId = session.value(QStringLiteral("UserId")).toString();
        target.otherUser = !userId.isEmpty() && !sameItemId(userId, ownUser);
        rows.push_back(std::move(target));
        userIds.append(userId);
    }
    // Users that show the same name each get the end of their id
    QStringList userNames;
    for (const Target &row : rows)
        userNames.append(row.user);
    const QStringList labels = distinctDisplayNames(userNames, userIds);
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i].user = labels.at(qsizetype(i));
    setRows(std::move(rows));
    setStatus(Ready);
}

void SessionTargetsModel::onListingFailed(const QString &family, int, const QString &, int channel)
{
    if (channel != Channel || family != QLatin1String("Sessions") || m_status != Loading)
        return;
    setRows({});
    setStatus(Failed);
}

void SessionTargetsModel::onPlayFinished(const QString &sessionId, bool success)
{
    const auto pending = m_pending.constFind(sessionId);
    if (pending == m_pending.cend())
        return;
    const QString name = *pending;
    m_pending.erase(pending);
    if (success)
        Q_EMIT playSucceeded(sessionId, name);
    else
        Q_EMIT playFailed(sessionId, name);
}

void SessionTargetsModel::setRows(std::vector<Target> rows)
{
    if (rows.empty() && m_rows.empty())
        return;
    const bool countChangedNow = rows.size() != m_rows.size();
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
    if (countChangedNow)
        Q_EMIT countChanged();
}

void SessionTargetsModel::setStatus(Status status)
{
    if (m_status == status)
        return;
    m_status = status;
    Q_EMIT statusChanged();
}

int SessionTargetsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : count();
}

QVariant SessionTargetsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.parent().isValid() || index.row() < 0 || index.row() >= count())
        return {};
    const Target &row = m_rows[size_t(index.row())];
    switch (role) {
    case SessionIdRole:
        return row.id;
    case DeviceNameRole:
        return row.device;
    case ClientNameRole:
        return row.client;
    case UserNameRole:
        return row.user;
    case OtherUserRole:
        return row.otherUser;
    case DeviceKindRole:
        return row.kind;
    }
    return {};
}

QHash<int, QByteArray> SessionTargetsModel::roleNames() const
{
    return {{SessionIdRole, "sessionId"},   {DeviceNameRole, "deviceName"},
            {ClientNameRole, "clientName"}, {UserNameRole, "userName"},
            {OtherUserRole, "otherUser"},   {DeviceKindRole, "deviceKind"}};
}
} // namespace Kinefin
