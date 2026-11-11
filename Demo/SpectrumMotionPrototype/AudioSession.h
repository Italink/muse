#pragma once

#include "MotionAnalyser.h"
#include <atomic>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

struct AudioOutputDevice {
    std::wstring id;
    std::string name;
    bool isDefault = false;
};

std::vector<AudioOutputDevice> audioOutputDevices();

struct MotionPlayback {
    MotionSource source = MotionSource::System;
    std::wstring path;
    std::wstring outputDeviceId;
    double begin = 0;
    double end = 0;
    bool audible = false;
    bool loop = true;
};

struct MotionStatus {
    MotionFrame frame;
    std::string name;
    std::string error;
    std::wstring outputDeviceId;
    int channels = 0;
    double position = 0;
    double duration = 0;
    bool ready = false;
    bool paused = false;
    bool ended = false;
    MotionSource source = MotionSource::System;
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
