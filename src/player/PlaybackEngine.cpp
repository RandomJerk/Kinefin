// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "PlaybackEngine.h"

#include <cmath>
#include <cstdlib>
#include <utility>

#include <QTimer>

#include <MpvAbstractItem>
#include <MpvController>

#include "api/JellyfinClient.h"

Q_LOGGING_CATEGORY(playerLog, "kinefin.player.engine")

namespace Kinefin {

// One tick is 100 ns (server time base); mpv reports seconds
static qint64 secondsToTicks(double seconds)
{
    return seconds <= 0.0 ? 0 : static_cast<qint64>(std::llround(seconds * 1e7));
}

// An eof within this distance of the duration is the item's end: the last time-pos may fall a few ms short, while a dropped connection also ends in eof far from the end and must keep its position
constexpr qint64 kEofSnapTicks = 5 * 10'000'000;
// How long a stop() waits for mpv's end-file before the session settles without it
constexpr int kStopWatchdogMs = 3000;
// How long a seek counts as running without mpv's playback-restart
constexpr int kSeekWatchdogMs = 5000;
// A playback restart this close to the seek's target is that seek's own: the load's first restart, or an earlier seek's, may still be queued behind it
constexpr qint64 kSeekLandingTicks = 2 * 10'000'000;

PlaybackEngine::PlaybackEngine(JellyfinClient &client, PlaybackSession &session, QObject *parent)
    : QObject(parent), m_client(client), m_session(session)
{
    m_stopWatchdog.setSingleShot(true);
    m_stopWatchdog.setInterval(kStopWatchdogMs);
    // The stream's Stopped report went out on the transition to Stopping: settling here only releases the session when mpv never answers (a refused stop, a dropped end-file reason, mpv gone)
    connect(&m_stopWatchdog, &QTimer::timeout, this, [this] {
        if (m_session.state() == PlaybackSession::State::Stopping) {
            qCWarning(playerLog) << "mpv never ended the stopped file, settling the session";
            m_session.stopped();
        }
    });
    m_seekWatchdog.setSingleShot(true);
    m_seekWatchdog.setInterval(kSeekWatchdogMs);
    connect(&m_seekWatchdog, &QTimer::timeout, this, &PlaybackEngine::settleSeek);
}

PlaybackEngine::~PlaybackEngine() = default;

bool PlaybackEngine::init(const QStringList &options)
{
    if (m_controller != nullptr) {
        return false;
    }
    m_controller = new MpvController(this);
    m_standalone = true;
    m_controller->init();
    wireController();
    // Standalone playback is used by the headless engine integration tests.
    applyInitialOptions();
    for (const QString &option : options) {
        const qsizetype equals = option.indexOf(QLatin1Char('='));
        if (equals <= 0) {
            qCWarning(playerLog) << "ignoring malformed mpv option" << option;
            continue;
        }
        const QString name = option.left(equals);
        const QString value = option.mid(equals + 1);
        setProperty(name, value);
    }
    return true;
}

bool PlaybackEngine::attach(MpvAbstractItem *item, MpvController *controller)
{
    if (!item || !controller || m_controller
        || (m_session.state() != PlaybackSession::State::Idle
            && m_session.route() != PlaybackSession::Route::Cast))
        return false;
    m_renderer = item;
    m_controller = controller;
    wireController();
    applyInitialOptions();
    return true;
}

void PlaybackEngine::applyInitialOptions()
{
    setProperty(QStringLiteral("network-timeout"), 15);
    // mpvqt creates and initializes the handle in one call, so this is the first point options can be set: a libmpv with Lua (Fedora's 0.41) loads its ytdl_hook by default, which would hand a failed http load to yt-dlp, and ytdl=no unloads it here (verified offline); a libmpv without Lua, like the Flatpak's, has neither the option nor the hook, and the set fails harmlessly
    setProperty(QStringLiteral("ytdl"), false);
    // mpv reads it only in mpv_initialize, where libmpv's config=no left no script folder to load from (verified offline): set too, so the handle reports it off
    setProperty(QStringLiteral("load-scripts"), false);
}

void PlaybackEngine::detach(const MpvAbstractItem *item, bool stopSession)
{
    if (!item || item != m_renderer)
        return;
    // The renderer's controller dies on its worker thread when the page closes.
    // Report Stopped before it does and do not keep its raw pointer afterwards.
    if (stopSession && m_session.state() != PlaybackSession::State::Idle) {
        m_session.stop();
        m_session.stopped();
    }
    m_stopWatchdog.stop();
    settleSeek();
    disconnect(m_controller, nullptr, this, nullptr);
    m_controller = nullptr;
    m_renderer = nullptr;
    // The end of the file will not reach this engine: the size it had goes with the picture
    clearVideoFacts();
}

void PlaybackEngine::setProperty(const QString &name, const QVariant &value)
{
    if (!m_controller)
        return;
    if (m_renderer)
        m_renderer->setProperty(name, value);
    else
        m_controller->setProperty(name, value);
}

void PlaybackEngine::setMpvProperty(const QString &name, const QVariant &value)
{
    // Names are supplied exclusively by the local settings map and player UI,
    // not by the server or the external deep-link parser.
    setProperty(name, value);
}

QVariant PlaybackEngine::mpvProperty(const QString &name) const
{
    if (!m_controller)
        return {};
    return m_renderer ? m_renderer->getProperty(name) : m_controller->getProperty(name);
}

QVariant PlaybackEngine::command(const QStringList &arguments)
{
    if (!m_controller)
        return {};
    return m_renderer ? m_renderer->commandBlocking(arguments) : m_controller->command(arguments);
}

bool PlaybackEngine::mpvCommand(const QStringList &arguments)
{
    return m_controller && !command(arguments).canConvert<ErrorReturn>();
}

void PlaybackEngine::wireController()
{
    connect(m_controller, &MpvController::fileStarted, this, &PlaybackEngine::onFileStarted);
    connect(m_controller, &MpvController::fileLoaded, this, [this] {
        qCDebug(playerLog) << "file loaded";
        readVideoSize();
        m_session.opened();
        if (m_startPaused)
            m_session.pause();
        // The renderer changed while the file opened: mpv may have loaded it without a context, so the video is chosen again now
        if (std::exchange(m_restorePending, false))
            restoreVideo(true);
        Q_EMIT fileLoaded();
    });
    // An event, unlike the `seeking` property, whose quick true-false flips mpv may leave unreported
    connect(m_controller, &MpvController::playbackRestart, this,
            &PlaybackEngine::onPlaybackRestart);
    connect(m_controller, &MpvController::endFile, this, &PlaybackEngine::onEndFile);
    connect(m_controller, &MpvController::hook, this, &PlaybackEngine::onHook);
    // The client API is thread-safe, so the renderer's handle takes the hook from this thread too; it is in place before the first loadfile
    if (m_hookedController != m_controller) {
        if (mpv_hook_add(m_controller->mpv(), 0, "on_load", 0) < 0)
            qCWarning(playerLog) << "mpv refused the on_load hook";
        else
            m_hookedController = m_controller;
    }
    connect(m_controller, &MpvController::propertyChanged, this,
            &PlaybackEngine::onPropertyChanged);
    struct Observed {
        const char *name = nullptr;
        mpv_format format = MPV_FORMAT_NONE;
        quint64 id = 0;
    };
    static const Observed observed[] = {
        {"time-pos", MPV_FORMAT_DOUBLE, 1},
        {"duration", MPV_FORMAT_DOUBLE, 2},
        {"seekable", MPV_FORMAT_FLAG, 3},
        {"paused-for-cache", MPV_FORMAT_FLAG, 4},
        {"speed", MPV_FORMAT_DOUBLE, 5},
        {"dwidth", MPV_FORMAT_INT64, 6},
        {"dheight", MPV_FORMAT_INT64, 7},
        {"frame-drop-count", MPV_FORMAT_INT64, 8},
        {"decoder-frame-drop-count", MPV_FORMAT_INT64, 9},
        {"hwdec-current", MPV_FORMAT_STRING, 10},
        {"video-dec-params", MPV_FORMAT_NODE, 11},
        {"vid", MPV_FORMAT_NODE, 12},
        {"video-params", MPV_FORMAT_NODE, 13},
    };
    for (const Observed &entry : observed) {
        if (m_renderer)
            m_renderer->observeProperty(QString::fromLatin1(entry.name), entry.format, entry.id);
        else
            m_controller->observeProperty(QString::fromLatin1(entry.name), entry.format, entry.id);
    }
    // This function wires both the standalone controller and the video renderer.
}

void PlaybackEngine::applyStreamAuthorization()
{
    if (m_controller == nullptr) {
        return;
    }
    // One mpv list entry with the full authorization value. The MediaBrowser header is full of the characters mpv's option list parser treats specially (commas, quotes): mpv's API string-form set slices the value on every comma (verified against libmpv 0.41), so the property must be set through a node array of one entry instead, which stores the whole value uninterpreted. The token lives only inside this property; neither the URL nor any log line sees it
    const QByteArray authorization = m_client.streamAuthorization();
    if (authorization.isEmpty()) {
        // Never leave a stale header behind when the identity went away
        setProperty(QStringLiteral("http-header-fields"), QVariantList{});
        return;
    }
    const QByteArray entry = QByteArrayLiteral("Authorization: ") + authorization;
    setProperty(QStringLiteral("http-header-fields"), QVariantList{QString::fromUtf8(entry)});
    // The exact value is never logged (project note: no tokens in URLs, signals or logs)
}

bool PlaybackEngine::open(const PlaybackSource &source, bool startPaused)
{
    if (m_controller == nullptr || m_session.state() != PlaybackSession::State::Idle) {
        return false;
    }
    // Without the on_load hook nothing judges what mpv opens: no playback rather than an unguarded one
    if (m_hookedController != m_controller)
        return false;
    if (source.itemId.isEmpty() || source.playSessionId.isEmpty() || source.url.isEmpty()) {
        return false;
    }
    PlaybackSession::Identity identity;
    identity.itemId = source.itemId.toStdString();
    identity.mediaSourceId = source.mediaSourceId.toStdString();
    identity.playSessionId = source.playSessionId.toStdString();
    const PlaybackSession::Route route =
        source.method == PlaybackSource::Method::Transcode ? PlaybackSession::Route::Transcoded
        : source.method == PlaybackSource::Method::Local   ? PlaybackSession::Route::Offline
                                                           : PlaybackSession::Route::Direct;
    if (!m_session.open(std::move(identity), route)) {
        return false;
    }
    m_positionTicks = 0;
    m_positionKnown = false;
    m_loadStarted = false;
    m_stopPending = false;
    m_stopWatchdog.stop();
    m_startPaused = startPaused;
    m_videoTrackId.reset();
    m_restorePending = false;
    m_cacheStalled = false;
    setHdrVideoFacts({});
    settleSeek();
    if (m_durationTicks != 0) {
        m_durationTicks = 0;
        Q_EMIT durationChanged(m_durationTicks);
    }
    if (m_canSeek) {
        m_canSeek = false;
        Q_EMIT canSeekChanged(m_canSeek);
    }
    m_issuedUrl = source.url;
    m_issuedServer = m_client.serverUrl();
    m_loadRefused = false;
    if (route == PlaybackSession::Route::Offline)
        setProperty(QStringLiteral("http-header-fields"), QVariantList{});
    else
        applyStreamAuthorization();
    // mpv keeps `pause` from one file to the next: every open says what it wants
    setProperty(QStringLiteral("pause"), startPaused);
    qCDebug(playerLog) << "opening"
                       << (route == PlaybackSession::Route::Transcoded ? "a transcoded stream"
                           : route == PlaybackSession::Route::Offline  ? "a local file"
                                                                       : "a direct stream");
    QStringList loadfile{QStringLiteral("loadfile"), source.url.toString(QUrl::FullyEncoded)};
    // A direct stream or a download is one file, so mpv follows no playlist, ordered chapters or other reference in it (a per-file option). A transcode needs them: FFmpeg's HLS demuxer opens its playlists and segments as references
    if (route != PlaybackSession::Route::Transcoded)
        loadfile << QStringLiteral("replace") << QStringLiteral("-1")
                 << QStringLiteral("access-references=no");
    const QVariant load = command(loadfile);
    if (load.canConvert<ErrorReturn>()) {
        // mpv refused the command outright: no stream ever started, so the session drops the phantom server session without a report
        m_session.failed();
        settleFailure();
        return false;
    }
    return true;
}

void PlaybackEngine::pause()
{
    if (m_controller == nullptr || !m_session.pause()) {
        return;
    }
    setProperty(QStringLiteral("pause"), true);
}

void PlaybackEngine::resume()
{
    if (m_controller == nullptr || !m_session.resume()) {
        return;
    }
    setProperty(QStringLiteral("pause"), false);
    // mpv does not tell the flag again: a stall that outlasted the pause is seen as one
    if (m_cacheStalled)
        m_session.buffering();
}

void PlaybackEngine::stop()
{
    if (m_controller == nullptr) {
        return;
    }
    switch (m_session.state()) {
    case PlaybackSession::State::Opening:
        // A stop sent before mpv began the load is dropped with no end-file at all, while a started load always ends with one (observed against libmpv 0.41): the stop waits for the start-file, and the session stays Stopping until that end-file, so a next open() can never meet a stale event of this load
        m_session.stop();
        m_stopWatchdog.start();
        if (m_loadStarted) {
            sendStop();
        } else {
            m_stopPending = true;
        }
        break;
    case PlaybackSession::State::Playing:
    case PlaybackSession::State::Paused:
    case PlaybackSession::State::Buffering: {
        // The file is loaded: mpv answers the stop with end-file("stop") and the session settles there
        m_session.stop();
        m_stopWatchdog.start();
        sendStop();
        break;
    }
    case PlaybackSession::State::Idle:
    case PlaybackSession::State::Stopping:
    case PlaybackSession::State::Failed:
        break;
    }
}

void PlaybackEngine::setRate(qreal rate)
{
    if (m_controller != nullptr) {
        setProperty(QStringLiteral("speed"), rate);
    }
}

void PlaybackEngine::seekTo(qint64 ticks)
{
    if (m_controller == nullptr || ticks < 0) {
        return;
    }
    const double seconds = static_cast<double>(ticks) / 1e7;
    m_seekTargetTicks = ticks;
    if (!m_seekPending) {
        m_seekPending = true;
        Q_EMIT seekingChanged(true);
    }
    m_seekWatchdog.start();
    // A refused seek never restarts the playback: nothing to wait for
    if (command(
            {QStringLiteral("seek"), QString::number(seconds, 'f', 3), QStringLiteral("absolute")})
            .canConvert<ErrorReturn>())
        settleSeek();
}

void PlaybackEngine::onPlaybackRestart()
{
    if (!m_seekPending)
        return;
    // The new time-pos may come after this event: whoever waits for the seek must read where it landed
    const QVariant position = mpvProperty(QStringLiteral("time-pos"));
    if (position.metaType() != QMetaType::fromType<double>())
        return;
    m_positionTicks = secondsToTicks(position.toDouble());
    m_positionKnown = true;
    Q_EMIT positionChanged(m_positionTicks);
    // Far from the target it is another restart; the seek's own follows (or the watchdog settles it)
    if (std::llabs(m_positionTicks - m_seekTargetTicks) <= kSeekLandingTicks)
        settleSeek();
}

void PlaybackEngine::settleSeek()
{
    m_seekWatchdog.stop();
    if (std::exchange(m_seekPending, false))
        Q_EMIT seekingChanged(false);
}

void PlaybackEngine::settleFailure()
{
    if (m_session.state() != PlaybackSession::State::Failed) {
        return;
    }
    // The best-effort remote stop for the actually started stream is the reporter's own doing on the Stopping transition; an opening failure reports nothing
    m_session.stop();
    m_session.stopped();
}

void PlaybackEngine::sendStop()
{
    const QVariant stopped = command({QStringLiteral("stop")});
    if (stopped.canConvert<ErrorReturn>()) {
        qCWarning(playerLog) << "mpv refused the stop command:"
                             << stopped.value<ErrorReturn>().error;
    }
}

// The key of `videoFacts()` that an mpv property feeds, null for any other property
static const char *videoFactKey(const QString &property)
{
    if (property == QLatin1String("dwidth"))
        return "videoWidth";
    if (property == QLatin1String("dheight"))
        return "videoHeight";
    if (property == QLatin1String("frame-drop-count"))
        return "droppedFrames";
    if (property == QLatin1String("decoder-frame-drop-count"))
        return "decoderDroppedFrames";
    if (property == QLatin1String("hwdec-current"))
        return "hwdec";
    return nullptr;
}

void PlaybackEngine::markEnded()
{
    if (m_positionKnown && m_durationTicks > 0)
        m_positionTicks = m_durationTicks;
}

bool PlaybackEngine::nearEnd() const
{
    return m_positionKnown && m_durationTicks > 0
           && m_durationTicks - m_positionTicks <= kEofSnapTicks;
}

void PlaybackEngine::onFileStarted()
{
    m_loadStarted = true;
    if (m_stopPending) {
        m_stopPending = false;
        sendStop();
    }
}

bool mpvMayOpen(const QString &target, const QUrl &issued, const QUrl &serverBase)
{
    if (target.isEmpty() || !issued.isValid())
        return false;
    const QString sent = issued.toString(QUrl::FullyEncoded);
    // A path is a local file to mpv, and mpv queues a file URL as its local path
    if (issued.scheme().isEmpty())
        return target == sent;
    if (issued.isLocalFile())
        return target == issued.toLocalFile() || target == sent;
    const auto port = [](const QUrl &url) {
        return url.port(url.scheme() == QLatin1String("https") ? 443 : 80);
    };
    return target == sent
           && (issued.scheme() == QLatin1String("http")
               || issued.scheme() == QLatin1String("https"))
           && issued.scheme() == serverBase.scheme() && !issued.host().isEmpty()
           && issued.host() == serverBase.host() && port(issued) == port(serverBase);
}

void PlaybackEngine::onHook(const QString &name, uint64_t hookId)
{
    // Detached: nothing can judge the file, and mpv continues the hook once the handle is destroyed
    if (m_controller == nullptr)
        return;
    if (name == QLatin1String("on_load")
        && !mpvMayOpen(mpvProperty(QStringLiteral("stream-open-filename")).toString(), m_issuedUrl,
                       m_issuedServer)) {
        qCWarning(playerLog)
            << "refused a file mpv was about to open: not the stream Kinefin issued";
        // A late hook of a load that the user's stop already ends is no failure of the stream
        m_loadRefused = m_session.state() == PlaybackSession::State::Opening;
        setProperty(QStringLiteral("http-header-fields"), QVariantList{});
        // Before the hook goes on: the file ends unopened, and the stop empties mpv's playlist, so no further entry is tried. On the renderer the blocking stop runs after the queued header change
        sendStop();
    }
    mpv_hook_continue(m_controller->mpv(), hookId);
}

void PlaybackEngine::onPropertyChanged(const QString &property, const QVariant &value)
{
    const bool isDouble = value.metaType() == QMetaType::fromType<double>();
    const bool isFlag = value.metaType() == QMetaType::fromType<bool>();
    if (property == QLatin1String("time-pos")) {
        if (!isDouble) {
            return; // absent past a file end or before a file starts
        }
        m_positionTicks = secondsToTicks(value.toDouble());
        m_positionKnown = true;
        Q_EMIT positionChanged(m_positionTicks);
    } else if (property == QLatin1String("duration")) {
        if (isDouble) {
            m_durationTicks = secondsToTicks(value.toDouble());
            Q_EMIT durationChanged(m_durationTicks);
        }
    } else if (property == QLatin1String("speed")) {
        if (isDouble) {
            m_rate = value.toDouble();
            Q_EMIT rateChanged(m_rate);
        }
    } else if (property == QLatin1String("seekable")) {
        if (isFlag) {
            m_canSeek = value.toBool();
            Q_EMIT canSeekChanged(m_canSeek);
        }
    } else if (property == QLatin1String("video-dec-params")) {
        if (value.isValid())
            Q_EMIT videoParamsChanged();
    } else if (property == QLatin1String("video-params")) {
        // Unavailable (an invalid value) while the video is off, as it is during the handover to the HDR surface and a reload: the last facts stay until the file ends, or the HDR path would leave for the gap and enter again. The strings come from the file, so they are capped
        if (!value.isValid())
            return;
        const QVariantMap params = value.toMap();
        HdrVideoFacts facts;
        facts.gamma = params.value(QStringLiteral("gamma")).toString().left(64);
        facts.primaries = params.value(QStringLiteral("primaries")).toString().left(64);
        facts.maxCll = params.value(QStringLiteral("max-cll")).toDouble();
        facts.maxFall = params.value(QStringLiteral("max-fall")).toDouble();
        facts.minLuma = params.value(QStringLiteral("min-luma")).toDouble();
        facts.maxLuma = params.value(QStringLiteral("max-luma")).toDouble();
        setHdrVideoFacts(facts);
    } else if (property == QLatin1String("vid")) {
        // Only a selected track is remembered: the off state is what restoreVideo repairs
        if (value.typeId() == QMetaType::LongLong || value.typeId() == QMetaType::Int)
            m_videoTrackId = value.toLongLong();
    } else if (const char *key = videoFactKey(property)) {
        const QString name = QString::fromLatin1(key);
        const bool isText = value.typeId() == QMetaType::QString;
        // An unavailable property arrives as an invalid value: the fact is unknown again
        const QVariant before = m_videoFacts.value(name);
        if (!value.isValid() || (isText && value.toString().isEmpty()))
            m_videoFacts.remove(name);
        else if (isText)
            m_videoFacts.insert(name, value.toString().left(64));
        else
            m_videoFacts.insert(name, value);
        if ((name == QLatin1String("videoWidth") || name == QLatin1String("videoHeight"))
            && m_videoFacts.value(name) != before)
            Q_EMIT videoSizeChanged();
    } else if (property == QLatin1String("paused-for-cache")) {
        // Cache stalls only mean Buffering around an actually Playing session: the state machine refuses every other path silently
        if (isFlag)
            m_cacheStalled = value.toBool();
        if (isFlag && value.toBool()) {
            m_session.buffering();
        } else if (isFlag) {
            m_session.bufferRecovered();
        }
    }
}

std::optional<qint64> videoTrackToRestore(const QVariantList &trackList,
                                          std::optional<qint64> previous)
{
    std::optional<qint64> first;
    std::optional<qint64> marked;
    for (const QVariant &entry : trackList) {
        const QVariantMap track = entry.toMap();
        const qint64 id = track.value(QStringLiteral("id")).toLongLong();
        if (track.value(QStringLiteral("type")).toString() != QLatin1String("video") || id <= 0)
            continue;
        if (previous && id == *previous)
            return id;
        if (track.value(QStringLiteral("albumart")).toBool())
            continue;
        if (!first)
            first = id;
        if (!marked && track.value(QStringLiteral("default")).toBool())
            marked = id;
    }
    return marked ? marked : first;
}

void PlaybackEngine::restoreVideo(bool afterLoad)
{
    if (m_controller == nullptr)
        return;
    switch (m_session.state()) {
    case PlaybackSession::State::Playing:
    case PlaybackSession::State::Paused:
    case PlaybackSession::State::Buffering:
        break;
    case PlaybackSession::State::Opening:
        // Settled once the file is loaded
        m_restorePending = true;
        return;
    default:
        return;
    }
    // A file whose video was never on (vid=no in a raw mpv.conf) was not turned off by the renderer: only a load during the change may choose a track the file never showed
    if (!m_videoTrackId && !afterLoad)
        return;
    const QVariant vid = mpvProperty(QStringLiteral("vid"));
    const bool off =
        (vid.typeId() == QMetaType::Bool && !vid.toBool())
        || (vid.typeId() == QMetaType::QString && vid.toString() == QLatin1String("no"));
    if (!off)
        return;
    const std::optional<qint64> track =
        videoTrackToRestore(mpvProperty(QStringLiteral("track-list")).toList(), m_videoTrackId);
    if (!track)
        return;
    qCDebug(playerLog) << "video was turned off, selecting track" << *track;
    setProperty(QStringLiteral("vid"), *track);
}

void PlaybackEngine::setHdrVideoFacts(const HdrVideoFacts &facts)
{
    if (facts == m_hdrVideoFacts)
        return;
    m_hdrVideoFacts = facts;
    Q_EMIT hdrVideoFactsChanged();
}

void PlaybackEngine::clearVideoFacts()
{
    setHdrVideoFacts({});
    const bool hadSize = m_videoFacts.contains(QStringLiteral("videoWidth"))
                         || m_videoFacts.contains(QStringLiteral("videoHeight"));
    m_videoFacts.clear();
    if (hadSize)
        Q_EMIT videoSizeChanged();
}

// mpv tells a property only when its value changes: a file of the size of the one before brings no event, so the size is read once the file has loaded
void PlaybackEngine::readVideoSize()
{
    if (m_videoFacts.contains(QStringLiteral("videoWidth"))
        && m_videoFacts.contains(QStringLiteral("videoHeight")))
        return;
    const auto isSize = [](const QVariant &value) {
        return (value.typeId() == QMetaType::LongLong || value.typeId() == QMetaType::Int)
               && value.toLongLong() > 0;
    };
    const QVariant width = mpvProperty(QStringLiteral("dwidth"));
    const QVariant height = mpvProperty(QStringLiteral("dheight"));
    if (!isSize(width) || !isSize(height))
        return;
    m_videoFacts.insert(QStringLiteral("videoWidth"), width);
    m_videoFacts.insert(QStringLiteral("videoHeight"), height);
    Q_EMIT videoSizeChanged();
}

void PlaybackEngine::onEndFile(const QString &mpvReason)
{
    // The file the on_load hook refused ends with mpv's stop: for the session it is the stream failing
    const QString reason =
        std::exchange(m_loadRefused, false) ? QStringLiteral("error") : mpvReason;
    qCDebug(playerLog) << "end file:" << reason;
    clearVideoFacts();
    settleSeek();
    const bool eofish = reason == QLatin1String("eof");
    switch (m_session.state()) {
    case PlaybackSession::State::Playing:
    case PlaybackSession::State::Paused:
    case PlaybackSession::State::Buffering:
        // Only an error is a failure: a natural end and a stop not driven by stop() (an external mpv command) are the ordinary one-Stop path
        if (reason == QLatin1String("error")) {
            m_session.failed();
            break;
        }
        if (eofish && nearEnd()) {
            m_positionTicks = m_durationTicks;
            Q_EMIT positionChanged(m_positionTicks);
        }
        m_session.stop();
        break;
    case PlaybackSession::State::Opening:
        if (reason == QLatin1String("stop")) {
            // A stop not driven by stop() reached mpv before the stream produced a fileLoaded: an ordinary teardown, not a failure (no server session was ever opened)
            m_session.stop();
        } else {
            // The load never produced a stream: an opening failure, which the gate says must not reach the server as a stop report
            m_session.failed();
        }
        break;
    case PlaybackSession::State::Stopping:
        // A stop() drive was handed to mpv before this; the file is actually gone
        m_session.stopped();
        break;
    case PlaybackSession::State::Failed:
    case PlaybackSession::State::Idle:
        break;
    }
    if (m_session.state() == PlaybackSession::State::Stopping) {
        m_session.stopped();
    } else {
        settleFailure();
    }
    m_stopWatchdog.stop();
    Q_EMIT streamEnded(reason);
}
} // namespace Kinefin
