#include "Packages.h"
#include "NowPlaying.h"
#include "StateStore.h"
#include "WidgetToolbar.h"
#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <windowsx.h>
#include <shellapi.h>
#include <shlobj.h>
#include <wrl.h>
#include <WebView2.h>
#include <array>
#include <optional>
#include <spectrum/Session.h>
#ifdef MUSE_HAS_STEMS
#include <spectrum/Stems.h>
#endif

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {
constexpr wchar_t hubClass[] = L"MuseHubWindow";
constexpr wchar_t wallClass[] = L"MuseWallpaperWindow";
constexpr wchar_t widgetClass[] = L"MuseWidgetWindow";
constexpr wchar_t hubUrl[] = L"https://muse-hub.example/index.html";
constexpr char hubStateKey[] = "hub";
constexpr char appSettingsPanel[] = "app-settings";
constexpr UINT trayMessage = WM_APP + 1;
constexpr UINT activateMessage = WM_APP + 2;
constexpr UINT trayAppSettings = 6;
constexpr UINT timerId = 1;
constexpr ULONGLONG shellRetryInterval = 5000;
constexpr size_t widgetLimit = 4;
enum class CaptionButton { None = -1, Settings, Theme, Minimize, Maximize, Close };
constexpr int settingsGlyph = 8;
constexpr std::array captionGlyphs{settingsGlyph, 0, 1, 2, 3};

std::wstring wide(const std::string& text)
{
    if (text.empty()) return {};
    const int inputLength = static_cast<int>(text.size());
    const int size = MultiByteToWideChar(CP_UTF8, 0, text.data(), inputLength, nullptr, 0);
    std::wstring result(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), inputLength, result.data(), size);
    return result;
}

template<typename Function>
std::wstring webString(Function get)
{
    PWSTR raw = nullptr;
    get(&raw);
    std::wstring result = raw ? raw : L"";
    CoTaskMemFree(raw);
    return result;
}

std::string utf8(const std::wstring& text)
{
    if (text.empty()) return {};
    const int inputLength = static_cast<int>(text.size());
    const int size = WideCharToMultiByte(CP_UTF8, 0, text.data(), inputLength, nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), inputLength, result.data(), size, nullptr, nullptr);
    return result;
}

