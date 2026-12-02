#pragma once
#include "DesktopHost.h"
#include <windows.h>

FullscreenObserver windowsFullscreenObserver(std::function<HWND()> foreground);
