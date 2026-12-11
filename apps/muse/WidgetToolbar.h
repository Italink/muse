#pragma once
#include <QPointer>
#include <QWidget>
#include <array>
#include <functional>
class QToolButton;

enum class WidgetToolbarAction { Topmost, Settings, Close };

class WidgetToolbar final : public QWidget {
public:
    WidgetToolbar();
    void showFor(QWidget* widget, bool light, bool pinned);
    void updateTopmost(bool pinned);
    void setTheme(bool light);
    void setTopmost(bool pinned);
    void reposition();
    QWidget* target() const { return isVisible() ? widget.data() : nullptr; }
    std::function<void(WidgetToolbarAction)> invoked;
protected:
    void paintEvent(QPaintEvent* event) override;
    void hideEvent(QHideEvent* event) override;
private:
    QPointer<QWidget> widget;
    QToolButton* pin = nullptr;
    std::array<QToolButton*, 3> buttons{};
    bool light = true;
};
