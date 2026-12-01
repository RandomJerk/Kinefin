// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "player/PlayerSettings.h"

#include "player/PlaybackEngine.h"
#include "settings/ClientSettings.h"

#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QScreen>
#include <QVariant>
#include <QWindow>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <utility>

namespace Kinefin {
namespace {
QString mpvBool(bool enabled)
{
    return enabled ? QStringLiteral("yes") : QStringLiteral("no");
}
} // namespace

PlayerSettings::PlayerSettings(ClientSettings &settings, PlaybackEngine &engine, QObject *parent)
    : QObject(parent), m_settings(settings), m_engine(engine)
{
    connect(
        &settings, &ClientSettings::valueChanged, this,
        [this](const QString &section, const QString &key) {
            // Night mode rebuilds only the audio chain, the volume boost sets only `volume-max` and HDR output is read by the HDR path alone: a full apply would reset the speed the user chose while playing
            if ((section == QLatin1String("audio")
                 && (key == QLatin1String("night_mode") || key == QLatin1String("volume_boost")))
                || (section == QLatin1String("video") && key == QLatin1String("hdr_output")))
                return;
            if (section == QLatin1String("audio") || section == QLatin1String("video")
                || section == QLatin1String("subtitles") || section == QLatin1String("other"))
                apply();
        });
    connect(&settings, &ClientSettings::valueChanged, this,
            [this](const QString &section, const QString &key) {
                if (section != QLatin1String("audio") || key != QLatin1String("night_mode")
                    || !m_engine.isInitialized())
                    return;
                applyAudioChain();
                applyOverrides({QStringLiteral("af"), QStringLiteral("audio-spdif")});
            });
    connect(&settings, &ClientSettings::valueChanged, this,
            [this](const QString &section, const QString &key) {
                if (section != QLatin1String("audio") || key != QLatin1String("volume_boost")
                    || !m_engine.isInitialized())
                    return;
                applyVolumeMax();
                applyOverrides({QStringLiteral("volume-max")});
            });
    // Only what the TLS options decide, as followRate() does for the rate: a full apply would reset what the user changed while playing
    const auto followTls = [this] {
        if (!m_engine.isInitialized())
            return;
        applyTls();
        applyOverrides({QStringLiteral("tls-verify"), QStringLiteral("tls-ca-file")});
    };
    connect(&settings, &ClientSettings::certificateErrorsIgnoredChanged, this, followTls);
    connect(&settings, &ClientSettings::valueChanged, this,
            [followTls](const QString &section, const QString &key) {
                if (section == QLatin1String("main")
                    && key == QLatin1String("autodetectCertBundle"))
                    followTls();
            });
}

bool PlayerSettings::audioDeviceChosen(const QString &wanted)
{
    return !wanted.isEmpty() && wanted != QLatin1String("auto");
}

QString PlayerSettings::availableAudioDevice(const QString &wanted, const QVariantList &devices)
{
    if (!audioDeviceChosen(wanted))
        return QStringLiteral("auto");
    const bool available =
        devices.isEmpty()
        || std::any_of(devices.cbegin(), devices.cend(), [&wanted](const QVariant &entry) {
               return entry.toMap().value(QStringLiteral("name")).toString() == wanted;
           });
    if (available)
        return wanted;
    qCWarning(playerLog) << "Audio device" << wanted << "is not listed by mpv, playing on auto";
    return QStringLiteral("auto");
}

QString PlayerSettings::hwdecValue(const QString &setting)
{
    return setting == QLatin1String("disabled") ? QStringLiteral("no")
           : setting == QLatin1String("copy")   ? QStringLiteral("auto-copy")
                                                : QStringLiteral("auto");
}

QStringList PlayerSettings::certBundleCandidates()
{
    return {QStringLiteral("/etc/ssl/certs/ca-certificates.crt"),
            QStringLiteral("/etc/pki/tls/certs/ca-bundle.crt"),
            QStringLiteral("/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"),
            QStringLiteral("/etc/ssl/ca-bundle.pem"), QStringLiteral("/etc/ssl/cert.pem")};
}

QString PlayerSettings::detectCertBundle(const QStringList &candidates)
{
    for (const QString &path : candidates) {
        const QFileInfo info(path);
        if (info.isFile() && info.isReadable())
            return path;
    }
    return {};
}

bool PlayerSettings::tlsVerify() const
{
    return !m_settings.certificateErrorsIgnored();
}

QString PlayerSettings::tlsCaFile() const
{
    const bool autodetect =
        m_settings.value(QStringLiteral("main"), QStringLiteral("autodetectCertBundle")).toBool();
    return autodetect ? detectCertBundle(certBundleCandidates()) : QString();
}

void PlayerSettings::applyTls()
{
    m_engine.setMpvProperty(QStringLiteral("tls-verify"), mpvBool(tlsVerify()));
    const QString bundle = tlsCaFile();
    // Without a bundle mpv and FFmpeg use their own defaults. An empty string is a path to mpv, not "unset": a bundle set earlier in the session stays until the next start (it is the system's own)
    if (!bundle.isEmpty())
        m_engine.setMpvProperty(QStringLiteral("tls-ca-file"), bundle);
}

void PlayerSettings::setWindow(QWindow *window)
{
    disconnect(m_windowConnection);
    m_window = window;
    if (window)
        m_windowConnection =
            connect(window, &QWindow::screenChanged, this, [this](QScreen *screen) {
                followScreen(screen);
                followRate();
            });
    followScreen(window ? window->screen() : nullptr);
    followRate();
}

void PlayerSettings::followScreen(QScreen *screen)
{
    disconnect(m_screenConnection);
    m_screen = screen;
    if (screen)
        m_screenConnection =
            connect(screen, &QScreen::refreshRateChanged, this, [this] { followRate(); });
}

// Only what the rate decides: a full apply would also reset what the user changed while playing, such as the speed
void PlayerSettings::followRate()
{
    if (!m_engine.isInitialized())
        return;
    applyDisplayRate();
    applyOverrides({QStringLiteral("display-fps-override"), QStringLiteral("audio-delay")});
}

qreal PlayerSettings::displayRate() const
{
    const QScreen *screen = m_screen ? m_screen.data() : QGuiApplication::primaryScreen();
    return screen ? screen->refreshRate() : 0;
}

void PlayerSettings::apply()
{
    if (!m_engine.isInitialized())
        return;
    // A default that mpv.conf may replace: with mpv's 50 ms the render call sleeps the thread that draws the interface too until the frame is due, and a scroll beside a playing video loses frames; a render of more than 10 ms (heavy shaders) then shows its frame late
    m_engine.setMpvProperty(QStringLiteral("video-timing-offset"), 0.01);
    applyConfFile();
    applyAudio();
    applyVideo();
    applySubtitles();
    applyTls();
    applyOverrides(); // intentionally last; same precedence as the web client
    if (m_hdrTarget)
        applyHdrTarget();
}

void PlayerSettings::applyAudio()
{
    const auto v = [this](const char *key) {
        return m_settings.value(QStringLiteral("audio"), QString::fromLatin1(key));
    };
    const QString type = v("devicetype").toString();
    m_engine.setMpvProperty(QStringLiteral("audio-exclusive"), mpvBool(v("exclusive").toBool()));
    const QString device = v("device").toString();
    m_engine.setMpvProperty(
        QStringLiteral("audio-device"),
        availableAudioDevice(
            device, audioDeviceChosen(device)
                        ? m_engine.mpvProperty(QStringLiteral("audio-device-list")).toList()
                        : QVariantList()));
    const bool normalize = v("normalize").toBool();
    m_engine.setMpvProperty(QStringLiteral("audio-normalize-downmix"), mpvBool(normalize));
    // Not a setting: a constant kept for parity with upstream's downmix
    m_engine.setMpvProperty(QStringLiteral("audio-swresample-o"),
                            QStringLiteral("surround_mix_level=1"));
    applyVolumeMax();
    m_engine.setMpvProperty(QStringLiteral("audio-channels"), type == QLatin1String("spdif")
                                                                  ? QStringLiteral("2.0")
                                                                  : v("channels").toString());
    applyAudioChain();
}

int PlayerSettings::volumeMax() const
{
    return m_settings.value(QStringLiteral("audio"), QStringLiteral("volume_boost")).toBool()
               ? BoostedVolumeMax
               : NormalVolumeMax;
}

// The player's slider and keys stop at the same limit (PlayerController::maxVolume)
void PlayerSettings::applyVolumeMax()
{
    m_engine.setMpvProperty(QStringLiteral("volume-max"), volumeMax());
}

QStringList PlayerSettings::passthroughCodecs() const
{
    const auto v = [this](const char *key) {
        return m_settings.value(QStringLiteral("audio"), QString::fromLatin1(key));
    };
    const QString type = v("devicetype").toString();
    QStringList codecs;
    if (type == QLatin1String("basic"))
        return codecs;
    for (const char *codec : {"ac3", "dts", "eac3", "truehd"}) {
        if ((type == QLatin1String("hdmi") || QString::fromLatin1(codec) == QLatin1String("ac3")
             || QString::fromLatin1(codec) == QLatin1String("dts"))
            && v(QByteArray("passthrough.").append(codec).constData()).toBool()) {
            codecs.append(QString::fromLatin1(codec));
        }
    }
    if (type == QLatin1String("hdmi") && v("passthrough.dts-hd").toBool()) {
        codecs.removeAll(QStringLiteral("dts"));
        codecs.append(QStringLiteral("dts-hd"));
    }
    return codecs;
}

bool PlayerSettings::passthroughConfigured() const
{
    return !passthroughCodecs().isEmpty();
}

void PlayerSettings::applyAudioChain()
{
    const auto v = [this](const char *key) {
        return m_settings.value(QStringLiteral("audio"), QString::fromLatin1(key));
    };
    const bool night = v("night_mode").toBool();
    // A filter cannot act on a bitstream: night mode decodes every passthrough codec (the settings keep their values)
    m_engine.setMpvProperty(QStringLiteral("audio-spdif"),
                            night ? QString() : passthroughCodecs().join(QLatin1Char(',')));
    // `af add` appends: the night filter runs before the AC-3 re-encoder
    m_engine.mpvCommand({QStringLiteral("af"), QStringLiteral("remove"), QStringLiteral("@night")});
    m_engine.mpvCommand({QStringLiteral("af"), QStringLiteral("remove"), QStringLiteral("@ac3")});
    // dynaudnorm rather than loudnorm (its dynamic mode upsamples to 192 kHz and buffers 3 s) or acompressor, which stays the fallback if dynaudnorm proves too slow
    if (night)
        m_engine.mpvCommand({QStringLiteral("af"), QStringLiteral("add"),
                             QStringLiteral("@night:lavfi-dynaudnorm=f=200:g=11:p=0.25:m=3")});
    if (v("devicetype").toString() == QLatin1String("spdif") && v("passthrough.ac3").toBool())
        m_engine.mpvCommand(
            {QStringLiteral("af"), QStringLiteral("add"), QStringLiteral("@ac3:lavcac3enc")});
}

void PlayerSettings::applyVideo()
{
    const auto v = [this](const char *key) {
        return m_settings.value(QStringLiteral("video"), QString::fromLatin1(key));
    };
    m_engine.setMpvProperty(QStringLiteral("hwdec"), hwdecValue(v("hardwareDecoding").toString()));
    m_engine.setMpvProperty(QStringLiteral("deinterlace"), mpvBool(v("deinterlace").toBool()));
    const QString forcedVo = v("debug.force_vo").toString().trimmed();
    if (!forcedVo.isEmpty())
        m_engine.setMpvProperty(QStringLiteral("vo"), forcedVo);
    m_engine.setMpvProperty(QStringLiteral("video-sync"), v("sync_mode").toString());
    m_engine.setMpvProperty(QStringLiteral("demuxer-max-bytes"),
                            QString(QString::number(v("cache").toInt()) + QStringLiteral("MiB")));
    if (!m_speedHeld)
        m_engine.setMpvProperty(QStringLiteral("speed"), v("default_playback_speed").toDouble());
    applyAspect();
    applyDisplayRate();
}

QString PlayerSettings::aspectMode() const
{
    if (!m_aspectOverride.isEmpty())
        return m_aspectOverride;
    const QString aspect =
        m_settings.value(QStringLiteral("video"), QStringLiteral("aspect")).toString();
    return aspect == QLatin1String("custom") || isAspectMode(aspect) ? aspect
                                                                     : QStringLiteral("normal");
}

bool PlayerSettings::isAspectMode(const QString &mode)
{
    static const QStringList modes{QStringLiteral("normal"),
                                   QStringLiteral("zoom"),
                                   QStringLiteral("force_4_3"),
                                   QStringLiteral("force_16_9"),
                                   QStringLiteral("force_16_9_if_4_3"),
                                   QStringLiteral("stretch"),
                                   QStringLiteral("noscaling")};
    return modes.contains(mode);
}

void PlayerSettings::setAspectOverride(const QString &mode)
{
    const QString wanted = isAspectMode(mode) ? mode : QString();
    if (wanted == m_aspectOverride)
        return;
    m_aspectOverride = wanted;
    if (!m_engine.isInitialized())
        return;
    reapplyAspect(true);
}

void PlayerSettings::applyLoadedAspect()
{
    // Only this mode depends on the decoded picture, which exists once the file is loaded
    if (!m_engine.isInitialized() || aspectMode() != QLatin1String("force_16_9_if_4_3"))
        return;
    reapplyAspect(false);
}

void PlayerSettings::reapplyAspect(bool reset)
{
    // Only the aspect properties: a full apply would also reset what the user changed while playing, such as the speed
    applyAspect(reset);
    applyOverrides({QStringLiteral("panscan"), QStringLiteral("video-aspect-override"),
                    QStringLiteral("keepaspect"), QStringLiteral("video-unscaled")});
}

void PlayerSettings::applyAspect(bool reset)
{
    const QString aspect = aspectMode();
    const bool custom = aspect == QLatin1String("custom");
    // Custom leaves mpv alone, unless a choice made for this playback has to be undone
    if (custom && !reset)
        return;
    m_engine.setMpvProperty(QStringLiteral("panscan"), 0.0);
    m_engine.setMpvProperty(QStringLiteral("video-aspect-override"), QStringLiteral("no"));
    m_engine.setMpvProperty(QStringLiteral("keepaspect"), QStringLiteral("yes"));
    m_engine.setMpvProperty(QStringLiteral("video-unscaled"), QStringLiteral("no"));
    if (custom)
        return;
    if (aspect == QLatin1String("zoom"))
        m_engine.setMpvProperty(QStringLiteral("panscan"), 1.0);
    else if (aspect == QLatin1String("force_4_3"))
        m_engine.setMpvProperty(QStringLiteral("video-aspect-override"), QStringLiteral("4:3"));
    else if (aspect == QLatin1String("force_16_9"))
        m_engine.setMpvProperty(QStringLiteral("video-aspect-override"), QStringLiteral("16:9"));
    else if (aspect == QLatin1String("force_16_9_if_4_3")) {
        const QVariantMap decoded =
            m_engine.mpvProperty(QStringLiteral("video-dec-params")).toMap();
        // A tolerance of 0.1 around 4/3, upstream's
        if (std::abs(decoded.value(QStringLiteral("aspect")).toDouble() - 4.0 / 3) <= 0.1)
            m_engine.setMpvProperty(QStringLiteral("video-aspect-override"),
                                    QStringLiteral("16:9"));
    } else if (aspect == QLatin1String("stretch"))
        m_engine.setMpvProperty(QStringLiteral("keepaspect"), QStringLiteral("no"));
    else if (aspect == QLatin1String("noscaling"))
        m_engine.setMpvProperty(QStringLiteral("video-unscaled"), QStringLiteral("yes"));
}

void PlayerSettings::applyDisplayRate()
{
    const double refresh = displayRate();
    // 0 lets mpv measure the rate itself, and clears the value of a previous screen
    m_engine.setMpvProperty(QStringLiteral("display-fps-override"),
                            refresh > 20.0 && refresh < 500.0 ? refresh : 0.0);
    const char *bucket = "normal";
    for (int fps : {24, 25, 50}) {
        if (std::abs(refresh - fps) <= 0.5) {
            bucket = fps == 24 ? "24hz" : fps == 25 ? "25hz" : "50hz";
            break;
        }
    }
    const QByteArray key = QByteArray("audio_delay.").append(bucket);
    const int delay = m_settings.value(QStringLiteral("video"), QString::fromLatin1(key)).toInt();
    m_engine.setMpvProperty(QStringLiteral("audio-delay"), delay / 1000.0 + m_audioOffset);
}

QList<std::pair<QString, QVariant>> PlayerSettings::subtitleProperties() const
{
    const auto v = [this](const char *key) {
        return m_settings.value(QStringLiteral("subtitles"), QString::fromLatin1(key));
    };
    QList<std::pair<QString, QVariant>> properties;
    properties.append({QStringLiteral("sub-ass-style-overrides"),
                       QString(QStringLiteral("ScaledBorderAndShadow=")
                               + mpvBool(v("ass_scale_border_and_shadow").toBool()))});
    properties.append({QStringLiteral("sub-ass-override"), v("ass_style_override").toString()});
    const int size = v("size").toInt();
    // The size setting is relative to 32, upstream's constant
    const double scale = size > 0 ? size / 32.0 : 1.0;
    properties.append({QStringLiteral("sub-scale"), scale});
    // Unknown to 0.41, where `sub-scale` covers both; 0.42 sizes the second subtitle alone
    properties.append({QStringLiteral("secondary-sub-scale"), scale});
    for (const auto &pair : {std::pair{"font", "sub-font"},
                             {"color", "sub-color"},
                             {"border_color", "sub-border-color"}}) {
        const QString value = v(pair.first).toString();
        if (!value.isEmpty())
            properties.append({QString::fromLatin1(pair.second), value});
    }
    const int border = v("border_size").toInt();
    if (border >= 0)
        properties.append({QStringLiteral("sub-border-size"), border});
    const QString bg = v("background_color").toString();
    const QString alpha = v("background_transparency").toString();
    // mpv reads #AARRGGBB: the alpha goes in right after the #
    if (QRegularExpression(QStringLiteral("^#[0-9a-fA-F]{6}$")).match(bg).hasMatch()
        && QRegularExpression(QStringLiteral("^[0-9a-fA-F]{2}$")).match(alpha).hasMatch())
        properties.append(
            {QStringLiteral("sub-back-color"), QString(QStringLiteral("#") + alpha + bg.mid(1))});
    const QStringList placement = v("placement").toString().split(QLatin1Char(','));
    const QString align = placement.value(0).trimmed().toLower();
    if (align == QLatin1String("left") || align == QLatin1String("center")
        || align == QLatin1String("right"))
        properties.append({QStringLiteral("sub-align-x"), align});
    const QString vertical = placement.value(1, align).trimmed().toLower();
    if (vertical == QLatin1String("top") || vertical == QLatin1String("bottom")) {
        // Upstream's values: 100 is the bottom edge of the sub-pos scale and 10 sits near the top
        properties.append({QStringLiteral("sub-pos"), vertical == QLatin1String("top") ? 10 : 100});
        // The second subtitle takes the opposite edge, at the top by default
        properties.append(
            {QStringLiteral("secondary-sub-pos"), vertical == QLatin1String("top") ? 100 : 0});
    }
    properties.append({QStringLiteral("sub-delay"), m_subtitleOffset});
    properties.append({QStringLiteral("secondary-sub-delay"), m_subtitleOffset});
    return properties;
}

void PlayerSettings::applySubtitles()
{
    for (const auto &[name, value] : subtitleProperties())
        m_engine.setMpvProperty(name, value);
}

void PlayerSettings::applyEntry(const MpvConfEntry &entry)
{
    if (entry.listOperation.isEmpty())
        m_engine.setMpvProperty(entry.name, entry.value);
    else
        m_engine.mpvCommand(
            {QStringLiteral("change-list"), entry.name, entry.listOperation, entry.value});
}

void PlayerSettings::applyConfFile(const QStringList &only)
{
    const MpvConf conf = m_settings.readMpvConf();
    if (only.isEmpty()) {
        for (const MpvConfProblem &problem : conf.problems) {
            if (problem.line == 0)
                qCWarning(playerLog) << "mpv.conf is not read: it is not a regular file, cannot be "
                                        "opened or is too large";
            else
                qCWarning(playerLog)
                    << "mpv.conf line" << problem.line << problem.name << "is not applied";
        }
    }
    for (const MpvConfEntry &entry : conf.entries) {
        if (only.isEmpty() || only.contains(entry.name))
            applyEntry(entry);
    }
}

void PlayerSettings::applyOverrides(const QStringList &only)
{
    const QString conf =
        m_settings.value(QStringLiteral("other"), QStringLiteral("other_conf")).toString();
    const MpvConf parsed = parseMpvConf(conf);
    // The whole setting is re-applied when a setting changes and parts of it for single options: only the whole round says what is wrong
    if (only.isEmpty()) {
        for (const MpvConfProblem &problem : parsed.problems)
            qCWarning(playerLog) << "Manual MPV Configuration line" << problem.line << problem.name
                                 << "is not applied";
    }
    for (const MpvConfEntry &entry : parsed.entries) {
        if (only.isEmpty() || only.contains(entry.name))
            applyEntry(entry);
    }
}

void PlayerSettings::setHdrTarget(std::optional<int> peak)
{
    if (peak == m_hdrTarget)
        return;
    m_hdrTarget = peak;
    if (m_engine.isInitialized())
        applyHdrTarget();
}

void PlayerSettings::applyHdrTarget()
{
    if (m_hdrTarget) {
        m_engine.setMpvProperty(QStringLiteral("target-trc"), QStringLiteral("pq"));
        m_engine.setMpvProperty(QStringLiteral("target-prim"), QStringLiteral("bt.2020"));
        m_engine.setMpvProperty(QStringLiteral("target-peak"), QString::number(*m_hdrTarget));
        return;
    }
    const QStringList names{QStringLiteral("target-trc"), QStringLiteral("target-prim"),
                            QStringLiteral("target-peak")};
    for (const QString &name : names)
        m_engine.setMpvProperty(name, QStringLiteral("auto"));
    applyConfFile(names);
    applyOverrides(names);
}

void PlayerSettings::setAudioOffset(double seconds)
{
    m_audioOffset = qBound(-10.0, seconds, 10.0);
    // The offset the user set while playing wins over mpv.conf, and nothing else is reset
    applyDisplayRate();
}
void PlayerSettings::setSubtitleOffset(double seconds)
{
    m_subtitleOffset = qBound(-10.0, seconds, 10.0);
    m_engine.setMpvProperty(QStringLiteral("sub-delay"), m_subtitleOffset);
    // One delay for both, as in jellyfin-web
    m_engine.setMpvProperty(QStringLiteral("secondary-sub-delay"), m_subtitleOffset);
}
} // namespace Kinefin
