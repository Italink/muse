#include "HubChrome.h"
#include <QApplication>
#include <QEvent>
#include <QFontDatabase>
#include <QIcon>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QRegion>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>
#include <cmath>

namespace {
enum class Action { Settings, Theme, Minimize, Maximize, Close };

class CaptionButton final : public QToolButton {
public:
    CaptionButton(Action action, QWidget* parent) : QToolButton(parent), action(action)
    {
        setFixedSize(44, 31);
        setAutoRaise(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::ArrowCursor);
        const char* name = action == Action::Settings ? "muse-settings" : action == Action::Theme ? "muse-theme" :
            action == Action::Minimize ? "muse-minimize" : action == Action::Maximize ? "muse-maximize" : "muse-close";
        setObjectName(name);
    }
    void setTheme(bool value) { light = value; update(); }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool hover = underMouse() || isDown();
        const bool close = action == Action::Close;
        const QColor background = !hover ? QColor(light ? "#ffffff" : "#14171f") :
            close ? QColor("#c13241") : QColor(light ? "#edf9fc" : "#203745");
        const QColor foreground = close && hover ? QColor(Qt::white) : QColor(light ? "#7c879b" : "#b6c2d4");
        painter.fillRect(rect(), background);
        painter.translate(width() * 0.5, 13);
        painter.setPen(QPen(foreground, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        const auto line = [&](double x1, double y1, double x2, double y2) {
            painter.drawLine(QPointF(x1, y1), QPointF(x2, y2));
        };
        if (action == Action::Settings) {
            QPolygonF outline;
            for (int i = 0; i < 32; ++i) {
                const auto angle = i * 0.19634954085;
                const auto radius = i % 4 == 1 || i % 4 == 2 ? 7.2 : 5.5;
                outline.append({std::cos(angle) * radius, std::sin(angle) * radius});
            }
            painter.drawPolygon(outline);
            painter.drawEllipse(QRectF(-2, -2, 4, 4));
        } else if (action == Action::Theme && !light) {
            painter.drawEllipse(QRectF(-3.2, -3.2, 6.4, 6.4));
            for (int ray = 0; ray < 8; ++ray) {
                const auto angle = ray * 0.7853981634;
                const auto dx = std::cos(angle), dy = std::sin(angle);
                line(dx * 5.4, dy * 5.4, dx * 7.1, dy * 7.1);
            }
        } else if (action == Action::Theme) {
            QPainterPath crescent;
            crescent.moveTo(1, -6);
            crescent.cubicTo(-7.7, -7.1, -9.4, 5.1, -1.8, 6.4);
            crescent.cubicTo(2.8, 7.1, 6, 4.5, 6.8, 0.9);
            crescent.cubicTo(1.6, 2.5, -1.3, -1.7, 1, -6);
            crescent.closeSubpath();
            painter.drawPath(crescent);
        } else if (action == Action::Minimize) {
            line(-5, 0, 5, 0);
        } else if (action == Action::Maximize) {
            if (window()->isMaximized()) {
                line(-2, -6, 6, -6);
                line(6, -6, 6, 2);
                painter.drawRect(QRectF(-5.5, -3, 8.5, 8.5));
            } else painter.drawRect(QRectF(-5, -5, 10, 10));
        } else {
            line(-5, -5, 5, 5);
            line(5, -5, -5, 5);
        }
        if (hasFocus()) {
            painter.resetTransform();
            painter.setPen(QPen(QColor(light ? "#00a7c2" : "#41d1e4"), 1, Qt::DotLine));
            painter.drawRect(rect().adjusted(3, 3, -4, -4));
        }
    }
private:
    Action action;
    bool light = false;
};

class ResizeHandle final : public QWidget {
public:
    ResizeHandle(QWidget* target, Qt::Edges edges, Qt::CursorShape cursor)
        : QWidget(target), host(target), edges(edges)
    {
        setObjectName("muse-resize-handle");
        setAttribute(Qt::WA_NoSystemBackground);
        setCursor(cursor);
    }
protected:
    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() != Qt::LeftButton || host->isMaximized()) return;
        origin = event->globalPosition().toPoint();
        initial = host->geometry();
        fallback = !host->windowHandle() || !host->windowHandle()->startSystemResize(edges);
        event->accept();
    }
    void mouseMoveEvent(QMouseEvent* event) override
    {
        if (!fallback || !event->buttons().testFlag(Qt::LeftButton)) return;
        const auto delta = event->globalPosition().toPoint() - origin;
        auto bounds = initial;
        if (edges.testFlag(Qt::LeftEdge)) bounds.setLeft(std::min(initial.left() + delta.x(), initial.right() - host->minimumWidth() + 1));
        if (edges.testFlag(Qt::RightEdge)) bounds.setRight(std::max(initial.right() + delta.x(), initial.left() + host->minimumWidth() - 1));
        if (edges.testFlag(Qt::TopEdge)) bounds.setTop(std::min(initial.top() + delta.y(), initial.bottom() - host->minimumHeight() + 1));
        if (edges.testFlag(Qt::BottomEdge)) bounds.setBottom(std::max(initial.bottom() + delta.y(), initial.top() + host->minimumHeight() - 1));
        host->setGeometry(bounds);
    }
    void mouseReleaseEvent(QMouseEvent*) override { fallback = false; }
private:
    QWidget* host;
    Qt::Edges edges;
    bool fallback = false;
    QPoint origin;
    QRect initial;
};

