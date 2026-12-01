// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariant>

#include <cstdint>

class MpvAbstractItem;
class MpvController;

namespace Kinefin {
class ClientSettings;
class JellyfinClient;
struct ThemeMedia;

// The theme songs and videos of the details pages (`library.themeSongs`, `library.themeVideos`, jellyfin-web's per-device switches): the page in view hands its item over, and the themes the server keeps for it, or for its nearest parent with some, play once each in the server's random order. A video wins over the songs when the page has a backdrop to show it in; it plays on the handle of that page's ThemeVideoItem, the songs on an mpv handle of their own. A page of the same owner (a season or an episode of the series) lets them go on, a video from where it had got to. They stop when no page of that owner shows a moment after the last one left the view, when `blocked` (QML: a playback, a cast, a SyncPlay group, a minimized window, no session), when their switch goes off and with the credentials. Never reported to the server, with no MPRIS entry and no inhibitor; neither mpv.conf nor the Manual MPV Configuration reaches the handles
class ThemeMediaController final : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool playing READ playing NOTIFY changed)
    // "song" or "video" while themes play, else empty
    Q_PROPERTY(QString kind READ kind NOTIFY changed)
    // The item the themes that play belong to
    Q_PROPERTY(QString ownerId READ ownerId NOTIFY changed)
    // The details page in view the themes play for, null when none
    Q_PROPERTY(QObject *page READ page NOTIFY changed)
    // The page whose backdrop shows the theme video: the page in view once the server named the owner of its themes, null while no video plays
    Q_PROPERTY(QObject *videoPage READ videoPage NOTIFY changed)
    Q_PROPERTY(bool blocked READ blocked WRITE setBlocked NOTIFY changed)

  public:
    // The listing channel of the ThemeMedia family (docs/architecture.md, Listing channels)
    static constexpr int Channel = 4098;
    // How long the themes go on after their page left the view, waiting for a page of the same owner
    static constexpr int LeaveGraceMs = 1000;

    // `mpvOptions` are name=value mpv options set on each theme handle: the songs' one when it is made, the first time a song plays, and a video item's when it is attached (ao=null in the tests)
    ThemeMediaController(JellyfinClient &client, ClientSettings &settings,
                         QStringList mpvOptions = {}, QObject *parent = nullptr);
    ~ThemeMediaController() override;

    bool playing() const { return !m_kind.isEmpty(); }
    QString kind() const { return m_kind; }
    QString ownerId() const { return m_ownerId; }
    QObject *page() const { return m_page; }
    QObject *videoPage() const { return m_videoPage.data(); }
    bool blocked() const { return m_blocked; }
    void setBlocked(bool blocked);

    // The details page `page` of `itemId`, a BaseItemKind `type`, came into view, `withBackdrop` when it has a backdrop a video can play in: the themes of the item are asked for, unless blocked or both switches are off; a kind that has none stops the ones playing
    Q_INVOKABLE void show(const QString &itemId, const QString &type, QObject *page,
                          bool withBackdrop = false);
    // The page left the view or went away
    Q_INVOKABLE void leave(QObject *page);
    // Stop Theme Song or Stop Theme Video: the owner's themes stay silent until another owner's play
    Q_INVOKABLE void stopForOwner();
    void stop();

    // The ThemeVideoItem of videoPage, once its renderer is ready: the videos play on its handle (MpvQt's, on a worker thread, which every call goes through `item`), from where the item of the same owner before it had got to. False while no theme video is wanted
    bool attachVideo(MpvAbstractItem *item, MpvController *controller);
    // The item goes, and the token in its handle with it
    void detachVideo(const MpvAbstractItem *item);

  Q_SIGNALS:
    void changed();

  private:
    bool enabled(const char *key) const;
    void onThemeMedia(const QString &itemId, const ThemeMedia &media, int channel);
    void start(const QString &kind, const QStringList &ids, const QString &ownerId);
    bool playCurrent();
    bool ensureSongPlayer();
    void stopSongPlayer();
    // Lets go of the video item's handle: its events are dropped from then on
    void forgetVideo();
    // The same, after the item stopped and lost the token
    void releaseVideo();
    void onEndFile(const QString &reason);
    // mpv is about to open a file: only the URL the load in progress issued opens, anything else stops the themes before it does
    void judgeLoad(const QString &target);
    void clearPage();
    // The calls of the player of the kind that plays: the songs' handle, or the video item's
    void setMpvProperty(const QString &name, const QVariant &value);
    QVariant mpvProperty(const QString &name);
    QVariant mpvCommand(const QStringList &arguments);

    JellyfinClient &m_client;
    ClientSettings &m_settings;
    QStringList m_mpvOptions;
    MpvController *m_songPlayer = nullptr;
    QPointer<MpvAbstractItem> m_videoItem;
    // Compared only: events of a handle let go of are dropped
    MpvController *m_videoController = nullptr;
    QList<QMetaObject::Connection> m_videoConnections;
    // Compared, never used after it went: the page's destroyed() clears it
    QObject *m_page = nullptr;
    QMetaObject::Connection m_pageConnection;
    bool m_pageWithBackdrop = false;
    QPointer<QObject> m_videoPage;
    QString m_pendingItemId;
    QString m_kind;
    QString m_ownerId;
    // The owner whose themes Stop Theme Song or Stop Theme Video silenced
    QString m_heldOwner;
    QStringList m_ids;
    qsizetype m_index = 0;
    // Where the video got to, for the item of the next page of the same owner
    double m_videoSeconds = 0;
    bool m_blocked = false;
    // A loadfile went out and its start-file has not come: an end-file until then is the previous file's
    bool m_awaitingStart = false;
    // What the loadfile in progress gave mpv, and the server it was issued for: the on_load hook lets nothing else open
    QUrl m_issuedUrl;
    QUrl m_issuedServer;
    QTimer m_leaveTimer;
};
} // namespace Kinefin
