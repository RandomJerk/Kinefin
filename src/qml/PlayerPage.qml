// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
pragma ComponentBehavior: Bound
import QtQuick
import QtQuick.Controls as Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.ki18n
import org.kde.kirigami as Kirigami

Kirigami.Page {
    id: page
    objectName: "playerPage"
    // Null in a window that is not Main
    readonly property Main shell: Window.window as Main
    required property var player
    required property ConnectionController connection
    // Watching together (SyncPlayController), null when the application gives none: in a group the speed, shuffle and repeat are the group's
    property var syncPlay: null
    readonly property bool grouped: syncPlay?.status === SyncPlayController.Joined
    // The group takes the player's actions: joined, following and online
    readonly property bool groupFollowing: grouped && syncPlay.following && !syncPlay.offline
    // The video item of the shell sits here while this page is in front
    readonly property Item videoSlot: slot
    title: player?.title || KI18n.i18n("Now Playing")
    padding: 0
    // The page reaches up under the shell header and out over the sidebar, which stay in the layout (a resize of the page row during the slide would end Kirigami's slide) and fade out while this page is in front: the video, the bars and the overlays span the whole window, and the sizes below are the content item's (availableHeight, availableWidth)
    topPadding: page.shell?.header?.visible ? -page.shell.header.height : 0
    // The reach over the sidebar is only while the page is the current one: a page that is leaving, or that waits above the current one, would show it as a strip of black at the edge of the window
    readonly property real reach: page.isShowing ? (page.shell?.sidebarWidth ?? 0) : 0
    leftPadding: page.mirrored ? 0 : -page.reach
    rightPadding: page.mirrored ? -page.reach : 0
    // The video fills the page and the bars float above it: the page row's toolbar would be a strip that never hides
    globalToolBarStyle: Kirigami.ApplicationHeaderStyle.None
    readonly property bool isShowing: page.shell?.pageStack.currentItem === page
    onIsShowingChanged: {
        if (isShowing)
            return;
        volumePopup.close();
    }
    property bool showChrome: true
    // Below the window's wide limit the controls row shows icons only, each with its text as tooltip and accessible name
    readonly property bool narrow: availableWidth < (page.shell?.wideLimit ?? 0)
    // The button at the end of the timeline shows the remaining time instead of the total, for as long as this page lives
    property bool showRemaining: false
    readonly property bool fullScreen: page.shell?.visibility === Window.FullScreen
    // An unknown length has neither a total nor a remaining time
    readonly property string endTimeLabel: {
        if (page.player.durationTicks <= 0)
            return "";
        if (!page.showRemaining)
            return page.player.timeText(page.player.durationTicks);
        return KI18n.i18nc("@action:button remaining playback time, with a minus sign", "−%1", page.player.timeText(Math.max(0, page.player.durationTicks - page.player.positionTicks)));
    }
    // The widest the elapsed time gets for this item: the total stands for every time (none is longer), and with tabular digits every digit is as wide as 0
    readonly property string widestElapsedLabel: page.player.timeText(Math.max(page.player.durationTicks, page.player.positionTicks)).replace(/[0-9]/g, "0")
    // The widest the end time button gets, whatever it shows: the remaining time adds its minus sign to the total
    readonly property string widestEndTimeLabel: KI18n.i18nc("@action:button remaining playback time, with a minus sign", "−%1", page.player.timeText(page.player.durationTicks)).replace(/[0-9]/g, "0")
    // Set by tests: the clock time the end of the item is counted from, in place of the real one
    property var fixedNow: null
    // Counts the 20 s ticks of the clock, so the end time follows it while nothing else changes, as in a pause
    property int clockTick: 0
    function endsAtFor(now, tick) {
        const left = page.player.durationTicks - page.player.positionTicks;
        if (page.player.durationTicks <= 0 || left <= 0)
            return "";
        // A tick is 100 ns; half a minute is added so that cutting the seconds off rounds to the nearest minute
        const end = new Date(now.getTime() + left / 10000 / Math.max(0.01, page.player.rate) + 30000);
        end.setSeconds(0, 0);
        return KI18n.i18nc("@info:status", "Ends at %1", end.toLocaleTimeString(Qt.locale(), Locale.ShortFormat));
    }
    // The position, the duration and the rate are the inputs: a seek or a new rate moves the end at once
    readonly property string endsAtText: page.endsAtFor(page.fixedNow ?? new Date(), page.clockTick)
    // The size of the video item in device pixels
    readonly property size videoPixelSize: {
        const ratio = Screen.devicePixelRatio;
        return Qt.size(Math.round(slot.width * ratio), Math.round(slot.height * ratio));
    }
    // Whether the Playback Info panel is open
    property bool playbackInfoShown: false
    function closePlaybackInfo() {
        page.playbackInfoShown = false;
        page.focusPrimary();
    }
    // The item's chapters, read from the player once per change rather than by each binding that needs them
    readonly property var chapters: page.player.chapters
    // An open menu or the queue panel keeps the bars up
    readonly property bool menuOpen: queuePanel.opened || audioMenu.opened || subtitlesMenu.opened || moreMenu.opened || contextMenu.opened
    // The lock keeps the bars up until it is opened again
    property bool osdLocked: false
    // A cast from its choice of a device on: casting is false while the server negotiates the stream for the device, also between two items of a cast
    readonly property bool castActive: page.player.casting || page.player.castTargetId.length > 0
    // What else keeps the bars up whatever the timer says: the lock, a pause, a cast, the pointer on a bar, a drag of the timeline
    readonly property bool barsHeld: osdLocked || page.player.paused || page.castActive || pointerOnBars || timeline.pressed
    // The pointer in the window over a panel of the bars or the margin around it, read from the one hover of the page: it follows every move and ends when the pointer leaves the window; one that has not moved since the bars last went does not count, as a parked pointer stays hovering under the blank cursor
    readonly property bool pointerOnBars: pointer.moved && pointer.hovered && osd.visible && (page.overPanel(topRow, topBar) || page.overPanel(bottomBar, osd))
    // A hold shows the bars even when no local input did, and when it ends they go after a short wait, unless local input started the full time more recently
    onBarsHeldChanged: {
        if (barsHeld) {
            showChrome = true;
        } else if (showChrome && !chromeTimer.running) {
            chromeReleaseTimer.restart();
        }
    }
    // A slow load: the time of the bars at the start only begins once the video plays (loading covers the server's answer and mpv opening the file)
    readonly property bool playerStarting: !page.player.active || page.player.loading
    onPlayerStartingChanged: if (!playerStarting && showChrome) chromeTimer.restart()
    // The volume slider keeps the bars up only while the pointer is on it or on the speaker, or drags it: one opened by the keyboard or a long press goes with the bars
    readonly property bool volumeHeld: volumePopup.opened && (muteButton.hovered || volumeHover.hovered || volumeSlider.pressed)

    // Whether the pointer is over `panel`, which stands in `holder`, or in the margin of the panels
    function overPanel(panel, holder) {
        const at = pointer.point.position;
        const margin = Kirigami.Units.largeSpacing;
        const top = holder.y + panel.y;
        return at.x >= panel.x - margin && at.x < panel.x + panel.width + margin && at.y >= top - margin && at.y < top + panel.height + margin;
    }
    // The page keeps the keyboard: the controls of the bars take it only through Tab, so the keys work whatever was clicked
    function focusPrimary() { page.forceActiveFocus(Qt.TabFocusReason); }
    function wakeChrome() {
        showChrome = true;
        chromeReleaseTimer.stop();
        chromeTimer.restart();
    }
    function hideChrome() {
        if (page.playerStarting || page.menuOpen || page.volumeHeld || page.barsHeld)
            return;
        // A control of a hidden bar would keep the keys: the page takes them back. The control gives its focus up first, or the page, a focus scope, would hand it back to it unseen when the bars show again
        if (page.focusIsInOsd()) {
            page.shell.activeFocusItem.focus = false;
            page.focusPrimary();
        }
        page.showChrome = false;
        pointer.moved = false;
        volumePopup.close();
    }
    // Leaving the page keeps the playback going: the shell parks the video in the mini player before the page goes
    // As Kirigami's Back does, the page in front only moves back one place; the shell takes the page left above once the stack settles, which deletes it (a pop of the page in front does not)
    function leavePlayer() {
        page.shell.parkVideo();
        page.shell.pageStack.currentIndex = Math.max(0, page.shell.pageStack.currentIndex - 1);
    }
    // The video moves into the picture-in-picture window and the page goes
    function pictureInPicture() {
        page.shell.enterPictureInPicture();
    }
    function closePlayer() { page.shell.stopPlayback(); }
    function takeScreenshot() {
        if (!page.player.screenshot()) {
            page.shell?.showPassiveNotification(KI18n.i18n("Could not save the screenshot"));
            return;
        }
        screenshotSaveDialog.currentFile = page.player.suggestedScreenshotUrl();
        screenshotSaveDialog.open();
    }
    // When a menu or popup last began to close: the click that closes one is not a click on the video
    property double popupClosedAt: 0
    function popupGone() {
        popupClosedAt = Date.now();
        // The page takes the keys again, so Space plays or pauses instead of pressing the button that opened the menu
        page.forceActiveFocus(Qt.PopupFocusReason);
        wakeChrome();
    }
    // Once a popup is fully closed, after Qt put the focus where it wants: the page takes it again unless another popup is open
    function popupClosed() {
        if (!page.shell?.popupOpen?.())
            page.forceActiveFocus(Qt.PopupFocusReason);
    }
    // The name of the segment among `bands` that `ticks` falls in, empty when it falls in none
    function segmentTitle(bands, ticks) {
        for (const band of bands) {
            if (ticks < band.startTicks || ticks >= band.endTicks)
                continue;
            switch (band.type) {
            case "Intro": return KI18n.i18nc("@info seek bar bubble: the part of the item the server marks as its intro", "Intro");
            case "Recap": return KI18n.i18nc("@info seek bar bubble: the part of the item the server marks as a recap", "Recap");
            case "Outro": return KI18n.i18nc("@info seek bar bubble: the part of the item the server marks as its outro", "Outro");
            }
        }
        return "";
    }
    // A subtitle file of this computer for the item that plays: chosen here or dropped on the page
    FileDialog {
        id: subtitleFileDialog
        objectName: "playerSubtitleFileDialog"
        title: KI18n.i18n("Add Subtitle File")
        nameFilters: [KI18n.i18n("Subtitles (*.srt *.ass *.ssa *.vtt)")]
        onAccepted: page.player.addSubtitleFile(selectedFile)
    }
    // Any drag of files is welcome (the player says what is wrong with a file, which a refused drag could not): one file at a time
    DropArea {
        objectName: "playerSubtitleDrop"
        anchors.fill: parent
        enabled: page.isShowing && !page.player.casting
        onEntered: drag => { drag.accepted = drag.hasUrls; }
        onDropped: drop => {
            if (drop.urls.length === 1)
                page.player.addSubtitleFile(drop.urls[0]);
            else
                page.shell.showPassiveNotification(KI18n.i18n("Drop one subtitle file at a time"));
            drop.accept();
            page.wakeChrome();
        }
    }
    // The volume slider pops up beside the speaker button, centred on it
    function showVolume() {
        volumeCloser.stop();
        // The slider says the level: a wheel notice still showing has nothing left to add
        volumeNoticeTimer.stop();
        volumeNotice.custom = "";
        // A long press on a touch screen has no hover to hold the bars: they stay their full time from here
        page.wakeChrome();
        volumePopup.open();
    }
    function stepVolume(steps) {
        page.shell.stepVolume(steps);
        // The slider says the same level: the notice is only for when the wheel turns with the slider out of sight
        if (!volumePopup.opened) {
            volumeNotice.custom = "";
            volumeNoticeTimer.restart();
        }
        page.wakeChrome();
    }
    // The player commands of the keyboard: the shell runs them, in every mode, and the page only wakes its bars
    function playerAction(name) {
        page.shell.playerAction(name);
        page.wakeChrome();
    }
    // The commands and labels the bars and the context menu share
    readonly property bool canTogglePause: page.player.active && !page.player.loading
    readonly property string pauseText: page.player.paused ? KI18n.i18n("Resume") : KI18n.i18n("Pause")
    readonly property string pauseIcon: page.player.paused ? "media-playback-start" : "media-playback-pause"
    readonly property string fullScreenText: page.fullScreen ? KI18n.i18nc("@action:button", "Exit Full Screen Mode") : KI18n.i18nc("@action:button", "Full Screen Mode")
    // A delay in seconds with one decimal, as the locale writes it
    function delayText(seconds) { return Number(seconds).toLocaleString(Qt.locale(), "f", 1); }
    // Sets the delay of the audio (`audio`) or of the subtitles to `seconds`, within ten seconds either way and in hundredths so that no run of tenths drifts, and says the new value over the picture. A renderer has no such delay: nothing happens while casting
    function setDelay(audio, seconds) {
        if (page.player.casting)
            return;
        const next = Math.round(Math.max(-10, Math.min(10, seconds)) * 100) / 100;
        if (audio) {
            page.player.adjustAudioDelay(next);
            page.showNotice(KI18n.i18n("Audio delay: %1 s", page.delayText(next)));
        } else {
            page.player.adjustSubtitleDelay(next);
            page.showNotice(KI18n.i18n("Subtitle delay: %1 s", page.delayText(next)));
        }
        page.wakeChrome();
    }
    // A positive audio step plays the audio later, measured on mpv whatever its manual says
    function stepDelay(audio, step) {
        page.setDelay(audio, (audio ? page.player.audioDelay : page.player.subtitleDelay) + step);
    }
    // A short line in the middle of the picture, which the volume wheel's percentage also uses
    function showNotice(text) {
        volumeNotice.custom = text;
        volumeNoticeTimer.restart();
    }
    function togglePlayback() { page.player.togglePause(); page.wakeChrome(); }
    function skipPrevious() { page.player.previous(); page.wakeChrome(); }
    function skipNext() { page.player.next(); page.wakeChrome(); }
    function toggleFullScreen() { page.shell.togglePlayerFullscreen(); page.wakeChrome(); }
    // The context menu opens at the pointer or, from the keyboard, at the centre of the video; never over another popup
    function showContextMenu(x, y) {
        page.wakeChrome();
        if (page.menuOpen || volumePopup.opened)
            return false;
        contextMenu.popup(x, y);
        return true;
    }
    function focusIsInOsd() {
        for (let item = page.shell?.activeFocusItem; item; item = item.parent) {
            if (item === osd)
                return true;
        }
        return false;
    }

    // Esc, Alt+Left and the mouse back button close the queue panel and the Playback Info panel first, then cancel the Up Next card, then leave a full screen the player entered, and only then leave the player
    onBackRequested: event => {
        if (volumePopup.opened) {
            volumePopup.close();
            event.accepted = true;
        } else if (queuePanel.opened) {
            queuePanel.close();
            event.accepted = true;
        } else if (page.playbackInfoShown) {
            page.closePlaybackInfo();
            event.accepted = true;
        } else if (page.player.upNextShown) {
            page.player.cancelUpNext();
            event.accepted = true;
        } else if (page.shell.playerFullscreen) {
            page.shell.togglePlayerFullscreen();
            page.wakeChrome();
            event.accepted = true;
        }
    }
    Keys.onPressed: event => {
        // Tab goes on to the focus chain, through the bars it shows first
        if (event.key === Qt.Key_Tab || event.key === Qt.Key_Backtab) {
            page.wakeChrome();
            return;
        }
        // A combination belongs to the window's shortcuts (Ctrl+Q, Alt+Left)
        if (!page.isShowing || (event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)))
            return;
        // A held key repeats the seeks only: a toggle would flicker
        if (event.isAutoRepeat && (event.key === Qt.Key_Space || event.key === Qt.Key_M || event.key === Qt.Key_F || event.key === Qt.Key_L || (event.key === Qt.Key_I && (event.modifiers & Qt.ShiftModifier)) || event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier)))) {
            event.accepted = true;
            return;
        }
        switch (event.key) {
        // Space is no activity: the pause hold shows the bars and a resume lets them go
        case Qt.Key_Space:
            page.shell.playerAction("playpause");
            event.accepted = true;
            return;
        case Qt.Key_M: page.playerAction("togglemute"); break;
        case Qt.Key_F: page.playerAction("togglefullscreen"); break;
        // Shift+I shows or hides Playback Info; I alone marks the clip start
        case Qt.Key_I:
            if (!(event.modifiers & Qt.ShiftModifier))
                page.player.markClipStart();
            else
                page.playbackInfoShown = !page.playbackInfoShown;
            break;
        case Qt.Key_O: page.player.markClipEnd(); break;
        case Qt.Key_Left: page.playerAction("rewind"); break;
        case Qt.Key_Right: page.playerAction("fastforward"); break;
        // The minute seeks have no command name: only the keyboard has them
        case Qt.Key_Up: page.player.seekRelative(60); break;
        case Qt.Key_Down: page.player.seekRelative(-60); break;
        // As mpv's own keys: Page Up goes on to the next chapter
        case Qt.Key_PageUp: page.player.stepChapter(1); break;
        case Qt.Key_PageDown: page.player.stepChapter(-1); break;
        // Play Now on the Up Next card, the remote's select included; without the card Return does nothing here
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (!page.player.upNextShown)
                return;
            page.player.playUpNext();
            break;
        case Qt.Key_Plus:
        case Qt.Key_Equal: page.playerAction("volumeup"); break;
        case Qt.Key_Minus: page.playerAction("volumedown"); break;
        // As mpv's own keys: L loops the marked part, the period steps a frame forward and the comma one back
        case Qt.Key_L: page.player.setClipLooping(!page.player.clipLooping); break;
        case Qt.Key_Period: page.player.frameStep(); break;
        case Qt.Key_Comma: page.player.frameBackStep(); break;
        // As mpv's own keys: Z moves the subtitles earlier and X later, Shift in steps of half a second (the audio delay is on Ctrl+- and Ctrl++, which are shortcuts of the window)
        case Qt.Key_Z: page.stepDelay(false, event.modifiers & Qt.ShiftModifier ? -0.5 : -0.1); break;
        case Qt.Key_X: page.stepDelay(false, event.modifiers & Qt.ShiftModifier ? 0.5 : 0.1); break;
        // The Menu key and Shift+F10 open the context menu at the centre of the video
        case Qt.Key_F10:
            if (!(event.modifiers & Qt.ShiftModifier))
                return;
        // fall through
        case Qt.Key_Menu:
            page.showContextMenu(page.availableWidth / 2, page.availableHeight / 2);
            break;
        default: return;
        }
        page.wakeChrome();
        event.accepted = true;
    }
    // The audio delay, in tenths of a second: Ctrl+- earlier, Ctrl++ later, Ctrl+0 back to none
    Shortcut {
        sequences: ["Ctrl+-"]
        enabled: page.isShowing && !page.player.casting
        onActivated: page.stepDelay(true, -0.1)
    }
    Shortcut {
        sequences: ["Ctrl++", "Ctrl+="]
        enabled: page.isShowing && !page.player.casting
        onActivated: page.stepDelay(true, 0.1)
    }
    Shortcut {
        sequences: ["Ctrl+0"]
        enabled: page.isShowing && !page.player.casting
        onActivated: page.setDelay(true, 0)
    }
    Shortcut {
        sequences: [StandardKey.FullScreen]
        enabled: page.isShowing
        autoRepeat: false
        onActivated: {
            page.shell.togglePlayerFullscreen();
            page.wakeChrome();
        }
    }
    Timer {
        id: chromeTimer
        objectName: "playerChromeTimer"
        interval: 3000
        onTriggered: page.hideChrome()
    }
    // The wait after a hold ends (a resume, the pointer leaving the window, the end of a cast) when no local input started the full time
    Timer {
        id: chromeReleaseTimer
        objectName: "playerChromeReleaseTimer"
        interval: 1000
        onTriggered: {
            if (!chromeTimer.running)
                page.hideChrome();
        }
    }
    Timer {
        id: clockTimer
        objectName: "playerClockTimer"
        interval: 20000
        repeat: true
        running: page.isShowing
        onTriggered: page.clockTick++
    }
    // Moving the keyboard through the bars keeps them up
    Connections {
        target: page.shell
        function onActiveFocusItemChanged() {
            if (page.focusIsInOsd())
                page.wakeChrome();
        }
    }
    focus: true
    Component.onCompleted: { wakeChrome(); Qt.callLater(focusPrimary); }
    // The HDR video is drawn in a surface below the window: the page lets it show through while that path is on
    readonly property bool hdrActive: page.shell?.hdrActive ?? false
    background: Rectangle {
        objectName: "playerPageBackground"
        color: page.hdrActive ? "transparent" : Kirigami.Theme.backgroundColor
    }
    Rectangle {
        objectName: "playerBackdrop"
        anchors.fill: parent
        color: page.hdrActive ? "transparent" : "black"
    }
    Item {
        id: slot
        objectName: "playerVideoSlot"
        anchors.fill: parent
    }
    // The wheel anywhere over the player steps the volume as over the speaker, a touchpad's travel added up to whole notches; the bars let it through, what scrolls (a menu, the queue) keeps it
    VolumeWheel {
        objectName: "playerWheel"
        anchors.fill: parent
        // The pointer hides with the bars, here and not on the page's hover: a MouseArea always gives the cursor (an arrow by default), so the one of the hover below would never show
        cursorShape: osd.wanted ? Qt.ArrowCursor : Qt.BlankCursor
        onStepped: steps => page.stepVolume(steps)
    }
    // A cast has no picture here: the device plays it, and this says where
    ColumnLayout {
        objectName: "playerCastView"
        anchors.centerIn: parent
        width: Math.min(parent.width - Kirigami.Units.gridUnit * 2, Kirigami.Units.gridUnit * 24)
        spacing: Kirigami.Units.largeSpacing
        visible: page.castActive
        Kirigami.Theme.colorSet: Kirigami.Theme.Complementary
        Kirigami.Theme.inherit: false
        // The busy indicator takes the icon's place while the device opens the stream, so nothing moves when it starts
        Item {
            Layout.alignment: Qt.AlignHCenter
            implicitWidth: Kirigami.Units.iconSizes.huge
            implicitHeight: Kirigami.Units.iconSizes.huge
            Kirigami.Icon {
                anchors.fill: parent
                source: "video-television"
                visible: !page.player.loading
            }
            Controls.BusyIndicator {
                objectName: "playerCastBusy"
                anchors.centerIn: parent
                running: visible
                visible: page.player.loading
            }
        }
        Controls.Label {
            objectName: "playerCastStatus"
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            text: page.player.loading ? KI18n.i18nc("@info:status %1 is a device name", "Opening on %1…", page.player.castTargetName) : KI18n.i18nc("@info:status %1 is a device name", "Playing on %1", page.player.castTargetName)
            textFormat: Text.PlainText
            wrapMode: Text.Wrap
            color: Kirigami.Theme.textColor
        }
        Controls.Button {
            Layout.alignment: Qt.AlignHCenter
            text: KI18n.i18nc("@action:button", "Stop Casting")
            icon.name: "media-playback-stop"
            onClicked: page.player.stopCasting()
        }
    }
    // Only a move of the pointer wakes the bars: the scene repeats the last hover position on every frame that changes something under it, and the page slides in under a parked pointer, so the position compared is the one in the scene
    HoverHandler {
        id: pointer
        objectName: "playerPointer"
        property point lastPosition: Qt.point(-1, -1)
        // Whether the pointer moved since the bars last went: a pointer parked on their place does not hold them
        property bool moved: false
        onPointChanged: {
            if (point.scenePosition.x === lastPosition.x && point.scenePosition.y === lastPosition.y)
                return;
            // The first position of the page can be a pointer parked there before it opened: it wakes the bars but does not hold them
            if (lastPosition.x >= 0)
                moved = true;
            lastPosition = point.scenePosition;
            page.wakeChrome();
        }
    }
    // A click on the video pauses or resumes after a short wait (unless the setting Click Video to Play/Pause is off), so the usual double click, which toggles full screen, never stops the video; a slower double click puts the pause back as the click before it changed it; a tap on a touch screen only shows the bars
    TapHandler {
        id: videoTap
        // Whether the last click of this run paused or resumed: the double click undoes it
        property bool toggledPause: false
        onTapped: (eventPoint, button) => {
            page.wakeChrome();
            // Only the first click of a run pauses: the second is a double click, a third neither
            if (videoTap.tapCount > 1)
                return;
            videoTap.toggledPause = false;
            // A click that closed a menu or popup is spent on it
            if (eventPoint.device.type === PointerDevice.TouchScreen || page.menuOpen || volumePopup.opened || Date.now() - page.popupClosedAt < Application.styleHints.mouseDoubleClickInterval)
                return;
            if (!(page.shell?.clickToPlayPause ?? true))
                return;
            // Nothing to pause while an item opens or after it failed
            if (page.player.active && !page.player.loading)
                clickPauseTimer.restart();
        }
        onDoubleTapped: (eventPoint, button) => {
            if (eventPoint.device.type === PointerDevice.TouchScreen)
                return;
            // The second click came in time: the first one pauses nothing
            if (clickPauseTimer.running) {
                clickPauseTimer.stop();
            } else if (videoTap.toggledPause) {
                page.player.togglePause();
                videoTap.toggledPause = false;
            }
            page.shell.togglePlayerFullscreen();
            page.wakeChrome();
        }
    }
    // A right click on the video opens the context menu at the pointer: it neither pauses nor toggles full screen, and the click that closes a menu or popup is spent on it
    TapHandler {
        objectName: "playerContextTap"
        acceptedButtons: Qt.RightButton
        onTapped: (eventPoint, button) => {
            if (eventPoint.device.type === PointerDevice.TouchScreen || Date.now() - page.popupClosedAt < Application.styleHints.mouseDoubleClickInterval) {
                page.wakeChrome();
                return;
            }
            page.showContextMenu(eventPoint.position.x, eventPoint.position.y);
        }
    }
    // The wait of a click before it pauses: shorter than the double-click interval of the system (400 ms in Plasma), long enough for a usual double click
    Timer {
        id: clickPauseTimer
        objectName: "playerClickPauseTimer"
        interval: 250
        onTriggered: {
            if (!page.player.active || page.player.loading)
                return;
            const wasPaused = page.player.paused;
            page.player.togglePause();
            videoTap.toggledPause = page.player.paused !== wasPaused;
        }
    }

    // The group waits for a member: what this player shows meanwhile, also when the bars hide
    ColumnLayout {
        objectName: "playerGroupWaiting"
        anchors.centerIn: parent
        // The player is black in every color scheme, so the spinner takes the Complementary (light on dark) colors, as the cast view does
        Kirigami.Theme.colorSet: Kirigami.Theme.Complementary
        Kirigami.Theme.inherit: false
        visible: page.groupFollowing && page.syncPlay.waiting && !page.player.loading && !page.player.errorText
        spacing: Kirigami.Units.largeSpacing
        FadeInOnShow {}
        Controls.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            running: visible
        }
        Controls.Label {
            Layout.alignment: Qt.AlignHCenter
            color: "white"
            text: KI18n.i18n("Waiting for the others…")
        }
    }

    // A member of the group came or went: named for a while under the top bar
    Controls.Label {
        id: groupNotice
        objectName: "playerGroupNotice"
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.top: parent.top
        anchors.topMargin: topBar.height + Kirigami.Units.largeSpacing
        visible: noticeTimer.running
        color: "white"
        textFormat: Text.PlainText
        Accessible.role: Accessible.AlertMessage
        Accessible.name: text
        background: Rectangle {
            color: Qt.alpha("black", 0.6)
            radius: Kirigami.Units.cornerRadius
        }
        padding: Kirigami.Units.largeSpacing
        Timer {
            id: noticeTimer
            interval: 4000
        }
    }
    // The wheel changes the volume with the slider out of sight: a short percentage in the middle says where it stands
    Controls.Label {
        id: volumeNotice
        objectName: "playerVolumeNotice"
        anchors.centerIn: parent
        // What a delay change says; empty for the volume's own text
        property string custom: ""
        visible: volumeNoticeTimer.running
        color: "white"
        text: custom.length > 0 ? custom : KI18n.i18nc("@info volume level", "Volume %1%", page.player.volume)
        textFormat: Text.PlainText
        background: Rectangle {
            color: Qt.alpha("black", 0.6)
            radius: Kirigami.Units.cornerRadius
        }
        padding: Kirigami.Units.largeSpacing
        // The volume's percentage repeats the slider; a delay change has nothing else to say it, so a screen reader is told
        Accessible.ignored: custom.length === 0
        Accessible.role: Accessible.AlertMessage
        Accessible.name: text
        Timer {
            id: volumeNoticeTimer
            interval: 900
            onTriggered: volumeNotice.custom = ""
        }
    }
    Connections {
        target: page.grouped ? page.syncPlay : null
        function onMemberJoined(name) {
            groupNotice.text = name.length > 0 ? KI18n.i18nc("@info %1 is a user name", "%1 joined the SyncPlay group", name) : KI18n.i18n("Someone joined the SyncPlay group");
            noticeTimer.restart();
        }
        function onMemberLeft(name) {
            groupNotice.text = name.length > 0 ? KI18n.i18nc("@info %1 is a user name", "%1 left the SyncPlay group", name) : KI18n.i18n("Someone left the SyncPlay group");
            noticeTimer.restart();
        }
    }

    // The loading and error overlay stays visible when the bars hide; a cast says that it is opening in its own view
    ColumnLayout {
        objectName: "playerLoadingOverlay"
        anchors.centerIn: parent
        // The player is black in every color scheme, so the spinner and the buttons take the Complementary (light on dark) colors, as the cast view does
        Kirigami.Theme.colorSet: Kirigami.Theme.Complementary
        Kirigami.Theme.inherit: false
        visible: (page.player.loading && !page.castActive) || !!page.player.errorText
        spacing: Kirigami.Units.largeSpacing
        FadeInOnShow {}
        Controls.BusyIndicator {
            Layout.alignment: Qt.AlignHCenter
            running: visible
            visible: page.player.loading && !page.castActive
        }
        Controls.Label {
            color: "white"
            textFormat: Text.PlainText
            text: page.player.errorText || KI18n.i18n("Opening video…")
        }
        RowLayout {
            Layout.alignment: Qt.AlignHCenter
            spacing: Kirigami.Units.smallSpacing
            // A lowered stream that did not open: it can be opened again where it stopped, at the bit rate before the step
            Controls.Button {
                objectName: "playerRetryButton"
                visible: !!page.player.errorText && !!page.player.canRetry
                // The primary action of the overlay when there is one, unless the item can go on here
                highlighted: !page.player.canContinueHere
                text: KI18n.i18nc("@action:button", "Try Again")
                icon.name: "view-refresh"
                onClicked: page.player.retryPlayback()
            }
            // A device failed: the item goes on here from where it stopped
            Controls.Button {
                objectName: "playerContinueHereButton"
                visible: page.player.canContinueHere
                highlighted: true
                text: KI18n.i18nc("@action:button", "Continue Here")
                icon.name: "computer"
                onClicked: page.player.castTo("local")
            }
            Controls.Button {
                objectName: "playerCloseAfterErrorButton"
                visible: !!page.player.errorText
                text: KI18n.i18n("Close Player")
                onClicked: page.closePlayer()
            }
        }
    }
    Controls.Button {
        id: skipButton
        objectName: "skipSegmentButton"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        anchors.bottomMargin: osd.bottomReach + Kirigami.Units.largeSpacing
        // The Up Next card takes its place over the credits; Cancel brings it back
        readonly property bool shown: page.player.skipLabel.length > 0 && !page.player.upNextShown
        // The last label stays while the button fades out, so it keeps its width
        property string shownLabel
        Binding on shownLabel {
            when: page.player.skipLabel.length > 0
            value: page.player.skipLabel
        }
        enabled: shown
        opacity: shown ? 1 : 0
        visible: shown || opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
        }
        text: shownLabel
        icon.name: "media-seek-forward"
        onClicked: { page.player.skipSegment(); page.wakeChrome(); }
    }
    // A clip or GIF in the making, outside the bars like Up Next: Cancel stops it and removes the file
    Rectangle {
        id: clipCard
        objectName: "playerClipCard"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        anchors.bottomMargin: osd.bottomReach + Kirigami.Units.largeSpacing
        enabled: page.player.clipSaving
        visible: page.player.clipSaving
        width: Math.min(clipRow.implicitWidth + Kirigami.Units.largeSpacing * 2, page.availableWidth - Kirigami.Units.largeSpacing * 2)
        height: clipRow.implicitHeight + Kirigami.Units.largeSpacing * 2
        radius: Kirigami.Units.cornerRadius
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        color: Qt.alpha(Kirigami.Theme.backgroundColor, 0.9)
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
        Accessible.role: Accessible.Grouping
        Accessible.name: KI18n.i18nc("@info accessible name of the card", "Saving the clip")
        BarClickGuard {}
        RowLayout {
            id: clipRow
            anchors.fill: parent
            anchors.margins: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.largeSpacing
            ColumnLayout {
                spacing: Kirigami.Units.smallSpacing
                Controls.Label {
                    objectName: "playerClipProgressLabel"
                    text: page.player.clipSavingGif
                          ? KI18n.i18n("Saving the GIF: %1%", Math.round(page.player.clipProgress * 100))
                          : KI18n.i18n("Saving the clip: %1%", Math.round(page.player.clipProgress * 100))
                }
                Controls.ProgressBar {
                    objectName: "playerClipProgress"
                    Layout.fillWidth: true
                    from: 0
                    to: 1
                    value: page.player.clipProgress
                }
            }
            Controls.Button {
                objectName: "playerClipCancel"
                focusPolicy: Qt.TabFocus
                text: KI18n.i18n("Cancel")
                onClicked: page.player.cancelClip()
            }
        }
    }
    // Up Next, outside the bars like Skip: its buttons take the keyboard only through Tab, so Return (Play Now) and Esc (Cancel) stay with the page
    Rectangle {
        id: upNextCard
        objectName: "playerUpNextCard"
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Kirigami.Units.largeSpacing
        anchors.bottomMargin: osd.bottomReach + Kirigami.Units.largeSpacing
        enabled: page.player.upNextShown
        opacity: page.player.upNextShown ? 1 : 0
        visible: page.player.upNextShown || opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
        }
        // The player empties the next item as the card goes: it fades out with what it showed
        property var shownItem: ({})
        property int shownSeconds: 0
        Binding on shownItem {
            when: page.player.upNextShown
            value: page.player.upNext
        }
        Binding on shownSeconds {
            when: page.player.upNextShown
            value: page.player.upNextSeconds
        }
        width: Math.min(upNextRow.implicitWidth + Kirigami.Units.largeSpacing * 2, page.availableWidth - Kirigami.Units.largeSpacing * 2)
        height: upNextRow.implicitHeight + Kirigami.Units.largeSpacing * 2
        radius: Kirigami.Units.cornerRadius
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        color: Qt.alpha(Kirigami.Theme.backgroundColor, 0.9)
        // An outline keeps it apart from a dark picture
        border.width: 1
        border.color: Qt.alpha(Kirigami.Theme.textColor, 0.2)
        Accessible.role: Accessible.Grouping
        Accessible.name: KI18n.i18nc("@info accessible name of the card", "Up Next")
        // A click beside the buttons is not one on the video
        BarClickGuard {}
        RowLayout {
            id: upNextRow
            anchors.fill: parent
            anchors.margins: Kirigami.Units.largeSpacing
            spacing: Kirigami.Units.largeSpacing
            Image {
                objectName: "playerUpNextImage"
                Layout.preferredHeight: Kirigami.Units.gridUnit * 5
                Layout.preferredWidth: Math.round(Kirigami.Units.gridUnit * 5 * 16 / 9)
                Layout.alignment: Qt.AlignTop
                visible: source.toString().length > 0
                source: upNextCard.shownItem.imageUrl ?? ""
                sourceSize.height: Kirigami.Units.gridUnit * 5
                fillMode: Image.PreserveAspectFit
                asynchronous: true
            }
            ColumnLayout {
                Layout.maximumWidth: Kirigami.Units.gridUnit * 16
                spacing: Kirigami.Units.smallSpacing
                // The card's accessible name says it already
                Kirigami.Heading {
                    level: 4
                    text: KI18n.i18nc("@title the card of the next item", "Up Next")
                    Accessible.ignored: true
                }
                Controls.Label {
                    objectName: "playerUpNextTitle"
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    maximumLineCount: 1
                    elide: Text.ElideRight
                    font.bold: true
                    text: upNextCard.shownItem.title ?? ""
                }
                Controls.Label {
                    objectName: "playerUpNextSubtitle"
                    Layout.fillWidth: true
                    visible: text.length > 0
                    textFormat: Text.PlainText
                    maximumLineCount: 1
                    elide: Text.ElideRight
                    text: upNextCard.shownItem.subtitle ?? ""
                }
                Controls.Label {
                    objectName: "playerUpNextCountdown"
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    text: KI18n.i18np("Starts in %1 second", "Starts in %1 seconds", upNextCard.shownSeconds)
                }
                RowLayout {
                    spacing: Kirigami.Units.smallSpacing
                    // Reached with Tab, a button takes Return itself, before the page reads it as Play Now
                    Controls.Button {
                        objectName: "playerUpNextPlay"
                        focusPolicy: Qt.TabFocus
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()
                        icon.name: "media-playback-start"
                        text: KI18n.i18nc("@action:button starts the next item at once", "Play Now")
                        Accessible.name: KI18n.i18nc("@action:button accessible name", "Play the Next Item Now")
                        onClicked: page.player.playUpNext()
                    }
                    Controls.Button {
                        objectName: "playerUpNextCancel"
                        focusPolicy: Qt.TabFocus
                        Keys.onReturnPressed: clicked()
                        Keys.onEnterPressed: clicked()
                        text: KI18n.i18nc("@action:button the next item does not start", "Cancel")
                        Accessible.name: KI18n.i18nc("@action:button accessible name", "Cancel Up Next")
                        onClicked: page.player.cancelUpNext()
                    }
                }
            }
        }
    }

    Timer {
        id: previewTimer
        interval: 160
        onTriggered: if (timeline.pressed)
            page.player.previewAt(Math.round(timeline.dragSeconds * 10000000))
    }
    Rectangle {
        id: previewPanel
        anchors.bottom: parent.bottom
        anchors.horizontalCenter: parent.horizontalCenter
        // Over the time bubble too, where that rises above the bottom panel
        anchors.bottomMargin: osd.bottomReach + Kirigami.Units.largeSpacing + (seekBubble.visible ? Math.max(0, seekBubble.height + Kirigami.Units.smallSpacing - Kirigami.Units.largeSpacing) : 0)
        width: Kirigami.Units.gridUnit * 16
        // Never taller than the room between the top bar and the bottom panel, which a short window leaves small
        height: previewImage.implicitHeight > 0 ? Math.max(0, Math.min(Kirigami.Units.gridUnit * 11, page.height - topBar.height - osd.bottomReach - Kirigami.Units.largeSpacing * 3)) : 0
        radius: Kirigami.Units.smallSpacing
        color: "#e9000000"
        visible: timeline.pressed && !!page.player.previewImage
        ColumnLayout {
            anchors.fill: parent
            anchors.margins: Kirigami.Units.smallSpacing
            Image {
                id: previewImage
                Layout.fillWidth: true
                Layout.fillHeight: true
                fillMode: Image.PreserveAspectFit
                source: page.player.previewImage
                asynchronous: true
            }
            Controls.Label {
                objectName: "playerPreviewChapter"
                Layout.alignment: Qt.AlignHCenter
                Layout.maximumWidth: parent.width
                // Kept for the whole item, so the picture does not resize while a drag crosses into a chapter
                visible: page.chapters.length > 0
                color: "white"
                textFormat: Text.PlainText
                maximumLineCount: 1
                elide: Text.ElideRight
                text: {
                    const chapters = page.chapters;
                    const index = page.player.chapterAt(Math.floor(timeline.dragSeconds * 10000000));
                    return index >= 0 && index < chapters.length ? chapters[index].name : "";
                }
            }
            Controls.Label {
                Layout.alignment: Qt.AlignHCenter
                color: "white"
                text: page.player.timeText(Math.floor(timeline.dragSeconds * 10000000))
            }
        }
    }

    // The bars are solid panels that float above the video and fade together, with no shade over the picture; the colour set of the window gives their text, icons and background
    Item {
        id: osd
        objectName: "playerOsd"
        anchors.fill: parent
        readonly property bool wanted: page.showChrome || !page.player.active || page.menuOpen || page.volumeHeld || page.barsHeld
        // How far up from the bottom of the window the bottom panel reaches, its margin included: what else stands at the bottom stands above it
        readonly property real bottomReach: bottomBar.height + Kirigami.Units.largeSpacing
        enabled: wanted
        opacity: wanted ? 1 : 0
        // Visible as soon as it is wanted, so the Tab that wakes the bars finds their controls while they fade in
        visible: wanted || opacity > 0
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
        }

        // The top of the video: Back is a square box, the title is plain text beside it, and the actions are buttons of the desktop style standing alone; all on one line
        Item {
            id: topBar
            objectName: "playerTopBar"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.top: parent.top
            // The side of the box of Back, which the standalone buttons are as high as
            readonly property real boxSize: Kirigami.Units.gridUnit * 2
            height: Math.max(boxSize, titleColumn.implicitHeight) + Kirigami.Units.largeSpacing * 2
            // The bar slides out of the window as it fades
            transform: Translate {
                y: osd.wanted ? 0 : -Kirigami.Units.gridUnit
                Behavior on y {
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
            }
            BarClickGuard { onClicked: page.wakeChrome() }
            RowLayout {
                id: topRow
                anchors.fill: parent
                anchors.margins: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.largeSpacing
                OsdButton {
                    id: backButton
                    objectName: "playerBackButton"
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: topBar.boxSize
                    Layout.preferredHeight: topBar.boxSize
                    icon.name: page.mirrored ? "go-previous-symbolic-rtl" : "go-previous-symbolic"
                    text: KI18n.i18nc("@action:button", "Back")
                    background: OsdBox { control: backButton }
                    onClicked: page.leavePlayer()
                }
                ColumnLayout {
                    id: titleColumn
                    Layout.fillWidth: true
                    Layout.alignment: Qt.AlignVCenter
                    spacing: 0
                    Kirigami.Heading {
                        id: playerTitle
                        objectName: "playerTitle"
                        Layout.fillWidth: true
                        level: 2
                        textFormat: Text.PlainText
                        text: page.player.title || KI18n.i18n("Now Playing")
                        elide: Text.ElideRight
                        // The text is on the picture whatever the colour scheme: white with a dark outline reads on a bright frame as on a dark one
                        color: "white"
                        style: Text.Outline
                        styleColor: Qt.rgba(0, 0, 0, 0.85)
                    }
                    Controls.Label {
                        id: playerSubtitle
                        objectName: "playerSubtitle"
                        Layout.fillWidth: true
                        visible: text.length > 0
                        textFormat: Text.PlainText
                        text: {
                            const player = page.player;
                            if (player.introNumber > 0)
                                return player.introCount > 1 ? KI18n.i18nc("@info player subtitle line while an intro plays", "Intro %1 of %2", player.introNumber, player.introCount) : KI18n.i18nc("@info player subtitle line while an intro plays", "Intro");
                            if (player.partCount > 1)
                                return KI18n.i18nc("@info player subtitle line of one part of a multi-part movie", "Part %1 of %2", player.partNumber, player.partCount);
                            return player.subtitle;
                        }
                        elide: Text.ElideRight
                        color: "white"
                        style: Text.Outline
                        styleColor: Qt.rgba(0, 0, 0, 0.85)
                    }
                }
                // In a SyncPlay group: says so, and opens the group's dialog
                TopAction {
                    objectName: "playerSyncPlayButton"
                    visible: page.grouped
                    icon.name: "system-users"
                    text: KI18n.i18nc("@action:button", "Show SyncPlay Group")
                    Controls.ToolTip.text: text
                    onClicked: page.shell?.openSyncPlay()
                }
                // Where the video plays: a device for a video that plays here, the way back for a cast
                TopAction {
                    id: castButton
                    objectName: "playerCastButton"
                    readonly property bool blockedByGroup: page.groupFollowing
                    visible: !page.player.localPlayback
                    enabled: !blockedByGroup
                    icon.name: "kinefin-cast"
                    text: KI18n.i18nc("@action:button", "Cast…")
                    Accessible.description: blockedByGroup ? Controls.ToolTip.text : ""
                    Controls.ToolTip.text: blockedByGroup ? KI18n.i18nc("@info:tooltip", "Not available while following a SyncPlay group") : text
                    Controls.ToolTip.visible: (hovered || visualFocus) && (display === Controls.AbstractButton.IconOnly || blockedByGroup)
                    onClicked: page.shell.castCurrent()
                }
                // The video in a window of its own; the mini player has no button here, it is an entry of More Actions and of the context menu, and Back leads to it as well
                TopAction {
                    objectName: "playerPictureInPictureButton"
                    icon.name: "window-duplicate"
                    text: KI18n.i18nc("@action:button", "Picture-in-Picture")
                    enabled: !page.player.casting
                    Accessible.description: page.player.casting ? Controls.ToolTip.text : ""
                    Controls.ToolTip.text: page.player.casting ? KI18n.i18nc("@info:tooltip", "Not available while casting") : text
                    Controls.ToolTip.visible: (hovered || visualFocus) && (display === Controls.AbstractButton.IconOnly || page.player.casting)
                    onClicked: page.pictureInPicture()
                }
            }
        }

        // The panel of the timeline and the controls, floating over the bottom of the video
        OsdPanel {
            id: bottomBar
            objectName: "playerBottomBar"
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.margins: Kirigami.Units.largeSpacing
            height: controls.implicitHeight + Kirigami.Units.largeSpacing * 2
            transform: Translate {
                y: osd.wanted ? 0 : Kirigami.Units.gridUnit
                Behavior on y {
                    NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
                }
            }
            ColumnLayout {
                id: controls
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: Kirigami.Units.largeSpacing
                spacing: Kirigami.Units.smallSpacing
                RowLayout {
                    objectName: "playerTimelineRow"
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    Controls.Label {
                        id: elapsedLabel
                        objectName: "playerElapsedLabel"
                        // As wide as the time button at the other end, its text centred as the button's is, so the timeline sits in the middle; never otherwise, so it does not move while the numbers change
                        readonly property real reservedWidth: page.player.durationTicks > 0 ? Math.max(widestElapsed.implicitWidth, timeButton.implicitWidth, widestTime.implicitWidth) : widestElapsed.implicitWidth
                        Layout.minimumWidth: reservedWidth
                        Layout.preferredWidth: reservedWidth
                        Layout.maximumWidth: reservedWidth
                        horizontalAlignment: Text.AlignHCenter
                        font.features: { "tnum": 1 }
                        textFormat: Text.PlainText
                        text: page.player.timeText(page.player.positionTicks)
                    }
                    // The elapsed time label with its widest text, never shown
                    Controls.Label {
                        id: widestElapsed
                        visible: false
                        font: elapsedLabel.font
                        text: page.widestElapsedLabel
                    }
                    Controls.Slider {
                        id: timeline
                        objectName: "playbackTimeline"
                        Layout.fillWidth: true
                        focusPolicy: Qt.TabFocus
                        enabled: page.player.canSeek && page.player.durationTicks > 0
                        from: 0
                        to: Math.max(1, page.player.durationTicks / 10000000)
                        // No step size: a drag would land on its multiples (and the style would draw a tick mark at each); with the focus here the arrow keys seek as the page's do
                        Keys.onLeftPressed: { page.player.seekRelative(-10); page.wakeChrome(); }
                        Keys.onRightPressed: { page.player.seekRelative(10); page.wakeChrome(); }
                        Keys.onUpPressed: { page.player.seekRelative(60); page.wakeChrome(); }
                        Keys.onDownPressed: { page.player.seekRelative(-60); page.wakeChrome(); }
                        property real dragSeconds: 0
                        // Where the user asked to go, from the first move of a drag until the player reports a position near it (or the timeout), -1 for none: the handle shows it instead of the old position, which stays until the seek lands
                        property real targetSeconds: -1
                        readonly property real playerSeconds: page.player.positionTicks / 10000000
                        value: pressed ? dragSeconds : (targetSeconds >= 0 ? targetSeconds : playerSeconds)
                        // The press switches the value to dragSeconds, which must already be what is shown for the handle not to jump
                        onValueChanged: if (!pressed)
                            dragSeconds = value
                        onPlayerSecondsChanged: if (!pressed && targetSeconds >= 0 && Math.abs(playerSeconds - targetSeconds) <= 1)
                            targetSeconds = -1
                        // A new item has another length, and its position is not the target of the old one
                        onToChanged: targetSeconds = -1
                        function seekTo(seconds) {
                            page.player.seek(Math.round(seconds * 10000000));
                            targetSeconds = Math.abs(seconds - playerSeconds) > 1 ? seconds : -1;
                            targetTimeout.restart();
                        }
                        onMoved: {
                            page.wakeChrome();
                            if (!pressed) {
                                seekTo(value);
                                return;
                            }
                            dragSeconds = value;
                            targetSeconds = value;
                            previewTimer.restart();
                        }
                        onPressedChanged: {
                            if (pressed) {
                                targetTimeout.stop();
                                page.wakeChrome();
                            } else {
                                previewTimer.stop();
                                seekTo(dragSeconds);
                                page.player.clearPreview();
                                page.wakeChrome();
                            }
                        }
                        // A seek the player never lands on (the server restarted its stream elsewhere, the player refused it) stops being shown after a few seconds
                        Timer {
                            id: targetTimeout
                            interval: 5000
                            onTriggered: timeline.targetSeconds = -1
                        }
                        Accessible.name: KI18n.i18n("Playback position")
                        // Above the style's own wheel handling, which would seek a tenth of the film per notch: the wheel sets the volume here as everywhere in the player
                        VolumeWheel {
                            anchors.fill: parent
                            onStepped: steps => page.stepVolume(steps)
                        }
                        // The start and the end of the marked range, even alone: the band needs both
                        Rectangle {
                            objectName: "playerClipStartMark"
                            readonly property real fraction: page.player.durationTicks > 0 && page.player.clipStartTicks >= 0 ? Math.min(1, page.player.clipStartTicks / page.player.durationTicks) : 0
                            visible: page.player.clipStartTicks >= 0
                            x: timeline.leftPadding + timeline.handle.width / 2 + (timeline.mirrored ? 1 - fraction : fraction) * (timeline.availableWidth - timeline.handle.width)
                            y: Math.round(timeline.topPadding + (timeline.availableHeight - height) / 2)
                            width: 2
                            height: timeline.availableHeight
                            color: Kirigami.Theme.highlightColor
                            Accessible.ignored: true
                        }
                        Rectangle {
                            objectName: "playerClipEndMark"
                            readonly property real fraction: page.player.durationTicks > 0 && page.player.clipEndTicks >= 0 ? Math.min(1, page.player.clipEndTicks / page.player.durationTicks) : 0
                            visible: page.player.clipEndTicks >= 0
                            x: timeline.leftPadding + timeline.handle.width / 2 + (timeline.mirrored ? 1 - fraction : fraction) * (timeline.availableWidth - timeline.handle.width)
                            y: Math.round(timeline.topPadding + (timeline.availableHeight - height) / 2)
                            width: 2
                            height: timeline.availableHeight
                            color: Kirigami.Theme.highlightColor
                            Accessible.ignored: true
                        }
                        // The segments the server knows (Intro, Recap, Outro), translucent bands across the groove under the clip band and the chapter marks: the name is in the bubble, not in the colour
                        Item {
                            id: segmentBands
                            // Read once here: the player notifies its duration with every position
                            readonly property real duration: page.player.durationTicks
                            anchors.fill: parent
                            Accessible.ignored: true
                            Repeater {
                                model: page.player.segmentBands
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property real startFraction: segmentBands.duration > 0 ? Math.min(1, modelData.startTicks / segmentBands.duration) : 0
                                    readonly property real endFraction: segmentBands.duration > 0 ? Math.min(1, modelData.endTicks / segmentBands.duration) : 0
                                    objectName: "playerSegmentBand"
                                    visible: endFraction > startFraction
                                    x: timeline.leftPadding + timeline.handle.width / 2 + (timeline.mirrored ? 1 - endFraction : startFraction) * (timeline.availableWidth - timeline.handle.width)
                                    width: (endFraction - startFraction) * (timeline.availableWidth - timeline.handle.width)
                                    y: Math.round(timeline.topPadding + (timeline.availableHeight - height) / 2)
                                    height: Kirigami.Units.smallSpacing * 2
                                    radius: Kirigami.Units.cornerRadius
                                    // The text colour, not neutralTextColor, which Breeze paints orange so that a band reads as a warning
                                    color: Qt.alpha(Kirigami.Theme.textColor, 0.45)
                                    Accessible.ignored: true
                                }
                            }
                        }
                        // The marked clip range, a translucent band under the chapter marks
                        Rectangle {
                            objectName: "playerClipBand"
                            readonly property real duration: page.player.durationTicks
                            readonly property real startFraction: duration > 0 && page.player.clipStartTicks >= 0 ? Math.min(1, page.player.clipStartTicks / duration) : 0
                            readonly property real endFraction: duration > 0 && page.player.clipEndTicks > page.player.clipStartTicks ? Math.min(1, page.player.clipEndTicks / duration) : startFraction
                            visible: page.player.clipStartTicks >= 0 && page.player.clipEndTicks > page.player.clipStartTicks
                            x: timeline.leftPadding + timeline.handle.width / 2 + (timeline.mirrored ? 1 - endFraction : startFraction) * (timeline.availableWidth - timeline.handle.width)
                            width: Math.abs(endFraction - startFraction) * (timeline.availableWidth - timeline.handle.width)
                            y: Math.round(timeline.topPadding + (timeline.availableHeight - height) / 2)
                            height: timeline.availableHeight
                            color: Qt.alpha(Kirigami.Theme.highlightColor, 0.35)
                            Accessible.ignored: true
                        }
                        // A thin cut in the groove where each chapter but the first starts, at the handle's middle for that time; the one under the handle hides with it, and the bar's own tick marks stay off
                        Item {
                            id: chapterMarks
                            // Read once here: the player notifies its duration with every position
                            readonly property real duration: page.player.durationTicks
                            anchors.fill: parent
                            Kirigami.Theme.colorSet: Kirigami.Theme.Window
                            Kirigami.Theme.inherit: false
                            Accessible.ignored: true
                            Repeater {
                                model: page.chapters
                                delegate: Rectangle {
                                    required property var modelData
                                    readonly property real fraction: chapterMarks.duration > 0 ? Math.min(1, modelData.startTicks / chapterMarks.duration) : 0
                                    readonly property real middle: timeline.leftPadding + timeline.handle.width / 2 + (timeline.mirrored ? 1 - fraction : fraction) * (timeline.availableWidth - timeline.handle.width)
                                    objectName: "playerChapterMark"
                                    visible: fraction > 0 && Math.abs(middle - timeline.handle.x - timeline.handle.width / 2) > timeline.handle.width / 2
                                    x: Math.round(middle)
                                    y: Math.round(timeline.topPadding + (timeline.availableHeight - height) / 2)
                                    width: 1
                                    height: Kirigami.Units.smallSpacing * 2
                                    color: Kirigami.Theme.backgroundColor
                                }
                            }
                        }
                        // A faint copy of the handle where a click would seek, under the pointer and kept to the groove, over the bands and marks; gone while the handle is dragged and near the real handle, which the style paints in the background, under every child
                        Rectangle {
                            id: seekGhost
                            objectName: "playerSeekGhost"
                            readonly property real grooveStart: timeline.leftPadding + timeline.handle.width / 2
                            readonly property real middle: Math.max(grooveStart, Math.min(seekHover.point.position.x, grooveStart + timeline.availableWidth - timeline.handle.width))
                            visible: seekHover.hovered && timeline.enabled && !timeline.pressed && Math.abs(middle - timeline.handle.x - timeline.handle.width / 2) >= timeline.handle.width
                            x: Math.round(middle - width / 2)
                            y: timeline.handle.y
                            width: timeline.handle.width
                            height: timeline.handle.height
                            radius: width / 2
                            color: Kirigami.Theme.backgroundColor
                            border.color: Kirigami.Theme.highlightColor
                            border.width: 1
                            opacity: 0.6
                            Accessible.ignored: true
                        }
                        // The pointer over the bar: the bubble below follows it, and each move of it wakes the bars
                        HoverHandler {
                            id: seekHover
                            objectName: "playerSeekHover"
                            property point lastPosition: Qt.point(-1, -1)
                            onPointChanged: {
                                if (point.position.x === lastPosition.x && point.position.y === lastPosition.y)
                                    return;
                                lastPosition = point.position;
                                page.wakeChrome();
                            }
                        }
                        // The time under the pointer, and above it the chapter there when the item has chapters, in a box over the bar that stays inside the bar's width; while the handle is dragged it follows the handle
                        Rectangle {
                            id: seekBubble
                            objectName: "playerSeekBubble"
                            // The pointer's place on the groove from its start edge, whatever the direction of the layout
                            readonly property real fraction: {
                                const span = timeline.availableWidth - timeline.handle.width;
                                if (span <= 0)
                                    return 0;
                                const along = Math.max(0, Math.min(1, (seekHover.point.position.x - timeline.leftPadding - timeline.handle.width / 2) / span));
                                return timeline.mirrored ? 1 - along : along;
                            }
                            readonly property real seconds: timeline.pressed ? timeline.dragSeconds : timeline.from + (timeline.to - timeline.from) * fraction
                            readonly property real middle: timeline.pressed ? timeline.handle.x + timeline.handle.width / 2 : seekHover.point.position.x
                            readonly property real ticks: Math.floor(seconds * 10000000)
                            readonly property int chapterIndex: page.player.chapterAt(ticks)
                            readonly property string chapterName: chapterIndex >= 0 && chapterIndex < page.chapters.length ? page.chapters[chapterIndex].name : ""
                            // The segment the time falls in, by its name
                            readonly property string segmentName: page.segmentTitle(page.player.segmentBands, ticks)
                            visible: timeline.pressed || (seekHover.hovered && timeline.enabled)
                            x: Math.round(Math.max(0, Math.min(middle - width / 2, timeline.width - width)))
                            y: -height - Kirigami.Units.smallSpacing
                            width: bubbleColumn.implicitWidth + Kirigami.Units.largeSpacing * 2
                            height: bubbleColumn.implicitHeight + Kirigami.Units.smallSpacing * 2
                            radius: Kirigami.Units.cornerRadius
                            color: Qt.alpha("black", 0.85)
                            Accessible.ignored: true
                            ColumnLayout {
                                id: bubbleColumn
                                anchors.centerIn: parent
                                spacing: 0
                                Controls.Label {
                                    objectName: "playerSeekBubbleChapter"
                                    Layout.alignment: Qt.AlignHCenter
                                    Layout.maximumWidth: Kirigami.Units.gridUnit * 16
                                    visible: text.length > 0
                                    color: "white"
                                    textFormat: Text.PlainText
                                    maximumLineCount: 1
                                    elide: Text.ElideRight
                                    text: seekBubble.chapterName
                                    Accessible.ignored: true
                                }
                                Controls.Label {
                                    objectName: "playerSeekBubbleSegment"
                                    Layout.alignment: Qt.AlignHCenter
                                    visible: text.length > 0
                                    color: "white"
                                    opacity: 0.8
                                    textFormat: Text.PlainText
                                    text: seekBubble.segmentName
                                    Accessible.ignored: true
                                }
                                Kirigami.Heading {
                                    objectName: "playerSeekBubbleTime"
                                    Layout.alignment: Qt.AlignHCenter
                                    level: 3
                                    color: "white"
                                    font.features: { "tnum": 1 }
                                    textFormat: Text.PlainText
                                    text: page.player.timeText(seekBubble.ticks)
                                    Accessible.ignored: true
                                }
                            }
                        }
                    }
                    Controls.ToolButton {
                        id: timeButton
                        objectName: "playerTimeButton"
                        visible: page.player.durationTicks > 0
                        // As wide as its widest text, so neither the button's frame nor the timeline beside it move while the numbers change
                        Layout.preferredWidth: Math.max(implicitWidth, widestTime.implicitWidth)
                        focusPolicy: Qt.TabFocus
                        font.features: { "tnum": 1 }
                        text: page.endTimeLabel
                        Accessible.name: page.showRemaining ? KI18n.i18nc("@action:button accessible name", "Remaining time %1", page.player.timeText(Math.max(0, page.player.durationTicks - page.player.positionTicks))) : KI18n.i18nc("@action:button accessible name", "Total time %1", page.player.timeText(page.player.durationTicks))
                        Accessible.description: Controls.ToolTip.text
                        Controls.ToolTip.text: page.showRemaining ? KI18n.i18nc("@info:tooltip", "Show total time") : KI18n.i18nc("@info:tooltip", "Show remaining time")
                        Controls.ToolTip.visible: hovered || visualFocus
                        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
                        onClicked: { page.showRemaining = !page.showRemaining; page.wakeChrome(); }
                    }
                    // The time button with its widest text, never shown: the style paints the text inside margins of its own, so only the style can say how wide that is
                    Controls.ToolButton {
                        id: widestTime
                        visible: false
                        font: timeButton.font
                        text: page.widestEndTimeLabel
                    }
                }
                RowLayout {
                    objectName: "playerControlRow"
                    Layout.fillWidth: true
                    spacing: Kirigami.Units.smallSpacing
                    OsdButton {
                        objectName: "playerPreviousButton"
                        visible: page.player.hasPrevious
                        icon.name: "media-skip-backward"
                        text: KI18n.i18n("Previous")
                        onClicked: page.skipPrevious()
                    }
                    OsdButton {
                        id: playButton
                        objectName: "playerPauseButton"
                        text: page.pauseText
                        icon.name: page.pauseIcon
                        enabled: page.canTogglePause
                        onClicked: page.togglePlayback()
                    }
                    OsdButton {
                        objectName: "playerNextButton"
                        visible: page.player.hasNext
                        icon.name: "media-skip-forward"
                        text: KI18n.i18n("Next")
                        onClicked: page.skipNext()
                    }
                    // A click mutes; hover, keyboard focus or a long press show the volume slider; the wheel and, with the focus here, Up and Down change the volume by five
                    OsdButton {
                        id: muteButton
                        objectName: "playerMuteButton"
                        // A device whose volume cannot be set has no volume to show
                        visible: !page.player.casting || page.player.castHasVolume
                        icon.name: page.player.muted || page.player.volume === 0 ? "audio-volume-muted" : page.player.volume < 34 ? "audio-volume-low" : page.player.volume < 67 ? "audio-volume-medium" : "audio-volume-high"
                        text: page.player.muted ? KI18n.i18n("Unmute") : KI18n.i18n("Mute")
                        Accessible.description: KI18n.i18nc("@info volume level", "Volume %1%", page.player.volume)
                        // The volume slider takes the tooltip's place beside the button (a deliberate HIG exception, see the architecture notes)
                        Controls.ToolTip.visible: (hovered || visualFocus) && !volumePopup.opened
                        onClicked: { page.player.toggleMute(); page.wakeChrome(); }
                        onPressAndHold: page.showVolume()
                        onHoveredChanged: hovered ? page.showVolume() : volumeCloser.restart()
                        onVisualFocusChanged: visualFocus ? page.showVolume() : volumeCloser.restart()
                        Keys.onUpPressed: event => { page.stepVolume(1); event.accepted = true; }
                        Keys.onDownPressed: event => { page.stepVolume(-1); event.accepted = true; }
                        VolumeWheel {
                            anchors.fill: parent
                            onStepped: steps => page.stepVolume(steps)
                        }
                    }
                    // The room beside the speaker, which the volume popup keeps to
                    Item {
                        id: controlGap
                        Layout.fillWidth: true
                    }
                    Controls.Label {
                        objectName: "playerEndsAtLabel"
                        // The icon-only row of a narrow window has no room for it
                        visible: text.length > 0 && !page.narrow
                        Layout.rightMargin: Kirigami.Units.largeSpacing
                        textFormat: Text.PlainText
                        text: page.endsAtText
                    }
                    OsdButton {
                        id: audioButton
                        objectName: "playerAudioButton"
                        display: page.narrow ? Controls.AbstractButton.IconOnly : Controls.AbstractButton.TextBesideIcon
                        enabled: page.player.audioTracks.length > 0 && !page.player.casting
                        // The menu role draws the style's menu arrow beside the label
                        Accessible.role: Accessible.ButtonMenu
                        icon.name: "audio-headphones"
                        text: KI18n.i18nc("@action:button audio tracks", "Audio")
                        onClicked: audioMenu.open()
                    }
                    OsdButton {
                        id: subtitlesButton
                        objectName: "playerSubtitlesButton"
                        display: page.narrow ? Controls.AbstractButton.IconOnly : Controls.AbstractButton.TextBesideIcon
                        Accessible.role: Accessible.ButtonMenu
                        icon.name: "media-view-subtitles-symbolic"
                        text: KI18n.i18nc("@action:button subtitle tracks", "Subtitles")
                        enabled: !page.player.casting
                        onClicked: subtitlesMenu.open()
                    }
                    OsdButton {
                        objectName: "playerFullScreenButton"
                        icon.name: page.fullScreen ? "view-restore" : "view-fullscreen"
                        text: page.fullScreenText
                        onClicked: page.toggleFullScreen()
                    }
                    OsdButton {
                        id: moreButton
                        objectName: "playerMoreButton"
                        icon.name: "overflow-menu"
                        text: KI18n.i18nc("@action:button", "More Actions")
                        onClicked: moreMenu.open()
                    }
                }
            }
        }
    }
    // Over the bars and the video, and it stays when the bars go; below the top bar while that is up
    PlaybackInfoOverlay {
        id: playbackInfo
        opacity: page.playbackInfoShown ? 1 : 0
        visible: page.playbackInfoShown || opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: Kirigami.Units.shortDuration; easing.type: Easing.OutCubic }
        }
        player: page.player
        playerSize: page.videoPixelSize
        hdrOutput: page.shell?.hdrOutput ?? null
        anchors.left: parent.left
        anchors.top: parent.top
        anchors.leftMargin: Kirigami.Units.largeSpacing
        anchors.topMargin: osd.wanted ? topBar.height + Kirigami.Units.largeSpacing : Kirigami.Units.largeSpacing
        width: Math.min(Kirigami.Units.gridUnit * 30, page.availableWidth - Kirigami.Units.largeSpacing * 2)
        maximumHeight: page.availableHeight - anchors.topMargin - osd.bottomReach
        Behavior on anchors.topMargin {
            NumberAnimation { duration: Kirigami.Units.longDuration; easing.type: Easing.OutCubic }
        }
        onCloseRequested: page.closePlaybackInfo()
    }
    // Each menu of the bottom bar opens above its button and never over it (below it when there is no room above, cut to the room when there is none either)
    PopupPlacement { popup: audioMenu; anchor: audioButton; preferAbove: true }
    PopupPlacement { popup: subtitlesMenu; anchor: subtitlesButton; preferAbove: true }
    PopupPlacement { popup: moreMenu; anchor: moreButton; preferAbove: true }
    // The menus of the bottom bar belong to the page, not to the bars: they keep the window's colours over the dark bars
    AudioMenu {
        id: audioMenu
        objectName: "playerAudioMenu"
        onAboutToHide: page.popupGone()
        onClosed: page.popupClosed()
    }
    SubtitleSearchDialog {
        id: subtitleSearchDialog
        player: page.player
    }
    FileDialog {
        id: clipSaveDialog
        property bool gif: false
        fileMode: FileDialog.SaveFile
        title: gif ? KI18n.i18n("Save GIF") : KI18n.i18n("Save Video Clip")
        nameFilters: gif ? [KI18n.i18n("GIF images (*.gif)")] : [KI18n.i18n("Video clips (*.mp4 *.webm)")]
        currentFile: page.player.suggestedClipUrl(gif)
        onAccepted: page.player.saveClip(gif, selectedFile)
    }
    // The frame is taken before the dialog opens, and the playback waits for either answer
    FileDialog {
        id: screenshotSaveDialog
        objectName: "playerScreenshotSaveDialog"
        fileMode: FileDialog.SaveFile
        title: KI18n.i18n("Save Screenshot")
        nameFilters: [KI18n.i18n("PNG images (*.png)")]
        onAccepted: {
            if (!page.player.saveScreenshot(selectedFile))
                page.shell?.showPassiveNotification(KI18n.i18n("Could not save the screenshot"));
        }
        onRejected: page.player.cancelScreenshot()
    }

    Connections {
        target: page.player
        // The shell tests load the page without a player
        ignoreUnknownSignals: true
        function onRemoteSubtitleDownloaded(subtitleId) {
            page.shell?.showPassiveNotification(KI18n.i18n("Subtitle downloaded"));
        }
        function onRemoteSubtitleDownloadFailed(subtitleId, httpStatus) {
            page.shell?.showPassiveNotification(KI18n.i18n("The subtitle could not be downloaded: check the connection and try again"));
        }
        function onRemoteSubtitleNotSaved(subtitleId) {
            page.shell?.showPassiveNotification(KI18n.i18n("The server could not save the subtitle: its administrator can check where the library stores subtitles"));
        }
        function onNightModePassthroughDisabled() {
            page.shell?.showPassiveNotification(KI18n.i18n("Night mode is on: passthrough is off until it is turned off"));
        }
    }

    SubtitlesMenu {
        id: subtitlesMenu
        objectName: "playerSubtitlesMenu"
        onAboutToHide: page.popupGone()
        onClosed: page.popupClosed()
    }
    MoreMenu {
        id: moreMenu
        objectName: "playerMoreMenu"
        onAboutToHide: page.popupGone()
        onClosed: page.popupClosed()
        leading: [
            Controls.MenuItem {
                objectName: "playerMoreMiniItem"
                icon.name: "window-minimize-pip"
                text: KI18n.i18nc("@action:button", "Show Mini Player")
                onTriggered: page.leavePlayer()
            },
            Controls.MenuSeparator {}
        ]
    }
    // The right click on the video: the controls of the bars, the mini player, then the longer More Actions list as one submenu so the menu stays short
    Controls.Menu {
        id: contextMenu
        objectName: "playerContextMenu"
        onAboutToHide: page.popupGone()
        onClosed: page.popupClosed()

        // The buttons the page shows over the video are reachable by Tab only: the entries come while their button shows, so the Menu key and a pad's West button reach them
        Controls.MenuItem {
            objectName: "playerContextSkipItem"
            visible: skipButton.shown
            height: visible ? implicitHeight : 0
            icon.name: "media-seek-forward"
            text: skipButton.shownLabel
            onTriggered: { page.player.skipSegment(); page.wakeChrome(); }
        }
        Controls.MenuItem {
            objectName: "playerContextRetryItem"
            visible: !!page.player.errorText && !!page.player.canRetry
            height: visible ? implicitHeight : 0
            icon.name: "view-refresh"
            text: KI18n.i18nc("@action:inmenu", "Try Again")
            onTriggered: page.player.retryPlayback()
        }
        Controls.MenuItem {
            objectName: "playerContextCloseItem"
            visible: !!page.player.errorText
            height: visible ? implicitHeight : 0
            icon.name: "window-close"
            text: KI18n.i18nc("@action:inmenu", "Close Player")
            onTriggered: page.closePlayer()
        }
        Controls.MenuItem {
            objectName: "playerContextCancelClipItem"
            visible: page.player.clipSaving
            height: visible ? implicitHeight : 0
            icon.name: "dialog-cancel"
            text: page.player.clipSavingGif ? KI18n.i18nc("@action:inmenu", "Cancel Saving the GIF") : KI18n.i18nc("@action:inmenu", "Cancel Saving the Clip")
            onTriggered: page.player.cancelClip()
        }
        Controls.MenuItem {
            objectName: "playerContextSyncPlayItem"
            visible: page.grouped
            height: visible ? implicitHeight : 0
            icon.name: "system-users"
            text: KI18n.i18nc("@action:inmenu", "Show SyncPlay Group")
            onTriggered: page.shell?.openSyncPlay()
        }
        Controls.MenuSeparator {
            visible: skipButton.shown || !!page.player.errorText || page.player.clipSaving || page.grouped
            height: visible ? implicitHeight : 0
        }
        Controls.MenuItem {
            objectName: "playerContextPauseItem"
            text: page.pauseText
            icon.name: page.pauseIcon
            enabled: page.canTogglePause
            onTriggered: page.togglePlayback()
        }
        Controls.MenuItem {
            objectName: "playerContextPreviousItem"
            // A menu keeps its entries in place: an entry with nothing to do is disabled, not hidden
            enabled: page.player.hasPrevious
            icon.name: "media-skip-backward"
            text: KI18n.i18n("Previous")
            onTriggered: page.skipPrevious()
        }
        Controls.MenuItem {
            objectName: "playerContextNextItem"
            enabled: page.player.hasNext
            icon.name: "media-skip-forward"
            text: KI18n.i18n("Next")
            onTriggered: page.skipNext()
        }
        Controls.MenuSeparator {}
        AudioMenu {
            objectName: "playerContextAudioMenu"
            namePrefix: "playerContext"
            enabled: page.player.audioTracks.length > 0 && !page.player.casting
            title: KI18n.i18nc("@action:button audio tracks", "Audio")
            icon.name: "audio-headphones"
        }
        SubtitlesMenu {
            objectName: "playerContextSubtitlesMenu"
            namePrefix: "playerContext"
            enabled: !page.player.casting
            title: KI18n.i18nc("@action:button subtitle tracks", "Subtitles")
            icon.name: "media-view-subtitles-symbolic"
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            objectName: "playerContextFullScreenItem"
            icon.name: page.fullScreen ? "view-restore" : "view-fullscreen"
            text: page.fullScreenText
            onTriggered: page.toggleFullScreen()
        }
        Controls.MenuItem {
            objectName: "playerContextMiniItem"
            icon.name: "window-minimize-pip"
            text: KI18n.i18nc("@action:button", "Show Mini Player")
            onTriggered: page.leavePlayer()
        }
        MoreMenu {
            id: contextMoreMenu
            objectName: "playerContextMoreMenu"
            namePrefix: "playerContextMore"
            title: KI18n.i18n("More Actions")
            icon.name: "overflow-menu"
        }
    }
    Controls.Popup {
        id: volumePopup
        objectName: "playerVolumePopup"
        // Beside the speaker, on the side of the reading direction where the panel has room, centred on it: above it, it would cover the elapsed time
        parent: muteButton
        x: muteButton.mirrored ? -width - Kirigami.Units.smallSpacing : muteButton.width + Kirigami.Units.smallSpacing
        y: Math.round((muteButton.height - height) / 2)
        // The keyboard stays with the speaker button and the page; a press on the speaker mutes and keeps the slider. No CloseOnEscape: its Escape shortcut would make the window's ambiguous and neither would fire, so the page's back closes it
        focus: false
        modal: false
        closePolicy: Controls.Popup.CloseOnPressOutsideParent
        padding: Kirigami.Units.smallSpacing
        // Only the way out fades: an enter transition would hold `opened` back, which the page's Escape and hover rules read; the exit leaves the opacity at 0, so each show puts it back
        onAboutToShow: opacity = 1
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Kirigami.Units.shortDuration; easing.type: Easing.InCubic }
        }
        // The window's colours, like the menus, not the dark bars' its parent has
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        // The bars hiding close it without waking them again
        onAboutToHide: page.popupClosedAt = Date.now()
        onClosed: if (page.showChrome) chromeTimer.restart()
        contentItem: Item {
            implicitWidth: volumeRow.implicitWidth
            implicitHeight: volumeRow.implicitHeight
            HoverHandler {
                id: volumeHover
                onHoveredChanged: if (!hovered) volumeCloser.restart()
            }
            // The slider, then the level at the far end from the speaker
            RowLayout {
                id: volumeRow
                anchors.fill: parent
                spacing: Kirigami.Units.smallSpacing
                Controls.Slider {
                    id: volumeSlider
                    objectName: "playerVolumeSlider"
                    Layout.alignment: Qt.AlignVCenter
                    // Seven grid units, or less where the next controls start sooner, so the popup covers none of them; three at least
                    Layout.preferredWidth: Math.max(Kirigami.Units.gridUnit * 3, Math.min(Kirigami.Units.gridUnit * 7, controlGap.width - volumePopup.leftPadding - volumePopup.rightPadding - volumeRow.spacing - volumeLevel.width))
                    orientation: Qt.Horizontal
                    focusPolicy: Qt.NoFocus
                    from: 0
                    to: page.player.maxVolume
                    // The level moves by five; the style would draw a tick mark at every step
                    stepSize: 5
                    Kirigami.StyleHints.tickMarkStepSize: -1
                    value: page.player.volume
                    onMoved: { page.player.setVolume(Math.round(value)); page.wakeChrome(); }
                    onPressedChanged: if (!pressed) volumeCloser.restart()
                    Accessible.name: KI18n.i18n("Volume")
                }
                // As wide as the widest level, so the popup keeps its width while the level changes
                Controls.Label {
                    id: volumeLevel
                    objectName: "playerVolumeLevel"
                    Layout.alignment: Qt.AlignVCenter
                    Layout.preferredWidth: Math.max(implicitWidth, widestVolume.implicitWidth)
                    horizontalAlignment: Text.AlignRight
                    font.features: { "tnum": 1 }
                    text: KI18n.i18nc("@label volume level", "%1%", page.player.volume)
                }
                // The level label with the widest level, never shown, measured the way the label renders
                Controls.Label {
                    id: widestVolume
                    visible: false
                    font: volumeLevel.font
                    text: KI18n.i18nc("@label volume level", "%1%", page.player.maxVolume)
                }
            }
            // Above the slider for the wheel only: presses go through to it
            VolumeWheel {
                anchors.fill: parent
                onStepped: steps => page.stepVolume(steps)
            }
        }
    }
    // The slider goes a moment after neither the pointer, the keyboard nor a drag holds it any more
    Timer {
        id: volumeCloser
        interval: 400
        onTriggered: {
            if (!muteButton.hovered && !muteButton.visualFocus && !volumeHover.hovered && !volumeSlider.pressed)
                volumePopup.close();
        }
    }
    Controls.Popup {
        id: queuePanel
        objectName: "nowPlayingPanel"
        modal: false
        focus: true
        // Where the bottom panel starts: the queue sits above it, since More Actions (a button of the panel) opens it and it must not cover that button
        readonly property real controlsTop: bottomBar.y
        width: Math.min(page.availableWidth, Kirigami.Units.gridUnit * 27)
        height: Math.max(0, Math.min(page.availableHeight * 0.75, Kirigami.Units.gridUnit * 32, controlsTop - Kirigami.Units.smallSpacing))
        x: page.availableWidth - width
        y: controlsTop - Kirigami.Units.smallSpacing - height
        closePolicy: Controls.Popup.CloseOnEscape | Controls.Popup.CloseOnPressOutside
        // Only the way out fades: an enter transition would hold `opened` back, which the page's Escape and hover rules read; the exit leaves the opacity at 0, so each show puts it back
        onAboutToShow: opacity = 1
        exit: Transition {
            NumberAnimation { property: "opacity"; from: 1; to: 0; duration: Kirigami.Units.shortDuration; easing.type: Easing.InCubic }
        }
        // The hide timer gives way while the panel is open: it starts again when the panel goes
        onAboutToHide: page.popupGone()
        onClosed: page.popupClosed()
        ColumnLayout {
            anchors.fill: parent
            Controls.Label { text: KI18n.i18n("Now Playing Queue"); font.bold: true }
            ListView {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                model: page.connection.queue
                delegate: Controls.ItemDelegate {
                    id: queueRow
                    required property int index
                    required property string itemId
                    required property string name
                    width: ListView.view.width
                    highlighted: page.player.currentIndex === index
                    Accessible.name: name
                    // The style shows its own tooltip, with the delegate's empty text, for a truncated label: the plain one below replaces it
                    Controls.ToolTip.visible: false
                    onClicked: { page.player.playQueue(index); queuePanel.close(); }

                    // The item's name comes from the server: plain text only
                    contentItem: Controls.Label {
                        id: queueName
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        textFormat: Text.PlainText
                        text: queueRow.name
                        color: queueRow.highlighted || queueRow.down ? Kirigami.Theme.highlightedTextColor : Kirigami.Theme.textColor
                    }

                    PlainToolTip {
                        visible: queueRow.hovered && queueName.truncated
                        text: queueRow.name
                    }
                }
            }
        }
    }

    // A click on a bar, beside its controls, is not a click on the video: it neither pauses nor toggles full screen; the user's handler wakes the bars
    component BarClickGuard: MouseArea {
        anchors.fill: parent
        acceptedButtons: Qt.AllButtons
    }
    // A button that stands alone on the top line, a box of the bars as high as the one of Back; its text is the tooltip when only the icon shows. The keys stay with the page: Tab reaches it
    component TopAction: Controls.Button {
        id: action

        // The desktop style gives a button the colours of the Button set, the window's, as the other boxes have, are asked for again
        Kirigami.Theme.colorSet: Kirigami.Theme.Window
        Kirigami.Theme.inherit: false
        Layout.alignment: Qt.AlignVCenter
        Layout.preferredHeight: topBar.boxSize
        hoverEnabled: true
        focusPolicy: Qt.TabFocus
        display: page.narrow ? Controls.AbstractButton.IconOnly : Controls.AbstractButton.TextBesideIcon
        leftPadding: Kirigami.Units.largeSpacing
        rightPadding: Kirigami.Units.largeSpacing
        topPadding: 0
        bottomPadding: 0
        Controls.ToolTip.visible: display === Controls.AbstractButton.IconOnly && (hovered || visualFocus)
        Controls.ToolTip.delay: Kirigami.Units.toolTipDelay
        // The style draws the text and the icon in its own background: both are drawn here, with the box
        background: OsdBox {
            control: action
            showIcon: false
        }
        contentItem: RowLayout {
            spacing: Kirigami.Units.smallSpacing
            opacity: action.enabled ? 1 : 0.4

            Kirigami.Icon {
                visible: action.icon.name !== ""
                source: action.icon.name
                color: Kirigami.Theme.textColor
                Layout.preferredWidth: Kirigami.Units.iconSizes.smallMedium
                Layout.preferredHeight: Kirigami.Units.iconSizes.smallMedium
            }
            Controls.Label {
                visible: action.display !== Controls.AbstractButton.IconOnly
                text: action.text
                textFormat: Text.PlainText
                color: Kirigami.Theme.textColor
                elide: Text.ElideRight
                Accessible.ignored: true
            }
        }
    }
    // A panel of the bars: a click on it is not a click on the video
    component OsdPanel: OsdBox {
        BarClickGuard { onClicked: page.wakeChrome() }
    }
    // The wheel steps the volume: five per notch, a touchpad's travel added up to whole notches
    component VolumeWheel: MouseArea {
        id: wheelArea
        signal stepped(int steps)
        property real travel: 0
        property double lastWheel: 0
        acceptedButtons: Qt.NoButton
        onWheel: wheel => {
            // A half notch left from a pause ago or from the other direction does not count
            const now = Date.now();
            if (now - wheelArea.lastWheel > 500 || wheelArea.travel * wheel.angleDelta.y < 0)
                wheelArea.travel = 0;
            wheelArea.lastWheel = now;
            wheelArea.travel += wheel.angleDelta.y;
            while (Math.abs(wheelArea.travel) >= 120) {
                const up = wheelArea.travel > 0;
                wheelArea.travel -= up ? 120 : -120;
                wheelArea.stepped(up ? 1 : -1);
            }
        }
    }
    // The entries of the Audio menu: the bottom bar's menu and the context menu's submenu are both one of these
    component AudioMenu: Controls.Menu {
        id: self
        // The prefix of the entries' object names, so a second instance has names of its own
        property string namePrefix: "player"
        Instantiator {
            model: page.player.audioTracks
            delegate: PlainMenuItem {
                required property var modelData
                plainText: modelData.name
                checkable: true
                autoExclusive: true
                checked: modelData.selected
                onTriggered: page.player.selectAudioTrack(modelData.id)
            }
            onObjectAdded: (index, object) => self.insertItem(index, object)
            onObjectRemoved: (index, object) => self.removeItem(object)
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            objectName: self.namePrefix + "NightMode"
            text: KI18n.i18n("Night Mode")
            checkable: true
            checked: page.player.nightMode
            onTriggered: page.player.setNightMode(checked)
        }
    }
    // The entries of the Subtitles menu, likewise
    component SubtitlesMenu: Controls.Menu {
        id: self
        property string namePrefix: "player"
        Controls.MenuItem {
            objectName: self.namePrefix + "SubtitlesOff"
            text: KI18n.i18nc("@item:inmenu no subtitles", "Off")
            checkable: true
            autoExclusive: true
            checked: !page.player.subtitleTracks.some(track => track.selected)
            onTriggered: page.player.selectSubtitleTrack(0)
        }
        Instantiator {
            model: page.player.subtitleTracks
            delegate: PlainMenuItem {
                required property var modelData
                plainText: modelData.name
                checkable: true
                autoExclusive: true
                checked: modelData.selected
                onTriggered: page.player.selectSubtitleTrack(modelData.id)
            }
            onObjectAdded: (index, object) => self.insertItem(index + 1, object)
            onObjectRemoved: (index, object) => self.removeItem(object)
        }
        // mpv's second subtitle slot: a text track other than the primary
        Controls.Menu {
            id: secondarySubtitlesMenu
            objectName: self.namePrefix + "SecondarySubtitlesMenu"
            title: KI18n.i18n("Secondary Subtitles")
            enabled: page.player.subtitleTracks.some(track => track.text && !track.selected)
            Controls.MenuItem {
                objectName: self.namePrefix + "SecondarySubtitlesOff"
                text: KI18n.i18nc("@item:inmenu no second subtitle", "Off")
                checkable: true
                autoExclusive: true
                checked: !page.player.subtitleTracks.some(track => track.secondary)
                onTriggered: page.player.selectSecondarySubtitleTrack(0)
            }
            Instantiator {
                model: page.player.subtitleTracks
                delegate: PlainMenuItem {
                    required property var modelData
                    visible: Boolean(modelData.text && !modelData.selected)
                    plainText: modelData.name
                    checkable: true
                    autoExclusive: true
                    checked: Boolean(modelData.secondary)
                    onTriggered: page.player.selectSecondarySubtitleTrack(modelData.id)
                }
                onObjectAdded: (index, object) =>
                                secondarySubtitlesMenu.insertItem(index + 1, object)
                onObjectRemoved: (index, object) => secondarySubtitlesMenu.removeItem(object)
            }
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            objectName: self.namePrefix + "AddFile"
            text: KI18n.i18n("Add Subtitle File…")
            enabled: !page.player.casting
            onTriggered: subtitleFileDialog.open()
        }
        Controls.MenuSeparator { visible: page.player.canManageSubtitles }
        Controls.MenuItem {
            objectName: self.namePrefix + "SearchOnline"
            text: KI18n.i18n("Search Online Subtitles…")
            visible: page.player.canManageSubtitles && !page.player.localPlayback
            enabled: !page.player.casting
            onTriggered: subtitleSearchDialog.open()
        }
        Controls.MenuSeparator { visible: page.player.externalSubtitles.length > 0 }
        Controls.MenuItem {
            text: KI18n.i18n("Download External Subtitles")
            enabled: false
            visible: page.player.externalSubtitles.length > 0
        }
        Instantiator {
            model: page.player.externalSubtitles
            delegate: PlainMenuItem {
                required property var modelData
                plainText: modelData.name
                onTriggered: page.player.downloadSubtitle(modelData.index)
            }
            onObjectAdded: (index, object) => self.addItem(object)
            onObjectRemoved: (index, object) => self.removeItem(object)
        }
    }
    // The entries of More Actions, likewise; a second instance adds its own `leading` entries in front
    component MoreMenu: Controls.Menu {
        id: moreRoot
        // The prefix of the entries' object names, so a second instance has names of its own
        property string namePrefix: "player"
        // Entries that come before the common ones, in order
        property list<QtObject> leading
        Component.onCompleted: {
            for (let i = 0; i < leading.length; ++i) {
                if (typeof leading[i].addMenu === "function")
                    insertMenu(i, leading[i]);
                else
                    insertItem(i, leading[i]);
            }
        }
        Controls.MenuItem {
            objectName: moreRoot.namePrefix + "ShuffleItem"
            text: KI18n.i18n("Shuffle")
            icon.name: "media-playlist-shuffle"
            checkable: true
            checked: page.player.shuffle
            // A series started from one of its episodes plays in order: only a queue shuffles, and a shuffle that is on can always be turned off; in a group it is the group's queue
            enabled: page.groupFollowing ? page.syncPlay.queue.count > 1 || page.player.shuffle : page.player.queueCount > 1 || page.player.shuffle
            onTriggered: page.player.setShuffle(!page.player.shuffle)
        }
        Controls.Menu {
            objectName: moreRoot.namePrefix + "RepeatMenu"
            title: KI18n.i18n("Repeat")
            icon.name: "media-playlist-repeat"
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "RepeatOff"
                text: KI18n.i18nc("@item:inmenu repeat", "Off")
                checkable: true
                autoExclusive: true
                checked: page.player.repeatMode === 0
                onTriggered: page.player.setRepeatMode(0)
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "RepeatAll"
                text: KI18n.i18nc("@item:inmenu repeat", "All")
                // A lone item repeats as the current item only; a repeat of all that is on can always be turned off
                enabled: page.groupFollowing || page.player.queueCount > 0 || page.player.hasNext || page.player.hasPrevious || page.player.repeatMode === 1
                checkable: true
                autoExclusive: true
                checked: page.player.repeatMode === 1
                onTriggered: page.player.setRepeatMode(1)
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "RepeatOne"
                text: KI18n.i18nc("@item:inmenu repeat", "Current Item")
                checkable: true
                autoExclusive: true
                checked: page.player.repeatMode === 2
                onTriggered: page.player.setRepeatMode(2)
            }
        }
        Controls.Menu {
            id: speedMenu
            objectName: moreRoot.namePrefix + "SpeedMenu"
            // A group plays at its own pace, and a cast has no local rate
            enabled: !page.groupFollowing && !page.player.casting
            title: KI18n.i18n("Playback Speed")
            icon.name: "speedometer"
            readonly property var steps: [0.5, 0.75, 1, 1.25, 1.5, 2, 3, 4]
            // The default speed setting takes any value from 0.5 to 4 and the player may be at one that is no step: it shows as an entry of its own, checked, in its place among the steps (a real property, so the entries are built again only when this value changes and not at every change of the player)
            readonly property real customRate: speedMenu.steps.some(step => Math.abs(step - page.player.rate) < 0.005) ? 0 : page.player.rate
            Instantiator {
                model: speedMenu.customRate > 0 ? speedMenu.steps.concat([speedMenu.customRate]).sort((a, b) => a - b) : speedMenu.steps
                delegate: Controls.MenuItem {
                    required property real modelData
                    text: KI18n.i18nc("@item:inmenu playback speed, %1 is the factor", "%1×", modelData)
                    checkable: true
                    autoExclusive: true
                    // mpv round-trips the speed as a double: a near-one value is the 1× step
                    checked: Math.abs(page.player.rate - modelData) < 0.005
                    onTriggered: page.player.setRate(modelData)
                }
                onObjectAdded: (index, object) => speedMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => speedMenu.removeItem(object)
            }
        }
        // This playback only
        Controls.Menu {
            objectName: moreRoot.namePrefix + "AspectMenu"
            title: KI18n.i18nc("@title:menu", "Aspect Ratio")
            icon.name: "zoom-fit-best"
            enabled: !page.player.casting
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "normal"; text: KI18n.i18nc("@item:inmenu aspect ratio", "Auto") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "zoom"; text: KI18n.i18nc("@item:inmenu aspect ratio", "Zoom") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "stretch"; text: KI18n.i18nc("@item:inmenu aspect ratio", "Stretch") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "force_4_3"; text: KI18n.i18nc("@item:inmenu aspect ratio", "4:3") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "force_16_9"; text: KI18n.i18nc("@item:inmenu aspect ratio", "16:9") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "force_16_9_if_4_3"; text: KI18n.i18nc("@item:inmenu aspect ratio", "Widescreen for 4:3 Video") }
            AspectItem { namePrefix: moreRoot.namePrefix; mode: "noscaling"; text: KI18n.i18nc("@item:inmenu aspect ratio", "Original Size") }
        }
        // A server max bit rate for this playback; disabled for local files, groups and without the transcode policy
        Controls.Menu {
            id: qualityMenu
            objectName: moreRoot.namePrefix + "QualityMenu"
            title: KI18n.i18n("Quality")
            icon.name: "view-statistics"
            enabled: page.player.qualityAvailable && !page.player.qualitySwitching && !page.player.casting
            Instantiator {
                model: page.player.qualitySteps
                delegate: PlainMenuItem {
                    required property var modelData
                    plainText: modelData.text
                    checkable: true
                    autoExclusive: true
                    checked: modelData.checked
                    onTriggered: page.player.setQuality(modelData.cap)
                }
                onObjectAdded: (index, object) => qualityMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => qualityMenu.removeItem(object)
            }
        }
        // Disabled rather than hidden when the item has none
        Controls.Menu {
            id: chaptersMenu
            objectName: moreRoot.namePrefix + "ChaptersMenu"
            title: KI18n.i18nc("@title:menu", "Chapters")
            icon.name: "bookmarks"
            enabled: page.chapters.length > 0
            Instantiator {
                model: page.chapters
                delegate: PlainMenuItem {
                    required property var modelData
                    required property int index
                    objectName: moreRoot.namePrefix + "Chapter_" + index
                    plainText: KI18n.i18nc("@item:inmenu chapter, %1 is its start time and %2 its name", "%1 — %2", modelData.time, modelData.name)
                    checkable: true
                    autoExclusive: true
                    checked: page.player.currentChapter === index
                    onTriggered: page.player.jumpToChapter(index)
                }
                onObjectAdded: (index, object) => chaptersMenu.insertItem(index, object)
                onObjectRemoved: (index, object) => chaptersMenu.removeItem(object)
            }
        }
        Controls.Menu {
            title: KI18n.i18n("AV Sync")
            icon.name: "settings-configure"
            enabled: !page.player.casting
            Controls.MenuItem { text: KI18n.i18n("Audio delay: %1 s", page.delayText(page.player.audioDelay)); enabled: false }
            Controls.MenuItem { text: KI18n.i18n("Audio earlier (−0.1 s)"); onTriggered: page.stepDelay(true, -0.1) }
            Controls.MenuItem { text: KI18n.i18n("Audio later (+0.1 s)"); onTriggered: page.stepDelay(true, 0.1) }
            Controls.MenuItem { text: KI18n.i18n("Reset the Audio Delay"); enabled: page.player.audioDelay !== 0; onTriggered: page.setDelay(true, 0) }
            Controls.MenuSeparator {}
            Controls.MenuItem { text: KI18n.i18n("Subtitle delay: %1 s", page.delayText(page.player.subtitleDelay)); enabled: false }
            Controls.MenuItem { text: KI18n.i18n("Subtitles earlier (−0.1 s)"); onTriggered: page.stepDelay(false, -0.1) }
            Controls.MenuItem { text: KI18n.i18n("Subtitles later (+0.1 s)"); onTriggered: page.stepDelay(false, 0.1) }
            Controls.MenuItem { text: KI18n.i18n("Reset the Subtitle Delay"); enabled: page.player.subtitleDelay !== 0; onTriggered: page.setDelay(false, 0) }
        }
        // Debanding and the shaders of the profile's shaders folder, on or off while the picture plays; the entries are read again each time the menu opens
        Controls.Menu {
            id: enhancementMenu
            objectName: moreRoot.namePrefix + "EnhancementMenu"
            title: KI18n.i18nc("@title:menu", "Video Enhancement")
            icon.name: "video-display"
            enabled: !page.player.casting
            onAboutToShow: page.player.refreshEnhancements()
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "Deband"
                text: KI18n.i18nc("@action:inmenu", "Deband")
                checkable: true
                checked: page.player.deband
                onTriggered: page.player.setDeband(!page.player.deband)
            }
            Controls.MenuSeparator {}
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "NoShaders"
                text: KI18n.i18nc("@info:status in a menu", "No shader files in the profile’s shaders folder")
                visible: page.player.shaders.length === 0
                enabled: false
            }
            Instantiator {
                model: page.player.shaders
                delegate: PlainMenuItem {
                    required property var modelData
                    required property int index
                    objectName: moreRoot.namePrefix + "Shader_" + index
                    plainText: modelData.name
                    checkable: true
                    checked: page.player.activeShaders.indexOf(modelData.file) >= 0
                    onTriggered: page.player.setShader(modelData.file, page.player.activeShaders.indexOf(modelData.file) < 0)
                }
                // After the Deband entry, the separator and the hint
                onObjectAdded: (index, object) => enhancementMenu.insertItem(index + 3, object)
                onObjectRemoved: (index, object) => enhancementMenu.removeItem(object)
            }
        }
        Controls.Menu {
            id: sleepMenu
            objectName: "playerSleepMenu"
            title: page.player.sleepAtEndOfItem ? KI18n.i18n("Sleep: End of Current Item")
                 : page.player.sleepAtEndOfQueue ? KI18n.i18n("Sleep: End of Queue")
                 : page.player.sleepRemainingMinutes > 0 ? KI18n.i18n("Sleep: %1 min", page.player.sleepRemainingMinutes)
                 : KI18n.i18n("Sleep Timer")
            icon.name: "chronometer"
            Controls.MenuItem {
                text: KI18n.i18n("Off")
                checkable: true
                autoExclusive: true
                checked: !page.player.sleepAtEndOfItem && !page.player.sleepAtEndOfQueue && page.player.sleepRemainingMinutes === 0
                onTriggered: page.player.setSleepTimer(0)
            }
            Controls.MenuItem {
                text: KI18n.i18n("End of Current Item")
                checkable: true
                autoExclusive: true
                checked: page.player.sleepAtEndOfItem
                onTriggered: page.player.setSleepAtEndOfItem(true)
            }
            Controls.MenuItem {
                text: KI18n.i18n("End of Queue")
                checkable: true
                autoExclusive: true
                checked: page.player.sleepAtEndOfQueue
                onTriggered: page.player.setSleepAtEndOfQueue(true)
            }
            Controls.MenuSeparator {}
            Instantiator {
                model: [15, 30, 45, 60, 90, 120]
                delegate: Controls.MenuItem {
                    required property int modelData
                    text: KI18n.i18np("%1 minute", "%1 minutes", modelData)
                    onTriggered: page.player.setSleepTimer(modelData)
                }
                // After the fixed entries and the separator
                onObjectAdded: (index, object) => sleepMenu.addItem(object)
                onObjectRemoved: (index, object) => sleepMenu.removeItem(object)
            }
        }
        // The tracks, speed and aspect the next episodes of this series would start with
        Controls.MenuItem {
            objectName: moreRoot.namePrefix + "ForgetSeriesItem"
            text: KI18n.i18nc("@action:inmenu", "Forget Series Choices")
            icon.name: "edit-clear-history"
            enabled: page.player.hasSeriesChoices
            onTriggered: page.player.forgetSeriesChoices()
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            objectName: moreRoot.namePrefix + "QueueItem"
            text: KI18n.i18n("Now Playing Queue")
            icon.name: "media-track-queue-amarok"
            visible: !page.player.localPlayback
            onTriggered: queuePanel.open()
        }
        Controls.MenuItem {
            text: KI18n.i18n("Screenshot")
            // The full-colour camera-photo of breeze has path data Qt's SVG renderer truncates, with a warning on every draw
            icon.name: "camera-photo-symbolic"
            enabled: !page.player.casting
            onTriggered: {
                page.wakeChrome();
                page.takeScreenshot();
            }
        }
        Controls.Menu {
            id: clipMenu
            objectName: moreRoot.namePrefix + "ClipMenu"
            title: KI18n.i18n("Clip")
            icon.name: "media-record"
            enabled: !page.player.casting
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipStart"
                text: KI18n.i18n("Set Start")
                enabled: page.player.active
                onTriggered: page.player.markClipStart()
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipEnd"
                text: KI18n.i18n("Set End")
                enabled: page.player.active
                onTriggered: page.player.markClipEnd()
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipLoop"
                text: KI18n.i18n("Loop the Marked Part")
                checkable: true
                checked: page.player.clipLooping
                enabled: page.player.canLoopClip || page.player.clipLooping
                onTriggered: page.player.setClipLooping(!page.player.clipLooping)
            }
            Controls.MenuSeparator {}
            // The marks in words, then the reason neither Save entry can be used
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipLine"
                text: page.player.clipLine
                visible: text.length > 0
                enabled: false
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipReason"
                text: page.player.clipReason
                visible: text.length > 0
                enabled: false
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipLengthReason"
                text: page.player.clipLengthReason
                visible: text.length > 0
                enabled: false
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipSaveVideo"
                text: KI18n.i18n("Save Video Clip…")
                enabled: page.player.clipVideoEnabled
                onTriggered: {
                    clipSaveDialog.gif = false;
                    clipSaveDialog.open();
                }
            }
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipSaveGif"
                text: KI18n.i18n("Save GIF…")
                enabled: page.player.clipGifEnabled
                onTriggered: {
                    clipSaveDialog.gif = true;
                    clipSaveDialog.open();
                }
            }
            Controls.MenuSeparator {}
            Controls.MenuItem {
                objectName: moreRoot.namePrefix + "ClipClear"
                text: KI18n.i18n("Clear Clip")
                enabled: page.player.clipStartTicks >= 0 || page.player.clipEndTicks >= 0
                onTriggered: page.player.clearClip()
            }
        }
        Controls.MenuItem {
            objectName: moreRoot.namePrefix + "PlaybackInfoItem"
            text: KI18n.i18nc("@action:inmenu", "Playback Info")
            icon.name: "dialog-information"
            checkable: true
            checked: page.playbackInfoShown
            onTriggered: page.playbackInfoShown = !page.playbackInfoShown
        }
        Controls.MenuSeparator {}
        Controls.MenuItem {
            objectName: moreRoot.namePrefix + "LockItem"
            icon.name: "object-locked"
            text: KI18n.i18nc("@action:inmenu", "Keep Controls Visible")
            checkable: true
            checked: page.osdLocked
            onTriggered: page.osdLocked = !page.osdLocked
        }
    }
    // A checkable entry of the Aspect Ratio menu: it follows the player's mode and sets it
    component AspectItem: Controls.MenuItem {
        required property string mode
        property string namePrefix: "player"
        objectName: namePrefix + "Aspect_" + mode
        checkable: true
        autoExclusive: true
        checked: page.player.aspectMode === mode
        onTriggered: page.player.setAspectMode(mode)
    }
}
