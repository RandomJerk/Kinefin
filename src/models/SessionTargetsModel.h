// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "api/JellyfinClient.h"

#include <QAbstractListModel>
#include <QHash>
#include <QPointer>

#include <vector>

namespace Kinefin {
// The user's other Jellyfin sessions an item can start on, the Jellyfin apps of the Cast dialog: one `GET /Sessions?controllableByUserId=` per reload() on its own listing channel, keeping the sessions that support remote control and play video, this client's own device left out. Never polled; the text is plain and capped, and play() takes only a session of the last answer. A session that got an item shows in the Remote Sessions dialog, which controls it from there
class SessionTargetsModel final : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)

  public:
    enum Status { Idle, Loading, Ready, Failed };
    Q_ENUM(Status)
    enum Role {
        SessionIdRole = Qt::UserRole + 1,
        DeviceNameRole,
        ClientNameRole,
        UserNameRole,
        // The session is another user's: the server may let this user control other users' sessions
        OtherUserRole,
        DeviceKindRole
    };
    static constexpr int Channel = 6656;
    static constexpr int MaxTargets = 50;

    explicit SessionTargetsModel(JellyfinClient *client, QObject *parent = nullptr);
    ~SessionTargetsModel() override;

    // Asks the server again; the rows stay until the answer replaces them
    Q_INVOKABLE void reload();
    // Empties the list and ignores the answer still on its way (the dialog closed)
    Q_INVOKABLE void clear();
    // Starts `itemId` on a listed session with the version and tracks the page chose (see JellyfinClient::sendSessionPlay). False, without a request, for a session the last answer did not list or arguments the client refuses; the outcome is playSucceeded or playFailed with the device name of the row
    Q_INVOKABLE bool play(const QString &sessionId, const QString &itemId, qint64 startTicks,
                          const QString &mediaSourceId, int audioStreamIndex,
                          int subtitleStreamIndex);

    Status status() const { return m_status; }
    int count() const { return int(m_rows.size()); }
    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

  Q_SIGNALS:
    void statusChanged();
    void countChanged();
    void playSucceeded(const QString &sessionId, const QString &deviceName);
    void playFailed(const QString &sessionId, const QString &deviceName);

  private:
    struct Target {
        QString id;
        QString device;
        QString client;
        QString user;
        QString kind;
        bool otherUser = false;
    };

    void onSessionsReady(const QJsonArray &sessions, int channel);
    void onListingFailed(const QString &family, int status, const QString &reason, int channel);
    void onPlayFinished(const QString &sessionId, bool success);
    void setRows(std::vector<Target> rows);
    void setStatus(Status status);

    QPointer<JellyfinClient> m_client;
    std::vector<Target> m_rows;
    // The sessions a play went to, with the name their row showed, until the server answers: the row may be gone by then
    QHash<QString, QString> m_pending;
    Status m_status = Idle;
};
} // namespace Kinefin
