// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "RemoteSessionsModel.h"

#include "ItemSummary.h"
#include "api/DisplayName.h"
#include "api/MediaSourceSelection.h"

#include <QJsonArray>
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

QString RemoteSessionsModel::userLine(const QJsonValue &value)
{
    return displayName(value.toString().left(MaxTextChars));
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

void RemoteSessionsModel::readPlayback(const QJsonObject &now, const QJsonObject &playState,
                                       Session *session)
{
    const qint64 runtime = now.value(QStringLiteral("RunTimeTicks")).toInteger(0);
    session->runtimeTicks =
        runtime > 0 && runtime <= JellyfinClient::MaxSessionSeekTicks ? runtime : 0;
    session->positionTicks = std::clamp<qint64>(
        playState.value(QStringLiteral("PositionTicks")).toInteger(0), 0, session->runtimeTicks);
    session->canSeek =
        session->runtimeTicks > 0 && playState.value(QStringLiteral("CanSeek")).toBool();
    for (const QJsonValue &value : now.value(QStringLiteral("MediaStreams")).toArray()) {
        const QJsonObject stream = value.toObject();
        const QString type = stream.value(QStringLiteral("Type")).toString();
        const qint64 index = stream.value(QStringLiteral("Index")).toInteger(-1);
        QVariantList *tracks = type == QLatin1String("Audio")      ? &session->audioTracks
                               : type == QLatin1String("Subtitle") ? &session->subtitleTracks
                                                                   : nullptr;
        if (!tracks || index < 0 || index > MaxTrackIndex || tracks->size() >= MaxTracks)
            continue;
        tracks->append(QVariantMap{
            {QStringLiteral("index"), int(index)},
            {QStringLiteral("label"),
             plainLine(stream.value(QStringLiteral("DisplayTitle"))).left(MaxTrackLabelChars)}});
    }
    const auto listed = [](const QVariantList &tracks, qint64 index) {
        return std::any_of(tracks.cbegin(), tracks.cend(), [index](const QVariant &track) {
            return track.toMap().value(QStringLiteral("index")).toInt() == index;
        });
    };
    const qint64 audio = playState.value(QStringLiteral("AudioStreamIndex")).toInteger(-1);
    session->audioIndex = listed(session->audioTracks, audio) ? int(audio) : -1;
    const qint64 subtitle = playState.value(QStringLiteral("SubtitleStreamIndex")).toInteger(-1);
    session->subtitleIndex = listed(session->subtitleTracks, subtitle) ? int(subtitle) : -1;
}

void RemoteSessionsModel::readPlaybackInfo(const QJsonObject &item, const QJsonObject &now,
                                           const QJsonObject &playState, Session *session)
{
    QVariantMap info;
    const QString method = playState.value(QStringLiteral("PlayMethod")).toString();
    if (method == QLatin1String("DirectPlay") || method == QLatin1String("DirectStream")
        || method == QLatin1String("Transcode"))
        info.insert(QStringLiteral("method"), method);
    for (const QJsonValue &value : now.value(QStringLiteral("MediaStreams")).toArray()) {
        const QJsonObject stream = value.toObject();
        if (stream.value(QStringLiteral("Type")).toString() == QLatin1String("Video")) {
            info.insert(
                QStringLiteral("video"),
                plainLine(stream.value(QStringLiteral("DisplayTitle"))).left(MaxTrackLabelChars));
            break;
        }
    }
    for (const QVariant &track : std::as_const(session->audioTracks)) {
        const QVariantMap map = track.toMap();
        if (map.value(QStringLiteral("index")).toInt() == session->audioIndex)
            info.insert(QStringLiteral("audio"), map.value(QStringLiteral("label")));
    }
    // What a transcode turns the item into, and why; the server sends TranscodingInfo for a transcode only
    const QJsonObject transcoding = item.value(QStringLiteral("TranscodingInfo")).toObject();
    if (method == QLatin1String("Transcode") && !transcoding.isEmpty()) {
        for (const auto &[key, field] :
             {std::pair{"videoCodec", "VideoCodec"}, std::pair{"audioCodec", "AudioCodec"}}) {
            const QString value = firstCodec(transcoding.value(QLatin1String(field)).toString());
            if (!value.isEmpty())
                info.insert(QLatin1String(key), value);
        }
        const qint64 bitrate = transcoding.value(QStringLiteral("Bitrate")).toInteger(0);
        if (bitrate >= MinBitrate && bitrate <= MaxBitrate)
            info.insert(QStringLiteral("bitrate"), bitrate);
        // Read as the player's own panel reads a media source's
        const QStringList reasons = transcodeReasons(transcoding);
        if (!reasons.isEmpty())
            info.insert(QStringLiteral("reasons"), reasons);
    }
    session->playbackInfo = info;
}

void RemoteSessionsModel::readNowPlaying(const QJsonObject &now, Session *session) const
{
    const ItemSummary item = parseItemSummary(now);
    session->itemId = item.id;
    session->itemType = item.type;
    session->seriesName = plainLine(now.value(QStringLiteral("SeriesName")));
    session->seasonNumber = item.seasonNumber;
    session->episodeNumber = item.episodeNumber;
    session->year = item.year;
    session->openable = isPlayableVideo(item.type);
    if (item.type == QLatin1String("Episode") && !item.seriesId.isEmpty()
        && !item.seriesPrimaryTag.isEmpty())
        session->imageUrl = m_client->imageUrl(item.seriesId, QStringLiteral("Primary"), ImageWidth,
                                               item.seriesPrimaryTag);
    if (session->imageUrl.isEmpty() && !item.primaryTag.isEmpty())
        session->imageUrl =
            m_client->imageUrl(item.id, QStringLiteral("Primary"), ImageWidth, item.primaryTag);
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
    connect(m_client, &JellyfinClient::sessionCommandSucceeded, this,
            [this](const QString &id, const QString &name) { onCommandFinished(id, name, true); });
    connect(m_client, &JellyfinClient::sessionCommandFailed, this,
            [this](const QString &id, const QString &name, int) {
                onCommandFinished(id, name, false);
            });
    connect(m_client, &JellyfinClient::usersReady, this, &RemoteSessionsModel::onUsersReady);
    connect(m_client, &JellyfinClient::sessionUserChanged, this,
            [this](const QString &id) { onCommandFinished(id, QStringLiteral("User"), true); });
    connect(m_client, &JellyfinClient::sessionUserChangeFailed, this,
            [this](const QString &id, const QString &, bool, int status) {
                if (m_pendingSessionId == id && m_pendingCommand == QLatin1String("User"))
                    m_failedUserChangeStatus = status;
                onCommandFinished(id, QStringLiteral("User"), false);
            });
    connect(m_client, &JellyfinClient::sessionMessageSent, this,
            [this](const QString &id) { onMessageFinished(id, true); });
    connect(m_client, &JellyfinClient::sessionMessageFailed, this,
            [this](const QString &id, int) { onMessageFinished(id, false); });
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
        m_failedUserChangeStatus = -1;
        Q_EMIT commandStateChanged();
    }
    // Only an administrator may add anyone but themselves, so only an administrator needs the users
    if (m_client->isAdministrator() && !m_client->fetchUsers(UsersChannel)) {
        m_usersFailed = true;
        Q_EMIT usersChanged();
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
    if (m_client)
        m_client->releaseListingChannel(UsersChannel);
    if (!m_serverUsers.isEmpty() || m_usersFailed) {
        m_serverUsers.clear();
        m_usersFailed = false;
        Q_EMIT usersChanged();
    }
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
        m_failedUserChangeStatus = -1;
        Q_EMIT commandStateChanged();
    }
    m_messageSending = false;
    clearMessageTarget();
}

