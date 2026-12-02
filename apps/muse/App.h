#pragma once
#include "DesktopHost.h"
#include <QString>
#include <functional>

struct AppOptions {
    QString dataDirectory, audioFile, report;
    bool smoke = false, smokeStems = false, preview = false;
    int quitAfter = 0;
    std::function<quintptr()> foregroundWindow = DesktopHost::foregroundWindow;
    bool loginStart = false;
    QString loginRunKey = QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run");
};
int runMuse(const AppOptions& options);
