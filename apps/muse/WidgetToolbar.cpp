#include "WidgetToolbar.h"
#include "PopupStyle.h"
#include "WebSurface.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHideEvent>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <algorithm>
#include <limits>

namespace {
QScreen* bestScreenFor(const QRect& bounds)
{
    const auto screens = QGuiApplication::screens();
    if (screens.isEmpty()) return QGuiApplication::primaryScreen();
    QScreen* best = nullptr;
    qint64 bestOverlap = 0;
    for (auto* screen : screens) {
        const auto inter = screen->geometry().intersected(bounds);
        const qint64 area = inter.isEmpty() ? 0 : static_cast<qint64>(inter.width()) * inter.height();
        if (area > bestOverlap) {
            bestOverlap = area;
            best = screen;
        }
    }
    if (best) return best;
    const auto center = bounds.center();
    qint64 bestDist = std::numeric_limits<qint64>::max();
    for (auto* screen : screens) {
        const auto area = screen->geometry();
        const qint64 dx = center.x() < area.left() ? area.left() - center.x() : center.x() > area.right() ? center.x() - area.right() : 0;
        const qint64 dy = center.y() < area.top() ? area.top() - center.y() : center.y() > area.bottom() ? center.y() - area.bottom() : 0;
        const qint64 dist = dx * dx + dy * dy;
        if (dist < bestDist) {
            bestDist = dist;
            best = screen;
        }
    }
    return best ? best : QGuiApplication::primaryScreen();
}
}

WidgetToolbar::WidgetToolbar() : QWidget(nullptr, Qt::Tool | Qt::FramelessWindowHint | Qt::WindowDoesNotAcceptFocus)
{
    setObjectName("muse-widget-toolbar");
    setAccessibleName("挂件菜单");
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_TranslucentBackground);
    setWindowFlag(Qt::NoDropShadowWindowHint);
    setFont(PopupStyle::font());
    auto* layout = new QHBoxLayout(this);
    layout->setContentsMargins(8, 7, 8, 9);
    layout->setSpacing(4);
    for (const auto& item : {std::pair{WidgetToolbarAction::Topmost, "置顶"},
                             std::pair{WidgetToolbarAction::Settings, "设置"},
                             std::pair{WidgetToolbarAction::Close, "关闭挂件"}}) {
        auto* button = new QToolButton(this);
        const auto index = static_cast<size_t>(item.first);
        buttons[index] = button;
        button->setObjectName(index == 0 ? "muse-widget-pin" : index == 1 ? "muse-widget-settings" : "muse-widget-close");
        button->setAccessibleName(QString::fromUtf8(item.second));
        button->setToolTip(button->accessibleName());
        button->setFixedSize(32, 30);
        button->setIconSize(QSize(16, 16));
        button->setAutoRaise(true);
        button->setFocusPolicy(Qt::NoFocus);
        if (item.first == WidgetToolbarAction::Topmost) { pin = button; pin->setCheckable(true); }
        layout->addWidget(button);
        connect(button, &QToolButton::clicked, this, [this, action = item.first] { if (invoked) invoked(action); });
    }
    setTheme(true);
}

void WidgetToolbar::showFor(QWidget* target, bool useLight, bool pinned)
{
    if (widget == target && isVisible()) {
        setTheme(useLight);
        updateTopmost(pinned);
        reposition();
        return;
    }
    hide();
    widget = target;
    setWindowFlag(Qt::WindowStaysOnTopHint, pinned);
    setTheme(useLight);
    setTopmost(pinned);
    adjustSize();
    reposition();
    show();
    if (auto* view = dynamic_cast<WebSurface*>(target)) view->setWidgetEditing(true);
}

void WidgetToolbar::updateTopmost(bool pinned)
{
    setTopmost(pinned);
    if (windowFlags().testFlag(Qt::WindowStaysOnTopHint) != pinned) {
        const auto targetWidget = widget;
        widget = nullptr;
        setWindowFlag(Qt::WindowStaysOnTopHint, pinned);
        widget = targetWidget;
        show();
    }
    raise();
    reposition();
}

void WidgetToolbar::setTheme(bool useLight)
{
    light = useLight;
    setProperty("lightTheme", light);
    const std::array symbols{PopupStyle::Symbol::Pin, PopupStyle::Symbol::Settings, PopupStyle::Symbol::Close};
    for (size_t i = 0; i < buttons.size(); ++i) buttons[i]->setIcon(PopupStyle::icon(symbols[i], light));
    setStyleSheet(QString(
        "QToolButton { background:transparent; border:none; border-radius:6px; padding:0; }"
        "QToolButton:hover, QToolButton:checked { background:%1; }"
        "QToolButton:pressed { background:%2; }"
        "QToolButton#muse-widget-close:hover, QToolButton#muse-widget-close:pressed { background:%3; }")
        .arg(light ? "#e6f6fa" : "#203e4c", light ? "#c7eef5" : "#285260", light ? "#fff0f2" : "#482d39"));
    update();
}

void WidgetToolbar::setTopmost(bool pinned)
{
    pin->setChecked(pinned);
    pin->setAccessibleName(pinned ? "取消置顶" : "置顶");
    pin->setToolTip(pin->accessibleName());
}

void WidgetToolbar::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    PopupStyle::paintPanel(painter, rect(), light);
}

void WidgetToolbar::hideEvent(QHideEvent* event)
{
    if (auto* view = dynamic_cast<WebSurface*>(widget.data())) view->setWidgetEditing(false);
    QWidget::hideEvent(event);
}

void WidgetToolbar::reposition()
{
    if (!widget) return;
    auto bounds = widget->frameGeometry();
    if (auto* view = dynamic_cast<WebSurface*>(widget.data()))
        bounds = QRect(view->mapToGlobal(view->widgetContentRect().topLeft()), view->widgetContentRect().size());
    auto* screen = bestScreenFor(bounds);
    const auto area = screen->availableGeometry();
    auto y = bounds.top() - height() - 4;
    if (y < area.top()) y = bounds.bottom() + 4;
    const int idealX = bounds.right() + 1 - width() + 4;
    move(std::clamp(idealX, area.left(), std::max(area.left(), area.right() - width() + 1)),
         std::clamp(y, area.top(), std::max(area.top(), area.bottom() - height() + 1)));
}
