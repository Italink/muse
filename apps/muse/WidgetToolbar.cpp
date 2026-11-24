#include "WidgetToolbar.h"

#include <dwmapi.h>
#include <objidl.h>
#include <gdiplus.h>
#include <algorithm>
#include <cmath>

namespace {
constexpr wchar_t toolbarClass[] = L"MuseWidgetToolbar";
constexpr int buttonSize = 28;
constexpr int padding = 4;
constexpr int gap = 3;
constexpr int edgeGap = 4;

Gdiplus::Color ink(COLORREF color)
{
    return Gdiplus::Color(255, GetRValue(color), GetGValue(color), GetBValue(color));
}

void fill(HDC dc, const RECT& bounds, COLORREF color)
{
    const auto brush = static_cast<HBRUSH>(GetStockObject(DC_BRUSH));
    SetDCBrushColor(dc, color);
    FillRect(dc, &bounds, brush);
}

void roundedFill(Gdiplus::Graphics& drawing, float x, float y, float width, float height, float radius,
                 COLORREF color)
{
    const float diameter = 2 * radius;
    Gdiplus::GraphicsPath path;
    path.AddArc(x, y, diameter, diameter, 180.0f, 90.0f);
    path.AddArc(x + width - diameter, y, diameter, diameter, 270.0f, 90.0f);
    path.AddArc(x + width - diameter, y + height - diameter, diameter, diameter, 0.0f, 90.0f);
    path.AddArc(x, y + height - diameter, diameter, diameter, 90.0f, 90.0f);
    path.CloseFigure();
    Gdiplus::SolidBrush brush(ink(color));
    drawing.FillPath(&brush, &path);
}

const wchar_t* actionName(WidgetToolbarAction action, bool topmost)
{
    switch (action) {
    case WidgetToolbarAction::Topmost: return topmost ? L"取消置顶" : L"置顶挂件";
    case WidgetToolbarAction::Settings: return L"设置参数";
    case WidgetToolbarAction::Close: return L"关闭挂件";
    }
    return L"";
}

void drawGlyph(Gdiplus::Graphics& drawing, WidgetToolbarAction action, bool topmost, COLORREF color)
{
    using namespace Gdiplus;
    Pen pen(ink(color), 1.45f);
    pen.SetStartCap(LineCapRound);
    pen.SetEndCap(LineCapRound);
    pen.SetLineJoin(LineJoinRound);
    switch (action) {
    case WidgetToolbarAction::Topmost: {
        if (!topmost) drawing.RotateTransform(-38.0f);
        const PointF shape[]{{-4.0f, -5.8f}, {4.0f, -5.8f}, {2.3f, -4.0f}, {2.3f, -0.7f},
            {4.5f, 1.8f}, {-4.5f, 1.8f}, {-2.3f, -0.7f}, {-2.3f, -4.0f}};
        drawing.DrawPolygon(&pen, shape, ARRAYSIZE(shape));
        drawing.DrawLine(&pen, 0.0f, 1.8f, 0.0f, 6.5f);
        break;
    }
    case WidgetToolbarAction::Settings: {
        std::array<PointF, 32> gear;
        constexpr std::array<float, 4> offsets{-0.34f, -0.16f, 0.16f, 0.34f};
        for (size_t tooth = 0; tooth < 8; ++tooth) {
            for (size_t side = 0; side < offsets.size(); ++side) {
                const float angle = (static_cast<float>(tooth) + offsets[side]) * 0.78539816f;
                const float radius = (side == 1 || side == 2) ? 6.6f : 4.9f;
                gear[tooth * offsets.size() + side] = {radius * std::cos(angle), radius * std::sin(angle)};
            }
        }
        drawing.DrawPolygon(&pen, gear.data(), static_cast<INT>(gear.size()));
        drawing.DrawEllipse(&pen, -2.15f, -2.15f, 4.3f, 4.3f);
        break;
    }
    case WidgetToolbarAction::Close:
        drawing.DrawLine(&pen, -4.5f, -4.5f, 4.5f, 4.5f);
        drawing.DrawLine(&pen, -4.5f, 4.5f, 4.5f, -4.5f);
        break;
    }
}
}

WidgetToolbar::~WidgetToolbar()
{
    hide();
}

bool WidgetToolbar::registerClass(HINSTANCE instance)
{
    WNDCLASSW type{};
    type.lpfnWndProc = windowProc;
    type.hInstance = instance;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    type.lpszClassName = toolbarClass;
    return RegisterClassW(&type) != 0;
}

