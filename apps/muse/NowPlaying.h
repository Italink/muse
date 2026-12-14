#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct MediaSessionChoice {
    std::string id;
    std::string label;
    bool playing = false;
    bool current = false;
    bool operator==(const MediaSessionChoice& other) const
    {
        return id == other.id && label == other.label && playing == other.playing && current == other.current;
    }
};

struct MediaFrame {
    std::uint64_t revision = 0, detailsRevision = 0;
    std::string appId, appLabel, title, artist, album, cover, lyrics;
    double position = 0, duration = 0, rate = 1;
    bool playing = false, lyricsResolved = false;
    std::vector<MediaSessionChoice> sessions;
};

class NowPlaying {
public:
    NowPlaying();
    ~NowPlaying();
    void enable(bool enabled, bool lyrics);
    void setPreferredSession(std::string appId);
    void retryLyrics();
    std::shared_ptr<const MediaFrame> snapshot();

private:
    void run();
    void publish(MediaFrame& frame);
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<bool> enabled{false}, lyricsEnabled{false}, stopping{false};
    std::string preferredSessionId;
    std::uint64_t preferenceSerial = 0, retrySerial = 0;
    std::shared_ptr<const MediaFrame> latest;
    std::thread worker;
};
