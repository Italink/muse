#include "DesktopHost.h"
#include "FullscreenObserverPrivate.h"
#include <QWidget>
#include <windows.h>
#include <string_view>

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

bool DesktopHost::applyWindowChrome(QWidget& surface, bool light, bool maximized)
{
    const auto hwnd = reinterpret_cast<HWND>(surface.effectiveWinId());
    if (!hwnd) return false;
    static const auto dwmSetWindowAttribute = []() {
        using Fn = HRESULT(WINAPI*)(HWND, DWORD, LPCVOID, DWORD);
        const HMODULE module = LoadLibraryW(L"dwmapi.dll");
        return module ? reinterpret_cast<Fn>(GetProcAddress(module, "DwmSetWindowAttribute")) : nullptr;
    }();
    if (!dwmSetWindowAttribute) return false;
    constexpr DWORD darkModeAttr = 20;
    constexpr DWORD cornerPrefAttr = 33;
    constexpr DWORD borderColorAttr = 34;
    const BOOL darkMode = light ? FALSE : TRUE;
    dwmSetWindowAttribute(hwnd, darkModeAttr, &darkMode, sizeof(darkMode));
    const DWORD cornerPref = maximized ? 1u : 2u;
    if (FAILED(dwmSetWindowAttribute(hwnd, cornerPrefAttr, &cornerPref, sizeof(cornerPref)))) return false;
    const COLORREF borderColor = maximized ? 0xFFFFFFFEu : (light ? RGB(0xD8, 0xE2, 0xEE) : RGB(0x27, 0x39, 0x4C));
    dwmSetWindowAttribute(hwnd, borderColorAttr, &borderColor, sizeof(borderColor));
    return true;
}

namespace {
std::optional<bool> coversWallpaper(const QWidget& surface, HWND foreground, HWND& framedMaximized)
{
    if (!foreground) return std::nullopt;
    wchar_t name[128]{};
    GetClassNameW(foreground, name, 128);
    const std::wstring_view kind(name);
    if (kind == L"Shell_TrayWnd" || kind == L"Shell_SecondaryTrayWnd" ||
        kind == L"NotifyIconOverflowWindow" || kind == L"TopLevelWindowForOverflowXamlIsland" ||
        kind == L"#32768") return std::nullopt;
    DWORD process = 0;
    GetWindowThreadProcessId(foreground, &process);
    if (process == GetCurrentProcessId() || kind == L"Progman" || kind == L"WorkerW" ||
        !IsWindowVisible(foreground) || IsIconic(foreground)) return false;
    const bool maximized = IsZoomed(foreground);
    if (!maximized || foreground != framedMaximized) framedMaximized = nullptr;
    if (maximized && (GetWindowLongPtrW(foreground, GWL_STYLE) & (WS_CAPTION | WS_THICKFRAME))) {
        framedMaximized = foreground;
        return false;
    }
    const auto monitor = MonitorFromWindow(reinterpret_cast<HWND>(surface.effectiveWinId()), MONITOR_DEFAULTTONEAREST);
    if (MonitorFromWindow(foreground, MONITOR_DEFAULTTONULL) != monitor) return false;
    MONITORINFO info{sizeof(MONITORINFO)};
    RECT client{};
    if (!GetMonitorInfoW(monitor, &info) || !GetClientRect(foreground, &client)) return false;
    // With no reserved work area, an already-borderless maximized window can look identical to fullscreen.
    if (maximized && EqualRect(&info.rcMonitor, &info.rcWork) && !framedMaximized) return false;
    MapWindowPoints(foreground, nullptr, reinterpret_cast<POINT*>(&client), 2);
    const auto& screen = info.rcMonitor;
    return client.left <= screen.left && client.top <= screen.top && client.right >= screen.right &&
        client.bottom >= screen.bottom;
}
}

FullscreenObserver windowsFullscreenObserver(std::function<HWND()> foreground)
{
    return [read = std::move(foreground), last = HWND{}, framedMaximized = HWND{}, episode = quint64{}]
        (const QWidget& surface) mutable -> std::optional<quint64> {
        const auto window = read();
        const auto fullscreen = coversWallpaper(surface, window, framedMaximized);
        if (!fullscreen) return std::nullopt;
        if (!*fullscreen) { last = nullptr; return 0; }
        if (last != window) { last = window; ++episode; }
        return episode;
    };
}

FullscreenObserver DesktopHost::fullscreenObserver()
{
    return windowsFullscreenObserver(GetForegroundWindow);
}
