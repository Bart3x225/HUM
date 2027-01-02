#include "focus.h"
#include "../backend.h"
#include "../surface.h"
#include "apps.h"

#include <QCoreApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <QScreen>
#include <windows.h>

namespace {
QTimer *waiting = nullptr;

void CALLBACK changed(HWINEVENTHOOK, DWORD, HWND, LONG, LONG, DWORD, DWORD)
{
    if (waiting)
        waiting->start(); // Alt+Tab raises several windows; ask once it is over.
}

// The frame of a Store app belongs to ApplicationFrameHost; its content doesn't.
BOOL CALLBACK content(HWND child, LPARAM result)
{
    DWORD owner = 0, frame = 0;
    GetWindowThreadProcessId(child, &owner);
    GetWindowThreadProcessId(GetAncestor(child, GA_ROOT), &frame);
    if (owner == frame)
        return TRUE;
    *reinterpret_cast<DWORD *>(result) = owner;
    return FALSE;
}
}

WinFocus::WinFocus(Backend &owner) : b(owner)
{
    settle.setSingleShot(true);
    settle.setInterval(80);
    connect(&settle, &QTimer::timeout, this, &WinFocus::query);
    // Win+Shift+Arrow moves a window to another monitor without an event we hook.
    watch.setInterval(1000);
    connect(&watch, &QTimer::timeout, this, &WinFocus::query);
    connect(&b, &Backend::changed, this, &WinFocus::sync);
    sync();
}

WinFocus::~WinFocus()
{
    for (auto *hook : hooks)
        if (hook)
            UnhookWinEvent(HWINEVENTHOOK(hook));
    if (waiting == &settle)
        waiting = nullptr;
}

void WinFocus::sync()
{
    const auto cfg = b.data.value("cfg").toMap();
    const bool wanted = cfg.value("follow").toBool() || cfg.value("gameSafe").toBool();
    if (wanted == watch.isActive())
        return;
    if (wanted) {
        waiting = &settle;
        watch.start();
        const DWORD events[] {EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_MOVESIZEEND};
        for (int i = 0; i < 2; ++i)
            hooks[i] = SetWinEventHook(events[i], events[i], nullptr, changed, 0, 0, WINEVENT_OUTOFCONTEXT);
        settle.start();
        return;
    }
    watch.stop();
    settle.stop();
    waiting = nullptr;
    for (auto &hook : hooks) {
        if (hook)
            UnhookWinEvent(HWINEVENTHOOK(hook));
        hook = nullptr;
    }
    b.put("focus", QVariantMap {});
}

void WinFocus::query()
{
    const auto window = GetForegroundWindow();
    if (!window || !watch.isActive())
        return;
    wchar_t name[64] {};
    GetClassNameW(window, name, 64);
    const auto kind = QString::fromWCharArray(name);
    // The taskbar, desktop and Alt+Tab list are not apps to keep a place for.
    for (auto shell : {"Shell_TrayWnd", "Shell_SecondaryTrayWnd", "Progman", "WorkerW", "XamlExplorerHostIslandWindow",
                       "ForegroundStaging", "MultitaskingViewFrame", "TaskSwitcherWnd"})
        if (kind == shell)
            return;
    DWORD pid = 0;
    GetWindowThreadProcessId(window, &pid);
    auto app = executable(pid);
    if (app == "applicationframehost.exe") {
        DWORD inner = 0;
        EnumChildWindows(window, content, LPARAM(&inner));
        if (!inner)
            return; // Still loading; the next check finds it.
        app = executable(inner);
    }
    if (app.isEmpty() || app == QFileInfo(QCoreApplication::applicationFilePath()).fileName().toLower())
        return;
    const auto monitor = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
    for (auto *screen : qGuiApp->screens()) {
        const auto *native = screen->nativeInterface<QNativeInterface::QWindowsScreen>();
        if (native && native->handle() == monitor)
            b.put("focus", QVariantMap {{"app", app.left(128)}, {"screen", screenKey(screen)}});
    }
}
