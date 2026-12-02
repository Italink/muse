#pragma once
#include <QMenu>
#include "WallpaperPlayback.h"
#include <array>
#include <functional>

class TrayMenu final : public QMenu {
public:
    TrayMenu();
    void setTheme(bool light);
    void setPauseReason(WallpaperPlayback::Pause reason);
    std::function<void()> openRequested, settingsRequested, themeRequested, pauseRequested, exitRequested;
protected:
    void paintEvent(QPaintEvent* event) override;
private:
    std::array<QAction*, 5> entries{};
    WallpaperPlayback::Pause pause = WallpaperPlayback::Pause::None;
    bool light = true;
};
