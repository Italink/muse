#include "PopupStyle.h"
#include <QFontDatabase>
#include <QIconEngine>
#include <QPainter>
#include <QPainterPath>
#include <cmath>

namespace {
void paintSymbol(QPainter& painter, const QRect& rect, PopupStyle::Symbol symbol, bool light,
                 QIcon::Mode mode, QIcon::State state)
{
    painter.save();
    painter.setRenderHint(QPainter::Antialiasing);
    const double side = std::min(rect.width(), rect.height());
    const double scale = side / 16.0;
    painter.translate(rect.x() + (rect.width() - side) * 0.5, rect.y() + (rect.height() - side) * 0.5);
    painter.scale(scale, scale);

    const bool active = mode == QIcon::Active || mode == QIcon::Selected || state == QIcon::On;
    const bool danger = symbol == PopupStyle::Symbol::Close || symbol == PopupStyle::Symbol::Exit;
    QColor color(mode == QIcon::Disabled ? (light ? "#98a4b7" : "#5c6c80") :
        active ? (danger ? (light ? "#c43545" : "#ff8c9a") : (light ? "#00748a" : "#5ce1f2")) :
        danger ? (light ? "#b25663" : "#d9929e") : (light ? "#556478" : "#a5b7cd"));
    painter.setPen(QPen(color, 1.35, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(Qt::NoBrush);
    const auto line = [&](double x1, double y1, double x2, double y2) {
        painter.drawLine(QPointF(x1, y1), QPointF(x2, y2));
    };
    if (symbol == PopupStyle::Symbol::Open) {
        painter.drawRoundedRect(QRectF(2, 2.5, 12, 9), 1.5, 1.5);
        line(5, 14, 11, 14);
        line(8, 11.5, 8, 14);
    } else if (symbol == PopupStyle::Symbol::Settings) {
        QPolygonF outline;
        for (int i = 0; i < 32; ++i) {
            const auto angle = i * 0.19634954085;
            const auto radius = i % 4 == 1 || i % 4 == 2 ? 6.1 : 4.7;
            outline.append({8 + std::cos(angle) * radius, 8 + std::sin(angle) * radius});
        }
        painter.drawPolygon(outline);
        painter.drawEllipse(QRectF(6, 6, 4, 4));
    } else if (symbol == PopupStyle::Symbol::Pin) {
        QPainterPath path;
        path.moveTo(5, 2.5); path.lineTo(11, 2.5); path.lineTo(10.2, 4);
        path.lineTo(10.2, 7); path.lineTo(12.2, 9.2); path.lineTo(3.8, 9.2);
        path.lineTo(5.8, 7); path.lineTo(5.8, 4); path.closeSubpath();
        painter.drawPath(path);
        line(8, 9.2, 8, 14);
    } else if (symbol == PopupStyle::Symbol::Sun) {
        painter.drawEllipse(QRectF(5, 5, 6, 6));
        for (int ray = 0; ray < 8; ++ray) {
            const auto angle = ray * 0.7853981634;
            line(8 + std::cos(angle) * 5, 8 + std::sin(angle) * 5,
                 8 + std::cos(angle) * 6.5, 8 + std::sin(angle) * 6.5);
        }
    } else if (symbol == PopupStyle::Symbol::Moon) {
        QPainterPath path;
        path.moveTo(8.5, 2); path.cubicTo(1, 1.3, 0.9, 12.6, 7, 13.6);
        path.cubicTo(11, 14.3, 13.5, 11.7, 14, 8.4);
        path.cubicTo(9.1, 10, 6.5, 6.4, 8.5, 2);
        path.closeSubpath();
        painter.drawPath(path);
    } else if (symbol == PopupStyle::Symbol::Pause) {
        line(5, 3, 5, 13); line(11, 3, 11, 13);
    } else if (symbol == PopupStyle::Symbol::Play) {
        painter.drawPolygon(QPolygonF{QPointF(4, 2.5), QPointF(13, 8), QPointF(4, 13.5)});
    } else if (symbol == PopupStyle::Symbol::Exit) {
        painter.drawArc(QRectF(2.5, 2.5, 11, 11), 135 * 16, 270 * 16);
        line(8, 1.8, 8, 7.5);
    } else {
        line(4, 4, 12, 12);
        line(12, 4, 4, 12);
    }
    painter.restore();
}

class SymbolIconEngine final : public QIconEngine {
public:
    SymbolIconEngine(PopupStyle::Symbol symbol, bool light) : symbol(symbol), light(light) {}
    void paint(QPainter* painter, const QRect& rect, QIcon::Mode mode, QIcon::State state) override
    {
        if (painter && !rect.isEmpty()) paintSymbol(*painter, rect, symbol, light, mode, state);
    }
    QPixmap scaledPixmap(const QSize& size, QIcon::Mode mode, QIcon::State state, qreal scale) override
    {
        const QSize target = size.isValid() ? size : QSize(16, 16);
        const qreal dpr = std::max<qreal>(1.0, scale);
        QPixmap pixels(qRound(target.width() * dpr), qRound(target.height() * dpr));
        pixels.setDevicePixelRatio(dpr);
        pixels.fill(Qt::transparent);
        QPainter painter(&pixels);
        paintSymbol(painter, QRect(QPoint(0, 0), target), symbol, light, mode, state);
        return pixels;
    }
    QPixmap pixmap(const QSize& size, QIcon::Mode mode, QIcon::State state) override
    {
        return scaledPixmap(size, mode, state, 1.0);
    }
    QIconEngine* clone() const override { return new SymbolIconEngine(symbol, light); }
private:
    PopupStyle::Symbol symbol;
    bool light;
};
}

QFont PopupStyle::font()
{
    auto result = QFontDatabase::systemFont(QFontDatabase::GeneralFont);
#ifdef Q_OS_WIN
    result.setFamilies({"Segoe UI", "Microsoft YaHei UI", "Microsoft YaHei"});
#else
    auto families = result.families();
    families.append({"PingFang SC", "Noto Sans CJK SC"});
    result.setFamilies(families);
#endif
    result.setPixelSize(13);
    return result;
}

QIcon PopupStyle::icon(Symbol symbol, bool light)
{
    return QIcon(new SymbolIconEngine(symbol, light));
}

void PopupStyle::paintPanel(QPainter& painter, const QRectF& bounds, bool light)
{
    painter.setRenderHint(QPainter::Antialiasing);
    const auto panel = bounds.adjusted(4, 3, -4, -5);
    painter.setPen(Qt::NoPen);
    for (int spread = 3; spread > 0; --spread) {
        painter.setBrush(QColor(0, 24, 42, light ? 8 : 16));
        painter.drawRoundedRect(panel.adjusted(-spread, 0, spread, spread), 10 + spread, 10 + spread);
    }
    painter.setPen(QPen(QColor(light ? "#d2dfec" : "#30465a"), 1));
    painter.setBrush(QColor(light ? "#ffffff" : "#182532"));
    painter.drawRoundedRect(panel, 10, 10);
}
