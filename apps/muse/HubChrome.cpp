#include "HubChrome.h"
#include "DesktopHost.h"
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
#include <algorithm>
#include <cmath>

namespace {
enum class Action { Settings, Theme, Minimize, Maximize, Close };

class CaptionButton final : public QToolButton {
public:
    CaptionButton(Action action, QWidget* parent) : QToolButton(parent), action(action)
    {
        setFixedSize(44, 35);
        setAutoRaise(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::ArrowCursor);
        const char* name = action == Action::Settings ? "muse-settings" : action == Action::Theme ? "muse-theme" :
            action == Action::Minimize ? "muse-minimize" : action == Action::Maximize ? "muse-maximize" : "muse-close";
        setObjectName(name);
    }
    void setTheme(bool value) { light = value; update(); }
    void setActiveState(bool value) { if (active != value) { active = value; update(); } }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const bool down = isDown();
        const bool hover = underMouse() || down;
        const bool close = action == Action::Close;
        QColor background(light ? "#ffffff" : "#182532");
        if (close && hover) background = QColor(down ? "#a92836" : "#c83545");
        else if (down) background = QColor(light ? "#d7f0f6" : "#284858");
        else if (hover) background = QColor(light ? "#e8f7fb" : "#203745");
        else if (active) background = QColor(light ? "#e6f6fa" : "#1d3847");

        QColor foreground(light ? "#5d6b7e" : "#a8bad0");
        if (close && hover) foreground = QColor(Qt::white);
        else if (active || (hover && !close)) foreground = QColor(light ? "#00748a" : "#5ce1f2");

        painter.fillRect(rect(), background);
        if (active && !close) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor(light ? "#00abc7" : "#32c3d8"));
            painter.drawRoundedRect(QRectF(12, height() - 2.5, width() - 24, 2.5), 1.5, 1.5);
        }
        painter.translate(width() * 0.5, height() * 0.5);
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
            painter.setPen(QPen(QColor(light ? "#00748a" : "#5ce1f2"), 1.2, Qt::DotLine));
            painter.drawRoundedRect(rect().adjusted(3, 3, -4, -4), 4, 4);
        }
    }
private:
    Action action;
    bool light = false;
    bool active = false;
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
    NavigationButton(HubSection section, QWidget* parent) : QToolButton(parent), section(section)
    {
        setFixedSize(92, 35);
        switch (section) {
        case HubSection::Wallpapers:
            setText("壁纸库");
            setObjectName("muse-nav-wallpapers");
            break;
        case HubSection::Widgets:
            setText("桌面挂件");
            setObjectName("muse-nav-widgets");
            break;
        case HubSection::Audio:
            setText("音频控制");
            setObjectName("muse-nav-audio");
            break;
        case HubSection::Export:
            setText("视频导出");
            setObjectName("muse-nav-export");
            break;
        }
        setAccessibleName(text());
        setCheckable(true);
        setAutoRaise(true);
        setFocusPolicy(Qt::StrongFocus);
        setCursor(Qt::PointingHandCursor);
    }
    void setTheme(bool value) { light = value; update(); }
    void setIndicator(bool value) { if (indicator != value) { indicator = value; update(); } }
protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const QColor accent(light ? "#00abc7" : "#32c3d8");
        const QColor activeInk(light ? "#00748a" : "#5ce1f2");
        const QColor ink = isChecked() ? activeInk : QColor(light ? "#556478" : "#9caec5");
        if (isChecked()) {
            QLinearGradient glow(0, 22, 0, height());
            auto tint = accent;
            tint.setAlpha(light ? 24 : 30);
            glow.setColorAt(0, Qt::transparent);
            glow.setColorAt(1, tint);
            painter.fillRect(rect(), glow);
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawRoundedRect(QRectF(8, height() - 2.5, width() - 16, 2.5), 1.5, 1.5);
        } else if (isDown()) {
            painter.fillRect(rect(), QColor(light ? "#ddf1f6" : "#233c4b"));
        } else if (underMouse()) {
            painter.fillRect(rect(), QColor(light ? "#eef8fb" : "#1d3140"));
        }
        painter.setPen(QPen(ink, 1.3, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        painter.setBrush(Qt::NoBrush);
        if (section == HubSection::Widgets) {
            painter.drawRoundedRect(QRectF(10, 10.5, 13, 13), 2, 2);
            painter.drawLine(QPointF(10, 15.5), QPointF(23, 15.5));
            painter.drawLine(QPointF(15, 15.5), QPointF(15, 23.5));
        } else if (section == HubSection::Audio) {
            painter.drawLine(QPointF(11, 15), QPointF(11, 20));
            painter.drawLine(QPointF(14.5, 11.5), QPointF(14.5, 23.5));
            painter.drawLine(QPointF(18, 9.5), QPointF(18, 25.5));
            painter.drawLine(QPointF(21.5, 13), QPointF(21.5, 22));
        } else if (section == HubSection::Export) {
            painter.drawRoundedRect(QRectF(9.5, 10.5, 14.5, 12.5), 2, 2);
            QPainterPath play;
            play.moveTo(15.2, 13.9);
            play.lineTo(19.6, 16.75);
            play.lineTo(15.2, 19.6);
            play.closeSubpath();
            painter.setBrush(ink);
            painter.setPen(Qt::NoPen);
            painter.drawPath(play);
            painter.setBrush(Qt::NoBrush);
        } else {
            painter.drawRoundedRect(QRectF(10, 9.5, 15, 12), 2, 2);
            painter.drawLine(QPointF(14, 24.5), QPointF(21, 24.5));
            painter.drawLine(QPointF(17.5, 21.5), QPointF(17.5, 24.5));
        }
        auto labelFont = font();
        labelFont.setWeight(isChecked() ? QFont::DemiBold : QFont::Normal);
        painter.setFont(labelFont);
        painter.setPen(ink);
        painter.drawText(QRect(30, 0, width() - 32, height()), Qt::AlignVCenter | Qt::AlignLeft, text());
        if (indicator) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(accent);
            painter.drawEllipse(QRectF(width() - 9, 7, 5, 5));
        }
        if (hasFocus()) {
            painter.setPen(QPen(activeInk, 1.2, Qt::DotLine));
            painter.drawRoundedRect(rect().adjusted(3, 3, -4, -4), 4, 4);
        }
    }
