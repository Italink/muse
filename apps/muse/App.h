#pragma once
#include <QString>

struct AppOptions {
    QString dataDirectory, audioFile, report;
    bool smoke = false, smokeStems = false, preview = false;
    int quitAfter = 0;
};
int runMuse(const AppOptions& options);
