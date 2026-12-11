#include "WidgetEditFrame.h"
#include <QMouseEvent>
#include <QCursor>
#include <QPainter>
#include <QRegion>
#include <QLinearGradient>
#include <algorithm>
#include <cmath>

WidgetEditFrame::WidgetEditFrame(QWidget* owner) : QWidget(owner), owner(owner)
{
    setObjectName("muse-widget-edit-frame");
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    hide();
}
Qt::Edges WidgetEditFrame::edgesAt(QPoint point) const
{
    Qt::Edges result;
    if (point.x() < 9) result |= Qt::LeftEdge;
    else if (point.x() >= width()-9) result |= Qt::RightEdge;
    if (point.y() < 9) result |= Qt::TopEdge;
    else if (point.y() >= height()-9) result |= Qt::BottomEdge;
    return result;
}
void WidgetEditFrame::updateCursor(Qt::Edges value)
{
    const bool horizontal = value.testFlag(Qt::LeftEdge) || value.testFlag(Qt::RightEdge);
    const bool vertical = value.testFlag(Qt::TopEdge) || value.testFlag(Qt::BottomEdge);
    if (horizontal && vertical) setCursor((value.testFlag(Qt::LeftEdge) == value.testFlag(Qt::TopEdge)) ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
    else setCursor(horizontal ? Qt::SizeHorCursor : vertical ? Qt::SizeVerCursor : Qt::ArrowCursor);
}
void WidgetEditFrame::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    setMask(QRegion(rect()) - QRegion(rect().adjusted(9,9,-9,-9)));
}
void WidgetEditFrame::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(QColor(10, 20, 32, 115), 1));
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(QRectF(rect()).adjusted(1.5, 1.5, -1.5, -1.5));
    painter.setPen(QPen(QColor(218, 240, 250, 128), 1));
    painter.drawRect(QRectF(rect()).adjusted(.5, .5, -.5, -.5));
    const auto active = underMouse() ? edgesAt(mapFromGlobal(QCursor::pos())) : Qt::Edges();
    for (int y : {0, 1}) for (int x : {0, 1}) {
        const bool hover = active.testFlag(x ? Qt::RightEdge : Qt::LeftEdge)
            || active.testFlag(y ? Qt::BottomEdge : Qt::TopEdge);
        painter.setPen(QPen(hover ? QColor(86, 232, 248, 250) : QColor(224, 246, 255, 220), 1, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
        const QPointF corner(x ? width() - .5 : .5, y ? height() - .5 : .5);
        const auto dx = x ? -1 : 1, dy = y ? -1 : 1;
        const QPointF handle[]{corner + QPointF(dx * 12, 0), corner, corner + QPointF(0, dy * 12)};
        painter.drawPolyline(handle, 3);
    }
}
void WidgetEditFrame::paintBackground(QPainter& painter, const QRect& bounds)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    QLinearGradient glass(bounds.topLeft(),bounds.bottomRight());
    glass.setColorAt(0,QColor(226,242,252,12));
    glass.setColorAt(1,QColor(226,242,252,4));
    painter.setPen(Qt::NoPen); painter.setBrush(glass);
    painter.drawRect(QRectF(bounds).adjusted(1,1,-1,-1));
    painter.restore();
}
void WidgetEditFrame::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) return;
    edges = edgesAt(event->position().toPoint());
    if (!edges) return;
    dragging = true; origin = event->globalPosition().toPoint(); initial = owner->geometry();
    updateCursor(edges); event->accept();
}
void WidgetEditFrame::mouseMoveEvent(QMouseEvent* event)
{
    if (!dragging) { updateCursor(edgesAt(event->position().toPoint())); update(); return; }
    const auto delta = event->globalPosition().toPoint() - origin;
    const auto snap = [](int value, int low, int high, int step) {
        step = std::max(1,step);
        const auto maximum = low + (high-low)/step*step;
        return std::clamp(low + static_cast<int>(std::lround(double(value-low)/step))*step,low,maximum);
    };
    auto bounds = initial;
    if (edges.testFlag(Qt::LeftEdge) || edges.testFlag(Qt::RightEdge)) {
        const auto width = snap(initial.width() + (edges.testFlag(Qt::LeftEdge) ? -delta.x() : delta.x()),
            owner->minimumWidth(),owner->maximumWidth(),owner->sizeIncrement().width());
        bounds.setWidth(width);
        if (edges.testFlag(Qt::LeftEdge)) bounds.moveRight(initial.right());
    }
    if (edges.testFlag(Qt::TopEdge) || edges.testFlag(Qt::BottomEdge)) {
        const auto height = snap(initial.height() + (edges.testFlag(Qt::TopEdge) ? -delta.y() : delta.y()),
            owner->minimumHeight(),owner->maximumHeight(),owner->sizeIncrement().height());
        bounds.setHeight(height);
        if (edges.testFlag(Qt::TopEdge)) bounds.moveBottom(initial.bottom());
    }
    owner->setGeometry(bounds);
    event->accept();
}
void WidgetEditFrame::mouseReleaseEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton || !dragging) return;
    dragging = false;
    if (owner->geometry() != initial && finished) finished();
    updateCursor(edgesAt(event->position().toPoint())); event->accept();
}
void WidgetEditFrame::leaveEvent(QEvent*)
{
    if (!dragging) { setCursor(Qt::ArrowCursor); update(); }
}
