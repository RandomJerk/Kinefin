// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// How the item plays, what the server transcodes and what the file is, over the video
Rectangle {
    id: overlay
    objectName: "playbackInfoOverlay"
    required property var player
    // The video item's size in pixels
    property size playerSize: Qt.size(0, 0)
    // The shell's HdrOutput, whose status text is the live "HDR output" row; the row is left out without it
    property var hdrOutput: null
    readonly property string hdrText: overlay.hdrOutput?.statusText ?? ""
    // The panel scrolls when its rows are taller than this
    property real maximumHeight: Kirigami.Units.gridUnit * 40
    // The last answer of the player's playbackInfo()
    property var info: ({})
    property string encodedInfo
    readonly property var sections: overlay.buildSections(overlay.info)
    // The size of the player and of the video in pixels, kept out of the sections so a resize changes one label and rebuilds no rows
    readonly property string sizesText: overlay.buildSizes(overlay.info, overlay.playerSize)
    signal closeRequested()

    implicitHeight: flick.contentHeight + Kirigami.Units.largeSpacing * 2
    height: Math.max(0, Math.min(implicitHeight, maximumHeight))
    radius: Kirigami.Units.smallSpacing
    color: Qt.alpha(Kirigami.Theme.backgroundColor, 0.85)
    Kirigami.Theme.colorSet: Kirigami.Theme.Window
    Kirigami.Theme.inherit: false
    Accessible.role: Accessible.Pane
    Accessible.name: KI18n.i18nc("@title:window accessible name of the panel", "Playback Info")

    // The rows are rebuilt only when the answer changed, and the scroll position stays through it
    function refresh() {
        const answer = overlay.player.playbackInfo();
        const encoded = JSON.stringify(answer);
        if (encoded === overlay.encodedInfo)
            return;
        overlay.encodedInfo = encoded;
        const scrolled = flick.contentY;
        overlay.info = answer;
        flick.contentY = scrolled;
    }
    Timer {
        objectName: "playbackInfoTimer"
        interval: 1000
        repeat: true
        running: overlay.visible
        triggeredOnStart: true
        onTriggered: overlay.refresh()
    }

    function present(value) {
        return value !== undefined && value !== null && String(value).length > 0;
    }
    // The decimals a value needs, up to three
    function fractionDigits(value) {
        for (let digits = 0; digits < 3; ++digits) {
            if (Math.abs(value - Number(value.toFixed(digits))) < 0.0005)
                return digits;
        }
        return 3;
    }
    function sizeText(bytes) {
        const mebibyte = 1024 * 1024;
        if (bytes >= 1024 * mebibyte)
            return KI18n.i18nc("@item:intext file size", "%1 GiB", PlaybackText.number(bytes / (1024 * mebibyte), 2));
        return KI18n.i18nc("@item:intext file size", "%1 MiB", PlaybackText.number(bytes / mebibyte, 1));
    }

    function buildSizes(info, playerSize) {
        const playerPixels = playerSize.width > 0 && playerSize.height > 0 ? playerSize.width + "×" + playerSize.height : "";
        const videoPixels = Number(info.videoWidth) > 0 && Number(info.videoHeight) > 0 ? info.videoWidth + "×" + info.videoHeight : "";
        return playerPixels.length > 0 && videoPixels.length > 0 ? KI18n.i18nc("@item:intext the size of the player, then the size of the video", "%1 / %2", playerPixels, videoPixels) : playerPixels + videoPixels;
    }

    // The sections of the panel, each with its rows (key, label, text); a row or a section with nothing to show is left out, and a live row takes its text from a property of its own
    function buildSections(info) {
        const sections = [];
        // Nothing is known while the item opens or restarts
        if (Object.keys(info).length === 0)
            return sections;
        const addSection = (key, title, rows) => {
            const shown = rows.filter(row => row.text.length > 0 || row.live === true);
            if (shown.length > 0)
                sections.push({ key: key, title: title, rows: shown });
        };
        const row = (key, label, parts) => ({ key: key, label: label, text: parts.filter(part => part.length > 0).join(" · ") });
        const text = value => overlay.present(value) ? String(value) : "";
        const positive = value => Number(value) > 0;

        const method = PlaybackText.methodText(info.playMethod);
        const stream = overlay.present(info.streamType) && overlay.present(info.protocol) ? PlaybackText.withDetail(info.streamType, info.protocol) : text(info.streamType) + text(info.protocol);
        const hwdec = text(info.hwdec);
        addSection("playback", KI18n.i18nc("@title:group", "Playback Info"), [
            row("player", KI18n.i18nc("@label", "Player"), [method.length > 0 ? PlaybackText.withDetail("mpv", method) : "mpv"]),
            row("streamType", KI18n.i18nc("@label", "Stream type"), [stream]),
            { key: "sizes", label: KI18n.i18nc("@label", "Player sizes"), text: "", live: true },
            row("hwdec", KI18n.i18nc("@label", "Hardware decoding"), [hwdec === "no" ? KI18n.i18nc("@item:intext hardware decoding is off", "Off") : hwdec]),
            { key: "hdrOutput", label: KI18n.i18nc("@label", "HDR output"), text: "", live: true },
            row("dropped", KI18n.i18nc("@label", "Frames dropped"), [overlay.present(info.droppedFrames) ? PlaybackText.number(info.droppedFrames, 0) : ""]),
            row("decoderDropped", KI18n.i18nc("@label", "Frames dropped by the decoder"), [overlay.present(info.decoderDroppedFrames) ? PlaybackText.number(info.decoderDroppedFrames, 0) : ""])
        ]);

        if (info.playMethod === "Transcode") {
            const reasons = Array.from(info.transcodeReasons ?? []).map(name => PlaybackText.reasonText(String(name))).filter(sentence => sentence.length > 0);
            addSection("transcoding", KI18n.i18nc("@title:group", "Transcoding Info"), [
                { key: "targetCodecs", label: KI18n.i18nc("@label", "Target codecs"), text: [text(info.targetVideoCodec), text(info.targetAudioCodec)].filter(codec => codec.length > 0).join(", ") },
                { key: "reasons", label: KI18n.i18nc("@label", "Reasons"), text: reasons.join("\n") }
            ]);
        }

        addSection("media", KI18n.i18nc("@title:group", "Original Media Info"), [
            row("container", KI18n.i18nc("@label", "Container"), [text(info.container), positive(info.sizeBytes) ? overlay.sizeText(Number(info.sizeBytes)) : "", positive(info.bitrate) ? PlaybackText.megabits(Number(info.bitrate)) : ""]),
            row("videoCodec", KI18n.i18nc("@label", "Video codec"), [text(info.videoCodec)]),
            row("videoAttributes", KI18n.i18nc("@label", "Video attributes"), [
                text(info.videoProfile),
                overlay.present(info.videoLevel) ? KI18n.i18nc("@item:intext video level", "Lv %1", info.videoLevel) : "",
                positive(info.videoBitrate) ? PlaybackText.megabits(Number(info.videoBitrate)) : "",
                positive(info.videoFps) ? KI18n.i18nc("@item:intext frames per second", "%1 fps", PlaybackText.number(info.videoFps, overlay.fractionDigits(Number(info.videoFps)))) : ""
            ]),
            row("videoBitDepth", KI18n.i18nc("@label", "Video bit depth"), [
                positive(info.videoBitDepth) ? KI18n.i18nc("@item:intext bits per colour channel", "%1 bit", PlaybackText.number(info.videoBitDepth, 0)) : "",
                text(info.videoPixelFormat),
                text(info.videoRange)
            ]),
            row("videoColors", KI18n.i18nc("@label", "Video colors"), [text(info.colorSpace), text(info.colorPrimaries), text(info.colorTransfer)]),
            row("audioCodec", KI18n.i18nc("@label", "Audio codec"), [text(info.audioCodec)]),
            row("audioAttributes", KI18n.i18nc("@label", "Audio attributes"), [
                positive(info.audioChannels) ? KI18n.i18nc("@item:intext number of audio channels", "%1 Ch", PlaybackText.number(info.audioChannels, 0)) : "",
                positive(info.audioBitrate) ? KI18n.i18nc("@item:intext audio bitrate", "%1 kbps", PlaybackText.number(Number(info.audioBitrate) / 1000, 0)) : "",
                positive(info.audioSampleRate) ? KI18n.i18nc("@item:intext audio sample rate", "%1 Hz", PlaybackText.number(info.audioSampleRate, 0)) : ""
            ])
        ]);
        return sections;
    }

    // A click on the panel, beside its controls, is not a click on the video
    MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }
    Flickable {
        id: flick
        anchors.fill: parent
        anchors.margins: Kirigami.Units.largeSpacing
        contentWidth: width
        contentHeight: column.implicitHeight
        clip: true
        boundsBehavior: Flickable.StopAtBounds
        // Reached with Tab, like the bars' controls, and only while the rows overflow: the player keeps the keys until then. An item that has the focus cannot stop taking Tab (Qt warns), so it lets go of it once the focus has left
        activeFocusOnTab: scrollable || activeFocus
        Accessible.role: Accessible.Pane
        Accessible.name: overlay.Accessible.name
        Controls.ScrollBar.vertical: Controls.ScrollBar {
            id: scrollBar
        }

        readonly property bool scrollable: contentHeight > height
        readonly property real lineStep: Kirigami.Units.gridUnit * 2
        function scrollBy(distance) {
            contentY = Math.max(0, Math.min(contentHeight - height, contentY + distance));
        }
        // The keys scroll a panel that overflows; otherwise they go on to the player (Up and Down seek, Page Up and Page Down change the chapter)
        Keys.onPressed: event => {
            if (!scrollable || event.modifiers !== Qt.NoModifier)
                return;
            switch (event.key) {
            case Qt.Key_Up: scrollBy(-lineStep); break;
            case Qt.Key_Down: scrollBy(lineStep); break;
            case Qt.Key_PageUp: scrollBy(-(height - lineStep)); break;
            case Qt.Key_PageDown: scrollBy(height - lineStep); break;
            default: return;
            }
            event.accepted = true;
        }
        ColumnLayout {
            id: column
            width: flick.width - scrollBar.implicitWidth - Kirigami.Units.smallSpacing
            spacing: Kirigami.Units.largeSpacing
            Controls.Label {
                objectName: "playbackInfoWaiting"
                visible: overlay.sections.length === 0
                Layout.fillWidth: true
                Layout.rightMargin: closeButton.width
                wrapMode: Text.Wrap
                textFormat: Text.PlainText
                text: KI18n.i18nc("@info:status", "Waiting for playback")
            }
            Repeater {
                model: overlay.sections
                delegate: ColumnLayout {
                    id: section
                    required property var modelData
                    required property int index
                    objectName: "playbackInfoSection_" + modelData.key
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    Kirigami.Heading {
                        objectName: "playbackInfoSectionTitle_" + section.modelData.key
                        Layout.fillWidth: true
                        // The close button sits over the end of the first title
                        Layout.rightMargin: section.index === 0 ? closeButton.width : 0
                        level: 3
                        textFormat: Text.PlainText
                        text: section.modelData.title
                    }
                    Repeater {
                        model: section.modelData.rows
                        delegate: RowLayout {
                            id: row
                            required property var modelData
                            // A live row shows once its text is known
                            visible: !modelData.live || (modelData.key === "sizes" ? overlay.sizesText.length > 0 : overlay.hdrText.length > 0)
                            Layout.fillWidth: true
                            spacing: Kirigami.Units.largeSpacing
                            Controls.Label {
                                Layout.preferredWidth: Kirigami.Units.gridUnit * 9
                                Layout.alignment: Qt.AlignTop
                                wrapMode: Text.Wrap
                                color: Kirigami.Theme.disabledTextColor
                                textFormat: Text.PlainText
                                text: row.modelData.label
                            }
                            Controls.Label {
                                objectName: "playbackInfoValue_" + row.modelData.key
                                Layout.fillWidth: true
                                Layout.alignment: Qt.AlignTop
                                wrapMode: Text.Wrap
                                textFormat: Text.PlainText
                                text: row.modelData.live ? (row.modelData.key === "sizes" ? overlay.sizesText : overlay.hdrText) : row.modelData.text
                            }
                        }
                    }
                }
            }
        }
    }
    // The focus ring of the scrolling area, which the style draws for no Flickable
    Rectangle {
        objectName: "playbackInfoFocusRing"
        anchors.fill: flick
        anchors.margins: -Kirigami.Units.smallSpacing
        visible: flick.activeFocus
        color: "transparent"
        radius: Kirigami.Units.smallSpacing
        border.width: 2
        border.color: Kirigami.Theme.focusColor
        Accessible.ignored: true
    }
    Controls.ToolButton {
        id: closeButton
        objectName: "playbackInfoCloseButton"
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: Kirigami.Units.smallSpacing
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        display: Controls.AbstractButton.IconOnly
        icon.name: "window-close"
        text: KI18n.i18nc("@action:button", "Close Playback Info")
        Controls.ToolTip.text: text
        Controls.ToolTip.visible: hovered || visualFocus
        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
        onClicked: overlay.closeRequested()
    }
}
