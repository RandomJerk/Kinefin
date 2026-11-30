// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "integration/SuspendInhibitor.h"

#include "player/PlayerController.h"

#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QVariantMap>
#include <KLocalizedString>

namespace Kinefin {
namespace {
const QString kService = QStringLiteral("org.freedesktop.portal.Desktop");
const QString kPath = QStringLiteral("/org/freedesktop/portal/desktop");
const QString kInhibit = QStringLiteral("org.freedesktop.portal.Inhibit");
const QString kRequest = QStringLiteral("org.freedesktop.portal.Request");
// The Inhibit portal's flags: 4 is Suspend, 8 is Idle (1 Logout, 2 User Switch)
constexpr uint kSuspend = 4;
constexpr uint kIdle = 8;
// The longest the exit waits for the release; the portal drops a dead client's inhibitions anyway
constexpr int kReleaseTimeoutMs = 500;
} // namespace

SuspendInhibitor::SuspendInhibitor(PlayerController &player, const QDBusConnection &bus,
                                   Scope scope, QObject *parent)
    : QObject(parent), m_player(player), m_bus(bus), m_scope(scope)
{
    m_settle.setSingleShot(true);
    m_settle.setInterval(0);
    connect(&m_settle, &QTimer::timeout, this, &SuspendInhibitor::update);
    connect(&m_player, &PlayerController::changed, &m_settle, qOverload<>(&QTimer::start));
    update();
}

SuspendInhibitor::~SuspendInhibitor()
{
    if (m_handle.isEmpty() || !m_bus.isConnected())
        return;
    const QDBusMessage call =
        QDBusMessage::createMethodCall(kService, m_handle, kRequest, QStringLiteral("Close"));
    m_bus.call(call, QDBus::Block, kReleaseTimeoutMs);
}

uint SuspendInhibitor::wantedFlags() const
{
    if (m_player.status() != PlayerController::Status::Playing)
        return 0;
    if (m_player.casting())
        return kSuspend;
    return m_scope == Scope::CastAndScreen ? kIdle : 0;
}

void SuspendInhibitor::update()
{
    const uint wanted = wantedFlags();
    if (m_failedFlags != wanted)
        m_failedFlags = 0;
    if (m_heldFlags != wanted)
        release();
    if (wanted == 0 || !m_handle.isEmpty() || m_pending || m_failedFlags != 0
        || !m_bus.isConnected())
        return;
    const QString reason =
        wanted == kSuspend
            ? i18nc("@info reason the desktop shows for staying awake",
                    "Casting a video to another device")
            : i18nc("@info reason the desktop shows for keeping the screen on", "Playing a video");
    QDBusMessage call =
        QDBusMessage::createMethodCall(kService, kPath, kInhibit, QStringLiteral("Inhibit"));
    call << QString() << wanted << QVariantMap{{QStringLiteral("reason"), reason}};
    m_pending = true;
    auto *watcher = new QDBusPendingCallWatcher(m_bus.asyncCall(call), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this,
            [this, wanted](QDBusPendingCallWatcher *finished) {
                finished->deleteLater();
                m_pending = false;
                const QDBusPendingReply<QDBusObjectPath> reply = *finished;
                if (reply.isError()) {
                    if (!(m_warnedFlags & wanted)) {
                        if (wanted == kSuspend)
                            qWarning("The computer may suspend while casting: %s",
                                     qPrintable(reply.error().message()));
                        else
                            qWarning("The screen may turn off during playback: %s",
                                     qPrintable(reply.error().message()));
                    }
                    m_warnedFlags |= wanted;
                    m_failedFlags = wanted;
                    update();
                    return;
                }
                m_handle = reply.value().path();
                m_heldFlags = wanted;
                // Playback may have paused, ended or moved between this screen and a cast while the answer was on its way
                update();
            });
}

void SuspendInhibitor::release()
{
    if (m_handle.isEmpty())
        return;
    const QDBusMessage call =
        QDBusMessage::createMethodCall(kService, m_handle, kRequest, QStringLiteral("Close"));
    m_handle.clear();
    m_heldFlags = 0;
    m_bus.asyncCall(call);
}
} // namespace Kinefin
