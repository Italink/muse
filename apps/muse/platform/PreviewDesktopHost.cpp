#include "DesktopHost.h"
bool DesktopHost::attach(QWidget&) { return false; }
bool DesktopHost::attached(const QWidget&) const { return false; }
void DesktopHost::fit(QWidget&) const {}
bool DesktopHost::applyWindowChrome(QWidget&, bool, bool) { return false; }
FullscreenObserver DesktopHost::fullscreenObserver() { return [](const QWidget&) { return 0; }; }
