// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

// The container, size, bitrate and streams of the media sources of an item, with a Copy action for the whole text
Kirigami.Dialog {
    id: dialog

    // The mediaSources of the item details: server data, shown as plain text only
    property var sources: []
    // The window that shows the passive notification
    property var window: null
    readonly property var entries: sources.map(source => ({ name: source.name, rows: sourceRows(source) }))

    title: KI18n.i18nc("@title:window", "Show Media Info")
    // The content lines up with the title, which the header insets by the same room
    padding: Kirigami.Units.largeSpacing
    preferredWidth: Kirigami.Units.gridUnit * 30
    maximumWidth: Kirigami.Units.gridUnit * 34
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4
    customFooterActions: [
        Kirigami.Action {
            objectName: "mediaInfoCopyAction"
            text: KI18n.i18nc("@action:button", "Copy")
            icon.name: "edit-copy"
            onTriggered: dialog.copyInfo()
        }
    ]

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    // One line per stream: the server's own description when it gives one (it already names the language, codec, layout and flags), with the resolution a video's leaves out; otherwise the stream piece by piece
    function streamText(stream, kind) {
        const parts = [];
        if (stream.title.length > 0) {
            parts.push(stream.title);
            if (kind === "video" && stream.width > 0 && stream.height > 0)
                parts.push(stream.width + "×" + stream.height);
            return parts.join(" · ");
        }
        if (stream.codec.length > 0)
            parts.push(stream.codec.toUpperCase());
        if (kind === "video" && stream.width > 0 && stream.height > 0)
            parts.push(stream.width + "×" + stream.height);
        if (kind === "audio" && stream.channels > 0)
            parts.push(KI18n.i18np("%1 channel", "%1 channels", stream.channels));
        if (stream.languageName.length > 0)
            parts.push(stream.languageName);
        if (stream.isDefault)
            parts.push(KI18n.i18n("Default"));
        if (stream.isForced)
            parts.push(KI18n.i18n("Forced"));
        if (stream.isExternal)
            parts.push(KI18n.i18n("External"));
        return parts.join(" · ");
    }

    // The rows of one source: label and value lines
    function sourceRows(source) {
        const rows = [];
        if (source.container.length > 0)
            rows.push({ label: KI18n.i18n("Container"), text: source.container });
        if (source.size > 0)
            rows.push({ label: KI18n.i18n("Size"), text: Qt.locale().formattedDataSize(source.size, 1) });
        if (source.bitrate > 0)
            rows.push({ label: KI18n.i18n("Bitrate"), text: KI18n.i18n("%1 Mbps", (source.bitrate / 1000000).toLocaleString(Qt.locale(), "f", 1)) });
        const streams = [
            { label: KI18n.i18n("Video"), kind: "video", list: source.video },
            { label: KI18n.i18n("Audio"), kind: "audio", list: source.audio },
            { label: KI18n.i18n("Subtitles"), kind: "subtitles", list: source.subtitles }
        ];
        for (const entry of streams) {
            if (entry.list.length > 0)
                rows.push({ label: entry.label, text: entry.list.map(stream => streamText(stream, entry.kind)).join("\n") });
        }
        return rows;
    }

    // The source name, then one "Label: value" line per row with the further lines of a value indented; sources are separated by a blank line
    function infoText() {
        return entries.map(entry => {
            const lines = entry.name.length > 0 ? [entry.name] : [];
            for (const row of entry.rows)
                lines.push(row.label + ": " + row.text.split("\n").join("\n    "));
            return lines.join("\n");
        }).join("\n\n");
    }

    function copyInfo() {
        clipboard.text = infoText();
        clipboard.selectAll();
        clipboard.copy();
        window?.showPassiveNotification(KI18n.i18n("Media info copied to the clipboard"));
    }

    ColumnLayout {
        spacing: Kirigami.Units.largeSpacing

        // Qt Quick has no clipboard API: a hidden TextEdit selects its text and copies it
        TextEdit {
            id: clipboard
            visible: false
            textFormat: TextEdit.PlainText
        }

        Repeater {
            model: dialog.entries
            delegate: ColumnLayout {
                id: source

                required property var modelData

                Layout.fillWidth: true
                spacing: Kirigami.Units.smallSpacing

                QQC2.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    wrapMode: Text.Wrap
                    font.bold: true
                    textFormat: Text.PlainText
                    text: source.modelData.name
                }

                GridLayout {
                    Layout.fillWidth: true
                    columns: 2
                    columnSpacing: Kirigami.Units.largeSpacing
                    rowSpacing: Kirigami.Units.smallSpacing

                    // Two cells per row: the label, then the value
                    Repeater {
                        model: source.modelData.rows.length * 2
                        delegate: QQC2.Label {
                            id: cell

                            required property int index
                            readonly property bool isValue: index % 2 === 1
                            readonly property var row: source.modelData.rows[Math.floor(index / 2)]

                            Layout.alignment: Qt.AlignTop
                            Layout.fillWidth: isValue
                            opacity: isValue ? 1 : 0.7
                            wrapMode: Text.Wrap
                            textFormat: Text.PlainText
                            text: isValue ? row?.text ?? "" : row?.label ?? ""
                        }
                    }
                }
            }
        }
    }
}
