// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.kirigami as Kirigami

// A bordered label for a short fact, with an optional icon before it: the facts of a details page, the device and the episode of a remote session; `accessibleName` says what it is when the caption alone does not
Rectangle {
    id: badge

    property string caption
    property string accessibleName: caption
    property string iconName
    property bool strong: false

    implicitWidth: badgeRow.implicitWidth + Kirigami.Units.largeSpacing
    implicitHeight: badgeRow.implicitHeight + Kirigami.Units.smallSpacing
    color: "transparent"
    radius: Kirigami.Units.cornerRadius
    border.width: 1
    border.color: Qt.alpha(Kirigami.Theme.textColor, 0.6)
    Accessible.role: Accessible.StaticText
    Accessible.name: accessibleName

    RowLayout {
        id: badgeRow
        anchors.centerIn: parent
        // Never wider than the badge, which a layout may make narrower than its text: the caption elides then
        width: Math.min(implicitWidth, badge.width - Kirigami.Units.largeSpacing)
        spacing: Kirigami.Units.smallSpacing

        Kirigami.Icon {
            visible: badge.iconName.length > 0
            Layout.preferredWidth: Kirigami.Units.iconSizes.small
            Layout.preferredHeight: Kirigami.Units.iconSizes.small
            source: badge.iconName
            Accessible.ignored: true
        }
        // The caption can come from the server: plain text only
        Controls.Label {
            objectName: "factBadgeCaption"
            Layout.fillWidth: true
            elide: Text.ElideRight
            textFormat: Text.PlainText
            font.weight: badge.strong ? Font.DemiBold : Font.Normal
            text: badge.caption
            Accessible.ignored: true
        }
    }
}
