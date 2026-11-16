#pragma once
#include "Realtime.h"
#include "Pcm.h"
#include <array>
#include <filesystem>
#include <memory>

namespace spectrum {
enum class Stem : std::uint8_t { Drums, Bass, Other, Vocals, Mixture, Accompaniment };
enum class StemBackend { Cpu, DirectML, Cuda };
enum class StemQuality { Realtime, Balanced, High, UltraLight, CpuRealtime, CpuBalanced };
enum class StemProfile { Fast = 1, LowLatency = 2, Balanced = 4, Efficient = 8 };
enum class StemState { Stopped, Idle, Loading, Warming, WaitingForInput, Running, Silent, Failed, Closed };
struct StemOptions {
    std::filesystem::path modelBundle, modelPath, runtimeDirectory;
    StemQuality quality = StemQuality::Realtime;
    StemBackend backend = StemBackend::DirectML;
    StemProfile profile = StemProfile::LowLatency;
    int cpuThreads = 0, gpuDevice = 0, extraContextHops = 0;
    bool reuseInputTransforms = true;
};
struct StemPatch {
    std::optional<std::filesystem::path> modelBundle, modelPath, runtimeDirectory;
    std::optional<StemQuality> quality;
    std::optional<StemBackend> backend;
    std::optional<StemProfile> profile;
    std::optional<int> cpuThreads, gpuDevice, extraContextHops;
    std::optional<bool> reuseInputTransforms;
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
    std::uint64_t generation = 0, streamId = 0, outputCount = 0, inferenceCount = 0, skippedInferenceCount = 0;
    std::uint64_t droppedFrames = 0, droppedOutputFrames = 0, transportDroppedFrames = 0;
    std::uint64_t resetInputFrames = 0, resetOutputFrames = 0, maxPcmDrainFrames = 0;
    std::size_t contextFrames = 0;
    int cpuThreads = 0, hops = 2;
    double lastSourceEndTime = -1, inferenceMs = 0, queueMs = 0, stftMs = 0, coreMs = 0, istftMs = 0;
    double maxInferenceMs = 0, maxInputQueueMs = 0;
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
    StemAudioReader(StemAudioReader&&) noexcept;
    StemAudioReader& operator=(StemAudioReader&&) noexcept;
    StemAudioReader(const StemAudioReader&) = delete;
    StemAudioReader& operator=(const StemAudioReader&) = delete;
    bool read(StemAudioBlock& destination);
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
    StemAnalyzer(const StemAnalyzer&) = delete;
    StemAnalyzer& operator=(const StemAnalyzer&) = delete;
    Result<void> start(PcmReader input, const StemOptions& options);
    void stop();
    AnalysisReader reader(Stem stem, Feature features = Feature::All);
    StemAudioReader audioReader(Stem stem);
    Result<ConfigRevision> configureSeparation(const StemPatch& patch);
    Result<ConfigRevision> configureAnalysis(const ConfigPatch& patch, std::optional<Stem> stem = {});
    StemStatus status() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
