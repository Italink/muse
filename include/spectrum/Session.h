#pragma once

#include "Realtime.h"
#include "Pcm.h"
#include <memory>
#include <string>
#include <vector>

namespace spectrum {

enum class AudioSource { Stopped, Output, File, Microphone, Mixed };

struct SourceConfig {
    AudioSource source = AudioSource::Stopped;
    std::wstring path;
    std::wstring outputDeviceId;
    double begin = 0;
    double end = 0;
    bool audible = true;
    bool loop = true;
    std::wstring inputDeviceId;
};
struct PlaybackOptions {
    double begin = 0, end = 0;
    bool audible = true, loop = true;
};
class Source {
public:
    static Source systemOutput();
    static Source output(std::wstring deviceId);
    static Source microphone(std::wstring deviceId = {});
    static Source mixed(std::wstring outputDeviceId = {}, std::wstring inputDeviceId = {});
    static Source file(std::wstring path, PlaybackOptions playback = {});

private:
    SourceConfig value;
    explicit Source(SourceConfig config)
        : value(std::move(config))
    {
    }
    friend class AudioSession;
};

struct AudioOutputDevice {
    std::wstring id;
    std::string name;
    bool isDefault = false;
};

std::vector<AudioOutputDevice> audioOutputDevices();
struct AudioInputDevice {
    std::wstring id;
    std::string name;
    bool isDefault = false;
};
std::vector<AudioInputDevice> audioInputDevices();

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
    std::wstring inputDeviceId;
};

class AudioSession {
public:
    AudioSession();
    ~AudioSession();
    AudioSession(const AudioSession &) = delete;
    AudioSession &operator=(const AudioSession &) = delete;
    void setSource(const SourceConfig &source);
    void setAnalysisConfig(const AnalysisConfig &config);
    void setPaused(bool paused);
    void restart();
    void stop();
    Result<void> start(const Source &source);
    AnalysisReader reader() const;
    PcmReader pcmReader();
    Result<ConfigRevision> configure(const ConfigPatch &patch);
    ConfigurationStatus configuration() const;
    SessionSnapshot snapshot() const;
    void snapshot(SessionSnapshot &destination) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace spectrum
