#pragma once
#include <QtGlobal>
#include <optional>
class QWidget;

class DesktopHost {
public:
    bool attach(QWidget& surface);
    bool attached(const QWidget& surface) const;
    void fit(QWidget& surface) const;
    static quintptr foregroundWindow();
    static std::optional<quintptr> fullscreenForeground(const QWidget& surface, quintptr foregroundWindow);
private:
    quintptr parent = 0;
};
