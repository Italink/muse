#pragma once
#include <QtGlobal>
class QWidget;

class DesktopHost {
public:
    bool attach(QWidget& surface);
    bool attached(const QWidget& surface) const;
    void fit(QWidget& surface) const;
private:
    quintptr parent = 0;
};
