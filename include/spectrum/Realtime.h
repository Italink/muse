#pragma once

#include "Analysis.h"
#include "Features.h"
#include <optional>
#include <string>
#include <variant>
#include <utility>

namespace spectrum {
namespace detail {
class FrameExchange;
struct AnalyzerContext;
struct SessionAccess;
} // namespace detail

enum class ErrorCode {
    InvalidConfiguration,
    PreparationFailed,
    AllocationFailed,
    InvalidSource,
    InputFailure,
    Cancelled
};
struct Error {
    ErrorCode code = ErrorCode::InvalidConfiguration;
    std::string message;
};
template <class T> class Result {
public:
    Result(T value)
        : result(std::move(value))
    {
    }
    Result(Error error)
        : result(std::move(error))
    {
    }
    explicit operator bool() const noexcept
    {
        return std::holds_alternative<T>(result);
    }
    const T &value() const &
    {
        return std::get<T>(result);
    }
    T &value() &
    {
        return std::get<T>(result);
    }
    T &&value() &&
    {
        return std::get<T>(std::move(result));
    }
    const Error &error() const
    {
        return std::get<Error>(result);
    }

private:
    std::variant<T, Error> result;
};
template <> class Result<void> {
public:
    Result() = default;
    Result(Error error)
        : failure(std::move(error))
    {
    }
    explicit operator bool() const noexcept
    {
        return !failure;
    }
    void value() const
    {
        if (failure)
            throw std::bad_variant_access();
    }
    const Error &error() const
    {
        return failure.value();
    }

private:
    std::optional<Error> failure;
};
using ConfigRevision = std::uint64_t;
struct SpectrumPatch {
    std::optional<int> bandCount;
    std::optional<double> lowFrequency, highFrequency, gainDb, bandwidthOffset, peakWidth, contrast,
        valleyFloor, toneWeight;
    std::optional<bool> adapt;
};
struct ConfigPatch {
    SpectrumPatch spectrum;
};

struct AudioFormat {
    int sampleRate = 48000;
    int channels = 2;
};
struct AudioClock {
    std::uint64_t streamId = 0, positionSamples = 0;
    int sampleRate = 0;
    double timeSeconds = 0;
};
struct AppliedConfiguration {
    ConfigRevision revision = 0;
    AudioClock clock;
    AnalysisConfig spectrum;
};
enum class ConfigurationState { Preparing, ReadyForTick, WaitingForInput, Applied, Failed };
struct ConfigurationFailure {
    ConfigRevision revision = 0;
    Error error;
};
struct ConfigurationStatus {
    AnalysisConfig target;
    ConfigRevision targetRevision = 0;
    std::optional<ConfigRevision> preparedRevision;
    std::optional<AppliedConfiguration> applied;
    ConfigurationState state = ConfigurationState::WaitingForInput;
    std::optional<ConfigurationFailure> error;
};
enum class InputState { WaitingForInput, Running, Paused, Stopped, Failed, Closed };
enum class InputKind { None, Pcm, SystemOutput, File, Microphone, Mixed };
struct InputFrame {
    InputState state = InputState::WaitingForInput;
    InputKind kind = InputKind::Pcm;
    AudioFormat format{0, 0};
    bool formatReady = false;
    std::string name;
    std::wstring outputDeviceId;
    std::optional<Error> error;
    std::wstring deviceId;
    std::wstring inputDeviceId;
};
struct PlaybackFrame {
    double positionSeconds = 0, durationSeconds = 0;
    bool paused = false, ended = false;
};
struct LevelFrame {
    bool ready = false;
    double rmsDbfs = -120;
};
struct SpectrumResult {
    bool ready = false;
    std::vector<double> frequenciesHz, heights;
    double autoGainDb = 0, shortestWindowMs = 0, longestWindowMs = 0, processingMilliseconds = 0;
};
struct RhythmEnergy {
    double bassPower = 0, midPower = 0, treblePower = 0;
};
enum class BeatState { WaitingForInput, Acquiring, Tracking, InsufficientEvidence, Silent };
struct BeatEstimate {
    double bpm = 0, phase = 0;
};
struct OnsetEvent {
    AudioClock clock;
    double strength = 0;
};
struct AccentEvent {
    AudioClock clock;
    double strength = 0;
};
struct BeatEvent {
    AudioClock clock;
    double bpm = 0, confidence = 0;
    bool predicted = true;
};
using RhythmEvent = std::variant<OnsetEvent, AccentEvent, BeatEvent>;
struct OnsetState {
    double strength = 0;
    std::uint64_t count = 0;
    std::optional<OnsetEvent> latest;
};
struct AccentState {
    double strength = 0;
    std::uint64_t count = 0;
    std::optional<AccentEvent> latest;
};
struct BeatFrame {
    BeatState state = BeatState::WaitingForInput;
    double confidence = 0;
    std::optional<BeatEstimate> estimate;
    std::uint64_t count = 0;
    std::optional<BeatEvent> latest;
};
struct RhythmResult {
    RhythmEnergy energy;
    OnsetState onset;
    AccentState accent;
    BeatFrame beat;
    double featureTime = 0;
};
struct FrameConfiguration {
    std::uint64_t revision = 0;
};
struct AnalysisFrame {
    FeatureAvailability features;
    std::uint64_t processingEpoch = 0;
    bool discontinuity = false;
    bool approximate = false;
    AudioClock clock;
    FrameConfiguration config;
    InputFrame input;
    std::optional<PlaybackFrame> playback;
    LevelFrame level;
    SpectrumResult spectrum;
    RhythmResult rhythm;
    std::vector<RhythmEvent> events;
    bool streamChanged = false;
    std::uint64_t eventsDropped = 0;
    FeatureState featureState(Feature feature) const noexcept
    {
        if (!any(features.requested & feature))
            return FeatureState::NotRequested;
        if (input.state == InputState::Failed)
            return FeatureState::Failed;
        return hasFeature(features.ready, feature) ? FeatureState::Ready : FeatureState::WarmingUp;
    }
};

class AnalysisReader {
public:
    ~AnalysisReader();
    AnalysisReader(AnalysisReader &&) noexcept;
    AnalysisReader &operator=(AnalysisReader &&) noexcept;
    AnalysisReader(const AnalysisReader &) = delete;
    AnalysisReader &operator=(const AnalysisReader &) = delete;
    const AnalysisFrame &read();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
    explicit AnalysisReader(std::unique_ptr<Impl> value);
    friend class detail::FrameExchange;
    friend struct detail::SessionAccess;
};

class AudioAnalyzer {
public:
    static constexpr std::size_t ReaderCapacity = 16;
    static constexpr std::size_t EventHistoryCapacity = 256;
    explicit AudioAnalyzer(AudioFormat format, const AnalysisConfig &config = {});
    ~AudioAnalyzer();
    AudioAnalyzer(const AudioAnalyzer &) = delete;
    AudioAnalyzer &operator=(const AudioAnalyzer &) = delete;
    AnalysisReader reader() const;
    void push(const float *interleaved, std::size_t frameCount);
    void reset();
    Result<ConfigRevision> configure(const ConfigPatch &patch);
    ConfigurationStatus configuration() const;

private:
    AudioAnalyzer(AudioFormat format,
                  const AnalysisConfig &config,
                  const detail::AnalyzerContext &context);
    friend struct detail::SessionAccess;
    struct Impl;
    std::unique_ptr<Impl> impl;
};
} // namespace spectrum
