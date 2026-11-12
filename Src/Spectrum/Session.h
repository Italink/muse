#pragma once

#include "Analysis.h"
#include <memory>
#include <string>
#include <vector>

namespace spectrum {

enum class AudioSource { Stopped, Output, File };

struct SourceConfig {
    AudioSource source = AudioSource::Stopped;
    std::wstring path;
    std::wstring outputDeviceId;
    double begin = 0;
    double end = 0;
    bool audible = true;
    bool loop = true;
};

struct AudioOutputDevice {
    std::wstring id;
    std::string name;
    bool isDefault = false;
};

std::vector<AudioOutputDevice> audioOutputDevices();

struct SessionSnapshot {
    SpectrumFrame spectrum;
    RhythmFrame rhythm;
    AudioSource source = AudioSource::Stopped;
    std::string name;
    std::string error;
    std::wstring outputDeviceId;
    double position = 0;
    double duration = 0;
    bool ready = false;
    bool paused = false;
    bool ended = false;
    unsigned generation = 0;
};

class AudioSession {
public:
    AudioSession();
    ~AudioSession();
    AudioSession(const AudioSession&) = delete;
    AudioSession& operator=(const AudioSession&) = delete;
    void setSource(const SourceConfig& source);
    void setAnalysisConfig(const AnalysisConfig& config);
    void setPaused(bool paused);
    void restart();
    void stop();
    SessionSnapshot snapshot() const;
    void snapshot(SessionSnapshot& destination) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

}
