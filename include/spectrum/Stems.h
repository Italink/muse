#pragma once
#include "Realtime.h"
#include "Pcm.h"
#include <array>
#include <chrono>
#include <filesystem>
#include <memory>

namespace spectrum {
enum class Stem : std::uint8_t { Drums, Bass, Other, Vocals, Mixture, Accompaniment };
enum class StemBackend { Cpu, DirectML, Cuda };
enum class StemPerformance { LowLatency, Balanced, Quality };
enum class StemState {
    Stopped,
    Idle,
    Loading,
    Warming,
    WaitingForInput,
    Running,
    Silent,
    Failed,
    Closed
};
struct StemOptions {
    std::filesystem::path modelBundle, runtimeDirectory;
    StemPerformance performance = StemPerformance::Balanced;
    StemBackend backend = StemBackend::DirectML;
    int gpuDevice = 0;
};
struct StemPatch {
    std::optional<std::filesystem::path> modelBundle, runtimeDirectory;
    std::optional<StemPerformance> performance;
    std::optional<StemBackend> backend;
    std::optional<int> gpuDevice;
};
struct StemWork {
    std::uint64_t frames = 0, spectrumTicks = 0, levelTicks = 0, rhythmFftTicks = 0, tempoTicks = 0;
};
struct StemTrackStatus {
    Feature requested = Feature::None;
    std::size_t analysisReaders = 0, audioReaders = 0;
    StemWork work;
};
struct StemStatus {
    StemState state = StemState::Stopped;
    bool ready = false;
    std::string error, provider, modelFamily;
    std::optional<Error> failure;
    std::filesystem::path modelPath;
    ConfigRevision targetRevision = 0, appliedRevision = 0;
    std::uint64_t generation = 0, streamId = 0, outputCount = 0, inferenceCount = 0,
                  skippedInferenceCount = 0;
    std::uint64_t updateSequence = 0;
    std::uint64_t droppedFrames = 0, droppedOutputFrames = 0, transportDroppedFrames = 0;
    std::uint64_t resetInputFrames = 0, resetOutputFrames = 0, maxPcmDrainFrames = 0;
    std::size_t contextFrames = 0;
    int cpuThreads = 0, hops = 2;
    double lastSourceEndTime = -1, inferenceMs = 0, queueMs = 0, stftMs = 0, coreMs = 0,
           istftMs = 0;
    double maxInferenceMs = 0, maxInputQueueMs = 0;
    StemPerformance performance = StemPerformance::Balanced;
    int outputFrames = 1024;
    double inputQueueLimitMs = 120;
    double outputWaitMs = 0;
    std::chrono::steady_clock::time_point nativeReadyAt{}, analysisPublishedAt{};
    std::array<StemTrackStatus, 6> tracks{};
};
struct StemAudioBlock {
    static constexpr int Frames = 1024, Rate = 44100, Channels = 2;
    AudioClock clock;
    std::uint64_t epoch = 0, generation = 0, droppedFrames = 0;
    int inputSampleRate = Rate, batchOffsetFrames = 0;
    bool silent = false;
    double inferenceMs = 0, queueMs = 0, latencyMs = 0, resamplerDelayMs = 0;
    double stftMs = 0, coreMs = 0, istftMs = 0;
    std::array<float, Frames * Channels> samples{};
};
class StemAudioReader {
public:
    ~StemAudioReader();
    StemAudioReader(StemAudioReader &&) noexcept;
    StemAudioReader &operator=(StemAudioReader &&) noexcept;
    StemAudioReader(const StemAudioReader &) = delete;
    StemAudioReader &operator=(const StemAudioReader &) = delete;
    bool read(StemAudioBlock &destination);
    bool closed() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    explicit StemAudioReader(std::unique_ptr<Impl> impl);
    friend class StemAnalyzer;
};
class StemAnalyzer {
public:
    StemAnalyzer();
    ~StemAnalyzer();
    StemAnalyzer(const StemAnalyzer &) = delete;
    StemAnalyzer &operator=(const StemAnalyzer &) = delete;
    Result<void> start(PcmReader input, const StemOptions &options);
    void stop();
    AnalysisReader reader(Stem stem, Feature features = Feature::All);
    StemAudioReader audioReader(Stem stem);
    Result<ConfigRevision> configureSeparation(const StemPatch &patch);
    Result<ConfigRevision> configureAnalysis(const ConfigPatch &patch,
                                             std::optional<Stem> stem = {});
    StemStatus status() const;
    bool waitForUpdate(std::uint64_t &sequence, std::chrono::milliseconds timeout) const;
    void interruptUpdateWait() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace spectrum
