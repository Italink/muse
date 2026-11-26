#pragma once
#include <QMenu>
#include <array>
#include <functional>

class TrayMenu final : public QMenu {
public:
    TrayMenu();
    void setTheme(bool light);
    std::function<void()> openRequested, settingsRequested, themeRequested, exitRequested;
protected:
    void paintEvent(QPaintEvent* event) override;
private:
    std::array<QAction*, 4> entries{};
    bool light = true;
};