HWND desktopLayer()
{
    const HWND programManager = FindWindowW(L"Progman", nullptr);
    if (!programManager) return nullptr;
    DWORD_PTR reply = 0;
    SendMessageTimeoutW(programManager, 0x052C, 0xD, 1, SMTO_BLOCK | SMTO_ABORTIFHUNG, 500, &reply);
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

struct View {
    HWND window = nullptr;
    ComPtr<ICoreWebView2Controller> controller;
    ComPtr<ICoreWebView2> web;
    bool ready = false;
    int topInset = 0;
    unsigned generation = 0;

    void resize() const
    {
        if (!controller) return;
        RECT bounds{};
        GetClientRect(window, &bounds);
        bounds.top = std::min(bounds.bottom, static_cast<LONG>(topInset));
        controller->put_Bounds(bounds);
    }

    void post(const Json& message) const
    {
        if (ready) postJson(wide(message.dump()));
    }

    void postJson(const std::wstring& message) const
    {
        if (ready && web) web->PostWebMessageAsJson(message.c_str());
    }

    void close()
    {
        ++generation;
        ready = false;
        web.Reset();
        if (controller) controller->Close();
        controller.Reset();
    }
};

struct Widget {
    const Package* package = nullptr;
    View view;
    ULONGLONG readyDeadline = 0;
    bool showLyrics = false;
};

struct WidgetClick {
    HWND window = nullptr;
    POINT position{};
    ULONGLONG time = 0;
    bool child = false;
    bool waiting = false;
};

RECT workArea(POINT position)
{
    MONITORINFO monitor{sizeof(monitor)};
    if (GetMonitorInfoW(MonitorFromPoint(position, MONITOR_DEFAULTTONEAREST), &monitor)) return monitor.rcWork;
    return {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
}

void placeWidget(HWND window, RECT bounds)
{
    const RECT area = workArea({bounds.left, bounds.top});
    const LONG width = std::min(bounds.right - bounds.left, area.right - area.left);
    const LONG height = std::min(bounds.bottom - bounds.top, area.bottom - area.top);
    SetWindowPos(window, nullptr, std::clamp(bounds.left, area.left, area.right - width),
                 std::clamp(bounds.top, area.top, area.bottom - height), width, height,
                 SWP_NOZORDER | SWP_NOACTIVATE);
}

class App {
public:
    App(HINSTANCE instance, files::path executable, files::path data, bool smoke, bool smokeStems)
        : instance(instance), directory(std::move(executable)), data(std::move(data)),
          stateStore(this->data / "settings.json"), smoke(smoke), smokeStems(smokeStems), reader(audio.reader()) {}

    int run()
    {
        Gdiplus::GdiplusStartupInput graphics;
        if (Gdiplus::GdiplusStartup(&graphicsToken, &graphics, nullptr) != Gdiplus::Ok) return 1;
        std::error_code error;
        files::create_directories(data / "wallpapers", error);
        scanPackages(directory / "wallpapers", packages);
        scanPackages(data / "wallpapers", packages);
        files::create_directories(data / "widgets", error);
        scanPackages(directory / "widgets", widgetPackages, true);
        scanPackages(data / "widgets", widgetPackages, true);
        loadSettings();
        taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
        if (!registerClass(hubClass) || !registerClass(wallClass) || !registerClass(widgetClass, CS_DBLCLKS)
            || !WidgetToolbar::registerClass(instance)) return 1;
        hub.window = CreateWindowExW(0, hubClass, smoke ? L"muse smoke" : L"muse", WS_OVERLAPPEDWINDOW,
            CW_USEDEFAULT, CW_USEDEFAULT, 900, 610, nullptr, nullptr, instance, this);
        if (!hub.window) return 1;
        restoreHubWindow();
        hub.topInset = scale(36);
        SetWindowPos(hub.window, nullptr, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE | SWP_FRAMECHANGED);
        applyTheme();
        if (!addTray()) {
            MessageBoxW(hub.window, L"无法创建系统托盘图标。", L"muse", MB_OK | MB_ICONERROR);
            return 1;
        }
        showHub();
        audioStarted = startCapture(mixedCapture);
        if (!SetTimer(hub.window, timerId, 16, nullptr)) return 1;
        const auto profile = data / "webview";
        const HRESULT started = CreateCoreWebView2EnvironmentWithOptions(nullptr, profile.c_str(), nullptr,
            Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
                [this](HRESULT result, ICoreWebView2Environment* created) -> HRESULT {
                    if (FAILED(result) || !created) {
                        startupError();
                        return S_OK;
                    }
                    environment = created;
                    createView(hub);
                    openWallpaper();
                    for (auto& widget : widgets) {
                        if (widget.package) openWidget(widget);
                    }
                    return S_OK;
                }).Get());
        if (FAILED(started)) {
            startupError();
            return 1;
        }
        smokeDeadline = GetTickCount64() + (smokeStems ? 35000 : 12000);
        MSG message{};
        int result = 0;
        while ((result = GetMessageW(&message, nullptr, 0, 0)) > 0) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        if (result == 0 && message.wParam == 0) persist();
        return result < 0 ? 1 : static_cast<int>(message.wParam);
    }

    ~App()
    {
        widgetToolbar.hide();
        stopStems();
        for (auto& widget : widgets) closeWidget(widget);
        wall.close();
        hub.close();
        if (wall.window && IsWindow(wall.window)) DestroyWindow(wall.window);
        if (hub.window && IsWindow(hub.window)) {
            NOTIFYICONDATAW icon = trayIcon();
            Shell_NotifyIconW(NIM_DELETE, &icon);
            DestroyWindow(hub.window);
        }
        audio.stop();
        if (graphicsToken) Gdiplus::GdiplusShutdown(graphicsToken);
    }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (message == WM_NCCREATE) {
            auto creation = reinterpret_cast<CREATESTRUCTW*>(lParam);
            SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
        }
        const auto app = reinterpret_cast<App*>(GetWindowLongPtrW(window, GWLP_USERDATA));
        if (app) return app->onWindowMessage(window, message, wParam, lParam);
        return DefWindowProcW(window, message, wParam, lParam);
    }

    bool registerClass(const wchar_t* name, UINT style = 0) const
    {
        WNDCLASSW type{};
        type.style = style;
        type.lpfnWndProc = windowProc;
        type.hInstance = instance;
        type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        type.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
        type.lpszClassName = name;
        return RegisterClassW(&type) != 0;
    }

    LRESULT onWindowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
    {
        if (window == hub.window) {
            if (taskbarCreated && message == taskbarCreated) {
                trayRetryAt = addTray() ? 0 : GetTickCount64() + shellRetryInterval;
                desktopChanged();
                return 0;
            }
            switch (message) {
            case WM_GETMINMAXINFO: {
                auto* limits = reinterpret_cast<MINMAXINFO*>(lParam);
                limits->ptMinTrackSize = {scale(390), scale(310)};
                return 0;
            }
            case WM_NCCALCSIZE:
                if (wParam && !IsZoomed(window)) {
                    auto* bounds = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                    const auto top = bounds->rgrc[0].top;
                    DefWindowProcW(window, message, wParam, lParam);
                    bounds->rgrc[0].top = top;
                    return 0;
                }
                if (wParam && IsZoomed(window)) {
                    auto* bounds = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                    MONITORINFO monitor{sizeof(monitor)};
                    if (GetMonitorInfoW(MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST), &monitor)) {
                        bounds->rgrc[0] = monitor.rcWork;
                        return 0;
                    }
                }
                break;
            case WM_NCHITTEST: {
                auto hit = DefWindowProcW(window, message, wParam, lParam);
                POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(window, &point);
                if (point.y < 0 || point.y >= hub.topInset || point.x < 0) return hit;
                if (!IsZoomed(window) && point.y < scale(5)) return HTTOP;
                return captionButton(point) != CaptionButton::None ? HTCLIENT : HTCAPTION;
            }
            case WM_PAINT:
                paintCaption();
                return 0;
            case WM_MOUSEMOVE: {
                const auto next = captionButton({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
                if (captionHover != next) {
                    captionHover = next;
                    redrawCaption();
                }
                if (next != CaptionButton::None) {
                    TRACKMOUSEEVENT request{sizeof(request), TME_LEAVE, window, 0};
                    TrackMouseEvent(&request);
                }
                break;
            }
            case WM_MOUSELEAVE:
                captionHover = CaptionButton::None;
                redrawCaption();
                return 0;
            case WM_LBUTTONDOWN:
                captionPressed = captionButton({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
                if (captionPressed != CaptionButton::None) SetCapture(window);
                return 0;
            case WM_LBUTTONUP: {
                const auto target = captionButton({GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)});
                const auto pressed = captionPressed;
                captionPressed = CaptionButton::None;
                if (GetCapture() == window) ReleaseCapture();
                if (target == pressed && target != CaptionButton::None) invokeCaption(target);
                return 0;
            }
            case WM_CAPTURECHANGED:
                captionPressed = CaptionButton::None;
                break;
            case WM_MEASUREITEM:
                if (auto* item = reinterpret_cast<MEASUREITEMSTRUCT*>(lParam); item && item->CtlType == ODT_MENU) {
                    item->itemWidth = scale(190);
                    item->itemHeight = scale(item->itemID == 4 ? 10 : item->itemID == 5 ? 64 : 36);
                    return TRUE;
                }
                break;
            case WM_DRAWITEM:
                if (auto* item = reinterpret_cast<DRAWITEMSTRUCT*>(lParam); item && item->CtlType == ODT_MENU) {
                    drawTrayItem(*item);
                    return TRUE;
                }
                break;
            case WM_CLOSE:
                persist();
                ShowWindow(window, SW_HIDE);
                return 0;
            case WM_EXITSIZEMOVE:
                persist();
                return 0;
            case WM_SYSCOMMAND: {
                const auto command = wParam & 0xfff0;
                if (command == SC_MAXIMIZE || command == SC_RESTORE) {
                    const auto result = DefWindowProcW(window, message, wParam, lParam);
                    persist();
                    return result;
                }
                break;
            }
            case WM_SHOWWINDOW:
                if (hub.controller) hub.controller->put_IsVisible(!!wParam);
                break;
            case WM_SIZE:
                hub.resize();
                redrawCaption();
                if (hub.controller) hub.controller->put_IsVisible(wParam != SIZE_MINIMIZED && IsWindowVisible(window));
                return 0;
            case WM_DPICHANGED:
                hub.topInset = scale(36);
                if (lParam) {
                    const auto& bounds = *reinterpret_cast<RECT*>(lParam);
                    SetWindowPos(window, nullptr, bounds.left, bounds.top, bounds.right - bounds.left,
                                 bounds.bottom - bounds.top, SWP_NOZORDER | SWP_NOACTIVATE);
                }
                hub.resize();
                redrawCaption();
                return 0;
            case WM_DISPLAYCHANGE:
                desktopChanged();
                return 0;
            case WM_POWERBROADCAST:
                if (wParam == PBT_APMRESUMEAUTOMATIC) desktopChanged();
                return TRUE;
            case WM_TIMER:
                if (wParam == timerId) tick();
                return 0;
            case activateMessage:
                showHub();
                return 0;
            case trayMessage:
                if (lParam == WM_LBUTTONUP) showHub();
                if (lParam == WM_RBUTTONUP || lParam == WM_CONTEXTMENU) trayMenu();
                return 0;
            }
        }
        if (window == wall.window) {
            if (message == WM_CLOSE) {
                if (!parent) {
                    ShowWindow(window, SW_HIDE);
                    status(L"等待桌面恢复");
                }
                return 0;
            }
            if (message == WM_SHOWWINDOW && wall.controller) wall.controller->put_IsVisible(!!wParam);
            if (message == WM_SIZE) {
                wall.resize();
                return 0;
            }
            if (message == WM_DPICHANGED_AFTERPARENT && parent) fitDesktop(window, parent);
            if (message == WM_NCDESTROY) wall.window = nullptr;
        }
        for (auto& widget : widgets) {
            if (window != widget.view.window) continue;
            switch (message) {
            case WM_PARENTNOTIFY:
                if (LOWORD(wParam) != WM_LBUTTONDOWN && LOWORD(wParam) != WM_LBUTTONDBLCLK) break;
                [[fallthrough]];
            case WM_LBUTTONDOWN: {
                POINT position{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ClientToScreen(window, &position);
                widgetPressed(widget, position, message == WM_PARENTNOTIFY);
                break;
            }
            case WM_NCLBUTTONDOWN:
                widgetPressed(widget, {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}, false);
                break;
            case WM_LBUTTONDBLCLK:
            case WM_NCLBUTTONDBLCLK:
                widgetClick = {};
                toggleWidgetToolbar(widget);
                break;
            case widgetToolbarMessage:
                if (widgetToolbar.target() == window && reinterpret_cast<HWND>(lParam) == widgetToolbar.handle())
                    invokeWidgetToolbar(widget, static_cast<WidgetToolbarAction>(wParam));
                return 0;
            case WM_SIZE:
                widget.view.resize();
                if (widgetToolbar.target() == window) widgetToolbar.reposition();
                return 0;
            case WM_MOVE:
                if (widget.view.controller) widget.view.controller->NotifyParentWindowPositionChanged();
                if (widgetToolbar.target() == window) widgetToolbar.reposition();
                if (widgetClick.window == window) widgetClick = {};
                return 0;
            case WM_DPICHANGED:
                placeWidget(window, *reinterpret_cast<const RECT*>(lParam));
                return 0;
            case WM_MOUSEACTIVATE:
                return MA_NOACTIVATE;
            case WM_EXITSIZEMOVE:
                persist();
                return 0;
            case WM_CLOSE:
                closeWidget(widget);
                saveWidgets();
                return 0;
            }
            break;
        }
        return DefWindowProcW(window, message, wParam, lParam);
    }

    void restoreHubWindow()
    {
        const auto saved = stateStore.window(hubStateKey);
        if (!saved || !saved->size) return;
        WINDOWPLACEMENT placement{sizeof(placement)};
        placement.showCmd = SW_HIDE;
        const auto [x, y] = saved->position;
        placement.rcNormalPosition = {x, y, x + saved->size->cx, y + saved->size->cy};
        SetWindowPlacement(hub.window, &placement);
    }

    void showHub() const
    {
        int command = SW_SHOW;
        if (IsIconic(hub.window)) {
            command = SW_RESTORE;
        } else if (!IsWindowVisible(hub.window)) {
            const auto saved = stateStore.window(hubStateKey);
            if (saved && saved->maximized) command = SW_SHOWMAXIMIZED;
        }
        ShowWindow(hub.window, command);
        SetForegroundWindow(hub.window);
    }

    void showHubPanel(const char* panel, const Json& widgetId = nullptr)
    {
        hubNavigation = {{"type", "navigate"}, {"panel", panel}};
        if (widgetId.is_string()) hubNavigation["widgetId"] = widgetId;
        showHub();
        hub.post(hubNavigation);
    }

    NOTIFYICONDATAW trayIcon() const
    {
        NOTIFYICONDATAW icon{};
        icon.cbSize = sizeof(icon);
        icon.hWnd = hub.window;
        icon.uID = 1;
        icon.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
        icon.uCallbackMessage = trayMessage;
        icon.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(1));
        wcscpy_s(icon.szTip, L"muse");
        return icon;
    }

    bool addTray() const
    {
        NOTIFYICONDATAW icon = trayIcon();
        return Shell_NotifyIconW(NIM_ADD, &icon) != FALSE;
    }

    void applyTheme()
    {
        const BOOL dark = lightTheme ? FALSE : TRUE;
        const COLORREF caption = lightTheme ? RGB(255, 255, 255) : RGB(20, 23, 31);
        const COLORREF text = lightTheme ? RGB(32, 39, 58) : RGB(237, 240, 249);
        DwmSetWindowAttribute(hub.window, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
        DwmSetWindowAttribute(hub.window, DWMWA_CAPTION_COLOR, &caption, sizeof(caption));
        DwmSetWindowAttribute(hub.window, DWMWA_TEXT_COLOR, &text, sizeof(text));
        redrawCaption();
        hub.post({{"type", "theme"}, {"light", lightTheme}});
        for (const auto& widget : widgets) widget.view.post({{"type", "theme"}, {"light", lightTheme}});
        widgetToolbar.setTheme(lightTheme);
    }

    void changeTheme(bool light)
    {
        if (lightTheme == light) return;
        lightTheme = light;
        applyTheme();
        persist();
    }

    int scale(int size) const
    {
        return MulDiv(size, GetDpiForWindow(hub.window), 96);
    }

    RECT buttonRect(CaptionButton button) const
    {
        RECT client{};
        GetClientRect(hub.window, &client);
        const int width = scale(44);
        const LONG right = client.right - (int(CaptionButton::Close) - int(button)) * width;
        return {right - width, scale(5), right, hub.topInset};
    }

    CaptionButton captionButton(POINT point) const
    {
        for (size_t index = 0; index < captionGlyphs.size(); ++index) {
            const auto button = static_cast<CaptionButton>(index);
            const auto bounds = buttonRect(button);
            if (PtInRect(&bounds, point)) return button;
        }
        return CaptionButton::None;
    }

    void redrawCaption() const
    {
        RECT bounds{};
        GetClientRect(hub.window, &bounds);
        bounds.bottom = hub.topInset;
        InvalidateRect(hub.window, &bounds, FALSE);
    }

    void invokeCaption(CaptionButton button)
    {
        switch (button) {
        case CaptionButton::Settings:
            showHubPanel(appSettingsPanel);
            break;
        case CaptionButton::Theme:
            changeTheme(!lightTheme);
            break;
        case CaptionButton::Minimize:
            SendMessageW(hub.window, WM_SYSCOMMAND, SC_MINIMIZE, 0);
            break;
        case CaptionButton::Maximize:
            SendMessageW(hub.window, WM_SYSCOMMAND, IsZoomed(hub.window) ? SC_RESTORE : SC_MAXIMIZE, 0);
            break;
        case CaptionButton::Close:
            SendMessageW(hub.window, WM_CLOSE, 0, 0);
            break;
        case CaptionButton::None:
            break;
        }
    }

    void paintGlyph(HDC dc, int glyph, float x, float y, COLORREF color) const
    {
        using namespace Gdiplus;
        Graphics drawing(dc);
        drawing.SetSmoothingMode(SmoothingModeAntiAlias);
        drawing.TranslateTransform(x, y);
        const auto dpi = static_cast<float>(GetDpiForWindow(hub.window)) / 96.0f;
        drawing.ScaleTransform(dpi, dpi);
        Pen pen(Color(255, GetRValue(color), GetGValue(color), GetBValue(color)), 1.35f);
        pen.SetStartCap(LineCapRound);
        pen.SetEndCap(LineCapRound);
        pen.SetLineJoin(LineJoinRound);
        const auto line = [&](float x1, float y1, float x2, float y2) {
            drawing.DrawLine(&pen, x1, y1, x2, y2);
        };
        switch (glyph) {
        case 0:
            drawing.DrawEllipse(&pen, -3.2f, -3.2f, 6.4f, 6.4f);
            for (int ray = 0; ray < 8; ++ray) {
                const auto angle = static_cast<float>(ray) * 0.78539816f;
                const auto dx = std::cos(angle), dy = std::sin(angle);
                line(dx * 5.4f, dy * 5.4f, dx * 7.1f, dy * 7.1f);
            }
            break;
        case 1:
            line(-5, 0, 5, 0);
            break;
        case 2:
            if (IsZoomed(hub.window)) {
                line(-2, -6, 6, -6);
                line(6, -6, 6, 2);
                drawing.DrawRectangle(&pen, -5.5f, -3.0f, 8.5f, 8.5f);
            } else drawing.DrawRectangle(&pen, -5.0f, -5.0f, 10.0f, 10.0f);
            break;
        case 3:
            line(-5, -5, 5, 5);
            line(5, -5, -5, 5);
            break;
        case 4: {
            GraphicsPath crescent;
            crescent.AddBezier(1.0f, -6.0f, -7.7f, -7.1f, -9.4f, 5.1f, -1.8f, 6.4f);
            crescent.AddBezier(-1.8f, 6.4f, 2.8f, 7.1f, 6.0f, 4.5f, 6.8f, 0.9f);
            crescent.AddBezier(6.8f, 0.9f, 1.6f, 2.5f, -1.3f, -1.7f, 1.0f, -6.0f);
            crescent.CloseFigure();
            drawing.DrawPath(&pen, &crescent);
            break;
        }
        case 5:
            drawing.DrawRectangle(&pen, -7.0f, -5.0f, 14.0f, 10.0f);
            line(-3.5f, 7, 3.5f, 7);
            break;
        case 6:
            line(-6, -4, 6, -4);
            line(-6, 0, 6, 0);
            line(-6, 4, 6, 4);
            line(-2, -6, -2, -2);
            line(3, -2, 3, 2);
            line(-1, 2, -1, 6);
            break;
        case 7:
            line(-1, -6, -6, -6);
            line(-6, -6, -6, 6);
            line(-6, 6, -1, 6);
            line(-2, 0, 7, 0);
            line(4, -3, 7, 0);
            line(7, 0, 4, 3);
            break;
        case settingsGlyph: {
            std::array<PointF, 32> outline;
            for (size_t i = 0; i < outline.size(); ++i) {
                const auto angle = float(i) * 0.19634954f;
                const auto radius = i % 4 == 1 || i % 4 == 2 ? 7.2f : 5.5f;
                outline[i] = {std::cos(angle) * radius, std::sin(angle) * radius};
            }
            drawing.DrawPolygon(&pen, outline.data(), static_cast<INT>(outline.size()));
            drawing.DrawEllipse(&pen, -2.0f, -2.0f, 4.0f, 4.0f);
            break;
        }
        }
    }

    void paintCaption() const
    {
        PAINTSTRUCT painting{};
        const HDC dc = BeginPaint(hub.window, &painting);
        RECT client{};
        GetClientRect(hub.window, &client);
        client.bottom = hub.topInset;
        const auto foreground = lightTheme ? RGB(32, 39, 58) : RGB(237, 240, 249);
        const auto background = lightTheme ? RGB(255, 255, 255) : RGB(20, 23, 31);
        const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        SetDCBrushColor(dc, background);
        FillRect(dc, &client, brush);
        const int icon = scale(17);
        DrawIconEx(dc, scale(12), (hub.topInset - icon) / 2,
            LoadIconW(instance, MAKEINTRESOURCEW(1)), icon, icon, 0, nullptr, DI_NORMAL);
        RECT title{scale(36), 0, buttonRect(CaptionButton::Settings).left, client.bottom};
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, foreground);
        const auto font = CreateFontW(-scale(13), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
        const auto oldFont = SelectObject(dc, font);
        DrawTextW(dc, L"muse", -1, &title, DT_SINGLELINE | DT_VCENTER | DT_END_ELLIPSIS);
        SelectObject(dc, oldFont);
        DeleteObject(font);

        for (size_t index = 0; index < captionGlyphs.size(); ++index) {
            const auto button = static_cast<CaptionButton>(index);
            const auto box = buttonRect(button);
            const bool hover = captionHover == button;
            const bool close = button == CaptionButton::Close;
            const auto fill = !hover ? background : close ? RGB(193, 50, 65) :
                lightTheme ? RGB(233, 238, 250) : RGB(44, 52, 73);
            SetDCBrushColor(dc, fill);
            FillRect(dc, &box, brush);
            const auto ink = close && hover ? RGB(255, 255, 255) : foreground;
            paintGlyph(dc, button == CaptionButton::Theme && lightTheme ? 4 : captionGlyphs[index],
                static_cast<float>(box.left + box.right) * 0.5f,
                static_cast<float>(hub.topInset) * 0.5f, ink);
        }
        EndPaint(hub.window, &painting);
    }

    const wchar_t* trayLabel(UINT id) const
    {
        switch (id) {
        case 1: return L"浏览壁纸";
        case 2: return L"退出 muse";
        case 3: return L"壁纸设置";
        case 5: return L"muse";
        case trayAppSettings: return L"muse 设置";
        default: return L"";
        }
    }

    void drawTrayItem(const DRAWITEMSTRUCT& item) const
    {
        const bool highlighted = (item.itemState & ODS_SELECTED) != 0;
        const auto background = lightTheme ? RGB(251, 252, 255) : RGB(27, 32, 44);
        SetDCBrushColor(item.hDC, background);
        const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
        FillRect(item.hDC, &item.rcItem, brush);
        RECT bounds = item.rcItem;
        bounds.left += scale(5);
        bounds.right -= scale(5);
        if (item.itemID == 4) {
            bounds.left += scale(9);
            bounds.right -= scale(9);
            bounds.top = (bounds.top + bounds.bottom) / 2;
            bounds.bottom = bounds.top + 1;
            SetDCBrushColor(item.hDC, lightTheme ? RGB(219, 225, 239) : RGB(62, 71, 94));
            FillRect(item.hDC, &bounds, brush);
            return;
        }
        if (item.itemID == 5) {
            paintTrayHeader(item, bounds);
            return;
        }
        if (highlighted) {
            RECT pill = bounds;
            InflateRect(&pill, 0, -scale(2));
            SetDCBrushColor(item.hDC, lightTheme ? RGB(229, 236, 255) : RGB(52, 65, 101));
            const auto previousBrush = SelectObject(item.hDC, brush);
            const auto previousPen = SelectObject(item.hDC, GetStockObject(NULL_PEN));
            RoundRect(item.hDC, pill.left, pill.top, pill.right, pill.bottom, scale(8), scale(8));
            SelectObject(item.hDC, previousPen);
            SelectObject(item.hDC, previousBrush);
        }
        SetBkMode(item.hDC, TRANSPARENT);
        SetTextColor(item.hDC, lightTheme ? RGB(32, 39, 58) : RGB(237, 240, 249));
        const auto font = CreateFontW(-scale(13), 0, 0, 0, FW_MEDIUM, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
        const auto previous = font ? SelectObject(item.hDC, font) : nullptr;
        const auto tint = item.itemID == 2 ? (lightTheme ? RGB(173, 62, 74) : RGB(241, 145, 149)) :
            (lightTheme ? RGB(72, 94, 164) : RGB(177, 192, 247));
        const auto glyph = item.itemID == trayAppSettings ? settingsGlyph :
            item.itemID == 1 ? 5 : item.itemID == 3 ? 6 : 7;
        paintGlyph(item.hDC, glyph,
            static_cast<float>(bounds.left + scale(19)), static_cast<float>(bounds.top + bounds.bottom) * 0.5f, tint);
        bounds.left += scale(37);
        DrawTextW(item.hDC, trayLabel(item.itemID), -1, &bounds, DT_SINGLELINE | DT_VCENTER | DT_NOPREFIX);
        if (previous) SelectObject(item.hDC, previous);
        if (font) DeleteObject(font);
    }

    void paintTrayHeader(const DRAWITEMSTRUCT& item, RECT bounds) const
    {
        const auto dc = item.hDC;
        const int size = scale(30);
        DrawIconEx(dc, bounds.left + scale(9), bounds.top + scale(17),
            LoadIconW(instance, MAKEINTRESOURCEW(1)), size, size, 0, nullptr, DI_NORMAL);
        bounds.left += scale(48);
        bounds.top += scale(12);
        const LONG headerTop = bounds.top;
        bounds.bottom = headerTop + scale(23);
        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, lightTheme ? RGB(31, 40, 64) : RGB(239, 243, 255));
        const auto font = CreateFontW(-scale(16), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE,
            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
            DEFAULT_PITCH, L"Segoe UI");
        const auto previous = font ? SelectObject(dc, font) : nullptr;
        DrawTextW(dc, L"muse", -1, &bounds, DT_SINGLELINE | DT_VCENTER);
        if (previous) SelectObject(dc, previous);
        if (font) DeleteObject(font);
        bounds.top = bounds.bottom;
        bounds.bottom = bounds.top + scale(17);
        SetTextColor(dc, lightTheme ? RGB(87, 100, 131) : RGB(163, 177, 208));
        const auto state = statusText.empty() ? L"桌面壁纸" : wide(statusText);
        DrawTextW(dc, state.c_str(), -1, &bounds, DT_SINGLELINE | DT_END_ELLIPSIS);
    }

    void trayMenu()
    {
        HMENU menu = CreatePopupMenu();
        if (!menu) return;
        for (const UINT id : {5u, 4u, 1u, 3u, trayAppSettings, 4u, 2u}) {
            MENUITEMINFOW item{};
            item.cbSize = sizeof(item);
            item.fMask = MIIM_ID | MIIM_FTYPE | MIIM_STRING | MIIM_STATE;
            item.wID = id;
            item.fType = MFT_OWNERDRAW;
            item.fState = id == 4 || id == 5 ? MFS_DISABLED : MFS_ENABLED;
            item.dwTypeData = const_cast<wchar_t*>(trayLabel(id));
            InsertMenuItemW(menu, GetMenuItemCount(menu), TRUE, &item);
        }
        POINT cursor{};
        GetCursorPos(&cursor);
        SetForegroundWindow(hub.window);
        const UINT choice = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_NONOTIFY,
                                           cursor.x, cursor.y, 0, hub.window, nullptr);
        DestroyMenu(menu);
        PostMessageW(hub.window, WM_NULL, 0, 0);
        if (choice == 1 || choice == 3) showHubPanel(choice == 3 ? "settings" : "wallpapers");
        if (choice == trayAppSettings) showHubPanel(appSettingsPanel);
        if (choice == 2) PostQuitMessage(0);
    }

    void startupError() const
    {
        if (!smoke) MessageBoxW(hub.window, L"无法启动 WebView2。请检查 WebView2 Runtime。", L"muse", MB_OK | MB_ICONERROR);
        PostQuitMessage(1);
    }

    bool fitDesktop(HWND window, HWND desktop) const
    {
        POINT origin{};
        return ScreenToClient(desktop, &origin) &&
               SetWindowPos(window, HWND_BOTTOM, origin.x, origin.y,
                            GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN), SWP_NOACTIVATE);
    }

    HWND createDesktopWindow(HWND desktop)
    {
        if (!desktop) return nullptr;
        const HWND window = CreateWindowExW(0, wallClass, L"muse wallpaper", WS_CHILD | WS_CLIPSIBLINGS,
            0, 0, 1, 1, desktop, nullptr, instance, this);
        if (window && !fitDesktop(window, desktop)) {
            if (IsWindow(window)) DestroyWindow(window);
            return nullptr;
        }
        return window;
    }

    void desktopChanged()
    {
        if (parent && wall.window) fitDesktop(wall.window, parent);
        if (desktopRetryAt) desktopRetryAt = GetTickCount64();
        for (const auto& widget : widgets) {
            RECT bounds{};
            if (widget.view.window && GetWindowRect(widget.view.window, &bounds)) {
                placeWidget(widget.view.window, bounds);
            }
        }
    }

    void closeWallpaper()
    {
        mediaEnabled = false;
        updateMediaDemand();
        wall.close();
        const HWND old = wall.window;
        wall.window = nullptr;
        parent = nullptr;
        desktopRetryAt = 0;
        if (old && IsWindow(old)) DestroyWindow(old);
    }

    void stopStems()
    {
#ifdef MUSE_HAS_STEMS
        stemReader.reset();
        if (stemAnalyzer) stemAnalyzer->stop();
        stemAnalyzer.reset();
#endif
    }

    void configureSpectrumShape(const Json& current)
    {
        const auto number = [&](const char* key, double fallback, double lo, double hi) {
            const auto value = current.find(key);
            return value != current.end() && value->is_number() ?
                std::clamp(value->get<double>(), lo, hi) : fallback;
        };
        const spectrum::AnalysisConfig defaults;
        const auto adapt = current.find("analysisAdapt");
        spectrum::ConfigPatch patch;
        auto& shape = patch.spectrum;
        shape.adapt = adapt != current.end() && adapt->is_boolean() ? adapt->get<bool>() : defaults.adapt;
        shape.gainDb = number("analysisGainDb", defaults.gainDb, -24, 24);
        shape.bandwidthOffset = number("analysisResponse", defaults.bandwidthOffset, 0, 8);
        shape.peakWidth = number("analysisPeakWidth", defaults.peakWidth, 0.25, 12);
        shape.contrast = number("analysisContrast", defaults.contrast, 0.5, 3);
        shape.valleyFloor = number("analysisValleyFloor", defaults.valleyFloor, 0, 0.3);
        shape.toneWeight = number("analysisToneWeight", defaults.toneWeight, 0, 1);
        const Json signature = {*shape.adapt, *shape.gainDb, *shape.bandwidthOffset,
            *shape.peakWidth, *shape.contrast, *shape.valleyFloor, *shape.toneWeight};
        if (shapeSignature == signature) return;
        if (!audio.configure(patch)) {
            status(L"无法应用频谱分析参数");
            return;
        }
#ifdef MUSE_HAS_STEMS
        if (stemAnalyzer && !stemAnalyzer->configureAnalysis(patch)) {
            status(L"无法应用分轨频谱参数");
            return;
        }
#endif
        shapeSignature = signature;
        spectrumShape = patch;
    }

    void configureSpectrumSource(const Json& current)
    {
        const auto sourceValue = current.find("audioSource");
        auto requested = sourceValue != current.end() && sourceValue->is_string() ?
            sourceValue->get<std::string>() : "mix";
        if (requested != "vocals" && requested != "drums" && requested != "bass"
            && requested != "other" && requested != "accompaniment") requested = "mix";
        const auto presetValue = current.find("stemPerformance");
        const auto preset = presetValue != current.end() && presetValue->is_string() ?
            presetValue->get<std::string>() : "low";
        if (requested == audioSource && (requested == "mix" || preset == stemPerformance)) return;
        audioSource = std::move(requested);
        stemPerformance = preset;
        audioSent = false;
        setAudioStatus(L"");
        if (audioSource == "mix") {
            stopStems();
            return;
        }
#ifdef MUSE_HAS_STEMS
        const auto bundle = directory / "stems";
        if (plainPath(bundle / "manifest.json") && plainPath(bundle / "runtime" / "onnxruntime.dll")) {
            const auto track = audioSource == "vocals" ? spectrum::Stem::Vocals :
                audioSource == "drums" ? spectrum::Stem::Drums :
                audioSource == "bass" ? spectrum::Stem::Bass :
                audioSource == "other" ? spectrum::Stem::Other : spectrum::Stem::Accompaniment;
            const auto performance = preset == "quality" ? spectrum::StemPerformance::Quality :
                preset == "balanced" ? spectrum::StemPerformance::Balanced : spectrum::StemPerformance::LowLatency;
            const auto model = performance == spectrum::StemPerformance::Quality ? L"scnet-1.95-fp16.onnx" :
                performance == spectrum::StemPerformance::Balanced ? L"scnet-0.975-fp16.onnx" : L"scnet-0.4875-fp16.onnx";
            for (const auto* asset : {model, L"scnet-fp16.weights.bin"}) {
                if (!plainPath(bundle / asset)) {
                    stopStems();
                    setAudioStatus((L"缺少分轨模型文件：" + std::wstring(asset) + L"，请安装完整分轨包").c_str());
                    return;
                }
            }
            if (stemAnalyzer) {
                spectrum::StemPatch patch;
                patch.performance = performance;
                const auto updated = stemAnalyzer->configureSeparation(patch);
                if (!updated) {
                    stopStems();
                    setAudioStatus((L"无法更新分轨性能档：" + wide(updated.error().message)).c_str());
                    return;
                }
            } else {
                stemAnalyzer = std::make_unique<spectrum::StemAnalyzer>();
                spectrum::StemOptions options;
                options.modelBundle = bundle;
                options.runtimeDirectory = bundle / "runtime";
                options.performance = performance;
                const auto startResult = stemAnalyzer->start(audio.pcmReader(), options);
                if (!startResult) {
                    stopStems();
                    setAudioStatus((L"无法启动分轨：" + wide(startResult.error().message)).c_str());
                    return;
                }
                const auto configured = stemAnalyzer->configureAnalysis(spectrumShape);
                if (!configured) {
                    stopStems();
                    setAudioStatus((L"无法应用分轨频谱参数：" + wide(configured.error().message)).c_str());
                    return;
                }
            }
            constexpr auto features = spectrum::Feature::Spectrum | spectrum::Feature::Onset | spectrum::Feature::Beat;
            auto next = stemAnalyzer->reader(track, features);
            stemReader.emplace(std::move(next));
            setAudioStatus(L"正在准备声部分离…");
            return;
        }
#endif
        setAudioStatus(L"当前构建缺少分轨组件或模型");
    }

    void setAudioStatus(const wchar_t* message)
    {
        const auto next = utf8(message);
        if (audioStatus == next) return;
        audioStatus = next;
        hub.post({{"type", "audioStatus"}, {"text", audioStatus}});
    }

    const char* captureMode() const
    {
        return mixedCapture ? "mixed" : "output";
    }

    void sendCaptureMode()
    {
        hub.post({{"type", "captureMode"}, {"mode", captureMode()}, {"error", captureError}});
    }

    bool startCapture(bool mixed)
    {
        const auto started = audio.start(mixed ? spectrum::Source::mixed() : spectrum::Source::systemOutput());
        captureError = started ? std::string() : started.error().message;
        if (started) audioSent = false;
        return static_cast<bool>(started);
    }

    void openWallpaper()
    {
        if (!environment || selected >= packages.size()) return;
        const auto current = values();
        configureSpectrumShape(current);
        configureSpectrumSource(current);
        mountWallpaper(desktopLayer());
    }

    void mountWallpaper(HWND desktop)
    {
        closeWallpaper();
        wall.window = createDesktopWindow(desktop);
        if (wall.window) {
            parent = desktop;
            status(L"桌面壁纸");
        } else {
            desktopRetryAt = GetTickCount64() + shellRetryInterval;
            wall.window = CreateWindowExW(WS_EX_TOOLWINDOW, wallClass, L"muse 壁纸预览", WS_OVERLAPPEDWINDOW,
                40, 80, 760, 470, hub.window, nullptr, instance, this);
            if (!wall.window) {
                status(L"无法创建壁纸窗口 · 等待桌面恢复");
                return;
            }
            status(L"窗口预览 · 等待桌面恢复");
        }
        ShowWindow(wall.window, SW_SHOWNOACTIVATE);
        createView(wall);
    }

    void recoverDesktop(ULONGLONG now)
    {
        if (parent && (!IsWindow(parent) || !wall.window || GetParent(wall.window) != parent)) {
            mountWallpaper(desktopLayer());
            return;
        }
        if (!desktopRetryAt || now < desktopRetryAt) return;
        if (wall.window && !wall.controller) return;
        desktopRetryAt = now + shellRetryInterval;
        const HWND desktop = desktopLayer();
        if (!desktop) return;
        if (!wall.window) {
            mountWallpaper(desktop);
            return;
        }
        const HWND window = createDesktopWindow(desktop);
        if (!window) return;
        if (FAILED(wall.controller->put_ParentWindow(window))) {
            if (IsWindow(window)) DestroyWindow(window);
            return;
        }
        const HWND preview = wall.window;
        wall.window = window;
        parent = desktop;
        desktopRetryAt = 0;
        audioSent = false;
        wall.resize();
        wall.controller->NotifyParentWindowPositionChanged();
        ShowWindow(window, SW_SHOWNOACTIVATE);
        wall.controller->put_IsVisible(IsWindowVisible(window));
        if (preview) DestroyWindow(preview);
        status(L"桌面壁纸");
    }

    void createView(View& view, Widget* widget = nullptr)
    {
        const auto generation = view.generation;
        const Package* package = widget ? widget->package : &view == &hub ? nullptr : &packages[selected];
        const HRESULT started = environment->CreateCoreWebView2Controller(view.window,
            Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                [this, &view, package, widget, generation](HRESULT result, ICoreWebView2Controller* created) -> HRESULT {
                    if (generation != view.generation || !view.window) {
                        if (created) created->Close();
                        return S_OK;
                    }
                    if (FAILED(result) || !created) {
                        viewError(view, widget);
                        return S_OK;
                    }
                    view.controller = created;
                    view.resize();
                    created->put_IsVisible(IsWindowVisible(view.window));
                    if (FAILED(created->get_CoreWebView2(&view.web)) || !configureView(view, package, widget)) {
                        viewError(view, widget);
                    }
                    return S_OK;
                }).Get());
        if (FAILED(started)) viewError(view, widget);
    }

    void viewError(View& view, Widget* widget)
    {
        if (widget) {
            closeWidget(*widget);
            saveWidgets("无法启动挂件");
        } else if (&view == &hub) startupError();
        else if (parent) mountWallpaper(nullptr);
        else {
            closeWallpaper();
            desktopRetryAt = GetTickCount64() + shellRetryInterval;
            status(L"无法启动壁纸预览 · 等待桌面恢复");
        }
    }

    bool configureView(View& view, const Package* package, Widget* widget)
    {
        ComPtr<ICoreWebView2_3> mapping;
        if (FAILED(view.web.As(&mapping))) return false;
        const auto root = package ? package->directory : directory / "hub";
        const std::wstring host = package ? wide(package->card.at("id").get<std::string>()) +
            (widget ? L".muse-widget.example" : L".muse-wallpaper.example") : L"muse-hub.example";
        if (FAILED(mapping->SetVirtualHostNameToFolderMapping(host.c_str(), root.c_str(),
            COREWEBVIEW2_HOST_RESOURCE_ACCESS_KIND_DENY))) return false;
        const std::wstring origin = L"https://" + host + L"/";
        const std::wstring url = package ? origin + wide(package->entry) : hubUrl;
        ComPtr<ICoreWebView2Settings> settings;
        if (FAILED(view.web->get_Settings(&settings))) return false;
        settings->put_AreDevToolsEnabled(FALSE);
        settings->put_AreDefaultContextMenusEnabled(FALSE);
        settings->put_IsStatusBarEnabled(FALSE);
        settings->put_AreHostObjectsAllowed(FALSE);
        if (widget) {
            ComPtr<ICoreWebView2Settings9> dragSettings;
            if (FAILED(settings.As(&dragSettings)) ||
                FAILED(dragSettings->put_IsNonClientRegionSupportEnabled(TRUE))) return false;
        }
        EventRegistrationToken token{};
        view.web->add_NavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>(
                [url](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                    const auto target = webString([&](PWSTR* value) { return args->get_Uri(value); });
                    if (target != url) args->put_Cancel(TRUE);
                    return S_OK;
                }).Get(), &token);
        view.web->add_FrameNavigationStarting(
            Callback<ICoreWebView2NavigationStartingEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
                    return args->put_Cancel(TRUE);
                }).Get(), &token);
        view.web->add_NewWindowRequested(
            Callback<ICoreWebView2NewWindowRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
                    return args->put_Handled(TRUE);
                }).Get(), &token);
        view.web->add_PermissionRequested(
            Callback<ICoreWebView2PermissionRequestedEventHandler>(
                [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
                    return args->put_State(COREWEBVIEW2_PERMISSION_STATE_DENY);
                }).Get(), &token);
        ComPtr<ICoreWebView2_4> downloads;
        if (SUCCEEDED(view.web.As(&downloads))) {
            downloads->add_DownloadStarting(
                Callback<ICoreWebView2DownloadStartingEventHandler>(
                    [](ICoreWebView2*, ICoreWebView2DownloadStartingEventArgs* args) -> HRESULT {
                        args->put_Handled(TRUE);
                        return args->put_Cancel(TRUE);
                    }).Get(), &token);
        }
        if (package && !restrictPackage(view, origin)) return false;
        const bool isHub = !package;
        const unsigned generation = view.generation;
        if (FAILED(view.web->add_WebMessageReceived(
            Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                [this, &view, widget, isHub, generation, url](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
                    if (generation != view.generation) return S_OK;
                    if (webString([&](PWSTR* value) { return args->get_Source(value); }) != url) return S_OK;
                    const auto text = webString([&](PWSTR* value) { return args->get_WebMessageAsJson(value); });
                    if (text.size() > 4096) return S_OK;
                    try {
                        const auto message = Json::parse(utf8(text));
                        if (widget) handleWidgetReady(*widget, message);
                        else handleMessage(isHub, message);
                    } catch (const Json::exception&) {
                        return S_OK;
                    }
                    return S_OK;
                }).Get(), &token))) return false;
        return SUCCEEDED(view.web->Navigate(url.c_str()));
    }

    bool restrictPackage(View& view, const std::wstring& origin)
    {
        ComPtr<ICoreWebView2_22> filters;
        if (FAILED(view.web.As(&filters)) || FAILED(filters->AddWebResourceRequestedFilterWithRequestSourceKinds(
            L"*", COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL, COREWEBVIEW2_WEB_RESOURCE_REQUEST_SOURCE_KINDS_ALL))) return false;
        EventRegistrationToken token{};
        return SUCCEEDED(view.web->add_WebResourceRequested(
            Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                [this, origin](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args) -> HRESULT {
                    ComPtr<ICoreWebView2WebResourceRequest> request;
                    if (FAILED(args->get_Request(&request))) return S_OK;
                    const auto uri = webString([&](PWSTR* value) { return request->get_Uri(value); });
                    if (uri.rfind(origin, 0) == 0) return S_OK;
                    ComPtr<ICoreWebView2WebResourceResponse> denied;
                    if (SUCCEEDED(environment->CreateWebResourceResponse(nullptr, 403, L"Forbidden", L"", &denied))) {
                        args->put_Response(denied.Get());
                    }
                    return S_OK;
                }).Get(), &token));
    }

    const Package* findWidgetPackage(const Json& id) const
    {
        const auto found = std::find_if(widgetPackages.begin(), widgetPackages.end(),
            [&](const Package& package) { return package.card.at("id") == id; });
        return found == widgetPackages.end() ? nullptr : &*found;
    }

    Widget* findWidget(const Package* package)
    {
        const auto found = std::find_if(widgets.begin(), widgets.end(),
            [&](const Widget& widget) { return widget.package == package; });
        return found == widgets.end() ? nullptr : &*found;
    }

    void widgetPressed(Widget& widget, POINT position, bool child)
    {
        const HWND window = widget.view.window;
        if (!widget.view.ready) return;
        const auto now = GetTickCount64();
        const auto elapsed = now - widgetClick.time;
        const bool sameWindow = widgetClick.window == window;
        const auto dx = std::abs(position.x - widgetClick.position.x);
        const auto dy = std::abs(position.y - widgetClick.position.y);
        if (sameWindow && dx == 0 && dy == 0 &&
            (elapsed == 0 || (elapsed < 20 && child != widgetClick.child))) return;

        const auto dpi = GetDpiForWindow(window);
        const bool doubleClick = sameWindow && widgetClick.waiting && elapsed <= GetDoubleClickTime() &&
            dx <= GetSystemMetricsForDpi(SM_CXDOUBLECLK, dpi) / 2 &&
            dy <= GetSystemMetricsForDpi(SM_CYDOUBLECLK, dpi) / 2;
        widgetClick = {window, position, now, child, !doubleClick};
        if (doubleClick) toggleWidgetToolbar(widget);
    }

    void toggleWidgetToolbar(Widget& widget)
    {
        if (!widget.view.ready) return;
        const HWND window = widget.view.window;
        const auto now = GetTickCount64();
        // WebView drag regions can report the same gesture through both mouse paths.
        if (lastToolbarGesture == window && now - lastToolbarGestureTime < 60) return;
        lastToolbarGesture = window;
        lastToolbarGestureTime = now;
        if (widgetToolbar.target() == window) widgetToolbar.hide();
        else widgetToolbar.show(instance, window, lightTheme, (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) != 0);
    }

    void invokeWidgetToolbar(Widget& widget, WidgetToolbarAction action)
    {
        const HWND window = widget.view.window;
        const auto& id = widget.package->card.at("id");
        switch (action) {
        case WidgetToolbarAction::Topmost: {
            const bool pinned = (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_TOPMOST) == 0;
            if (SetWindowPos(window, pinned ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0, 0,
                SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE)) {
                stateStore.value("widgetTopmost")[id.get_ref<const std::string&>()] = pinned;
                widgetToolbar.setTopmost(pinned);
                persist();
            }
            break;
        }
        case WidgetToolbarAction::Settings:
            widgetToolbar.hide();
            showHubPanel("settings", id);
            break;
        case WidgetToolbarAction::Close:
            SendMessageW(window, WM_CLOSE, 0, 0);
            break;
        }
    }

    void openWidget(Widget& widget)
    {
        const RECT area = workArea({0, 0});
        const auto& id = widget.package->card.at("id").get_ref<const std::string&>();
        const auto saved = stateStore.window(id);
        POINT position = saved ? saved->position : POINT{area.right - 22, area.top + 28};
        const auto title = wide(widget.package->card.at("name").get<std::string>());
        const auto& topmost = stateStore.value("widgetTopmost");
        const auto stored = topmost.find(id);
        const bool pinned = stored == topmost.end() || !stored->is_boolean() || stored->get<bool>();
        const DWORD style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (pinned ? WS_EX_TOPMOST : 0);
        widget.view.window = CreateWindowExW(style,
            widgetClass, title.c_str(), WS_POPUP | WS_CLIPCHILDREN, position.x, position.y,
            1, 1, nullptr, nullptr, instance, this);
        if (!widget.view.window) {
            viewError(widget.view, &widget);
            return;
        }
        const auto dpi = static_cast<int>(GetDpiForWindow(widget.view.window));
        const auto size = widgetBoundsSize(widget, packageValues(*widget.package, stateStore.value("widgetValues")));
        if (!saved) {
            position.x -= size.cx;
            position.y += static_cast<LONG>(&widget - widgets.data()) * (size.cy + MulDiv(12, dpi, 96));
        }
        placeWidget(widget.view.window, {position.x, position.y, position.x + size.cx, position.y + size.cy});
        const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(widget.view.window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        widget.readyDeadline = GetTickCount64() + 12000;
        createView(widget.view, &widget);
    }

    void closeWidget(Widget& widget)
    {
        rememberWidgetWindow(widget);
        const HWND old = widget.view.window;
        if (old && widgetToolbar.target() == old) widgetToolbar.hide();
        if (old && widgetClick.window == old) widgetClick = {};
        if (old && lastToolbarGesture == old) lastToolbarGesture = nullptr;
        widget.readyDeadline = 0;
        widget.showLyrics = false;
        widget.view.close();
        widget.view.window = nullptr;
        widget.package = nullptr;
        if (old && IsWindow(old)) DestroyWindow(old);
    }

    void sendWidgets() const
    {
        Json available = Json::array(), active = Json::array();
        for (const auto& package : widgetPackages) {
            auto card = package.card;
            card["values"] = packageValues(package, stateStore.value("widgetValues"));
            available.push_back(std::move(card));
        }
        for (const auto& widget : widgets) {
            if (widget.package) active.push_back(widget.package->card.at("id"));
        }
        hub.post({{"type", "widgets"}, {"packages", std::move(available)}, {"active", std::move(active)},
                  {"limit", widgetLimit}, {"status", widgetStatus}});
    }

    void saveWidgets(const char* status = "")
    {
        widgetStatus = status;
        updateMediaDemand();
        persist();
        sendWidgets();
    }

    void changeWidget(const Json& id, bool enabled)
    {
        const auto* package = findWidgetPackage(id);
        if (!package) return;
        auto* widget = findWidget(package);
        if (enabled == (widget != nullptr)) {
            sendWidgets();
            return;
        }
        if (enabled) {
            widget = findWidget(nullptr);
            if (!widget) {
                widgetStatus = "最多同时启用四个挂件";
                sendWidgets();
                return;
            }
            widget->package = package;
            openWidget(*widget);
            if (!widget->package) return;
        } else {
            closeWidget(*widget);
        }
        saveWidgets();
    }

    void handleWidgetReady(Widget& widget, const Json& message)
    {
        if (widget.view.ready || message.value("type", "") != "ready" ||
            message.value("version", 0) != 1) return;
        widget.view.ready = true;
        widget.readyDeadline = 0;
        ShowWindow(widget.view.window, SW_SHOWNOACTIVATE);
        widget.view.controller->put_IsVisible(TRUE);
        widget.view.post({{"type", "theme"}, {"light", lightTheme}});
        sendWidgetSettings(widget);
        audioSent = false;
        widgetMediaRevision.reset();
        widgetPositionRevision.reset();
    }

    void loadWidgetSettings(const Json& saved)
    {
        if (!saved.is_array()) return;
        for (const auto& item : saved) {
            auto* slot = findWidget(nullptr);
            if (!slot) break;
            if (!item.is_object() || !item.contains("id")) continue;
            const auto* package = findWidgetPackage(item.at("id"));
            if (!package || findWidget(package)) continue;
            slot->package = package;
        }
    }

    void loadSettings()
    {
        stateStore.load();
        const StateStore& saved = stateStore;
        const auto& theme = saved.value("lightTheme");
        lightTheme = theme.is_boolean() && theme.get<bool>();
        mixedCapture = saved.value("captureMode") == "mixed";
        const auto& id = saved.value("selected");
        for (size_t i = 0; i < packages.size(); ++i) {
            if (packages[i].card.at("id") == id) selected = i;
        }
        loadWidgetSettings(saved.value("widgets"));
    }

    void rememberWidgetWindow(const Widget& widget)
    {
        RECT bounds{};
        if (!widget.view.ready || !GetWindowRect(widget.view.window, &bounds)) return;
        const auto& id = widget.package->card.at("id").get_ref<const std::string&>();
        stateStore.rememberWindow(id, {{bounds.left, bounds.top}, std::nullopt, false});
    }

    void rememberHubWindow()
    {
        WINDOWPLACEMENT placement{sizeof(placement)};
        if (!IsWindowVisible(hub.window) || !GetWindowPlacement(hub.window, &placement)) return;
        // SetWindowPlacement restores these workspace coordinates directly.
        const auto& bounds = placement.rcNormalPosition;
        const bool maximized = IsZoomed(hub.window) ||
            (IsIconic(hub.window) && (placement.flags & WPF_RESTORETOMAXIMIZED));
        stateStore.rememberWindow(hubStateKey, {{bounds.left, bounds.top},
            SIZE{bounds.right - bounds.left, bounds.bottom - bounds.top}, maximized});
    }

    void persist()
    {
        rememberHubWindow();
        Json active = Json::array();
        for (const auto& widget : widgets) {
            if (!widget.package) continue;
            rememberWidgetWindow(widget);
            active.push_back({{"id", widget.package->card.at("id")}});
        }
        stateStore.value("selected") = selected < packages.size() ? packages[selected].card.at("id") : Json("");
        stateStore.value("lightTheme") = lightTheme;
        stateStore.value("captureMode") = captureMode();
        stateStore.value("widgets") = std::move(active);
        if (!stateStore.save()) status(L"无法保存设置");
    }

    static Json packageValues(const Package& package, const Json& saved)
    {
        Json result = Json::object();
        const auto& card = package.card;
        const auto stored = saved.find(card.at("id").get<std::string>());
        for (const auto& setting : card.at("settings")) {
            const auto key = setting.at("key").get<std::string>();
            result[key] = setting.at("default");
            if (stored == saved.end() || !stored->is_object()) continue;
            const auto value = stored->find(key);
            if (value != stored->end() && validValue(setting, *value)) result[key] = *value;
        }
        return result;
    }

    Json values() const
    {
        return selected < packages.size() ? packageValues(packages[selected], stateStore.value("values")) : Json::object();
    }

    static bool storeSetting(const Package& package, Json& saved, const std::string& key, const Json& value)
    {
        const auto& settings = package.card.at("settings");
        const auto setting = std::find_if(settings.begin(), settings.end(),
            [&](const Json& setting) { return setting.at("key") == key; });
        if (setting == settings.end() || !validValue(*setting, value)) return false;
        auto updated = packageValues(package, saved);
        updated[key] = value;
        saved[package.card.at("id").get<std::string>()] = std::move(updated);
        return true;
    }

    static bool settingEnabled(const Json& settings, const char* key)
    {
        const auto value = settings.find(key);
        return value != settings.end() && value->is_boolean() && value->get<bool>();
    }

    static SIZE widgetBoundsSize(const Widget& widget, const Json& settings)
    {
        const auto dpi = static_cast<int>(GetDpiForWindow(widget.view.window));
        const auto dimension = [&](const char* key, LONG fallback, double lo, double hi) {
            const auto value = settings.find(key);
            const auto logical = value != settings.end() && value->is_number()
                ? std::lround(std::clamp(value->get<double>(), lo, hi)) : fallback;
            return static_cast<LONG>(MulDiv(logical, dpi, 96));
        };
        return {dimension("windowWidth", widget.package->widgetSize.cx, 180, 640),
                dimension("windowHeight", widget.package->widgetSize.cy, 64, 360)};
    }

    void sendWidgetSettings(Widget& widget, bool resize = false)
    {
        const auto current = packageValues(*widget.package, stateStore.value("widgetValues"));
        RECT bounds{};
        if (resize && widget.view.window && GetWindowRect(widget.view.window, &bounds)) {
            const auto size = widgetBoundsSize(widget, current);
            bounds.right = bounds.left + size.cx;
            bounds.bottom = bounds.top + size.cy;
            placeWidget(widget.view.window, bounds);
        }
        if (!widget.view.ready) return;
        const bool lyrics = settingEnabled(current, "showLyrics");
        if (widget.showLyrics != lyrics) {
            widget.showLyrics = lyrics;
            widgetMediaRevision.reset();
            widgetPositionRevision.reset();
        }
        widget.view.post({{"type", "settings"}, {"version", 1}, {"values", current}});
        updateMediaDemand();
    }

    void changeWidgetSettings(const Json& message, bool reset)
    {
        const auto& id = message.at("id");
        const auto* package = findWidgetPackage(id);
        if (!package) return;
        bool resize = reset;
        if (reset) {
            stateStore.value("widgetValues").erase(id.get<std::string>());
        } else {
            const auto key = message.at("key").get<std::string>();
            if (!storeSetting(*package, stateStore.value("widgetValues"), key, message.at("value"))) return;
            resize = key == "windowWidth" || key == "windowHeight";
        }
        if (auto* widget = findWidget(package)) sendWidgetSettings(*widget, resize);
        persist();
        if (reset) sendWidgets();
    }

    void sendCatalog() const
    {
        Json cards = Json::array();
        for (const auto& package : packages) cards.push_back(package.card);
        hub.post({{"type", "catalog"}, {"packages", std::move(cards)}, {"values", values()},
                  {"selected", selected < packages.size() ? packages[selected].card.at("id") : Json("")}});
    }

    void sendSettings()
    {
        const auto current = values();
        const bool lyrics = settingEnabled(current, "showLyrics");
        mediaLyricsEnabled = lyrics;
        mediaEnabled = wall.ready && (lyrics || settingEnabled(current, "showNowPlaying") ||
                                      settingEnabled(current, "showCover"));
        updateMediaDemand();
        updateMediaStatus(nowPlaying.snapshot());
        wall.post({{"type", "settings"}, {"version", 1}, {"values", current}});
    }

    void updateMediaStatus(const std::shared_ptr<const MediaFrame>& frame)
    {
        const wchar_t* next = L"";
        if (mediaEnabled && mediaLyricsEnabled) {
            if (!frame || frame->title.empty()) next = L"等待播放器发布正在播放的曲目";
            else if (!frame->lyricsResolved) next = L"正在匹配同步歌词…";
            else if (frame->lyrics.empty()) next = L"当前曲目暂未匹配到同步歌词";
        }
        const auto message = utf8(next);
        if (message == mediaStatus) return;
        mediaStatus = message;
        hub.post({{"type", "mediaStatus"}, {"text", mediaStatus}});
    }

    bool widgetsReady() const
    {
        return std::any_of(widgets.begin(), widgets.end(), [](const Widget& widget) { return widget.view.ready; });
    }

    bool widgetLyricsNeeded() const
    {
        return std::any_of(widgets.begin(), widgets.end(),
                           [](const Widget& widget) { return widget.view.ready && widget.showLyrics; });
    }

    void updateMediaDemand()
    {
        nowPlaying.enable(mediaEnabled || widgetsReady(), (mediaEnabled && mediaLyricsEnabled) || widgetLyricsNeeded());
    }

    static Json mediaDetails(const MediaFrame& frame, bool lyrics)
    {
        Json message{{"type", "media"}, {"version", 1}, {"title", frame.title}, {"artist", frame.artist},
                     {"album", frame.album}, {"cover", frame.cover}};
        if (lyrics) {
            message["lyrics"] = frame.lyrics;
            message["lyricsResolved"] = frame.lyricsResolved;
        }
        return message;
    }

    static Json mediaPosition(const MediaFrame& frame)
    {
        return {{"type", "mediaPosition"}, {"version", 1}, {"position", frame.position},
                {"duration", frame.duration}, {"playing", frame.playing}, {"rate", frame.rate}};
    }

    void sendWidgetMedia(const MediaFrame& frame)
    {
        if (widgetMediaRevision != frame.detailsRevision) {
            widgetMediaRevision = frame.detailsRevision;
            std::wstring tracks, syncedLyrics;
            for (const auto& widget : widgets) {
                if (!widget.view.ready) continue;
                auto& payload = widget.showLyrics ? syncedLyrics : tracks;
                if (payload.empty()) payload = wide(mediaDetails(frame, widget.showLyrics).dump());
                widget.view.postJson(payload);
            }
        }
        if (widgetPositionRevision == frame.revision || !widgetLyricsNeeded()) return;
        widgetPositionRevision = frame.revision;
        const auto payload = wide(mediaPosition(frame).dump());
        for (const auto& widget : widgets) {
            if (widget.showLyrics) widget.view.postJson(payload);
        }
    }

    void sendMedia(bool wallpaperVisible, bool activeWidgets)
    {
        if (!mediaEnabled && !activeWidgets) return;
        const auto frame = nowPlaying.snapshot();
        if (!frame) return;
        if (activeWidgets) sendWidgetMedia(*frame);
        if (!wallpaperVisible || !mediaEnabled || frame->revision == mediaRevision) return;
        mediaRevision = frame->revision;
        updateMediaStatus(frame);
        if (frame->detailsRevision != mediaDetailsRevision) {
            mediaDetailsRevision = frame->detailsRevision;
            wall.post(mediaDetails(*frame, true));
        }
        wall.post(mediaPosition(*frame));
    }

    const spectrum::AnalysisFrame& spectrumFrame(const spectrum::AnalysisFrame& capture)
    {
        if (audioSource == "mix") return capture;
#ifdef MUSE_HAS_STEMS
        if (stemReader) {
            const auto now = GetTickCount64();
            if (now >= nextStemStatus) {
                nextStemStatus = now + 250;
                const auto state = stemAnalyzer->status();
                if (state.state == spectrum::StemState::Failed) setAudioStatus((L"声部分离启动失败：" + wide(state.error)).c_str());
                else if (state.ready) setAudioStatus(L"");
            }
            return stemReader->read();
        }
#endif
        static const spectrum::AnalysisFrame empty;
        return empty;
    }

    void sendAudio(bool wallpaperVisible, const spectrum::AnalysisFrame& capture)
    {
        const auto& frame = spectrumFrame(capture);
        const auto& clock = frame.clock;
        const bool spectrumReady = frame.input.state != spectrum::InputState::Failed && frame.spectrum.ready;
        if (audioSent && lastStream == clock.streamId && lastSample == clock.positionSamples
            && lastSpectrumReady == spectrumReady) return;
        audioSent = true;
        lastStream = clock.streamId;
        lastSample = clock.positionSamples;
        lastSpectrumReady = spectrumReady;
        const auto& beat = frame.rhythm.beat;
        const double beatPulse = beat.estimate && beat.state == spectrum::BeatState::Tracking
            ? std::clamp(1.0 - beat.estimate->phase * 5.0, 0.0, 1.0) : 0.0;
        const auto& onset = frame.rhythm.onset.latest;
        const double age = onset ? clock.timeSeconds - onset->clock.timeSeconds : 0.0;
        const double onsetPulse = onset && onset->clock.streamId == clock.streamId && age >= 0 && age < 0.12
            ? std::clamp(onset->strength, 0.0, 1.0) * std::exp(-age / 0.045) : 0.0;
        const Json message{{"type", "audio"}, {"version", 1}, {"source", audioSource},
                           {"streamId", audioSource + ":" + std::to_string(clock.streamId)},
                           {"timeSeconds", clock.timeSeconds}, {"beatPulse", beatPulse}, {"onsetPulse", onsetPulse},
                           {"bands", spectrumReady ? Json(frame.spectrum.heights) : Json::array()}};
        const auto serialized = wide(message.dump());
        if (wallpaperVisible) wall.postJson(serialized);
        for (const auto& widget : widgets) widget.view.postJson(serialized);
    }

    void status(const wchar_t* text)
    {
        statusText = utf8(text);
        hub.post({{"type", "status"}, {"text", statusText}});
    }

    void handleMessage(bool isHub, const Json& message)
    {
        const auto type = message.value("type", "");
        if (type == "ready") {
            if (isHub) {
                hub.ready = true;
                sendCatalog();
                sendWidgets();
                hub.post({{"type", "status"}, {"text", statusText}});
                hub.post({{"type", "audioStatus"}, {"text", audioStatus}});
                hub.post({{"type", "mediaStatus"}, {"text", mediaStatus}});
                hub.post({{"type", "theme"}, {"light", lightTheme}});
                sendCaptureMode();
                hub.post(hubNavigation);
            } else if (message.value("version", 0) == 1) {
                wall.ready = true;
                audioSent = false;
                mediaRevision = mediaDetailsRevision = 0;
                sendSettings();
            }
            return;
        }
        if (!isHub || !hub.ready) return;
        if (type == "widget" && message.contains("enabled") && message["enabled"].is_boolean()) {
            changeWidget(message.at("id"), message["enabled"].get<bool>());
            return;
        }
        if (type == "widgetSetting" || type == "resetWidgetSettings") {
            changeWidgetSettings(message, type == "resetWidgetSettings");
            return;
        }
        if (type == "theme" && message.contains("light") && message["light"].is_boolean()) {
            changeTheme(message["light"].get<bool>());
            return;
        }
        if (type == "captureMode" && message.contains("mode")) {
            const auto& mode = message["mode"];
            if (mode != "mixed" && mode != "output") return;
            const bool mixed = mode == "mixed";
            if (mixed != mixedCapture || !audioStarted) {
                audioStarted = startCapture(mixed);
                if (audioStarted) {
                    mixedCapture = mixed;
                    persist();
                }
            }
            sendCaptureMode();
            return;
        }
        if (type == "select") {
            for (size_t i = 0; i < packages.size(); ++i) {
                if (packages[i].card.at("id") != message.at("id")) continue;
                selected = i;
                persist();
                sendCatalog();
                openWallpaper();
                return;
            }
        }
        if (type == "resetSettings" && selected < packages.size()) {
            const auto& id = packages[selected].card.at("id");
            if (message.at("id") != id) return;
            stateStore.value("values").erase(id.get<std::string>());
            persist();
            const auto current = values();
            configureSpectrumShape(current);
            configureSpectrumSource(current);
            sendSettings();
            sendCatalog();
            return;
        }
        if (type == "setting" && selected < packages.size()) {
            const auto& package = packages[selected];
            const auto& card = package.card;
            if (message.at("id") != card.at("id")) return;
            const auto key = message.at("key").get<std::string>();
            if (!storeSetting(package, stateStore.value("values"), key, message.at("value"))) return;
            persist();
            if (key == "audioSource" || key == "stemPerformance") configureSpectrumSource(values());
            else if (key.rfind("analysis", 0) == 0) configureSpectrumShape(values());
            sendSettings();
            if (smoke && key == "gain" && message.at("value") == 1.5) smokeSettings = true;
        }
    }

    void tick()
    {
        const auto now = GetTickCount64();
        if (trayRetryAt && now >= trayRetryAt) {
            trayRetryAt = addTray() ? 0 : now + shellRetryInterval;
        }
        recoverDesktop(now);
        for (auto& widget : widgets) {
            if (widget.readyDeadline && now >= widget.readyDeadline) viewError(widget.view, &widget);
        }
        const bool wallpaperVisible = wall.ready && wall.window && (parent || IsWindowVisible(wall.window));
        const bool activeWidgets = widgetsReady();
        const auto& capture = reader.read();
        const auto kind = mixedCapture ? spectrum::InputKind::Mixed : spectrum::InputKind::SystemOutput;
        if (audioStarted && capture.input.kind == kind) {
            if (capture.input.error && captureError != capture.input.error->message) {
                captureError = capture.input.error->message;
                sendCaptureMode();
            } else if (capture.input.state == spectrum::InputState::Running && !captureError.empty()) {
                captureError.clear();
                sendCaptureMode();
            }
        }
        if (wallpaperVisible || activeWidgets) {
            sendAudio(wallpaperVisible, capture);
            sendMedia(wallpaperVisible, activeWidgets);
        }
        if (!smoke) return;
        if (wall.ready && hub.ready && !smokeSelectionChecked) {
            smokeSelectionChecked = true;
            const auto alternate = std::find_if(packages.begin(), packages.end(), [](const Package& package) {
                return package.card.at("id") == "io.muse.smoke-copy";
            });
            if (alternate != packages.end() && packages[selected].card.at("id") != alternate->card.at("id")) {
                smokeWaitForSelection = true;
                hub.web->ExecuteScript(
                    LR"(document.querySelector('[data-package="io.muse.smoke-copy"]').click();)"
                    L"document.querySelector('.action').click();", nullptr);
            }
        }
        if (smokeWaitForSelection && packages[selected].card.at("id") == "io.muse.smoke-copy") {
            smokeWaitForSelection = false;
        }
        if (wall.ready && hub.ready && !smokeCommand && !smokeWaitForSelection) {
            smokeCommand = true;
            if (smokeStems) {
                hub.web->ExecuteScript(
                    L"const source=document.querySelector('[data-setting=audioSource]');"
                    L"source.value='vocals'; source.dispatchEvent(new Event('input'));", nullptr);
            }
            hub.web->ExecuteScript(
                L"document.querySelector('#current-card .card').click();"
                L"const slider=document.querySelector('[data-setting=gain]');"
                L"slider.value='1.5';slider.dispatchEvent(new Event('input'));"
                L"const peak=document.querySelector('[data-setting=analysisPeakWidth]');"
                L"peak.value='1.75';peak.dispatchEvent(new Event('input'));", nullptr);
            PostMessageW(hub.window, WM_CLOSE, 0, 0);
        }
        if (wall.ready && smokeSettings && !IsWindowVisible(hub.window) && !smokeCheckPending
            && audio.configuration().target.peakWidth == 1.75) {
            smokeCheckPending = true;
            const HRESULT launched = wall.web->ExecuteScript(
                smokeStems ?
                    L"settings.gain === 1.5 && streamId?.startsWith('vocals:') && bands.length === 256" :
                    L"settings.gain === 1.5 && bands.length === 256 && barCount === 256 && Math.max(...bands) > 0.001 && "
                    L"document.querySelector('canvas').width > 0",
                Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
                    [this](HRESULT result, LPCWSTR value) -> HRESULT {
                        smokeCheckPending = false;
                        if (SUCCEEDED(result) && value && wcscmp(value, L"true") == 0) PostQuitMessage(0);
                        return S_OK;
                    }).Get());
            if (FAILED(launched)) smokeCheckPending = false;
        }
        if (!audioStarted || GetTickCount64() >= smokeDeadline) {
            PostQuitMessage(1);
        }
    }

    HINSTANCE instance;
    files::path directory, data;
    StateStore stateStore;
    bool smoke = false, smokeStems = false;
    spectrum::AudioSession audio;
    spectrum::AnalysisReader reader;
    NowPlaying nowPlaying;
    bool mediaEnabled = false, mediaLyricsEnabled = false;
    std::string mediaStatus;
    std::uint64_t mediaRevision = 0, mediaDetailsRevision = 0;