void RemoteSessionsModel::clearMessageTarget()
{
    if (m_messageTargetId.isEmpty())
        return;
    m_messageTargetId.clear();
    m_messageTargetName.clear();
    Q_EMIT messageTargetChanged();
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
    setOwnSession({}, {}, {});
}

void RemoteSessionsModel::setOwnSession(const QString &id, const QString &userId,
                                        const QVariantList &users)
{
    if (m_ownSessionId == id && m_ownUserId == userId && m_ownAdditionalUsers == users)
        return;
    m_ownSessionId = id;
    m_ownUserId = userId;
    m_ownAdditionalUsers = users;
    Q_EMIT ownSessionChanged();
}

QVariantList RemoteSessionsModel::readAdditionalUsers(const QJsonValue &value)
{
    QStringList ids;
    QStringList names;
    for (const QJsonValue &entry : value.toArray()) {
        if (ids.size() >= MaxAdditionalUsers)
            break;
        const QJsonObject user = entry.toObject();
        const QString id = user.value(QStringLiteral("UserId")).toString();
        const QString name = userLine(user.value(QStringLiteral("UserName")));
        if (isValidJellyfinId(id) && !name.isEmpty()) {
            ids.append(id);
            names.append(name);
        }
    }
    const QStringList labels = distinctDisplayNames(names, ids);
    QVariantList users;
    for (qsizetype i = 0; i < ids.size(); ++i)
        users.append(
            QVariantMap{{QStringLiteral("id"), ids.at(i)}, {QStringLiteral("name"), labels.at(i)}});
    return users;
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
    QString ownId;
    QString ownUserId;
    QVariantList ownUsers;
    const auto validUser = [](const QJsonValue &value) {
        const QString id = value.toString();
        return isValidJellyfinId(id) ? id : QString();
    };
    for (const QJsonValue &value : sessions) {
        const QJsonObject item = value.toObject();
        const QString id = item.value(QStringLiteral("Id")).toString();
        if (!isValidJellyfinId(id) || ids.contains(id.toLower()))
            continue;
        // This very client is no remote session to control: only who watches along on it is kept
        if (m_client
            && item.value(QStringLiteral("DeviceId"))
                       .toString()
                       .compare(m_client->deviceId(), Qt::CaseInsensitive)
                   == 0) {
            if (ownId.isEmpty()) {
                ownId = id;
                ownUserId = validUser(item.value(QStringLiteral("UserId")));
                ownUsers = readAdditionalUsers(item.value(QStringLiteral("AdditionalUsers")));
            }
            continue;
        }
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
        session.user = userLine(item.value(QStringLiteral("UserName")));
        session.kind = deviceKind(session.client, session.device);
        session.title = plainLine(now.value(QStringLiteral("Name")));
        session.playing =
            !now.isEmpty() && isValidJellyfinId(now.value(QStringLiteral("Id")).toString());
        session.paused = session.playing && playState.value(QStringLiteral("IsPaused")).toBool();
        session.controllable =
            session.playing && item.value(QStringLiteral("SupportsMediaControl")).toBool();
        for (const QJsonValue &name : item.value(QStringLiteral("SupportedCommands")).toArray()) {
            const QString command = name.toString();
            if ((JellyfinClient::sessionCommandNames().contains(command)
                 || command == QLatin1String("DisplayMessage"))
                && !session.commands.contains(command))
                session.commands.append(command);
        }
        session.muted = playState.value(QStringLiteral("IsMuted")).toBool();
        if (session.playing) {
            readPlayback(now, playState, &session);
            readNowPlaying(now, &session);
            readPlaybackInfo(item, now, playState, &session);
        }
        session.userId = validUser(item.value(QStringLiteral("UserId")));
        session.additionalUsers =
            readAdditionalUsers(item.value(QStringLiteral("AdditionalUsers")));
        session.watchable =
            !session.userId.isEmpty()
            && (m_client->isAdministrator()
                || session.userId.compare(m_client->userId(), Qt::CaseInsensitive) != 0);
        rows.push_back(std::move(session));
    }
    // Users that show the same name each get the end of their id
    QStringList userNames;
    QStringList userIds;
    for (const Session &row : rows) {
        userNames.append(row.user);
        userIds.append(row.userId);
    }
    const QStringList labels = distinctDisplayNames(userNames, userIds);
    for (size_t i = 0; i < rows.size(); ++i)
        rows[i].user = labels.at(qsizetype(i));
    applySessions(std::move(rows));
    m_truncated = truncated;
    setOwnSession(ownId, ownUserId, ownUsers);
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
        if (kept.commands != fresh->commands)
            roles << CommandsRole;
        if (kept.positionTicks != fresh->positionTicks)
            roles << PositionTicksRole;
        if (kept.runtimeTicks != fresh->runtimeTicks)
            roles << RuntimeTicksRole;
        if (kept.canSeek != fresh->canSeek)
            roles << CanSeekRole;
        if (kept.muted != fresh->muted)
            roles << MutedRole;
        if (kept.audioIndex != fresh->audioIndex)
            roles << AudioIndexRole;
        if (kept.subtitleIndex != fresh->subtitleIndex)
            roles << SubtitleIndexRole;
        if (kept.audioTracks != fresh->audioTracks)
            roles << AudioTracksRole;
        if (kept.subtitleTracks != fresh->subtitleTracks)
            roles << SubtitleTracksRole;
        if (kept.additionalUsers != fresh->additionalUsers)
            roles << AdditionalUsersRole;
        if (kept.watchable != fresh->watchable)
            roles << WatchableRole;
        if (kept.itemId != fresh->itemId)
            roles << ItemIdRole;
        if (kept.itemType != fresh->itemType)
            roles << ItemTypeRole;
        if (kept.seriesName != fresh->seriesName)
            roles << SeriesNameRole;
        if (kept.seasonNumber != fresh->seasonNumber)
            roles << SeasonNumberRole;
        if (kept.episodeNumber != fresh->episodeNumber)
            roles << EpisodeNumberRole;
        if (kept.year != fresh->year)
            roles << YearRole;
        if (kept.imageUrl != fresh->imageUrl)
            roles << ImageUrlRole;
        if (kept.openable != fresh->openable)
            roles << OpenableRole;
        if (kept.playbackInfo != fresh->playbackInfo)
            roles << PlaybackInfoRole;
        // The session's user has no role of its own: Also Watching reads it from the row
        if (roles.isEmpty() && kept.userId == fresh->userId)
            continue;
        kept = *fresh;
        if (!roles.isEmpty())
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

void RemoteSessionsModel::onUsersReady(const QVariantList &users, int channel)
{
    if (!m_open || channel != UsersChannel)
        return;
    m_serverUsers = users;
    m_usersFailed = false;
    Q_EMIT usersChanged();
}

void RemoteSessionsModel::onListingFailed(const QString &family, int, const QString &, int channel)
{
    if (m_open && channel == UsersChannel && family == QLatin1String("Users")) {
        m_usersFailed = true;
        Q_EMIT usersChanged();
        return;
    }
    if (!m_open || m_status != Loading || channel != 0 || family != QLatin1String("Sessions"))
        return;
    clearRows();
    setStatus(Failed);
}

// A row of the last answer that may take a command now, by its exact id; null while the dialog is closed, loading for the first time or waiting for another command
const RemoteSessionsModel::Session *RemoteSessionsModel::sessionFor(const QString &sessionId) const
{
    if (!m_open || m_status != Ready || commandPending() || !m_client)
        return nullptr;
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&sessionId](const Session &row) { return row.id == sessionId; });
    return it == m_rows.cend() ? nullptr : &*it;
}

