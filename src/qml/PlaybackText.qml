// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma Singleton
import QtQuick
import org.kde.ki18n

// The words of a playback's facts, the same in the player's own panel and in the information of another session
QtObject {
    function number(value, digits) {
        return Number(value).toLocaleString(Qt.locale(), "f", digits);
    }
    function withDetail(value, detail) {
        return KI18n.i18nc("@item:intext a value with its detail in brackets", "%1 (%2)", value, detail);
    }
    function megabits(bitsPerSecond) {
        return KI18n.i18nc("@item:intext bitrate", "%1 Mbps", number(bitsPerSecond / 1000000, 1));
    }
    function methodText(method) {
        switch (method) {
        case "Direct":
        case "DirectPlay": return KI18n.i18nc("@item:intext how the item plays", "Direct Play");
        case "DirectStream": return KI18n.i18nc("@item:intext how the item plays: the server repackages the file without converting it", "Direct Stream");
        case "Transcode": return KI18n.i18nc("@item:intext how the item plays", "Transcoding");
        case "Local": return KI18n.i18nc("@item:intext how the item plays: a downloaded file on this device", "Local File");
        default: return "";
        }
    }
    // The sentence of a reason the server gives for transcoding, empty for a name this app does not know
    function reasonText(name) {
        switch (name) {
        case "ContainerNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The container is not supported");
        case "VideoCodecNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video codec is not supported");
        case "AudioCodecNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The audio codec is not supported");
        case "SubtitleCodecNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The subtitle codec is not supported");
        case "AudioIsExternal": return KI18n.i18nc("@item:intext transcoding reason", "The audio is in an external file");
        case "SecondaryAudioNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "Secondary audio is not supported");
        case "VideoProfileNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video profile is not supported");
        case "VideoLevelNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video level is not supported");
        case "VideoResolutionNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video resolution is not supported");
        case "VideoBitDepthNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video bit depth is not supported");
        case "VideoFramerateNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video frame rate is not supported");
        case "RefFramesNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The number of reference frames is not supported");
        case "AnamorphicVideoNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "Anamorphic video is not supported");
        case "InterlacedVideoNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "Interlaced video is not supported");
        case "AudioChannelsNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The number of audio channels is not supported");
        case "AudioProfileNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The audio profile is not supported");
        case "AudioSampleRateNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The audio sample rate is not supported");
        case "AudioBitDepthNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The audio bit depth is not supported");
        case "ContainerBitrateExceedsLimit": return KI18n.i18nc("@item:intext transcoding reason", "The container bitrate exceeds the limit");
        case "VideoBitrateNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video bitrate is not supported");
        case "AudioBitrateNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The audio bitrate is not supported");
        case "UnknownVideoStreamInfo": return KI18n.i18nc("@item:intext transcoding reason", "The video stream information is unknown");
        case "UnknownAudioStreamInfo": return KI18n.i18nc("@item:intext transcoding reason", "The audio stream information is unknown");
        case "DirectPlayError": return KI18n.i18nc("@item:intext transcoding reason", "Direct Play failed");
        case "VideoRangeTypeNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video range type is not supported");
        case "VideoCodecTagNotSupported": return KI18n.i18nc("@item:intext transcoding reason", "The video codec tag is not supported");
        case "StreamCountExceedsLimit": return KI18n.i18nc("@item:intext transcoding reason", "The number of streams exceeds the limit");
        default: return "";
        }
    }
}
