#pragma once
#include <QIcon>
#include <QWidget>
#include <array>
#include <functional>

class QToolButton;

class HubChrome final : public QWidget {
public:
    explicit HubChrome(QWidget* window);
    void setTheme(bool light);
    void setLibrary(bool widgets);
    void setNavigationState(bool widgets, bool inSettings);
    std::function<void()> settingsRequested, themeRequested;
    std::function<void(bool)> libraryRequested;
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
    std::array<QToolButton*, 2> navigation{};
    std::array<QWidget*, 8> resizeHandles{};
    bool light = false, fallbackMove = false;
    QPoint moveOffset;
};
