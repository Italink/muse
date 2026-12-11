#pragma once
#include <QPoint>
#include <QRect>
#include <QWidget>
#include <functional>

class QPainter;

class WidgetEditFrame final : public QWidget {
public:
    explicit WidgetEditFrame(QWidget* owner);
    static void paintBackground(QPainter& painter, const QRect& bounds);
    std::function<void()> finished;
protected:
    void paintEvent(QPaintEvent*) override;
    void resizeEvent(QResizeEvent*) override;
    void mousePressEvent(QMouseEvent*) override;
    void mouseMoveEvent(QMouseEvent*) override;
    void mouseReleaseEvent(QMouseEvent*) override;
    void leaveEvent(QEvent*) override;
private:
    Qt::Edges edgesAt(QPoint point) const;
    void updateCursor(Qt::Edges edges);
    QWidget* owner;
    Qt::Edges edges;
    QPoint origin;
    QRect initial;
    bool dragging = false;
};