private:
    HubSection section;
    bool light = false;
    bool indicator = false;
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
    constexpr std::array sections{HubSection::Wallpapers, HubSection::Widgets, HubSection::Audio, HubSection::Export};
    for (size_t i = 0; i < sections.size(); ++i) {
        const auto section = sections[i];
        navigation[i] = new NavigationButton(section, this);
        connect(navigation[i], &QToolButton::clicked, this, [this, section] {
            setNavigationState(section, false);
            if (sectionRequested) sectionRequested(section);
        });
    }
    setNavigationState(HubSection::Wallpapers, false);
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
                           QString("最小化"), QString(host->isMaximized() ? "还原" : "最大化"), QString("关闭到托盘")};
    for (size_t i = 0; i < buttons.size(); ++i) {
        static_cast<CaptionButton*>(buttons[i])->setTheme(light);
        buttons[i]->setAccessibleName(names[i]);
        buttons[i]->setToolTip(names[i]);
    }
    for (auto* button : navigation) static_cast<NavigationButton*>(button)->setTheme(light);
    updateFrame();
    update();
}

void HubChrome::setNavigationState(HubSection section, bool inSettings)
{
    const auto activeIndex = static_cast<size_t>(section);
    for (size_t i = 0; i < navigation.size(); ++i) {
        navigation[i]->setChecked(!inSettings && i == activeIndex);
    }
    static_cast<CaptionButton*>(buttons[0])->setActiveState(inSettings);
}

void HubChrome::setExportActive(bool active)
{
    static_cast<NavigationButton*>(navigation[static_cast<size_t>(HubSection::Export)])->setIndicator(active);
}

void HubChrome::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.fillRect(rect(), QColor(light ? "#ffffff" : "#182532"));
    const QRect iconRect(14, (height() - 1 - 18) / 2, 18, 18);
    if (!brandIcon.isNull())
        painter.drawPixmap(iconRect, brandIcon.pixmap(QSize(48, 48), devicePixelRatioF()));
    auto brand = font();
    brand.setPixelSize(18);
    brand.setBold(true);
    brand.setItalic(true);
    painter.setFont(brand);
    painter.setPen(QColor(light ? "#008ca5" : "#41d1e4"));
    painter.drawText(QRect(39, 0, 90, height() - 1), Qt::AlignVCenter | Qt::AlignLeft, "muse");
    painter.setPen(QColor(light ? "#dde5f0" : "#27394c"));
    painter.drawLine(0, height() - 1, width(), height() - 1);
}

void HubChrome::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    for (int i = 0; i < 5; ++i) buttons[i]->move(width() - (5 - i) * 44, 0);
    constexpr int navButtonWidth = 92;
    constexpr int navTotalWidth = navButtonWidth * 4;
    const bool showNav = width() >= 720;
    const int centeredX = (width() - navTotalWidth) / 2;
    const int leftBound = 118;
    const int rightBound = width() - 5 * 44 - navTotalWidth - 8;
    const int navX = width() >= 840 ? centeredX : std::clamp(centeredX, leftBound, std::max(leftBound, rightBound));
    for (size_t i = 0; i < navigation.size(); ++i) {
        navigation[i]->setVisible(showNav);
        navigation[i]->move(navX + static_cast<int>(i) * navButtonWidth, 0);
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
    const bool dwmChrome = DesktopHost::applyWindowChrome(*host, light, maximized);
    const int margin = (maximized || dwmChrome) ? 0 : 1;
    if (host->layout()) host->layout()->setContentsMargins(margin, margin, margin, margin);
    host->setStyleSheet(QString("#muse-hub { background:%1; border:%2; }")
        .arg(light ? "#ffffff" : "#182532",
             (maximized || dwmChrome) ? "none" : light ? "1px solid #d8e2ee" : "1px solid #27394c"));
    if (maximized || dwmChrome) {
        host->clearMask();
    } else {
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
