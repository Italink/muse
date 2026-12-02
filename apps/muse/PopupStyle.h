#pragma once
#include <QFont>
#include <QIcon>
#include <QRectF>
class QPainter;

namespace PopupStyle {
enum class Symbol { Open, Settings, Sun, Moon, Exit, Pin, Close, Pause, Play };
QFont font();
QIcon icon(Symbol symbol, bool light);
void paintPanel(QPainter& painter, const QRectF& bounds, bool light);
}
