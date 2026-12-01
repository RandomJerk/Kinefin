// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "api/PlaybackReport.h"

#include <QJsonArray>

#include <algorithm>

namespace Kinefin {
std::optional<QJsonObject> playbackReportBody(const PlaybackReport &report)
{
    if (!isValidJellyfinId(report.itemId) || !isValidJellyfinId(report.mediaSourceId)
        || !isValidJellyfinId(report.playSessionId) || report.positionTicks < 0)
        return std::nullopt;
    QJsonObject body{{QStringLiteral("ItemId"), report.itemId},
                     {QStringLiteral("MediaSourceId"), report.mediaSourceId},
                     {QStringLiteral("PlaySessionId"), report.playSessionId},
                     {QStringLiteral("PositionTicks"), report.positionTicks}};
    if (report.audioStreamIndex && *report.audioStreamIndex >= 0)
        body.insert(QStringLiteral("AudioStreamIndex"), *report.audioStreamIndex);
    if (report.subtitleStreamIndex && *report.subtitleStreamIndex >= -1)
        body.insert(QStringLiteral("SubtitleStreamIndex"), *report.subtitleStreamIndex);
    // The server's scale ends at 100: a boosted level above it is reported as 100
    if (report.volumeLevel && *report.volumeLevel >= 0)
        body.insert(QStringLiteral("VolumeLevel"), std::min(*report.volumeLevel, 100));
    if (report.muted)
        body.insert(QStringLiteral("IsMuted"), *report.muted);
    if (!report.playlistItemId.isEmpty() && isValidJellyfinId(report.playlistItemId))
        body.insert(QStringLiteral("PlaylistItemId"), report.playlistItemId);
    if (report.repeatMode >= 0 && report.repeatMode <= 2) {
        const QStringList tokens{QStringLiteral("RepeatNone"), QStringLiteral("RepeatAll"),
                                 QStringLiteral("RepeatOne")};
        body.insert(QStringLiteral("RepeatMode"), tokens.at(report.repeatMode));
    }
    if (report.shuffle)
        body.insert(QStringLiteral("PlaybackOrder"),
                    *report.shuffle ? QStringLiteral("Shuffle") : QStringLiteral("Default"));
    if (!report.nowPlayingQueue.isEmpty()) {
        QJsonArray queue;
        for (const QString &id : report.nowPlayingQueue) {
            if (!isValidJellyfinId(id) || queue.size() == 500)
                break;
            queue.append(QJsonObject{{QStringLiteral("Id"), id}});
        }
        if (!queue.isEmpty())
            body.insert(QStringLiteral("NowPlayingQueue"), queue);
    }
    if (report.kind == PlaybackReport::Kind::Stopped) {
        body.insert(QStringLiteral("Failed"), report.failed);
        return body;
    }
    body.insert(QStringLiteral("IsPaused"), report.isPaused);
    body.insert(QStringLiteral("CanSeek"), report.canSeek);
    // DirectStream is never reported: the media source selection never picks it
    body.insert(QStringLiteral("PlayMethod"), report.method == PlaybackSource::Method::Direct
                                                  ? QStringLiteral("DirectPlay")
                                                  : QStringLiteral("Transcode"));
    return body;
}

const QStringList &supportedGeneralCommands()
{
    // PlayState, Play and PlayNext name the Playstate and Play messages, which arrive as their own types. Every name must be one the server's GeneralCommandType knows: 12.4 answers 400 to a Capabilities body with a single unknown name and the session is left without commands
    static const QStringList commands{QStringLiteral("MoveUp"),
                                      QStringLiteral("MoveDown"),
                                      QStringLiteral("MoveLeft"),
                                      QStringLiteral("MoveRight"),
                                      QStringLiteral("Select"),
                                      QStringLiteral("Back"),
                                      QStringLiteral("GoHome"),
                                      QStringLiteral("VolumeUp"),
                                      QStringLiteral("VolumeDown"),
                                      QStringLiteral("Mute"),
                                      QStringLiteral("Unmute"),
                                      QStringLiteral("ToggleMute"),
                                      QStringLiteral("SetVolume"),
                                      QStringLiteral("SetAudioStreamIndex"),
                                      QStringLiteral("SetSubtitleStreamIndex"),
                                      QStringLiteral("SetMaxStreamingBitrate"),
                                      QStringLiteral("ToggleFullscreen"),
                                      QStringLiteral("SetRepeatMode"),
                                      QStringLiteral("SetShuffleQueue"),
                                      QStringLiteral("DisplayMessage"),
                                      QStringLiteral("PlayState"),
                                      QStringLiteral("Play"),
                                      QStringLiteral("PlayNext")};
    return commands;
}

QJsonObject clientCapabilitiesBody(bool mediaControlSupported)
{
    return {{QStringLiteral("PlayableMediaTypes"), QJsonArray{QStringLiteral("Video")}},
            {QStringLiteral("SupportedCommands"),
             mediaControlSupported ? QJsonArray::fromStringList(supportedGeneralCommands())
                                   : QJsonArray()},
            {QStringLiteral("SupportsMediaControl"), mediaControlSupported},
            {QStringLiteral("SupportsPersistentIdentifier"), true}};
}
} // namespace Kinefin
