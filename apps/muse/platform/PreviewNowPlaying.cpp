#include "NowPlaying.h"
NowPlaying::NowPlaying() : latest(std::make_shared<MediaFrame>()) {}
NowPlaying::~NowPlaying() = default;
void NowPlaying::enable(bool, bool) {}
void NowPlaying::setPreferredSession(std::string) {}
void NowPlaying::retryLyrics() {}
std::shared_ptr<const MediaFrame> NowPlaying::snapshot() { return latest; }
