// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QPointer>
#include <QtQml/qqmlregistration.h>
#include <MpvAbstractItem>

namespace Kinefin {
class ThemeMediaController;
}

// A details page's theme video, drawn in place of its backdrop: MpvQt makes this item an mpv handle of its own on a worker thread, apart from the player's, and the window's ThemeMediaController plays the video on it once its renderer is ready. The scene is SDR: an HDR video shows as the SDR picture mpv makes of it
class ThemeVideoItem : public MpvAbstractItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(ThemeVideoItem)
    Q_PROPERTY(QObject *controller READ controller WRITE setController NOTIFY controllerChanged)
    // A file loaded on the item's handle: its picture fades in over the backdrop
    Q_PROPERTY(bool showing READ showing NOTIFY showingChanged)
  public:
    explicit ThemeVideoItem(QQuickItem *parent = nullptr);
    ~ThemeVideoItem() override;
    QObject *controller() const;
    void setController(QObject *controller);
    bool showing() const { return m_showing; }
  Q_SIGNALS:
    void controllerChanged();
    void showingChanged();
    // Called by the vendored mpvqt renderer by name when the window cannot make a render context: the video then never starts and the backdrop stays
    void rendererFailed();

  private:
    void attachWhenReady();
    QPointer<Kinefin::ThemeMediaController> m_controller;
    bool m_ready = false;
    bool m_showing = false;
};
