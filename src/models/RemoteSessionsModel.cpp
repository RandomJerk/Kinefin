// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RemoteSessionsModel.h"

#include <QJsonObject>
#include <QSet>

#include <algorithm>
#include <iterator>
#include <utility>

namespace Kinefin {
QString RemoteSessionsModel::plainLine(const QJsonValue &value)
{
    QString clean = value.toString().left(MaxTextChars);
    for (QChar &character : clean) {
        const QChar::Category category = character.category();
        if (category == QChar::Other_Control || category == QChar::Other_Format
            || category == QChar::Separator_Line || category == QChar::Separator_Paragraph)
            character = QLatin1Char(' ');
    }
    return clean.simplified();
}

QString RemoteSessionsModel::deviceKind(const QString &client, const QString &device)
{
    const QString c = client.toLower();
    const QString d = device.toLower();
    const auto mentions = [](const QString &text, std::initializer_list<const char *> words) {
        return std::any_of(words.begin(), words.end(), [&text](const char *word) {
            return text.contains(QLatin1String(word));
        });
    };
    // The order matters: a TV app names Android too, a tablet's app names iOS
    if (mentions(c, {"android tv", "androidtv", "tizen", "webos", "roku", "fire tv", "firetv",
                     "kodi", "apple tv", "tvos", "xbox", "playstation", "chromecast"})
        || mentions(d, {" tv", "tv ", "shield", "bravia", "chromecast", "roku", "fire tv"})
        || d == QLatin1String("tv"))
        return QStringLiteral("tv");
    if (mentions(c, {"ipad"}) || mentions(d, {"ipad", "tablet"}))
        return QStringLiteral("tablet");
    if (mentions(c, {"android", "ios", "iphone", "swiftfin", "findroid", "mobile"})
        || mentions(d, {"iphone", "phone", "pixel", "galaxy"}))
        return QStringLiteral("phone");
    if (mentions(c, {"web"}) || mentions(d, {"firefox", "chrome", "safari", "edge", "opera"}))
        return QStringLiteral("browser");
    if (mentions(c, {"media player", "desktop", "kinefin", "mpv", "shim", "delfin", "theater"}))
        return QStringLiteral("computer");
    return QStringLiteral("other");
}

RemoteSessionsModel::RemoteSessionsModel(JellyfinClient *client, QObject *parent)
    : QAbstractListModel(parent), m_client(client)
{
    m_pollTimer.setInterval(PollIntervalMs);
    connect(&m_pollTimer, &QTimer::timeout, this, [this] {
        if (!commandPending())
            reload();
    });
    if (!m_client)
        return;
    connect(m_client, &JellyfinClient::sessionsReady, this, &RemoteSessionsModel::onSessionsReady);
    connect(m_client, &JellyfinClient::listingFailed, this, &RemoteSessionsModel::onListingFailed);
    connect(m_client, &JellyfinClient::sessionPlaystateSucceeded, this,
            [this](const QString &id, const QString &command) {
                onCommandFinished(id, command, true);
            });
    connect(m_client, &JellyfinClient::sessionPlaystateFailed, this,
            [this](const QString &id, const QString &command, int) {
                onCommandFinished(id, command, false);
            });
    connect(m_client, &JellyfinClient::credentialsCleared, this, &RemoteSessionsModel::clear);
}

bool RemoteSessionsModel::open()
{
    if (!m_client || !m_client->isAuthenticated()) {
        clear();
        setStatus(Failed);
        return false;
    }
    if (m_open)
        return true;
    m_open = true;
    if (m_commandFailed) {
        m_commandFailed = false;
        Q_EMIT commandStateChanged();
    }
    m_pollTimer.start();
    reload();
    return true;
}

void RemoteSessionsModel::reload()
{
    if (!m_open || m_status == Loading)
        return;
    setStatus(Loading);
    if (!m_client || !m_client->fetchSessions(true)) {
        clearRows();
        setStatus(Failed);
    }
}

void RemoteSessionsModel::close()
{
    m_open = false;
    m_pollTimer.stop();
    clearRows();
    // A command already sent cannot be unsent. Keep it pending until its reply,
    // including across a quick close/reopen, so a duplicate callback cannot be
    // mistaken for the completion of a newly issued command.
    setStatus(Idle);
}

void RemoteSessionsModel::clear()
{
    close();
    if (commandPending() || m_commandFailed) {
        m_pendingSessionId.clear();
        m_pendingCommand.clear();
        m_commandFailed = false;
        Q_EMIT commandStateChanged();
    }
}

void RemoteSessionsModel::clearRows()
{
    const bool hadRows = !m_rows.empty();
    if (hadRows) {
        beginResetModel();
        m_rows.clear();
        endResetModel();
        Q_EMIT countChanged();
    }
    if (m_truncated) {
        m_truncated = false;
        Q_EMIT statusChanged();
    }
}

void RemoteSessionsModel::setStatus(Status status)
{
    if (m_status == status)
        return;
    m_status = status;
    Q_EMIT statusChanged();
}

void RemoteSessionsModel::onSessionsReady(const QJsonArray &sessions, int channel)
{
    // Channel 0 is this model's: the Cast dialog's Jellyfin apps ask on their own
    if (!m_open || m_status != Loading || channel != 0)
        return;
    std::vector<Session> rows;
    rows.reserve(std::min(int(sessions.size()), MaxSessions));
    QSet<QString> ids;
    bool truncated = false;
    for (const QJsonValue &value : sessions) {
        const QJsonObject item = value.toObject();
        const QString id = item.value(QStringLiteral("Id")).toString();
        if (!isValidJellyfinId(id) || ids.contains(id.toLower()))
            continue;
        // This very client is no remote session to control
        if (m_client
            && item.value(QStringLiteral("DeviceId"))
                       .toString()
                       .compare(m_client->deviceId(), Qt::CaseInsensitive)
                   == 0)
            continue;
        if (int(rows.size()) >= MaxSessions) {
            truncated = true;
            break;
        }
        ids.insert(id.toLower());
        const QJsonObject now = item.value(QStringLiteral("NowPlayingItem")).toObject();
        const QJsonObject playState = item.value(QStringLiteral("PlayState")).toObject();
        Session session;
        session.id = id;
        session.device = plainLine(item.value(QStringLiteral("DeviceName")));
        session.client = plainLine(item.value(QStringLiteral("Client")));
        session.user = plainLine(item.value(QStringLiteral("UserName")));
        session.kind = deviceKind(session.client, session.device);
        session.title = plainLine(now.value(QStringLiteral("Name")));
        session.playing =
            !now.isEmpty() && isValidJellyfinId(now.value(QStringLiteral("Id")).toString());
        session.paused = session.playing && playState.value(QStringLiteral("IsPaused")).toBool();
        session.controllable =
            session.playing && item.value(QStringLiteral("SupportsMediaControl")).toBool();
        rows.push_back(std::move(session));
    }
    applySessions(std::move(rows));
    m_truncated = truncated;
    setStatus(Ready);
}

// Diff by session id, never a reset: a view keeps its items (and the keyboard focus inside them) across a poll. Rows that stay keep their position even when the server reorders them, new sessions are appended in the order of the answer, gone ones are removed
void RemoteSessionsModel::applySessions(std::vector<Session> rows)
{
    const auto sameId = [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) == 0;
    };
    const auto isIn = [&sameId](const std::vector<Session> &list, const QString &id) {
        return std::any_of(list.cbegin(), list.cend(),
                           [&](const Session &row) { return sameId(row.id, id); });
    };
    const int before = int(m_rows.size());
    for (int i = int(m_rows.size()) - 1; i >= 0; --i) {
        if (isIn(rows, m_rows[size_t(i)].id))
            continue;
        beginRemoveRows({}, i, i);
        m_rows.erase(m_rows.begin() + i);
        endRemoveRows();
    }
    for (int i = 0; i < int(m_rows.size()); ++i) {
        Session &kept = m_rows[size_t(i)];
        const auto fresh = std::find_if(rows.cbegin(), rows.cend(), [&](const Session &row) {
            return sameId(row.id, kept.id);
        });
        QList<int> roles;
        if (kept.id != fresh->id)
            roles << SessionIdRole;
        if (kept.device != fresh->device)
            roles << DeviceNameRole;
        if (kept.client != fresh->client)
            roles << ClientNameRole;
        if (kept.user != fresh->user)
            roles << UserNameRole;
        if (kept.kind != fresh->kind)
            roles << DeviceKindRole;
        if (kept.title != fresh->title)
            roles << NowPlayingRole;
        if (kept.playing != fresh->playing)
            roles << PlayingRole;
        if (kept.paused != fresh->paused)
            roles << PausedRole;
        if (kept.controllable != fresh->controllable)
            roles << CanControlRole;
        if (roles.isEmpty())
            continue;
        kept = *fresh;
        Q_EMIT dataChanged(index(i), index(i), roles);
    }
    std::vector<Session> added;
    for (Session &row : rows) {
        if (!isIn(m_rows, row.id))
            added.push_back(std::move(row));
    }
    if (!added.empty()) {
        const int first = int(m_rows.size());
        beginInsertRows({}, first, first + int(added.size()) - 1);
        std::move(added.begin(), added.end(), std::back_inserter(m_rows));
        endInsertRows();
    }
    if (int(m_rows.size()) != before)
        Q_EMIT countChanged();
}

