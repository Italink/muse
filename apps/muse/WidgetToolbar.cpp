#include "WidgetToolbar.h"
#include "WebSurface.h"
#include <QHideEvent>
#include "PopupStyle.h"
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QPainter>
#include <QScreen>
#include <QToolButton>
#include <algorithm>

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
                             std::pair{WidgetToolbarAction::Close, "关闭"}}) {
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
        .arg(light ? "#e7f8fb" : "#203e4c", light ? "#c7eef5" : "#285260", light ? "#fff0f2" : "#482d39"));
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
        bounds = QRect(view->mapToGlobal(view->widgetContentRect().topLeft()),view->widgetContentRect().size());
    auto* screen = QGuiApplication::screenAt(bounds.center());
    if (!screen) screen = QGuiApplication::primaryScreen();
    const auto area = screen->availableGeometry();
    auto y = bounds.top() - height() - 6;
    if (y < area.top()) y = bounds.bottom() + 6;
    move(std::clamp(bounds.right() - width(), area.left(), std::max(area.left(), area.right() - width() + 1)),
         std::clamp(y, area.top(), std::max(area.top(), area.bottom() - height() + 1)));
}