#ifdef MUSE_HAS_STEMS
    std::unique_ptr<spectrum::StemAnalyzer> stemAnalyzer;
    std::optional<spectrum::AnalysisReader> stemReader;
    ULONGLONG nextStemStatus = 0;
#endif
    ComPtr<ICoreWebView2Environment> environment;
    View hub, wall;
    HWND parent = nullptr;
    UINT taskbarCreated = 0;
    ULONGLONG desktopRetryAt = 0, trayRetryAt = 0;
    std::vector<Package> packages;
    std::vector<Package> widgetPackages;
    std::array<Widget, widgetLimit> widgets;
    WidgetToolbar widgetToolbar;
    WidgetClick widgetClick;
    HWND lastToolbarGesture = nullptr;
    ULONGLONG lastToolbarGestureTime = 0;
    std::string widgetStatus;
    std::optional<std::uint64_t> widgetMediaRevision, widgetPositionRevision;
    size_t selected = 0;
    bool lightTheme = false;
    bool mixedCapture = false;
    ULONG_PTR graphicsToken = 0;
    Json hubNavigation{{"type", "navigate"}, {"panel", "wallpapers"}};
    CaptionButton captionHover = CaptionButton::None, captionPressed = CaptionButton::None;
    Json shapeSignature;
    spectrum::ConfigPatch spectrumShape;
    std::string statusText;
    std::string audioSource = "mix", stemPerformance, audioStatus, captureError;
    std::uint64_t lastStream = 0, lastSample = 0;
    bool audioSent = false, lastSpectrumReady = false;
    bool audioStarted = false, smokeSettings = false, smokeCommand = false, smokeCheckPending = false;
    bool smokeSelectionChecked = false, smokeWaitForSelection = false;
    ULONGLONG smokeDeadline = 0;
};
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR commandLine, int)
{
    const bool smokeStems = wcscmp(commandLine, L"--smoke-stems") == 0;
    const bool smoke = smokeStems || wcscmp(commandLine, L"--smoke") == 0;
    HANDLE mutex = CreateMutexW(nullptr, FALSE, smoke ? L"Local\\muse-smoke" : L"Local\\muse");
    if (!mutex) return 1;
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        for (int attempt = 0; attempt < 20; ++attempt) {
            const HWND window = FindWindowW(hubClass, smoke ? L"muse smoke" : L"muse");
            if (window) {
                DWORD process = 0;
                GetWindowThreadProcessId(window, &process);
                AllowSetForegroundWindow(process);
                PostMessageW(window, activateMessage, 0, 0);
                break;
            }
            Sleep(50);
        }
        CloseHandle(mutex);
        return 0;
    }
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    wchar_t executable[32768]{};
    const DWORD length = GetModuleFileNameW(nullptr, executable, ARRAYSIZE(executable));
    PWSTR local = nullptr;
    int result = 1;
    if (length && length < ARRAYSIZE(executable)
        && SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        if (SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))) {
            {
                App app(instance, files::path(executable).parent_path(),
                        files::path(local) / (smoke ? L"muse-smoke" : L"muse"), smoke, smokeStems);
                result = app.run();
            }
            CoUninitialize();
        }
    }
    CoTaskMemFree(local);
    CloseHandle(mutex);
    return result;
}