class NavigationButton final : public QToolButton {
public:
    NavigationButton(bool widgets, QWidget* parent) : QToolButton(parent), widgets(widgets)
    {
        setFixedSize(94, 36);
        setText(widgets ? "桌面挂件" : "壁纸库");
        setAccessibleName(text());
        setObjectName(widgets ? "muse-nav-widgets" : "muse-nav-wallpapers");
        setCheckable(true);
        setAutoRaise(true);
        setCursor(Qt::PointingHandCursor);
    }
    void setTheme(bool value) { light = value; update(); }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor accent(light ? "#00a6c2" : "#41d1e4");
        const QColor ink = isChecked() ? accent : QColor(light ? "#657086" : "#9caec5");
        if (isChecked()) {
            QLinearGradient glow(0, 26, 0, 36);
            auto tint = accent;
            tint.setAlpha(25);
            glow.setColorAt(0, Qt::transparent);
            glow.setColorAt(1, tint);
            painter.fillRect(rect(), glow);
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(QRectF(7, 33, width() - 14, 3), 2, 2);
        } else if (underMouse()) painter.fillRect(rect(), QColor(light ? "#f2fafc" : "#1b303d"));
        painter.setPen(QPen(ink, 1.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        if (widgets) {
            painter.drawRoundedRect(QRectF(10, 11, 13, 13), 2, 2);
            painter.drawLine(QPointF(10, 16), QPointF(23, 16));
            painter.drawLine(QPointF(15, 16), QPointF(15, 24));
        } else {
            painter.drawRoundedRect(QRectF(10, 10, 15, 12), 2, 2);
            painter.drawLine(QPointF(14, 25), QPointF(21, 25));
            painter.drawLine(QPointF(17.5, 22), QPointF(17.5, 25));
        }
        painter.setFont(font());
        painter.setPen(ink);
        painter.drawText(QRect(32, 0, width() - 34, height() - 1), Qt::AlignVCenter | Qt::AlignLeft, text());
    }
private:
    bool widgets, light = false;
};
}

HubChrome::HubChrome(QWidget* window) : QWidget(window), host(window)
{
    setObjectName("muse-titlebar");
    setAccessibleName("muse 标题栏");
    setFixedHeight(36);
    host->setWindowFlag(Qt::FramelessWindowHint);
    auto font = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#ifdef Q_OS_WIN
    font.setFamilies({"Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei"});
#else
    auto families = font.families();
    families.append({"PingFang SC", "Noto Sans CJK SC"});
    font.setFamilies(families);
#endif
    font.setPixelSize(13);
    setFont(font);
    for (int i = 0; i < 5; ++i) {
        auto* button = new CaptionButton(static_cast<Action>(i), this);
        buttons[i] = button;
        connect(button, &QToolButton::clicked, this, [this, i] {
            switch (static_cast<Action>(i)) {
            case Action::Settings: if (settingsRequested) settingsRequested(); break;
            case Action::Theme: if (themeRequested) themeRequested(); break;
            case Action::Minimize: host->showMinimized(); break;
            case Action::Maximize: toggleMaximized(); break;
            case Action::Close: host->close(); break;
            }
        });
    }
    for (int i = 0; i < 2; ++i) {
        navigation[i] = new NavigationButton(i == 1, this);
        connect(navigation[i], &QToolButton::clicked, this, [this, i] {
            setLibrary(i == 1);
            if (libraryRequested) libraryRequested(i == 1);
        });
    }
    setLibrary(false);
    resizeHandles = {
        new ResizeHandle(host, Qt::TopEdge | Qt::LeftEdge, Qt::SizeFDiagCursor),
        new ResizeHandle(host, Qt::TopEdge, Qt::SizeVerCursor),
        new ResizeHandle(host, Qt::TopEdge | Qt::RightEdge, Qt::SizeBDiagCursor),
        new ResizeHandle(host, Qt::LeftEdge, Qt::SizeHorCursor),
        new ResizeHandle(host, Qt::RightEdge, Qt::SizeHorCursor),
        new ResizeHandle(host, Qt::BottomEdge | Qt::LeftEdge, Qt::SizeBDiagCursor),
        new ResizeHandle(host, Qt::BottomEdge, Qt::SizeVerCursor),
        new ResizeHandle(host, Qt::BottomEdge | Qt::RightEdge, Qt::SizeFDiagCursor),
    };
    host->installEventFilter(this);
    static_cast<QVBoxLayout*>(host->layout())->insertWidget(0, this);
    setTheme(false);
}

