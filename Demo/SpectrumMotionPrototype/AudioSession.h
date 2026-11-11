#pragma once

#include "MotionAnalyser.h"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>

struct MotionPlayback {
    MotionSource source = MotionSource::Clusters;
    std::wstring path;
    double begin = 0;
    double end = 0;
    bool audible = false;
    bool loop = true;
};

struct MotionStatus {
    MotionFrame frame;
    std::string name;
    std::string error;
    double position = 0;
    double duration = 0;
    bool ready = false;
    bool paused = false;
    bool ended = false;
    MotionSource source = MotionSource::Clusters;
    unsigned generation = 0;
};

class AudioSession {
public:
    AudioSession();
    ~AudioSession();
    void setPlayback(const MotionPlayback& value);
    void setControls(const MotionControls& value);
    void setPaused(bool value);
    void restart();
    MotionStatus snapshot() const;

private:
    void run();
    mutable std::mutex mutex;
    MotionPlayback playback;
    MotionControls controls;
    MotionStatus current;
    std::atomic<bool> running{true};
    std::atomic<bool> paused{false};
    std::atomic<unsigned> generation{0};
    std::thread worker;
};
