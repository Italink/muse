#pragma once

#include "MediaModel.h"
#include <memory>

namespace nowplaying {

class MediaSessionSource {
public:
    MediaSessionSource();
    ~MediaSessionSource();
    MediaSessionSource(const MediaSessionSource &) = delete;
    MediaSessionSource &operator=(const MediaSessionSource &) = delete;
    quint64 configure(bool enabled, const QString &selectedSession);
    MediaSnapshot snapshot() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace nowplaying