void HubChrome::setTheme(bool useLight)
{
    light = useLight;
    setProperty("lightTheme", light);
    const std::array names{QString("muse 设置"), QString(light ? "切换到深色主题" : "切换到浅色主题"),
                           QString("最小化"), QString(host->isMaximized() ? "还原" : "最大化"), QString("关闭")};
    for (size_t i = 0; i < buttons.size(); ++i) {
        static_cast<CaptionButton*>(buttons[i])->setTheme(light);
        buttons[i]->setAccessibleName(names[i]);
        buttons[i]->setToolTip(names[i]);
    }
    for (auto* button : navigation) static_cast<NavigationButton*>(button)->setTheme(light);
    updateFrame();
    update();
}

void HubChrome::setLibrary(bool widgets)
{
    navigation[0]->setChecked(!widgets);
    navigation[1]->setChecked(widgets);
}

void HubChrome::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.fillRect(rect(), QColor(light ? "#ffffff" : "#14171f"));
    auto brand = font();
    brand.setPixelSize(18);
    brand.setBold(true);
    brand.setItalic(true);
    painter.setFont(brand);
    painter.setPen(QColor(light ? "#00a7c2" : "#41d1e4"));
    painter.drawText(QRect(21, 0, 100, height() - 1), Qt::AlignVCenter | Qt::AlignLeft, "muse");
    painter.setPen(QColor(light ? "#e9edf3" : "#263445"));
    painter.drawLine(0, height() - 1, width(), height() - 1);
}
void HubChrome::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    for (int i = 0; i < 5; ++i) buttons[i]->move(width() - (5 - i) * 44, 5);
    for (int i = 0; i < 2; ++i) {
        navigation[i]->setVisible(width() >= 690);
        navigation[i]->move((width() - 188) / 2 + i * 94, 0);
    }
}
void HubChrome::toggleMaximized()
{
    if (host->isMaximized()) host->showNormal();
    else host->showMaximized();
}
void HubChrome::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) return;
    moveOffset = event->globalPosition().toPoint() - host->pos();
    fallbackMove = !host->windowHandle() || !host->windowHandle()->startSystemMove();
    event->accept();
}
void HubChrome::mouseMoveEvent(QMouseEvent* event)
{
    if (fallbackMove && event->buttons().testFlag(Qt::LeftButton) && !host->isMaximized())
        host->move(event->globalPosition().toPoint() - moveOffset);
}
void HubChrome::mouseReleaseEvent(QMouseEvent*) { fallbackMove = false; }
void HubChrome::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) { fallbackMove = false; toggleMaximized(); event->accept(); }
}
bool HubChrome::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == host && (event->type() == QEvent::Resize || event->type() == QEvent::WindowStateChange
        || event->type() == QEvent::Show)) {
        updateFrame();
        buttons[3]->setAccessibleName(host->isMaximized() ? "还原" : "最大化");
        buttons[3]->setToolTip(buttons[3]->accessibleName());
        buttons[3]->update();
    }
    return QWidget::eventFilter(watched, event);
}
void HubChrome::updateFrame()
{
    const bool maximized = host->isMaximized() || host->isFullScreen();
    if (host->layout()) host->layout()->setContentsMargins(maximized ? 0 : 1, maximized ? 0 : 1,
                                                         maximized ? 0 : 1, maximized ? 0 : 1);
    host->setStyleSheet(QString("#muse-hub { background:%1; border:%2; }")
        .arg(light ? "#ffffff" : "#14171f", maximized ? "none" : light ? "1px solid #d7dfef" : "1px solid #303646"));
    if (maximized) host->clearMask();
    else {
        QPainterPath path;
        path.addRoundedRect(QRectF(host->rect()), 8, 8);
        host->setMask(QRegion(path.toFillPolygon().toPolygon()));
    }
    constexpr int grip = 5;
    const auto w = host->width(), h = host->height();
    const std::array<QRect, 8> geometry{{{0, 0, grip, grip}, {grip, 0, w - grip * 2, grip},
        {w - grip, 0, grip, grip}, {0, grip, grip, h - grip * 2}, {w - grip, grip, grip, h - grip * 2},
        {0, h - grip, grip, grip}, {grip, h - grip, w - grip * 2, grip}, {w - grip, h - grip, grip, grip}}};
    for (size_t i = 0; i < resizeHandles.size(); ++i) {
        resizeHandles[i]->setGeometry(geometry[i]);
        resizeHandles[i]->setVisible(!maximized);
        resizeHandles[i]->raise();
    }
}
