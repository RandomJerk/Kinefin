// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDBusConnection>
#include <QObject>
#include <QString>
#include <QTimer>

namespace Kinefin {
class PlayerController;

// Keeps the computer from suspending while a cast plays, from the renderer's load (its opening and buffering included), through the Inhibit portal with the suspend flag only: the screen may still turn off, since the video is on another screen. With Scope::CastAndScreen it also keeps the screen on while the player plays here (opening, loading and buffering included) with the idle flag, in place of ScreenSaverInhibitor, since a portal needs no D-Bus grant in the Flatpak. The portal's request is closed when playback pauses or ends, and on destruction; a move between this screen and a cast closes one request and opens the other. A desktop without the portal is warned about once per flag
class SuspendInhibitor final : public QObject {
    Q_OBJECT
  public:
    enum class Scope { Cast, CastAndScreen };

    SuspendInhibitor(PlayerController &player, const QDBusConnection &bus,
                     Scope scope = Scope::Cast, QObject *parent = nullptr);
    ~SuspendInhibitor() override;

    // For the tests: whether the portal granted an inhibition that is still held
    bool inhibiting() const { return !m_handle.isEmpty(); }

  private:
    uint wantedFlags() const;
    void update();
    void release();

    // Read a turn of the event loop after the player changed: an episode that ends and starts the next one on the same device passes through Stopped
    QTimer m_settle;

    PlayerController &m_player;
    QDBusConnection m_bus;
    const Scope m_scope;
    // The portal's request object: closing it ends the inhibition
    QString m_handle;
    // The portal flags that m_handle was granted for
    uint m_heldFlags = 0;
    bool m_pending = false;
    uint m_warnedFlags = 0;
    // The flags whose last try failed during this run of playback: the next try waits for the next run
    uint m_failedFlags = 0;
};
} // namespace Kinefin