bool RemoteSessionsModel::startCommand(const QString &sessionId, const QString &command, bool sent)
{
    if (!sent)
        return false;
    m_pendingSessionId = sessionId;
    m_pendingCommand = command;
    m_commandFailed = false;
    m_failedUserChangeStatus = -1;
    Q_EMIT commandStateChanged();
    return true;
}

bool RemoteSessionsModel::control(const QString &sessionId, const QString &command)
{
    static const QStringList commands{QStringLiteral("Pause"),      QStringLiteral("Unpause"),
                                      QStringLiteral("Stop"),       QStringLiteral("PreviousTrack"),
                                      QStringLiteral("NextTrack"),  QStringLiteral("Rewind"),
                                      QStringLiteral("FastForward")};
    const Session *session = sessionFor(sessionId);
    if (!session || !session->controllable || !commands.contains(command)
        || (command == QLatin1String("Pause") && session->paused)
        || (command == QLatin1String("Unpause") && !session->paused))
        return false;
    return startCommand(sessionId, command, m_client->sendSessionPlaystate(sessionId, command));
}

bool RemoteSessionsModel::seek(const QString &sessionId, qint64 ticks)
{
    const Session *session = sessionFor(sessionId);
    if (!session || !session->controllable || !session->canSeek || ticks < 0
        || ticks > session->runtimeTicks)
        return false;
    return startCommand(sessionId, QStringLiteral("Seek"),
                        m_client->sendSessionPlaystate(sessionId, QStringLiteral("Seek"), ticks));
}