void RemoteSessionsModel::onListingFailed(const QString &family, int, const QString &, int channel)
{
    if (!m_open || m_status != Loading || channel != 0 || family != QLatin1String("Sessions"))
        return;
    clearRows();
    setStatus(Failed);
}

bool RemoteSessionsModel::control(const QString &sessionId, const QString &command)
{
    if (!m_open || m_status != Ready || commandPending()
        || (command != QLatin1String("Pause") && command != QLatin1String("Unpause")
            && command != QLatin1String("Stop")))
        return false;
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(), [&sessionId](const Session &row) {
        return row.id == sessionId && row.controllable;
    });
    if (it == m_rows.cend() || (command == QLatin1String("Pause") && it->paused)
        || (command == QLatin1String("Unpause") && !it->paused))
        return false;
    if (!m_client || !m_client->sendSessionPlaystate(sessionId, command))
        return false;
    m_pendingSessionId = sessionId;
    m_pendingCommand = command;
    m_commandFailed = false;
    Q_EMIT commandStateChanged();
    return true;
}

void RemoteSessionsModel::onCommandFinished(const QString &id, const QString &command, bool success)
{
    if (m_pendingSessionId != id || m_pendingCommand != command)
        return;
    m_pendingSessionId.clear();
    m_pendingCommand.clear();
    m_commandFailed = !success;
    Q_EMIT commandStateChanged();
    if (success && m_open && m_status != Loading)
        reload();
}

int RemoteSessionsModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant RemoteSessionsModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= int(m_rows.size()))
        return {};
    const Session &row = m_rows[size_t(index.row())];
    switch (role) {
    case SessionIdRole:
        return row.id;
    case DeviceNameRole:
        return row.device;
    case ClientNameRole:
        return row.client;
    case UserNameRole:
        return row.user;
    case NowPlayingRole:
        return row.title;
    case PlayingRole:
        return row.playing;
    case PausedRole:
        return row.paused;
    case CanControlRole:
        return row.controllable;
    case DeviceKindRole:
        return row.kind;
    }
    return {};
}

QHash<int, QByteArray> RemoteSessionsModel::roleNames() const
{
    return {{SessionIdRole, "sessionId"},   {DeviceNameRole, "deviceName"},
            {ClientNameRole, "clientName"}, {UserNameRole, "userName"},
            {NowPlayingRole, "nowPlaying"}, {PlayingRole, "playing"},
            {PausedRole, "paused"},         {CanControlRole, "canControl"},
            {DeviceKindRole, "deviceKind"}};
}
} // namespace Kinefin