void WidgetToolbar::show(HINSTANCE instance, HWND target, bool useLight, bool pinned)
{
    hide();
    light = useLight;
    topmost = pinned;
    widget = target;
    const DWORD style = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | (pinned ? WS_EX_TOPMOST : 0);
    window = CreateWindowExW(style, toolbarClass, L"挂件工具栏", WS_POPUP | WS_CLIPCHILDREN,
        0, 0, 0, 0, widget, nullptr, instance, this);
    if (!window) {
        widget = nullptr;
        return;
    }

    const DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUNDSMALL;
    DwmSetWindowAttribute(window, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_WIN95_CLASSES};
    InitCommonControlsEx(&controls);
    tooltip = CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, TOOLTIPS_CLASSW, nullptr,
        WS_POPUP | TTS_ALWAYSTIP | TTS_NOPREFIX, 0, 0, 0, 0, window, nullptr, instance, nullptr);
    for (size_t index = 0; index < buttons.size(); ++index) {
        const UINT id = static_cast<UINT>(index + 1);
        const auto* label = actionName(static_cast<WidgetToolbarAction>(id), topmost);
        auto& button = buttons[index];
        button = CreateWindowExW(0, L"BUTTON", label, WS_CHILD | WS_VISIBLE | BS_OWNERDRAW,
            0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<UINT_PTR>(id)), instance, nullptr);
        if (!button) {
            hide();
            return;
        }
        SetWindowSubclass(button, buttonProc, 1, reinterpret_cast<DWORD_PTR>(this));
        updateTooltip(button, label, true);
    }
    reposition();
    ShowWindow(window, SW_SHOWNOACTIVATE);
}

void WidgetToolbar::hide()
{
    const HWND previous = window;
    window = widget = tooltip = hotButton = nullptr;
    buttons = {};
    dpi = 0;
    if (previous) DestroyWindow(previous);
}

void WidgetToolbar::reposition()
{
    if (!window || !widget) return;
    RECT bounds{};
    MONITORINFO monitor{sizeof(monitor)};
    if (!GetWindowRect(widget, &bounds) ||
        !GetMonitorInfoW(MonitorFromWindow(widget, MONITOR_DEFAULTTONEAREST), &monitor)) return;

    const UINT nextDpi = GetDpiForWindow(widget);
    const auto scale = [nextDpi](int value) { return MulDiv(value, nextDpi, 96); };
    const int size = scale(buttonSize);
    const int inset = scale(padding);
    const int spacing = scale(gap);
    const LONG width = size * static_cast<LONG>(buttons.size()) + 2 * (inset + spacing);
    const LONG height = size + 2 * inset;
    const auto& area = monitor.rcWork;
    const LONG x = std::clamp(bounds.right - width, area.left, std::max(area.left, area.right - width));
    LONG y = bounds.top - height - scale(edgeGap);
    if (y < area.top) y = bounds.bottom + scale(edgeGap);
    if (y + height > area.bottom) y = bounds.top;
    y = std::clamp(y, area.top, std::max(area.top, area.bottom - height));
    SetWindowPos(window, nullptr, x, y, width, height, SWP_NOZORDER | SWP_NOACTIVATE);
    if (dpi != nextDpi) {
        dpi = nextDpi;
        for (size_t index = 0; index < buttons.size(); ++index) {
            const int left = inset + static_cast<int>(index) * (size + spacing);
            SetWindowPos(buttons[index], nullptr, left, inset, size, size, SWP_NOZORDER | SWP_NOACTIVATE);
        }
    }
}

void WidgetToolbar::setTheme(bool useLight)
{
    light = useLight;
    if (window) RedrawWindow(window, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN);
}

void WidgetToolbar::setTopmost(bool pinned)
{
    topmost = pinned;
    const auto* label = actionName(WidgetToolbarAction::Topmost, topmost);
    if (const HWND button = buttons.front()) {
        SetWindowTextW(button, label);
        updateTooltip(button, label, false);
        InvalidateRect(button, nullptr, FALSE);
    }
}

void WidgetToolbar::updateTooltip(HWND button, const wchar_t* text, bool add)
{
    if (!tooltip) return;
    TOOLINFOW tool{sizeof(tool)};
    tool.uFlags = TTF_IDISHWND | TTF_SUBCLASS;
    tool.hwnd = window;
    tool.uId = reinterpret_cast<UINT_PTR>(button);
    tool.lpszText = const_cast<PWSTR>(text);
    SendMessageW(tooltip, add ? TTM_ADDTOOLW : TTM_UPDATETIPTEXTW, 0, reinterpret_cast<LPARAM>(&tool));
}