bool RemoteSessionsModel::command(const QString &sessionId, const QString &name, int value)
{
    const Session *session = sessionFor(sessionId);
    if (!session || !session->commands.contains(name))
        return false;
    const bool audio = name == QLatin1String("SetAudioStreamIndex");
    const bool subtitles = name == QLatin1String("SetSubtitleStreamIndex");
    QVariantMap arguments;
    if (audio || subtitles) {
        const QVariantList &tracks = audio ? session->audioTracks : session->subtitleTracks;
        const bool listed = std::any_of(tracks.cbegin(), tracks.cend(), [value](const QVariant &t) {
            return t.toMap().value(QStringLiteral("index")).toInt() == value;
        });
        if (!session->playing || (!listed && !(subtitles && value == -1)))
            return false;
        arguments.insert(QStringLiteral("Index"), QString::number(value));
    }
    return startCommand(sessionId, name, m_client->sendSessionCommand(sessionId, name, arguments));
}

bool RemoteSessionsModel::watchTarget(const QString &sessionId, QString *userId,
                                      QVariantList *users) const
{
    if (!m_ownSessionId.isEmpty() && sessionId == m_ownSessionId) {
        *userId = m_ownUserId;
        *users = m_ownAdditionalUsers;
        return true;
    }
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&sessionId](const Session &row) { return row.id == sessionId; });
    if (it == m_rows.cend())
        return false;
    *userId = it->userId;
    *users = it->additionalUsers;
    return true;
}

