// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigamiaddons.formcard as FormCard

// One row of a SettingsSectionModel, shown with the form delegate of its kind. Changes go back through the model (`model.value`), which refuses what the setting definition does not allow
Loader {
    id: row

    required property var model
    required property string key
    required property string label
    required property string kind
    required property var options
    required property var value
    required property real minimum
    required property real maximum
    required property bool disabled
    // The heading of the group the row sits under: a short label ("Color" under Border) is read with it
    property string groupTitle: ""
    // --ignore-certificate-errors forces ignoreSSLErrors on for the run: its switch shows on and cannot be turned off
    property bool certificateErrorsForced: false
    readonly property bool forced: key === "ignoreSSLErrors" && certificateErrorsForced
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    // The HDR output of the shell: the row is disabled with the reason it gives while the build or the desktop cannot offer it
    readonly property var hdrOutput: row.shell?.hdrOutput ?? null
    readonly property bool hdrUnavailable: key === "hdr_output" && hdrOutput !== null && !hdrOutput.available
    readonly property string accessibleLabel: groupTitle.length > 0 ? KI18n.i18nc("@info:accessible a settings group heading and a setting under it", "%1: %2", groupTitle, label) : label

    Layout.fillWidth: true
    sourceComponent: {
        switch (kind) {
        case "switch":
            return switchDelegate;
        case "choice":
            return choiceDelegate;
        case "number":
            return numberDelegate;
        case "multiline":
            return multilineDelegate;
        default:
            return textDelegate;
        }
    }

    Component {
        id: switchDelegate
        FormCard.FormSwitchDelegate {
            Accessible.name: row.accessibleLabel
            text: row.label
            description: {
                switch (row.key) {
                case "fullscreenOnPlayback":
                    return KI18n.i18n("Also when another Jellyfin client starts the playback. Not while casting");
                case "clickToPlayPause":
                    return KI18n.i18n("In the full player. A double click toggles full screen whether this is on or off");
                case "newBadge":
                    return KI18n.i18n("Items added within the last 7 days are marked New until they are played");
                case "themeSongs":
                    return KI18n.i18n("Plays the item’s theme songs while its details page is open");
                case "themeVideos":
                    return KI18n.i18n("Plays the item’s theme video in place of its backdrop while its details page is open");
                case "ignoreSSLErrors":
                    return row.forced ? KI18n.i18n("On for this run: Kinefin was started with --ignore-certificate-errors")
                                      : KI18n.i18n("Accepts invalid server certificates. Unsafe on networks you do not trust");
                case "kodiSidecars":
                    return KI18n.i18n("Writes a .nfo and a poster next to each exported file");
                case "night_mode":
                    return KI18n.i18n("Quiet dialogue louder and loud scenes quieter. Audio passthrough is off while it is on");
                case "volume_boost":
                    return KI18n.i18n("Raises the volume limit of the player to 200%");
                case "cinema_mode":
                    return KI18n.i18n("Plays the intros the server offers before a video you start from the beginning. The server needs an intros plugin");
                case "adaptive_bitrate":
                    return KI18n.i18n("Measures the connection before playing from outside the server’s network, and lowers the quality when the stream keeps stalling");
                case "exportOnCompletion":
                    return KI18n.i18n("Disabled until a persistent folder is granted on this system");
                case "deleteWatched":
                    return KI18n.i18n("Deletes a download when you close it in this player after 90 percent. Exported copies stay");
                case "desktopNotifications":
                    return KI18n.i18n("Shows the progress in Plasma’s notifications and Task Manager, and notifies when the queue is done or a download fails");
                }
                return "";
            }
            checked: row.forced || row.value
            enabled: !row.forced && !row.disabled
            onToggled: row.model.value = checked
        }
    }

    Component {
        id: choiceDelegate
        FormCard.FormComboBoxDelegate {
            enabled: !row.disabled && !row.hdrUnavailable
            Accessible.name: row.accessibleLabel
            text: row.label
            description: row.hdrUnavailable ? row.hdrOutput.unavailableReason : row.key === "uiScale" ? KI18n.i18n("Takes effect the next time Kinefin starts") : ""
            model: row.options
            textRole: "text"
            valueRole: "value"
            currentIndex: row.options.findIndex(option => option.value === row.value)
            onActivated: row.model.value = currentValue
        }
    }

    Component {
        id: numberDelegate
        FormCard.FormSpinBoxDelegate {
            enabled: !row.disabled
            Accessible.name: row.accessibleLabel
            // Only a decimal setting (the playback speed) has a range; it is edited in hundredths because a spin box counts integers
            readonly property bool fractional: row.maximum > row.minimum
            readonly property int divisor: fractional ? 100 : 1

            DoubleValidator {
                id: decimalValidator
                bottom: row.minimum
                top: row.maximum
                decimals: 2
                notation: DoubleValidator.StandardNotation
            }
            IntValidator {
                id: wholeValidator
                bottom: -2147483647
                top: 2147483647
            }

            label: row.label
            from: fractional ? Math.round(row.minimum * divisor) : -2147483647
            to: fractional ? Math.round(row.maximum * divisor) : 2147483647
            stepSize: fractional ? 5 : 1
            value: Math.round(row.value * divisor)
            // The default validator takes the range as whole numbers, which would refuse "1.5"
            validator: fractional ? decimalValidator : wholeValidator
            textFromValue: (number, locale) => Number(number / divisor).toLocaleString(locale, "f", fractional ? 2 : 0)
            // Number.fromLocaleString throws on text that is not a number: keep the current value then
            valueFromText: (text, locale) => {
                try {
                    return Math.round(Number.fromLocaleString(locale, text) * divisor);
                } catch (error) {
                    return value;
                }
            }
            // kirigami-addons 1.11 (the minimum image's) has no valueModified: the binding above sets the same value back, so only a value the user changed differs from the setting
            onValueChanged: if (value !== Math.round(row.value * divisor)) row.model.value = value / divisor
        }
    }

    Component {
        id: textDelegate
        FormCard.FormTextFieldDelegate {
            enabled: !row.disabled
            Accessible.name: row.accessibleLabel
            label: row.label
            text: row.value
            onEditingFinished: row.model.value = text
        }
    }

    Component {
        id: multilineDelegate
        FormCard.FormTextAreaDelegate {
            enabled: !row.disabled
            Accessible.name: row.accessibleLabel
            label: row.label
            text: row.value
            onEditingFinished: row.model.value = text
        }
    }
}
