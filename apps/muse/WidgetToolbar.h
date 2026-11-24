#pragma once

#include <windows.h>
#include <commctrl.h>
#include <array>

inline constexpr UINT widgetToolbarMessage = WM_APP + 3;

enum class WidgetToolbarAction : UINT {
    Topmost = 1,
    Settings,
    Close,
};

class WidgetToolbar {
public:
    WidgetToolbar() = default;
    ~WidgetToolbar();
    WidgetToolbar(const WidgetToolbar&) = delete;
    WidgetToolbar& operator=(const WidgetToolbar&) = delete;

    static bool registerClass(HINSTANCE instance);
    void show(HINSTANCE instance, HWND widget, bool light, bool topmost);
    void hide();
    void reposition();
    void setTheme(bool light);
    void setTopmost(bool topmost);

    HWND target() const { return widget; }
    HWND handle() const { return window; }

private:
    static LRESULT CALLBACK windowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    static LRESULT CALLBACK buttonProc(HWND button, UINT message, WPARAM wParam, LPARAM lParam,
                                      UINT_PTR id, DWORD_PTR data);
    LRESULT onMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam);
    void paintButton(const DRAWITEMSTRUCT& item) const;
    void setHotButton(HWND button);
    void updateTooltip(HWND button, const wchar_t* text, bool add);

    HWND window = nullptr;
    HWND widget = nullptr;
    HWND tooltip = nullptr;
    HWND hotButton = nullptr;
    std::array<HWND, 3> buttons{};
    UINT dpi = 0;
    bool light = false;
    bool topmost = true;
};
