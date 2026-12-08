// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "api/JellyfinClient.h"

#include <QAbstractListModel>
#include <QTimer>

#include <vector>

namespace Kinefin {
// The sessions the signed-in user may control. Polls only between open() and close() (the Remote Sessions dialog), never while a reload or a command is under way; never exposes raw JSON or accepts a session id supplied outside its snapshot. A failed refresh discards stale controls rather than letting them target a device whose permissions or playing state may have changed. A reload keeps the rows of the sessions that stay (updated in place, new ones appended, gone ones removed) so a view keeps its items and focus
class RemoteSessionsModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(bool truncated READ truncated NOTIFY statusChanged)
    Q_PROPERTY(bool commandPending READ commandPending NOTIFY commandStateChanged)
    Q_PROPERTY(bool commandFailed READ commandFailed NOTIFY commandStateChanged)
    // The device name of the session prepareMessage() chose (empty when it sent none, or when none is chosen)
    Q_PROPERTY(QString messageTargetName READ messageTargetName NOTIFY messageTargetChanged)
    // -1 unless the last command that failed was an Also Watching change: then its status (0 for a transport error)
    Q_PROPERTY(int failedUserChangeStatus READ failedUserChangeStatus NOTIFY commandStateChanged)
    // This device's own session in the last answer, which the rows leave out (empty when it was not listed), and who watches along on it, as {id, name}
    Q_PROPERTY(QString ownSessionId READ ownSessionId NOTIFY ownSessionChanged)
    Q_PROPERTY(QVariantList ownAdditionalUsers READ ownAdditionalUsers NOTIFY ownSessionChanged)
    // The users of the server as {id, name}, read at open() for an administrator only (UsersChannel), and whether that failed
    Q_PROPERTY(QVariantList serverUsers READ serverUsers NOTIFY usersChanged)
    Q_PROPERTY(bool usersFailed READ usersFailed NOTIFY usersChanged)

  public:
    enum Status { Idle, Loading, Ready, Failed };
    Q_ENUM(Status)
    enum Role {
        SessionIdRole = Qt::UserRole + 1,
        DeviceNameRole,
        ClientNameRole,
        UserNameRole,
        NowPlayingRole,
        PlayingRole,
        PausedRole,
        CanControlRole,
        DeviceKindRole,
        CommandsRole,
        PositionTicksRole,
        RuntimeTicksRole,
        CanSeekRole,
        MutedRole,
        AudioIndexRole,
        SubtitleIndexRole,
        AudioTracksRole,
        SubtitleTracksRole,
        AdditionalUsersRole,
        WatchableRole,
        ItemIdRole,
        ItemTypeRole,
        SeriesNameRole,
        SeasonNumberRole,
        EpisodeNumberRole,
        YearRole,
        ImageUrlRole,
        OpenableRole,
        PlaybackInfoRole
    };
    static constexpr int MaxSessions = 100;
    static constexpr int MaxTextChars = 128;
    static constexpr int PollIntervalMs = 5000;
    static constexpr int MaxTracks = 64;
    static constexpr int MaxTrackIndex = 1024;
    static constexpr int MaxTrackLabelChars = 64;
    static constexpr int MaxAdditionalUsers = 16;
    // The transcode bitrates kept, the range the player's own panel keeps (1 kbit/s to 1 Gbit/s)
    static constexpr qint64 MinBitrate = 1'000;
    static constexpr qint64 MaxBitrate = 1'000'000'000;
    // The width asked of the cover, the queue thumbnails' width
    static constexpr int ImageWidth = 240;
    // The listing channel of serverUsers (docs/architecture.md, Listing channels)
    static constexpr int UsersChannel = 6150;

    explicit RemoteSessionsModel(JellyfinClient *client, QObject *parent = nullptr);

    // What kind of device a session runs on, guessed from its client and device names (the server says no more): "tv", "tablet", "phone", "browser", "computer", or "other"
    static QString deviceKind(const QString &client, const QString &device);
    // A session's text as a row shows it: one line of at most MaxTextChars, control, format and line-separator characters as spaces
    static QString plainLine(const QJsonValue &value);
    // A user's name as a row shows it: cut to MaxTextChars and shown by displayName(), the one rule of every user name (device, client and title text keep plainLine)
    static QString userLine(const QJsonValue &value);

    Q_INVOKABLE bool open();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void close();
    // Pause, Unpause, Stop, PreviousTrack, NextTrack, Rewind and FastForward, only for a currently playing, controllable session returned by the last successful GET /Sessions
    Q_INVOKABLE bool control(const QString &sessionId, const QString &command);
    // A Seek of such a session that says it can seek, to 0 up to its runtime
    Q_INVOKABLE bool seek(const QString &sessionId, qint64 ticks);
    // A general command the session lists in its `commands`: SetAudioStreamIndex and SetSubtitleStreamIndex take `value`, a track of the row (-1 turns subtitles off) while it plays, the others ignore it
    Q_INVOKABLE bool command(const QString &sessionId, const QString &name, int value = 0);
    // Send Message…: a row of the last answer that lists DisplayMessage becomes the target, which outlives close() (the dialog gives way to the message dialog) until the answer to sendMessage() or the end of the session; refused while a message is on its way
    Q_INVOKABLE bool prepareMessage(const QString &sessionId);
    // The text for the prepared target only (JellyfinClient::sendSessionMessage's limits); the outcome is messageSent or messageFailed with the target's device name, and the target is gone after either
    Q_INVOKABLE bool sendMessage(const QString &text);
    // Who the Also Watching menu of a session (a row or ownSessionId) offers, as {id, name, checked}: for an administrator every user of serverUsers but the session's own user, for anyone else themselves on another user's session; empty for a session without a user
    Q_INVOKABLE QVariantList watchChoices(const QString &sessionId) const;
    // Adds a user watchChoices() offers unchecked, or takes off one it offers checked; one command at a time, like the others
    Q_INVOKABLE bool setSessionUser(const QString &sessionId, const QString &userId, bool add);