LRESULT CALLBACK WidgetToolbar::windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE) {
        const auto creation = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    const auto self = reinterpret_cast<WidgetToolbar*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    return self ? self->onMessage(window, message, wParam, lParam) : DefWindowProcW(window, message, wParam, lParam);
}

LRESULT CALLBACK WidgetToolbar::buttonProc(HWND button, UINT message, WPARAM wParam, LPARAM lParam,
                                           UINT_PTR id, DWORD_PTR data)
{
    const auto self = reinterpret_cast<WidgetToolbar*>(data);
    if (message == WM_MOUSEMOVE && self->hotButton != button) {
        TRACKMOUSEEVENT tracking{sizeof(tracking), TME_LEAVE, button, 0};
        TrackMouseEvent(&tracking);
        self->setHotButton(button);
    } else if (message == WM_MOUSELEAVE && self->hotButton == button) {
        self->setHotButton(nullptr);
    } else if (message == WM_NCDESTROY) {
        RemoveWindowSubclass(button, buttonProc, id);
    }
    return DefSubclassProc(button, message, wParam, lParam);
}

void WidgetToolbar::setHotButton(HWND button)
{
    if (hotButton) InvalidateRect(hotButton, nullptr, FALSE);
    hotButton = button;
    if (hotButton) InvalidateRect(hotButton, nullptr, FALSE);
}

LRESULT WidgetToolbar::onMessage(HWND handle, UINT message, WPARAM wParam, LPARAM lParam)
{
    switch (message) {
    case WM_MOUSEACTIVATE: return MA_NOACTIVATE;
    case WM_ERASEBKGND: return 1;
    case WM_PAINT: {
        PAINTSTRUCT painting{};
        const HDC dc = BeginPaint(handle, &painting);
        RECT bounds{};
        GetClientRect(handle, &bounds);
        fill(dc, bounds, light ? RGB(208, 218, 233) : RGB(62, 71, 90));
        InflateRect(&bounds, -1, -1);
        fill(dc, bounds, light ? RGB(251, 253, 255) : RGB(24, 29, 40));
        EndPaint(handle, &painting);
        return 0;
    }
    case WM_DRAWITEM: {
        const auto& item = *reinterpret_cast<const DRAWITEMSTRUCT*>(lParam);
        if (item.CtlType != ODT_BUTTON) break;
        paintButton(item);
        return TRUE;
    }
    case WM_COMMAND:
        if (HIWORD(wParam) == BN_CLICKED && widget) {
            PostMessageW(widget, widgetToolbarMessage, LOWORD(wParam), reinterpret_cast<LPARAM>(handle));
            return 0;
        }
        break;
    }
    return DefWindowProcW(handle, message, wParam, lParam);
}

void WidgetToolbar::paintButton(const DRAWITEMSTRUCT& item) const
{
    const auto& bounds = item.rcItem;
    const auto action = static_cast<WidgetToolbarAction>(item.CtlID);
    const bool selected = action == WidgetToolbarAction::Topmost && topmost;
    const bool hover = item.hwndItem == hotButton || (item.itemState & ODS_SELECTED);
    const bool danger = hover && action == WidgetToolbarAction::Close;
    fill(item.hDC, bounds, light ? RGB(251, 253, 255) : RGB(24, 29, 40));

    const float scale = static_cast<float>(dpi) / 96.0f;
    Gdiplus::Graphics drawing(item.hDC);
    drawing.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
    if (hover || selected) {
        const float inset = scale;
        const auto background = danger ? (light ? RGB(255, 233, 236) : RGB(79, 36, 48)) :
            selected ? (light ? RGB(226, 233, 254) : RGB(48, 58, 91)) :
            (light ? RGB(235, 240, 250) : RGB(42, 50, 69));
        roundedFill(drawing, static_cast<float>(bounds.left) + inset, static_cast<float>(bounds.top) + inset,
            static_cast<float>(bounds.right - bounds.left) - 2 * inset,
            static_cast<float>(bounds.bottom - bounds.top) - 2 * inset, scale * 5, background);
    }
    drawing.TranslateTransform(static_cast<float>(bounds.left + bounds.right) / 2,
        static_cast<float>(bounds.top + bounds.bottom) / 2);
    drawing.ScaleTransform(scale, scale);
    const auto foreground = danger ? (light ? RGB(168, 39, 58) : RGB(255, 164, 178)) :
        selected ? (light ? RGB(55, 76, 166) : RGB(197, 208, 255)) :
        (light ? RGB(48, 59, 79) : RGB(232, 237, 249));
    drawGlyph(drawing, action, topmost, foreground);
}
