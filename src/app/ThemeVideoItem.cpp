// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ThemeVideoItem.h"
#include "player/ThemeMediaController.h"

#include <MpvController>

ThemeVideoItem::ThemeVideoItem(QQuickItem *parent) : MpvAbstractItem(parent)
{
    connect(this, &MpvAbstractItem::ready, this, [this] {
        m_ready = true;
        attachWhenReady();
    });
    // Queued from MpvQt's worker thread
    connect(mpvController(), &MpvController::fileLoaded, this, [this] {
        if (m_showing)
            return;
        m_showing = true;
        Q_EMIT showingChanged();
    });
}

ThemeVideoItem::~ThemeVideoItem()
{
    if (m_controller)
        m_controller->detachVideo(this);
}

QObject *ThemeVideoItem::controller() const
{
    return m_controller.data();
}

void ThemeVideoItem::setController(QObject *object)
{
    auto *candidate = qobject_cast<Kinefin::ThemeMediaController *>(object);
    if (candidate == m_controller)
        return;
    if (m_controller)
        m_controller->detachVideo(this);
    m_controller = candidate;
    attachWhenReady();
    Q_EMIT controllerChanged();
}

void ThemeVideoItem::attachWhenReady()
{
    if (m_ready && m_controller)
        m_controller->attachVideo(this, mpvController());
}
