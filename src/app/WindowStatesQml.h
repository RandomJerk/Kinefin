// SPDX-FileCopyrightText: 2026 Kinefin contributors
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

namespace Kinefin {
// Full screen as a state added to the window's others and taken off again, which QML's `visibility` cannot do: KWin gives back a maximized window only when the full screen was laid over its maximized state (set to Maximized from FullScreen, the window comes back unmaximized at its normal size)
class WindowStatesQml : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(WindowStates)
    QML_SINGLETON

  public:
    explicit WindowStatesQml(QObject *parent = nullptr) : QObject(parent) {}

    // Full screen over what the window is (maximized or not); a minimized window comes up, shown and activated as showFullScreen() does
    Q_INVOKABLE void enterFullScreen(QWindow *window) const
    {
        if (!window)
            return;
        window->setWindowStates((window->windowStates() & ~Qt::WindowMinimized)
                                | Qt::WindowFullScreen);
        window->setVisible(true);
        window->requestActivate();
    }
    // Back to what the window was under the full screen
    Q_INVOKABLE void leaveFullScreen(QWindow *window) const
    {
        if (window)
            window->setWindowStates(window->windowStates() & ~Qt::WindowFullScreen);
    }
    // A minimized window comes back as it was, maximized or full screen too, where showNormal() would drop that
    Q_INVOKABLE void unminimize(QWindow *window) const
    {
        if (window && (window->windowStates() & Qt::WindowMinimized))
            window->setWindowStates(window->windowStates() & ~Qt::WindowMinimized);
    }
};
} // namespace Kinefin
