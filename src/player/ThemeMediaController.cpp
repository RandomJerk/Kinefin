// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ThemeMediaController.h"

#include <QLoggingCategory>

#include <utility>

#include <MpvAbstractItem>
#include <MpvController>

#include "api/JellyfinClient.h"
#include "player/PlaybackEngine.h"
#include "player/PlayerSettings.h"
#include "settings/ClientSettings.h"

Q_LOGGING_CATEGORY(themeLog, "kinefin.player.theme")

namespace Kinefin {

namespace {
const QString kSong = QStringLiteral("song");
const QString kVideo = QStringLiteral("video");
} // namespace

ThemeMediaController::ThemeMediaController(JellyfinClient &client, ClientSettings &settings,
                                           QStringList mpvOptions, QObject *parent)
    : QObject(parent), m_client(client), m_settings(settings), m_mpvOptions(std::move(mpvOptions))
{
    m_leaveTimer.setSingleShot(true);
    m_leaveTimer.setInterval(LeaveGraceMs);
    connect(&m_leaveTimer, &QTimer::timeout, this, &ThemeMediaController::stop);
    connect(&m_client, &JellyfinClient::themeMediaReady, this, &ThemeMediaController::onThemeMedia);
    connect(&m_client, &JellyfinClient::listingFailed, this,
            [this](const QString &family, int, const QString &, int channel) {
                if (channel != Channel || family != QLatin1String("ThemeMedia"))
                    return;
                m_pendingItemId.clear();
                stop();
            });
    // The token leaves the handles with the session
    connect(&m_client, &JellyfinClient::credentialsCleared, this, [this] {
        m_heldOwner.clear();
        clearPage();
        stop();
    });
    connect(
        &m_settings, &ClientSettings::valueChanged, this,
        [this](const QString &section, const QString &key) {
            if (section != QLatin1String("library"))
                return;
            if ((key == QLatin1String("themeSongs") && m_kind == kSong && !enabled("themeSongs"))
                || (key == QLatin1String("themeVideos") && m_kind == kVideo
                    && !enabled("themeVideos")))
                stop();
        });
}

ThemeMediaController::~ThemeMediaController() = default;

bool ThemeMediaController::enabled(const char *key) const
{
    return m_settings.value(QStringLiteral("library"), QString::fromLatin1(key)).toBool();
}

void ThemeMediaController::setBlocked(bool blocked)
{
    if (blocked == m_blocked)
        return;
    m_blocked = blocked;
    if (blocked) {
        clearPage();
        stop();
    }
    Q_EMIT changed();
}

void ThemeMediaController::show(const QString &itemId, const QString &type, QObject *page,
                                bool withBackdrop)
{
    if (!page || m_blocked)
        return;
    m_leaveTimer.stop();
    if (page != m_page) {
        disconnect(m_pageConnection);
        m_page = page;
        m_pageConnection =
            connect(page, &QObject::destroyed, this, [this](QObject *gone) { leave(gone); });
        Q_EMIT changed();
    }
    m_pageWithBackdrop = withBackdrop;
    // The kinds jellyfin-web plays themes for on a details page
    static const QStringList kinds{QStringLiteral("Movie"),  QStringLiteral("Series"),
                                   QStringLiteral("Season"), QStringLiteral("Episode"),
                                   QStringLiteral("BoxSet"), QStringLiteral("Video")};
    if ((!enabled("themeSongs") && !enabled("themeVideos")) || !kinds.contains(type)) {
        m_client.releaseListingChannel(Channel);
        m_pendingItemId.clear();
        stop();
        return;
    }
    m_pendingItemId = m_client.fetchThemeMedia(itemId, Channel) ? itemId : QString();
    if (m_pendingItemId.isEmpty())
        stop();
}

// cppcheck-suppress constParameterPointer ; QML calls it with the page, a QObject *
void ThemeMediaController::leave(QObject *page)
{
    if (!page || page != m_page)
        return;
    clearPage();
    if (playing())
        m_leaveTimer.start();
    Q_EMIT changed();
}

void ThemeMediaController::clearPage()
{
    disconnect(m_pageConnection);
    m_page = nullptr;
    if (!m_pendingItemId.isEmpty()) {
        m_client.releaseListingChannel(Channel);
        m_pendingItemId.clear();
    }
}

void ThemeMediaController::stopForOwner()
{
    if (!playing())
        return;
    m_heldOwner = m_ownerId;
    stop();
}

void ThemeMediaController::stop()
{
    m_leaveTimer.stop();
    stopSongPlayer();
    releaseVideo();
    m_issuedUrl.clear();
    m_ids.clear();
    m_index = 0;
    m_videoSeconds = 0;
    if (!playing())
        return;
    m_kind.clear();
    m_ownerId.clear();
    m_videoPage = nullptr;
    Q_EMIT changed();
}

void ThemeMediaController::onThemeMedia(const QString &itemId, const ThemeMedia &media, int channel)
{
    if (channel != Channel || itemId != m_pendingItemId)
        return;
    m_pendingItemId.clear();
    if (m_blocked || !m_page)
        return;
    const bool video = enabled("themeVideos") && m_pageWithBackdrop && !media.videoIds.isEmpty();
    if (!video && (!enabled("themeSongs") || media.songIds.isEmpty())) {
        stop();
        return;
    }
    const QString kind = video ? kVideo : kSong;
    QString owner = video ? media.videoOwnerId : media.songOwnerId;
    if (owner.isEmpty())
        owner = itemId;
    if (owner == m_heldOwner) {
        stop();
        return;
    }
    // Another page of the same owner: the themes go on, a video in this page's backdrop
    if (kind == m_kind && owner == m_ownerId) {
        if (video && m_videoPage != m_page) {
            m_videoPage = m_page;
            Q_EMIT changed();
        }
        return;
    }
    start(kind, video ? media.videoIds : media.songIds, owner);
}

void ThemeMediaController::start(const QString &kind, const QStringList &ids,
                                 const QString &ownerId)
{
    if (kind != kSong)
        stopSongPlayer();
    // The item of another page goes with that page, the one of this page plays the new videos
    if (kind != kVideo || m_videoPage != m_page)
        releaseVideo();
    m_kind = kind;
    m_ids = ids;
    m_index = 0;
    m_ownerId = ownerId;
    m_heldOwner.clear();
    m_videoSeconds = 0;
    m_videoPage = kind == kVideo ? m_page : nullptr;
    if (!playCurrent()) {
        stop();
        return;
    }
    Q_EMIT changed();
}

bool ThemeMediaController::playCurrent()
{
    const bool video = m_kind == kVideo;
    const QString id = m_ids.value(m_index);
    const QUrl url = video ? m_client.streamUrl(id) : m_client.audioStreamUrl(id);
    const QByteArray authorization = m_client.streamAuthorization();
    if (url.isEmpty() || authorization.isEmpty())
        return false;
    // The item of videoPage starts the video once its renderer is ready
    if (video && !m_videoItem)
        return true;
    if (!video && !ensureSongPlayer())
        return false;
    const QString device =
        m_settings.value(QStringLiteral("audio"), QStringLiteral("device")).toString();
    setMpvProperty(QStringLiteral("audio-device"),
                   PlayerSettings::availableAudioDevice(
                       device, PlayerSettings::audioDeviceChosen(device)
                                   ? mpvProperty(QStringLiteral("audio-device-list")).toList()
                                   : QVariantList()));
    // The same transport rules as the player's (PlayerSettings::applyTls): mpv does not verify certificates by default
    setMpvProperty(QStringLiteral("tls-verify"), m_settings.certificateErrorsIgnored()
                                                     ? QStringLiteral("no")
                                                     : QStringLiteral("yes"));
    if (m_settings.value(QStringLiteral("main"), QStringLiteral("autodetectCertBundle")).toBool()) {
        const QString bundle =
            PlayerSettings::detectCertBundle(PlayerSettings::certBundleCandidates());
        if (!bundle.isEmpty())
            setMpvProperty(QStringLiteral("tls-ca-file"), bundle);
    }
    m_issuedUrl = url;
    m_issuedServer = m_client.serverUrl();
    // One node array entry, as PlaybackEngine::applyStreamAuthorization explains: the token stays inside this property and out of the URL and the log
    setMpvProperty(
        QStringLiteral("http-header-fields"),
        QVariantList{QString::fromUtf8(QByteArrayLiteral("Authorization: ") + authorization)});
    QString options = QStringLiteral("access-references=no");
    if (video && m_videoSeconds > 0)
        options += QStringLiteral(",start=") + QString::number(m_videoSeconds, 'f', 3);
    m_awaitingStart = true;
    return !mpvCommand({QStringLiteral("loadfile"), url.toString(QUrl::FullyEncoded),
                        QStringLiteral("replace"), QStringLiteral("-1"), options})
                .canConvert<ErrorReturn>();
}

bool ThemeMediaController::ensureSongPlayer()
{
    if (m_songPlayer)
        return true;
    auto *player = new MpvController(this);
    player->init();
    // Without the on_load hook nothing judges what mpv opens: no themes rather than unguarded ones
    if (mpv_hook_add(player->mpv(), 0, "on_load", 0) < 0) {
        qCWarning(themeLog) << "mpv refused the on_load hook of the theme songs";
        delete player;
        return false;
    }
    m_songPlayer = player;
    connect(player, &MpvController::fileStarted, this, [this] {
        if (m_kind == kSong)
            m_awaitingStart = false;
    });
    connect(player, &MpvController::endFile, this, [this](const QString &reason) {
        if (m_kind == kSong)
            onEndFile(reason);
    });
    connect(player, &MpvController::hook, this, [this](const QString &name, uint64_t hookId) {
        if (name == QLatin1String("on_load")) {
            // A load of songs that no longer play stops before it opens
            if (m_kind == kSong)
                judgeLoad(
                    m_songPlayer->getProperty(QStringLiteral("stream-open-filename")).toString());
            else
                stopSongPlayer();
        }
        mpv_hook_continue(m_songPlayer->mpv(), hookId);
    });
    player->setProperty(QStringLiteral("vid"), QStringLiteral("no"));
    player->setProperty(QStringLiteral("audio-display"), QStringLiteral("no"));
    player->setProperty(QStringLiteral("network-timeout"), 15);
    for (const QString &option : std::as_const(m_mpvOptions)) {
        const qsizetype equals = option.indexOf(QLatin1Char('='));
        if (equals > 0)
            player->setProperty(option.left(equals), option.mid(equals + 1));
    }
    return true;
}

void ThemeMediaController::stopSongPlayer()
{
    if (!m_songPlayer)
        return;
    m_songPlayer->setProperty(QStringLiteral("http-header-fields"), QVariantList{});
    m_songPlayer->command({QStringLiteral("stop")});
}

bool ThemeMediaController::attachVideo(MpvAbstractItem *item, MpvController *controller)
{
    if (!item || !controller || m_kind != kVideo)
        return false;
    if (item == m_videoItem)
        return true;
    releaseVideo();
    // Without the on_load hook nothing judges what mpv opens: no video rather than an unguarded one
    if (mpv_hook_add(controller->mpv(), 0, "on_load", 0) < 0) {
        qCWarning(themeLog) << "mpv refused the on_load hook of a theme video";
        stop();
        return false;
    }
    m_videoItem = item;
    m_videoController = controller;
    // The controller lives on MpvQt's worker thread: its signals come queued, and one of a handle let go of in the meantime is dropped
    m_videoConnections = {
        connect(controller, &MpvController::fileStarted, this,
                [this, controller] {
                    if (controller == m_videoController)
                        m_awaitingStart = false;
                }),
        connect(controller, &MpvController::endFile, this,
                [this, controller](const QString &reason) {
                    if (controller == m_videoController)
                        onEndFile(reason);
                }),
        connect(controller, &MpvController::propertyChanged, this,
                [this, controller](const QString &property, const QVariant &value) {
                    if (controller == m_videoController && property == QLatin1String("time-pos")
                        && value.metaType() == QMetaType::fromType<double>())
                        m_videoSeconds = value.toDouble();
                }),
        // A handle let go of goes with its item, and mpv continues the hook then
        connect(controller, &MpvController::hook, this,
                [this, controller](const QString &name, uint64_t hookId) {
                    if (controller != m_videoController)
                        return;
                    if (name == QLatin1String("on_load"))
                        judgeLoad(m_videoItem->getProperty(QStringLiteral("stream-open-filename"))
                                      .toString());
                    mpv_hook_continue(controller->mpv(), hookId);
                }),
    };
    item->observeProperty(QStringLiteral("time-pos"), MPV_FORMAT_DOUBLE, 1);
    item->setProperty(QStringLiteral("network-timeout"), 15);
    // The player's choice of decoder, and its render timing: libmpv's render call sleeps the thread that draws the interface until the frame is due (docs/architecture.md, Decisions)
    item->setProperty(
        QStringLiteral("hwdec"),
        PlayerSettings::hwdecValue(
            m_settings.value(QStringLiteral("video"), QStringLiteral("hardwareDecoding"))
                .toString()));
    item->setProperty(QStringLiteral("video-timing-offset"), 0.01);
    for (const QString &option : std::as_const(m_mpvOptions)) {
        const qsizetype equals = option.indexOf(QLatin1Char('='));
        if (equals > 0)
            item->setProperty(option.left(equals), option.mid(equals + 1));
    }
    if (!playCurrent()) {
        stop();
        return false;
    }
    return true;
}

void ThemeMediaController::detachVideo(const MpvAbstractItem *item)
{
    if (item && item == m_videoItem.data())
        forgetVideo();
}

void ThemeMediaController::forgetVideo()
{
    for (const QMetaObject::Connection &connection : std::as_const(m_videoConnections))
        disconnect(connection);
    m_videoConnections.clear();
    m_videoItem.clear();
    m_videoController = nullptr;
}

void ThemeMediaController::releaseVideo()
{
    MpvAbstractItem *item = m_videoItem.data();
    forgetVideo();
    if (!item)
        return;
    // The blocking stop runs after the queued header change, both before an on_load hook in progress goes on
    item->setProperty(QStringLiteral("http-header-fields"), QVariantList{});
    item->commandBlocking({QStringLiteral("stop")});
}

void ThemeMediaController::onEndFile(const QString &reason)
{
    if (m_awaitingStart || !playing())
        return;
    if (reason == QLatin1String("eof") && m_index + 1 < m_ids.size()) {
        ++m_index;
        m_videoSeconds = 0;
        if (playCurrent())
            return;
    }
    stop();
}

void ThemeMediaController::judgeLoad(const QString &target)
{
    if (mpvMayOpen(target, m_issuedUrl, m_issuedServer))
        return;
    qCWarning(themeLog)
        << "refused a file a theme was about to open: not the stream Kinefin issued";
    // Before the hook goes on: the file ends unopened
    stop();
}

void ThemeMediaController::setMpvProperty(const QString &name, const QVariant &value)
{
    if (m_kind == kVideo) {
        if (m_videoItem)
            m_videoItem->setProperty(name, value);
    } else if (m_songPlayer) {
        m_songPlayer->setProperty(name, value);
    }
}

QVariant ThemeMediaController::mpvProperty(const QString &name)
{
    if (m_kind == kVideo)
        return m_videoItem ? m_videoItem->getProperty(name) : QVariant();
    return m_songPlayer ? m_songPlayer->getProperty(name) : QVariant();
}

QVariant ThemeMediaController::mpvCommand(const QStringList &arguments)
{
    if (m_kind == kVideo)
        return m_videoItem ? m_videoItem->commandBlocking(arguments) : QVariant();
    return m_songPlayer ? m_songPlayer->command(arguments) : QVariant();
}

} // namespace Kinefin
