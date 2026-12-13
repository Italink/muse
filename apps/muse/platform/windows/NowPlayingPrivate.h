#pragma once

#include "NowPlaying.h"
#include <atomic>
#include <chrono>
#include <cstdint>
#include <string>

namespace nowplaying_win {

struct LyricsEndpoint {
    std::wstring host;
    std::uint16_t port = 443;
    bool secure = true;
};

struct LyricsEndpoints {
    LyricsEndpoint lrclib{L"lrclib.net"};
    LyricsEndpoint qqSearch{L"u6.y.qq.com"};
    LyricsEndpoint qqLyrics{L"c.y.qq.com"};
    LyricsEndpoint netease{L"music.163.com"};
};

struct LyricsSchedule {
    std::chrono::steady_clock::time_point nextAttempt{};
    double requestedDuration = 0;
    unsigned attempts = 0;
    bool refreshedDuration = false;

    void refreshForDuration(MediaFrame& frame);
    void complete(MediaFrame& frame, bool transientFailure,
                  std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
};

struct RawTimeline {
    double start = 0;
    double end = 0;
    double position = 0;
    std::int64_t updatedTicks = 0;
    bool playing = false;
    double rate = 1.0;
};

struct ResolvedTimeline {
    double position = 0;
    double duration = 0;
    double rate = 1.0;
    bool playing = false;
};

struct TimelineTracker {
    bool hasPrevious = false;
    RawTimeline previous{};
    bool hasAnchor = false;
    bool awaitingNewTimeline = false;
    double anchorPosition = 0;
    double duration = 0;
    double rate = 1.0;
    bool playing = false;
    std::chrono::steady_clock::time_point anchorTime{};

    ResolvedTimeline update(const RawTimeline& raw, bool newTrack,
                            std::chrono::steady_clock::time_point steadyNow,
                            std::int64_t utcNowTicks);
};

std::string lookupLyrics(const MediaFrame& frame, const std::atomic<bool>& stopping,
                         bool& transientFailure, const LyricsEndpoints& endpoints = {});

} // namespace nowplaying_win
