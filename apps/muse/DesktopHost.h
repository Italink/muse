#pragma once
#include <QtGlobal>
#include <optional>
#include <functional>
class QWidget;
using FullscreenObserver = std::function<std::optional<quint64>(const QWidget&)>;

class DesktopHost {
public:
    bool attach(QWidget& surface);
    bool attached(const QWidget& surface) const;
    void fit(QWidget& surface) const;
    static FullscreenObserver fullscreenObserver();
private:
    quintptr parent = 0;
};
