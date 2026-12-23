#pragma once

#include <QGuiApplication>
#include <QScopedValueRollback>
#include <QWindow>
#include <qt_windows.h>
#include <commctrl.h>
#include <windowsx.h>

namespace softloaf::trichrome::desktop {

// Qt can maximize a frameless window by resizing it to the work area without
// setting WS_MAXIMIZE. Use the same test for clipping and resize hit targets.
inline bool StudioFillsScreen(HWND hwnd, const QWindow* window) {
    return IsZoomed(hwnd) || window->windowState() == Qt::WindowMaximized ||
           window->windowState() == Qt::WindowFullScreen;
}

inline void UpdateStudioCorners(HWND hwnd, const QWindow* window) {
    // SetWindowRgn sends synchronous window-position notifications.
    static thread_local bool updating = false;
    if (updating || IsIconic(hwnd)) return;
    QScopedValueRollback<bool> guard(updating, true);
    if (StudioFillsScreen(hwnd, window)) {
        SetWindowRgn(hwnd, nullptr, TRUE);
        return;
    }

    RECT bounds{};
    if (!GetWindowRect(hwnd, &bounds)) return;
    const int width = bounds.right - bounds.left;
    const int height = bounds.bottom - bounds.top;
    constexpr qreal cornerRadius = 5; // logical pixels, restored window only
    const int diameter = qRound(2 * cornerRadius * window->devicePixelRatio());
    // GDI RoundRect excludes the bottom and right endpoints.
    const HRGN region = CreateRoundRectRgn(0, 0, width + 1, height + 1, diameter, diameter);
    // Windows takes ownership only on success. Do not leave a stale smaller
    // clip after a failed resize.
    if (!region || !SetWindowRgn(hwnd, region, TRUE)) {
        if (region) DeleteObject(region);
        SetWindowRgn(hwnd, nullptr, TRUE);
    }
}

// Use the system resizing loop and work area. Only Studio's client area
// replaces the frame; the QML controls still use normal QWindow operations.
inline LRESULT CALLBACK StudioFrameProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                        UINT_PTR id, DWORD_PTR data) {
    switch (msg) {
    case WM_NCCALCSIZE:
        return 0;
    case WM_SIZE:
    case WM_DPICHANGED: {
        const auto result = DefSubclassProc(hwnd, msg, wp, lp);
        if (IsWindow(hwnd))
            UpdateStudioCorners(hwnd, reinterpret_cast<QWindow*>(data));
        return result;
    }
    case WM_GETMINMAXINFO: {
        const auto result = DefSubclassProc(hwnd, msg, wp, lp);
        MONITORINFO monitor{};
        monitor.cbSize = sizeof(monitor);
        if (GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &monitor)) {
            auto* m = reinterpret_cast<MINMAXINFO*>(lp);
            const auto& work = monitor.rcWork;
            m->ptMaxPosition = {work.left - monitor.rcMonitor.left, work.top - monitor.rcMonitor.top};
            m->ptMaxSize = {work.right - work.left, work.bottom - work.top};
        }
        return result;
    }
    case WM_NCHITTEST: {
        if (IsIconic(hwnd) || StudioFillsScreen(hwnd, reinterpret_cast<QWindow*>(data))) return HTCLIENT;
        POINT p{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
        RECT r{};
        if (!ScreenToClient(hwnd, &p) || !GetClientRect(hwnd, &r)) break;
        const int edge = qRound(5 * reinterpret_cast<QWindow*>(data)->devicePixelRatio());
        const bool left = p.x < edge, right = p.x >= r.right - edge;
        if (p.y < edge) return left ? HTTOPLEFT : right ? HTTOPRIGHT : HTTOP;
        if (p.y >= r.bottom - edge) return left ? HTBOTTOMLEFT : right ? HTBOTTOMRIGHT : HTBOTTOM;
        return left ? HTLEFT : right ? HTRIGHT : HTCLIENT;
    }
    case WM_NCDESTROY:
        RemoveWindowSubclass(hwnd, StudioFrameProc, id);
        break;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

inline void InstallStudioTitleBar(QWindow* window) {
    if (!window || !window->handle() || QGuiApplication::platformName() != "windows") return;
    const auto hwnd = reinterpret_cast<HWND>(window->winId());
    if (!SetWindowSubclass(hwnd, StudioFrameProc, 1, reinterpret_cast<DWORD_PTR>(window))) return;
    const auto style = GetWindowLongPtrW(hwnd, GWL_STYLE);
    SetWindowLongPtrW(hwnd, GWL_STYLE, style | WS_THICKFRAME | WS_SYSMENU | WS_MINIMIZEBOX | WS_MAXIMIZEBOX);
    SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                 SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    UpdateStudioCorners(hwnd, window);
    QObject::connect(window, &QWindow::windowStateChanged, window, [hwnd, window] {
        if (window->handle() && reinterpret_cast<HWND>(window->winId()) == hwnd)
            UpdateStudioCorners(hwnd, window);
    }, Qt::QueuedConnection);
}

}  // namespace softloaf::trichrome::desktop
