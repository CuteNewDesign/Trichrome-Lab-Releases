#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <QGuiApplication>
#include <QWindow>
#include <qt_windows.h>

namespace softloaf::trichrome::desktop {

// Qt's Windows backend adds the application display name and inherits the
// process icon. Keep both on Studio; only these four QML windows opt out.
inline void InstallChildWindowChrome() {
    if (QGuiApplication::platformName() != QStringLiteral("windows")) return;
    for (auto* window : QGuiApplication::allWindows()) {
        const auto name = window->objectName();
        if (name != QStringLiteral("lightWindow") && name != QStringLiteral("ccmWindow") &&
            name != QStringLiteral("rgbControlWindow") && name != QStringLiteral("aboutWindow"))
            continue;

        // Run after Qt creates the native handle and formats its title. Never
        // call winId() on a hidden window just to create a native resource.
        const auto sync = [window] {
            if (!window->isVisible() || !window->handle()) return;
            const auto hwnd = reinterpret_cast<HWND>(window->winId());
            if (!hwnd) return;
            const auto style = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            if (!(style & WS_EX_DLGMODALFRAME)) {
                SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_DLGMODALFRAME);
                SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                             SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
            }
            SendMessageW(hwnd, WM_SETICON, ICON_SMALL, 0);
            SendMessageW(hwnd, WM_SETICON, ICON_BIG, 0);
            SetWindowTextW(hwnd, window->title().toStdWString().c_str());
        };
        QObject::connect(window, &QWindow::visibleChanged, window, sync, Qt::QueuedConnection);
        QObject::connect(window, &QWindow::windowTitleChanged, window, sync, Qt::QueuedConnection);
    }
}

}  // namespace softloaf::trichrome::desktop
#endif