QVariantList RemoteSessionsModel::watchChoices(const QString &sessionId) const
{
    QString owner;
    QVariantList watching;
    if (!m_client || !watchTarget(sessionId, &owner, &watching) || owner.isEmpty())
        return {};
    const auto sameId = [](const QString &a, const QString &b) {
        return a.compare(b, Qt::CaseInsensitive) == 0;
    };
    QVariantList choices;
    const auto offer = [&](const QString &id, const QString &name) {
        const bool checked =
            std::any_of(watching.cbegin(), watching.cend(), [&](const QVariant &user) {
                return sameId(user.toMap().value(QStringLiteral("id")).toString(), id);
            });
        choices.append(QVariantMap{{QStringLiteral("id"), id},
                                   {QStringLiteral("name"), name},
                                   {QStringLiteral("checked"), checked}});
    };
    if (m_client->isAdministrator()) {
        for (const QVariant &user : m_serverUsers) {
            const QVariantMap entry = user.toMap();
            const QString id = entry.value(QStringLiteral("id")).toString();
            if (!sameId(id, owner))
                offer(id, entry.value(QStringLiteral("name")).toString());
        }
    } else if (!sameId(owner, m_client->userId()) && !m_client->userDisplayName().isEmpty()) {
        offer(m_client->userId(), m_client->userDisplayName());
    }
    // Users that show the same name each get the end of their id
    QStringList ids;
    QStringList names;
    for (const QVariant &choice : std::as_const(choices)) {
        ids.append(choice.toMap().value(QStringLiteral("id")).toString());
        names.append(choice.toMap().value(QStringLiteral("name")).toString());
    }
    const QStringList labels = distinctDisplayNames(names, ids);
    for (qsizetype i = 0; i < choices.size(); ++i) {
        QVariantMap choice = choices.at(i).toMap();
        choice.insert(QStringLiteral("name"), labels.at(i));
        choices[i] = choice;
    }
    return choices;
}

bool RemoteSessionsModel::setSessionUser(const QString &sessionId, const QString &userId, bool add)
{
    if (!m_open || m_status != Ready || commandPending() || !m_client)
        return false;
    const QVariantList choices = watchChoices(sessionId);
    const bool offered = std::any_of(choices.cbegin(), choices.cend(), [&](const QVariant &choice) {
        const QVariantMap entry = choice.toMap();
        return entry.value(QStringLiteral("id")).toString() == userId
               && entry.value(QStringLiteral("checked")).toBool() != add;
    });
    if (!offered)
        return false;
    return startCommand(sessionId, QStringLiteral("User"),
                        m_client->setSessionUser(sessionId, userId, add));
}

