// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami
import org.kde.coreaddons as Core

// Compact information overlay, following the Keyboard Shortcuts dialog pattern
Kirigami.Dialog {
    id: dialog
    objectName: "aboutDialogContent"

    // A development build's time, shown in place of the version when set
    property string displayVersion: ""

    // The AboutData singleton is registered by code, so no qmltypes describe it (qmllint of Qt 6.10 and 6.11)
    // qmllint disable unresolved-type missing-property
    readonly property var aboutData: Core.AboutData
    // qmllint enable unresolved-type missing-property

    // Overridable for the tests; an entry shows only for an http or https address
    property string homepage: aboutData.homepage
    property string bugAddress: aboutData.bugAddress

    // The room around the content
    readonly property real contentMargin: Kirigami.Units.largeSpacing * 2

    function webUrl(address: string): string {
        return /^https?:\/\//i.test(address) ? address : "";
    }

    // A link is reachable by Tab, opens with Enter or Space, is read as a link, and is underlined and followed by the external-link icon, so the colour is not the only cue
    component Entry: ColumnLayout {
        id: entry

        property string title
        property string url

        visible: url.length > 0
        spacing: 0
        Layout.fillWidth: true
        // A layout takes its maximum from its children otherwise: an entry whose only child is the link would stay 0 wide
        Layout.maximumWidth: Number.POSITIVE_INFINITY

        // Left-aligned (LinkButton centres its text) and only as wide as its text, so the empty room at its right does not open the link
        Kirigami.UrlButton {
            url: entry.url
            text: entry.title
            font.underline: true
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignLeft
            Accessible.role: Accessible.Link
            Layout.maximumWidth: entry.width
        }
    }

    title: KI18n.i18n("About Kinefin")
    standardButtons: Kirigami.Dialog.NoButton
    footer: null
    preferredWidth: Kirigami.Units.gridUnit * 27
    maximumHeight: absoluteMaximumHeight - Kirigami.Units.gridUnit * 4

    header: DialogTitleBar {
        title: dialog.title
        onCloseRequested: dialog.close()
    }

    // The dialog sizes itself from an Item's implicitHeight and scrolls the content when the window is too short
    Item {
        implicitHeight: column.implicitHeight + dialog.contentMargin * 2

        ColumnLayout {
            id: column
            objectName: "aboutDialogColumn"
            anchors {
                left: parent.left
                right: parent.right
                top: parent.top
                leftMargin: dialog.contentMargin
                rightMargin: dialog.contentMargin
                topMargin: dialog.contentMargin
            }
            spacing: Kirigami.Units.smallSpacing

            RowLayout {
                spacing: Kirigami.Units.largeSpacing * 2
                Layout.fillWidth: true
                Kirigami.Icon {
                    source: "io.github.the_beper.Kinefin"
                    Layout.preferredWidth: Kirigami.Units.iconSizes.huge
                    Layout.preferredHeight: Kirigami.Units.iconSizes.huge
                }
                ColumnLayout {
                    spacing: 0
                    Layout.fillWidth: true
                    Kirigami.Heading {
                        level: 2
                        text: KI18n.i18n("Kinefin %1", dialog.displayVersion || dialog.aboutData.version)
                        textFormat: Text.PlainText
                    }
                    Controls.Label {
                        text: dialog.aboutData.shortDescription
                        textFormat: Text.PlainText
                        color: Kirigami.Theme.disabledTextColor
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                    Controls.Label {
                        text: dialog.aboutData.copyrightStatement
                        textFormat: Text.PlainText
                        color: Kirigami.Theme.disabledTextColor
                        wrapMode: Text.Wrap
                        Layout.fillWidth: true
                    }
                }
            }

            Kirigami.Separator {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                Layout.bottomMargin: Kirigami.Units.largeSpacing
            }
            Entry {
                objectName: "aboutHomepageEntry"
                title: KI18n.i18n("Homepage")
                url: dialog.webUrl(dialog.homepage)
            }
            Entry {
                objectName: "aboutBugEntry"
                title: KI18n.i18n("Report a bug")
                url: dialog.webUrl(dialog.bugAddress)
            }
            Entry {
                objectName: "aboutLicenseEntry"
                title: KI18n.i18n("License: GPL v3")
                url: "https://www.gnu.org/licenses/gpl-3.0.html"
            }
            Controls.Label {
                Layout.fillWidth: true
                Layout.topMargin: Kirigami.Units.largeSpacing
                text: KI18n.i18n("Built with Qt and KDE Frameworks")
                color: Kirigami.Theme.disabledTextColor
                wrapMode: Text.Wrap
            }
        }
    }
}
