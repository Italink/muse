#pragma once
#include <QIcon>
#include <QWidget>
#include <array>
#include <functional>

class QToolButton;

enum class HubSection { Wallpapers, Widgets, Audio, Export };

class HubChrome final : public QWidget {
public:
    explicit HubChrome(QWidget* window);
    void setTheme(bool light);
    void setNavigationState(HubSection section, bool inSettings);
    void setExportActive(bool active);
    std::function<void()> settingsRequested, themeRequested;
    std::function<void(HubSection)> sectionRequested;
protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    void updateFrame();
    void toggleMaximized();
    QWidget* host;
    QIcon brandIcon{":/muse/Muse.ico"};
    std::array<QToolButton*, 5> buttons{};
    std::array<QToolButton*, 4> navigation{};
    std::array<QWidget*, 8> resizeHandles{};
    bool light = false, fallbackMove = false;
    QPoint moveOffset;
};
