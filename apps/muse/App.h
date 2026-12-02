#pragma once
#include "DesktopHost.h"
#include <QString>
#include <functional>

struct AppOptions {
    QString dataDirectory, audioFile, report;
    bool smoke = false, smokeStems = false, preview = false;
    int quitAfter = 0;
    FullscreenObserver fullscreen = DesktopHost::fullscreenObserver();
    bool loginStart = false;
    QString loginRegistryRoot = QStringLiteral("HKEY_CURRENT_USER\\Software"), loginProfile;
};
int runMuse(const AppOptions& options);
