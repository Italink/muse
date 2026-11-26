#include "DesktopHost.h"
#include "DesktopHost.h"
#include <QWidget>
#include <windows.h>

namespace {
HWND desktopLayer()
{
    const HWND manager = FindWindowW(L"Progman", nullptr);
    if (!manager) return nullptr;
    DWORD_PTR reply = 0;
    SendMessageTimeoutW(manager, 0x052C, 0xD, 1, SMTO_BLOCK | SMTO_ABORTIFHUNG, 500, &reply);
    HWND result = nullptr;
    EnumWindows([](HWND window, LPARAM data) -> BOOL {
        if (!FindWindowExW(window, nullptr, L"SHELLDLL_DefView", nullptr)) return TRUE;
        auto& layer = *reinterpret_cast<HWND*>(data);
        layer = FindWindowExW(window, nullptr, L"WorkerW", nullptr);
        if (!layer) layer = FindWindowExW(nullptr, window, L"WorkerW", nullptr);
        if (layer && FindWindowExW(layer, nullptr, L"SHELLDLL_DefView", nullptr)) layer = nullptr;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&result));
    return result;
}
}

bool DesktopHost::attach(QWidget& surface)
{
    const auto desktop = desktopLayer();
    if (!desktop) return false;
    const auto window = reinterpret_cast<HWND>(surface.winId());
    const auto style = GetWindowLongPtrW(window, GWL_STYLE);
    SetWindowLongPtrW(window, GWL_STYLE, (style & ~(WS_POPUP | WS_CAPTION | WS_THICKFRAME)) | WS_CHILD);
    SetLastError(0);
    const auto previous = SetParent(window, desktop);
    if (!previous && GetLastError()) {
        SetWindowLongPtrW(window, GWL_STYLE, style);
        return false;
    }
    parent = reinterpret_cast<quintptr>(desktop);
    fit(surface);
    return attached(surface);
}

bool DesktopHost::attached(const QWidget& surface) const
{
    const auto desktop = reinterpret_cast<HWND>(parent);
    const auto window = reinterpret_cast<HWND>(surface.effectiveWinId());
    return desktop && IsWindow(desktop) && IsWindow(window) && GetParent(window) == desktop;
}

void DesktopHost::fit(QWidget& surface) const
{
    if (!attached(surface)) return;
    const auto desktop = reinterpret_cast<HWND>(parent);
    POINT origin{};
    ScreenToClient(desktop, &origin);
    SetWindowPos(reinterpret_cast<HWND>(surface.winId()), HWND_BOTTOM, origin.x, origin.y,
                 GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_NOACTIVATE);
}