bool RemoteSessionsModel::prepareMessage(const QString &sessionId)
{
    // The rows of a poll still on its way are those of the last answer: choosing among them sends nothing
    if (m_messageSending || !m_open)
        return false;
    const auto it = std::find_if(m_rows.cbegin(), m_rows.cend(),
                                 [&sessionId](const Session &row) { return row.id == sessionId; });
    if (it == m_rows.cend() || !it->commands.contains(QLatin1String("DisplayMessage")))
        return false;
    m_messageTargetId = it->id;
    m_messageTargetName = it->device;
    Q_EMIT messageTargetChanged();
    return true;
}

bool RemoteSessionsModel::sendMessage(const QString &text)
{
    if (m_messageSending || m_messageTargetId.isEmpty() || !m_client)
        return false;
    if (!m_client->sendSessionMessage(m_messageTargetId, text)) {
        clearMessageTarget();
        return false;
    }
    m_messageSending = true;
    return true;
}

void RemoteSessionsModel::onMessageFinished(const QString &sessionId, bool success)
{
    if (!m_messageSending || sessionId != m_messageTargetId)
        return;
    m_messageSending = false;
    const QString name = m_messageTargetName;
    clearMessageTarget();
    if (success)
        Q_EMIT messageSent(name);
    else
        Q_EMIT messageFailed(name);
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
    case CommandsRole:
        return row.commands;
    case PositionTicksRole:
        return row.positionTicks;
    case RuntimeTicksRole:
        return row.runtimeTicks;
    case CanSeekRole:
        return row.canSeek;
    case MutedRole:
        return row.muted;
    case AudioIndexRole:
        return row.audioIndex;
    case SubtitleIndexRole:
        return row.subtitleIndex;
    case AudioTracksRole:
        return row.audioTracks;
    case SubtitleTracksRole:
        return row.subtitleTracks;
    case AdditionalUsersRole:
        return row.additionalUsers;
    case WatchableRole:
        return row.watchable;
    case ItemIdRole:
        return row.itemId;
    case ItemTypeRole:
        return row.itemType;
    case SeriesNameRole:
        return row.seriesName;
    case SeasonNumberRole:
        return row.seasonNumber;
    case EpisodeNumberRole:
        return row.episodeNumber;
    case YearRole:
        return row.year;
    case ImageUrlRole:
        return row.imageUrl;
    case OpenableRole:
        return row.openable;
    case PlaybackInfoRole:
        return row.playbackInfo;
    }
    return {};
}

QHash<int, QByteArray> RemoteSessionsModel::roleNames() const
{
    return {{SessionIdRole, "sessionId"},
            {DeviceNameRole, "deviceName"},
            {ClientNameRole, "clientName"},
            {UserNameRole, "userName"},
            {NowPlayingRole, "nowPlaying"},
            {PlayingRole, "playing"},
            {PausedRole, "paused"},
            {CanControlRole, "canControl"},
            {DeviceKindRole, "deviceKind"},
            {CommandsRole, "commands"},
            {PositionTicksRole, "positionTicks"},
            {RuntimeTicksRole, "runtimeTicks"},
            {CanSeekRole, "canSeek"},
            {MutedRole, "muted"},
            {AudioIndexRole, "audioIndex"},
            {SubtitleIndexRole, "subtitleIndex"},
            {AudioTracksRole, "audioTracks"},
            {SubtitleTracksRole, "subtitleTracks"},
            {AdditionalUsersRole, "additionalUsers"},
            {WatchableRole, "watchable"},
            {ItemIdRole, "itemId"},
            {ItemTypeRole, "itemType"},
            {SeriesNameRole, "seriesName"},
            {SeasonNumberRole, "seasonNumber"},
            {EpisodeNumberRole, "episodeNumber"},
            {YearRole, "year"},
            {ImageUrlRole, "imageUrl"},
            {OpenableRole, "openable"},
            {PlaybackInfoRole, "playbackInfo"}};
}
} // namespace Kinefin
