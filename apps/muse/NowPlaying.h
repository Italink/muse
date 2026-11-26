#pragma once

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <atomic>
#include <condition_variable>
#include <memory>
#include <mutex>
#include <thread>

struct MediaFrame {
    std::uint64_t revision = 0, detailsRevision = 0;
    std::string title, artist, album, cover, lyrics;
    double position = 0, duration = 0, rate = 1;
    bool playing = false, lyricsResolved = false;
};

class NowPlaying {
public:
    NowPlaying();
    ~NowPlaying();
    void enable(bool enabled, bool lyrics);
    std::shared_ptr<const MediaFrame> snapshot();

private:
    void run();
    void publish(MediaFrame& frame);
    std::mutex mutex;
    std::condition_variable changed;
    std::atomic<bool> enabled{false}, lyricsEnabled{false}, stopping{false};
    std::shared_ptr<const MediaFrame> latest;
    std::thread worker;
};
