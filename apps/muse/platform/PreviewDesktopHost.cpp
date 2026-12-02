#include "DesktopHost.h"
bool DesktopHost::attach(QWidget&) { return false; }
bool DesktopHost::attached(const QWidget&) const { return false; }
void DesktopHost::fit(QWidget&) const {}
quintptr DesktopHost::foregroundWindow() { return 0; }
std::optional<quintptr> DesktopHost::fullscreenForeground(const QWidget&, quintptr) { return 0; }