    Status status() const { return m_status; }
    int count() const { return int(m_rows.size()); }
    bool truncated() const { return m_truncated; }
    bool commandPending() const { return !m_pendingSessionId.isEmpty(); }
    bool commandFailed() const { return m_commandFailed; }
    QString messageTargetName() const { return m_messageTargetName; }
    int failedUserChangeStatus() const { return m_failedUserChangeStatus; }
    QString ownSessionId() const { return m_ownSessionId; }
    QVariantList ownAdditionalUsers() const { return m_ownAdditionalUsers; }
    QVariantList serverUsers() const { return m_serverUsers; }
    bool usersFailed() const { return m_usersFailed; }
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  Q_SIGNALS:
    void statusChanged();
    void countChanged();
    void commandStateChanged();
    void messageTargetChanged();
    void messageSent(const QString &deviceName);
    void messageFailed(const QString &deviceName);
    void ownSessionChanged();
    void usersChanged();

  private:
    struct Session {
        QString id;
        QString device;
        QString client;
        QString user;
        QString title;
        QString kind;
        bool playing = false;
        bool paused = false;
        bool controllable = false;
        // SupportedCommands that sessionCommandNames() has, and DisplayMessage
        QStringList commands;
        qint64 positionTicks = 0;
        qint64 runtimeTicks = 0;
        bool canSeek = false;
        bool muted = false;
        int audioIndex = -1;
        int subtitleIndex = -1;
        // {index, label}: the label is the stream's DisplayTitle as plainLine gives it, cut to MaxTrackLabelChars, and may be empty
        QVariantList audioTracks;
        QVariantList subtitleTracks;
        // The session's own user, empty without one, and who watches along, as {id, name}
        QString userId;
        QVariantList additionalUsers;
        // Whether its Also Watching menu has an entry: it has a user, and the signed-in user is an administrator or not that user
        bool watchable = false;
        // What it plays, as ItemSummary reads it: the item id and type (empty while nothing plays), the series name of an episode as plainLine gives it, season and episode numbers (-1 when unknown) and the production year (0 when unknown)
        QString itemId;
        QString itemType;
        QString seriesName;
        int seasonNumber = -1;
        int episodeNumber = -1;
        int year = 0;
        // The cover: an episode's series poster, else the item's own Primary image; empty without one
        QUrl imageUrl;
        // Whether it has a details page to go to: a video, as isPlayableVideo tells
        bool openable = false;
        // How it plays, for its information: `method` (DirectPlay, DirectStream or Transcode), the titles of the `video` stream and of the `audio` track, and for a transcode the target `videoCodec` and `audioCodec`, the `bitrate` and the `reasons` (the server's names)
        QVariantMap playbackInfo;
    };

    // The position, the runtime and the tracks of what a session plays
    static void readPlayback(const QJsonObject &now, const QJsonObject &playState,
                             Session *session);
    // How a session plays, from its PlayState and TranscodingInfo and the item's streams; text through plainLine, codecs and reasons as checked tokens
    static void readPlaybackInfo(const QJsonObject &item, const QJsonObject &now,
                                 const QJsonObject &playState, Session *session);
    // What a session plays: the identity, the numbers and the cover URL, which only JellyfinClient::imageUrl builds
    void readNowPlaying(const QJsonObject &now, Session *session) const;
    // The users of a session's AdditionalUsers with a valid id and a name, at most MaxAdditionalUsers
    static QVariantList readAdditionalUsers(const QJsonValue &value);
    const Session *sessionFor(const QString &sessionId) const;
    // The own user and the extra users of a row or of the own session, by its exact id; false when it is neither
    bool watchTarget(const QString &sessionId, QString *userId, QVariantList *users) const;
    void setOwnSession(const QString &id, const QString &userId, const QVariantList &users);
    void onUsersReady(const QVariantList &users, int channel);
    bool startCommand(const QString &sessionId, const QString &command, bool sent);
    void setStatus(Status status);
    void clearRows();
    void applySessions(std::vector<Session> rows);
    void clear();
    void onSessionsReady(const QJsonArray &sessions, int channel);
    void onListingFailed(const QString &family, int status, const QString &reason, int channel);
    void onCommandFinished(const QString &sessionId, const QString &command, bool success);
    void onMessageFinished(const QString &sessionId, bool success);
    void clearMessageTarget();

    JellyfinClient *m_client = nullptr;
    std::vector<Session> m_rows;
    QTimer m_pollTimer;
    QString m_pendingSessionId;
    QString m_pendingCommand;
    Status m_status = Idle;
    bool m_open = false;
    bool m_truncated = false;
    bool m_commandFailed = false;
    QString m_messageTargetId;
    QString m_messageTargetName;
    bool m_messageSending = false;
    int m_failedUserChangeStatus = -1;
    QString m_ownSessionId;
    QString m_ownUserId;
    QVariantList m_ownAdditionalUsers;
    QVariantList m_serverUsers;
    bool m_usersFailed = false;
};
} // namespace Kinefin
