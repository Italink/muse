#pragma once
#include <QtGlobal>

class WallpaperPlayback {
public:
    enum class Pause { None, Manual, Fullscreen };

    Pause reason() const
    {
        if (manual) return Pause::Manual;
        return automatic && fullscreen && !overridden ? Pause::Fullscreen : Pause::None;
    }
    void toggle()
    {
        const bool resume = reason() != Pause::None;
        manual = !resume;
        overridden = resume && fullscreen;
    }
    void observe(quintptr foreground)
    {
        if (fullscreen != foreground) overridden = false;
        fullscreen = foreground;
    }
    bool automatic = true;
private:
    quintptr fullscreen = 0;
    bool manual = false, overridden = false;
};
