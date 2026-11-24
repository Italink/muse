#include <spectrum/Stems.h>
#include <muse/private/FrameExchangePrivate.h>
#include <muse/private/ConfigurationControlPrivate.h>
#include "StemTrackAnalysisPrivate.h"
#include "StemAudioExchangePrivate.h"
#include "StemPerformancePrivate.h"
#include "NativeStemControllerPrivate.h"
#include "StreamingResamplerPrivate.h"
#include <windows.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <functional>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <tuple>

namespace spectrum {
namespace {
using Controller = stems::NativeStemController;
using Snapshot = detail::AnalysisSnapshot;
using TrackAnalysis = stems::detail::StemTrackAnalysis;
constexpr int Rate = StemAudioBlock::Rate, Frames = StemAudioBlock::Frames;
constexpr std::size_t TrackCount = 6;
using AudioExchange = stems::detail::StemAudioExchange;
constexpr Feature FeatureBits[] = {Feature::Level,
                                   Feature::Spectrum,
                                   Feature::Energy,
                                   Feature::Onset,
                                   Feature::Accent,
                                   Feature::Beat};
std::size_t indexOf(Stem stem)
{
    const auto index = static_cast<std::size_t>(stem);
    if (index >= TrackCount)
        throw std::invalid_argument("Invalid stem");
    return index;
}
StemWork addWork(StemWork a, const StemWork &b)
{
    a.frames += b.frames;
    a.spectrumTicks += b.spectrumTicks;
    a.levelTicks += b.levelTicks;
    a.rhythmFftTicks += b.rhythmFftTicks;
    a.tempoTicks += b.tempoTicks;
    return a;
}
struct Shared {
    std::mutex mutex;
    std::condition_variable updates;
    std::uint64_t updateSequence = 0;
    std::function<void()> wakeInput;
    void notify()
    {
        if (wakeInput)
            wakeInput();
    }
    bool stopping = false;
    StemOptions options;
    ConfigRevision revision = 1;
    std::array<AnalysisConfig, TrackCount> configs;
    std::array<ConfigRevision, TrackCount> analysisRevision{};
    ConfigRevision analysisSerial = 1;
    std::array<std::array<std::size_t, 6>, TrackCount> references{};
    std::array<std::size_t, TrackCount> analysisReaders{}, audioReaders{};
    std::array<std::shared_ptr<detail::FrameExchange>, TrackCount> exchanges;
    std::array<std::weak_ptr<AudioExchange>, TrackCount> audioExchanges;
    StemStatus status;
    std::array<std::uint64_t, TrackCount> eventWatermarks{}, analysisEpochs{};
    std::array<std::array<std::uint64_t, 3>, TrackCount> eventTotals{};
    std::uint64_t pipelineSerial = 0;
    void publishUpdate()
    {
        status.updateSequence = ++updateSequence;
        updates.notify_all();
    }
    Shared()
    {
        analysisRevision.fill(1);
    }
    std::array<Feature, TrackCount> demand() const
    {
        std::array<Feature, TrackCount> result{};
        for (std::size_t track = 0; track < TrackCount; ++track)
            for (std::size_t bit = 0; bit < 6; ++bit)
                if (references[track][bit])
                    result[track] |= FeatureBits[bit];
        return result;
    }
};
struct Lease {
    std::shared_ptr<Shared> state;
    std::size_t track;
    Feature features;
    bool audio;
    Lease(std::shared_ptr<Shared> shared, std::size_t index, Feature requested, bool pcm)
        : state(std::move(shared)),
          track(index),
          features(requested),
          audio(pcm)
    {
        std::lock_guard lock(state->mutex);
        if (audio)
            ++state->audioReaders[track];
        else {
            ++state->analysisReaders[track];
            for (std::size_t i = 0; i < 6; ++i)
                if (hasFeature(features, FeatureBits[i]))
                    ++state->references[track][i];
        }
        state->notify();
    }
    ~Lease()
    {
        std::lock_guard lock(state->mutex);
        if (audio)
            --state->audioReaders[track];
        else {
            --state->analysisReaders[track];
            for (std::size_t i = 0; i < 6; ++i)
                if (hasFeature(features, FeatureBits[i]))
                    --state->references[track][i];
        }
        state->notify();
    }
};
struct Track {
    Feature features = Feature::None;
    std::unique_ptr<TrackAnalysis> analysis;
    Snapshot snapshot;
    StemWork completedWork;
    ConfigRevision configRevision = 0;
    std::uint64_t epoch = 0, eventSequence = 0, eventCount = 0;
    std::array<std::uint64_t, 3> eventTotals{};
    std::array<detail::PublishedEvent, AudioAnalyzer::EventHistoryCapacity> history;
    std::optional<OnsetEvent> onset;
    std::optional<AccentEvent> accent;
    std::optional<BeatEvent> beat;
    double origin = 0, lastEnd = -1;
    void reset()
    {
        if (analysis)
            completedWork = addWork(completedWork, analysis->work());
        analysis.reset();
        features = Feature::None;
        lastEnd = -1;
        ++epoch;
        eventCount = 0;
        onset.reset();
        accent.reset();
        beat.reset();
        snapshot = {};
        snapshot.processingEpoch = epoch;
        snapshot.typedEventTotals = true;
        snapshot.eventWatermark = eventSequence;
        snapshot.eventTotals = eventTotals;
    }
};
int availableThreads()
{
    DWORD_PTR process = 0, system = 0;
    int count = 0;
    if (GetProcessAffinityMask(GetCurrentProcess(), &process, &system))
        while (process) {
            count += int(process & 1);
            process >>= 1;
        }
    if (!count)
        count = int(std::max(1u, std::thread::hardware_concurrency()));
    return std::min(4, count);
}
void validateOptions(const StemOptions &options)
{
    stems::detail::performancePreset(options.performance);
    const auto backend = int(options.backend);
    if (options.gpuDevice < 0 || backend < 0 || backend > 2)
        throw std::invalid_argument("Invalid stem options");
}
stems::NativeSeparator::Options resolve(const StemOptions &options)
{
    stems::NativeSeparator::Options result;
    if (options.modelBundle.empty())
        throw std::runtime_error("No stem model bundle configured");
    result.modelPath = std::filesystem::absolute(
        options.modelBundle / stems::detail::performancePreset(options.performance).modelFile);
    result.runtimeDirectory = std::filesystem::absolute(
        options.runtimeDirectory.empty() ? result.modelPath.parent_path() / "runtime"
                                         : options.runtimeDirectory);
    if (!std::filesystem::is_regular_file(result.modelPath))
        throw std::runtime_error("Stem ONNX model file was not found");
    result.provider = static_cast<stems::NativeProvider>(options.backend);
    result.cpuThreads = availableThreads();
    result.gpuDevice = options.gpuDevice;
    result.reuseInputTransforms = true;
    return result;
}
bool sameModel(const StemOptions &a, const StemOptions &b)
{
    return std::tie(a.modelBundle, a.runtimeDirectory, a.performance, a.backend, a.gpuDevice) ==
           std::tie(b.modelBundle, b.runtimeDirectory, b.performance, b.backend, b.gpuDevice);
}
AudioClock clockAt(std::uint64_t stream, double time)
{
    const auto samples = static_cast<std::uint64_t>(std::llround(std::max(0., time) * Rate));
    return {stream, samples, Rate, double(samples) / Rate};
}
} // namespace

struct StemAudioReader::Impl {
    std::shared_ptr<AudioExchange> exchange;
    std::shared_ptr<Lease> lease;
    std::size_t cursor = 0;
    ~Impl()
    {
        if (exchange)
            exchange->detach(cursor);
    }
};
StemAudioReader::StemAudioReader(std::unique_ptr<Impl> value)
    : impl_(std::move(value))
{
}
StemAudioReader::~StemAudioReader() = default;
StemAudioReader::StemAudioReader(StemAudioReader &&) noexcept = default;
StemAudioReader &StemAudioReader::operator=(StemAudioReader &&) noexcept = default;
bool StemAudioReader::read(StemAudioBlock &result)
{
    if (!impl_)
        return false;
    return impl_->exchange->read(impl_->cursor, result);
}
bool StemAudioReader::closed() const noexcept
{
    return !impl_ || impl_->exchange->closed();
}

struct StemAnalyzer::Impl {
    std::shared_ptr<Shared> shared = std::make_shared<Shared>();
    std::thread thread;
    std::mutex lifecycle;
    ~Impl()
    {
        stop();
        for (auto &exchange : shared->exchanges)
            if (exchange)
                exchange->close();
        std::lock_guard lock(shared->mutex);
        for (auto &weak : shared->audioExchanges)
            if (auto exchange = weak.lock())
                exchange->close();
    }
    void stop()
    {
        std::lock_guard operation(lifecycle);
        stopUnlocked();
    }
    void stopUnlocked()
    {
        {
            std::lock_guard lock(shared->mutex);
            shared->stopping = true;
            shared->notify();
        }
        if (thread.joinable())
            thread.join();
        {
            std::lock_guard lock(shared->mutex);
            shared->publishUpdate();
        }
    }
    void run(PcmReader source)
    {
        {
            std::lock_guard lock(shared->mutex);
            shared->wakeInput = [&source] { source.interruptWait(); };
        }
        struct WakeGuard {
            std::shared_ptr<Shared> state;
            ~WakeGuard()
            {
                std::lock_guard lock(state->mutex);
                state->wakeInput = {};
            }
        } wakeGuard{shared};
        Controller controller;
        controller.setOutputNotifier([&source] { source.interruptWait(); });
        std::array<Track, TrackCount> tracks;
        std::array<Feature, TrackCount> demands{};
        std::array<std::size_t, TrackCount> audioDemand{};
        std::array<AnalysisConfig, TrackCount> configs;
        std::array<ConfigRevision, TrackCount> configRevisions{};
        std::array<std::shared_ptr<detail::FrameExchange>, TrackCount> exchanges;
        StemOptions options;
        ConfigRevision applied = 0, failedRevision = 0;
        std::uint64_t pipeline = 0, stream = 0, nativeEpoch = 0, totalInference = 0,
                      totalSkipped = 0, totalInputDrop = 0, totalOutputDrop = 0;
        {
            std::lock_guard lock(shared->mutex);
            pipeline = shared->pipelineSerial;
            for (std::size_t i = 0; i < TrackCount; ++i) {
                tracks[i].eventSequence = shared->eventWatermarks[i];
                tracks[i].eventTotals = shared->eventTotals[i];
                tracks[i].epoch = shared->analysisEpochs[i];
            }
        }
        bool active = false;
        InputState previousInput = InputState::WaitingForInput;
        double lastEnd = -1;
        std::uint64_t announcedOutput = 0, announcedGeneration = 0;
        ConfigRevision announcedRevision = 0;
        StemState announcedState = StemState::Stopped;
        bool announcedReady = false;
        stems::StreamingResampler mixtureResampler;
        std::vector<float> converted, mixtureResampled;
        stems::detail::StereoRingBuffer mixturePending;
        Controller::Output mixtureOutput, nativeOutput;
        int mixtureRate = 0, mixtureChannels = 0;
        std::uint64_t mixtureExpected = 0, mixtureEmitted = 0;
        double mixtureOrigin = 0;
        std::optional<std::uint64_t> transportBaseline;
        const auto audioExchange = [&](std::size_t track) {
            std::lock_guard lock(shared->mutex);
            return shared->audioExchanges[track].lock();
        };
        const auto flush = [&](InputState input,
                               const std::optional<Error> &failure = std::nullopt) {
            ++pipeline;
            nativeEpoch = 0;
            lastEnd = -1;
            mixtureRate = 0;
            mixturePending.clear();
            for (std::size_t index = 0; index < TrackCount; ++index) {
                auto &track = tracks[index];
                track.reset();
                track.snapshot.clock = clockAt(stream, 0);
                track.snapshot.input = {input, InputKind::Pcm, {Rate, 2}, true};
                track.snapshot.config.revision = configRevisions[index];
                detail::InputDescriptor descriptor;
                descriptor.error = failure;
                if (exchanges[index]) {
                    exchanges[index]->setDescriptor(descriptor);
                    exchanges[index]->publish(track.snapshot);
                }
                if (auto exchange = audioExchange(index))
                    exchange->clear();
            }
        };
        const auto stopController = [&] {
            if (!active)
                return;
            controller.stop();
            const auto status = controller.status();
            totalInference += status.inferenceCount;
            totalSkipped += status.skippedInferenceCount;
            totalInputDrop += status.droppedFrames;
            totalOutputDrop += status.droppedOutputFrames;
            active = false;
        };
        const auto publish = [&](const Controller::Output &output) {
            const auto consumedAt = std::chrono::steady_clock::now();
            if (output.streamId != source.streamId() || source.state() != InputState::Running)
                return;
            if ((nativeEpoch && nativeEpoch != output.epoch) ||
                (lastEnd >= 0 && std::abs(output.sourceTime - lastEnd) > 1. / Rate))
                flush(InputState::Running);
            nativeEpoch = output.epoch;
            const auto end = output.sourceTime + output.frames / double(Rate);
            for (std::size_t index = 0; index < TrackCount; ++index) {
                if (!any(demands[index]) && !audioDemand[index])
                    continue;
                const auto required = index == std::size_t(Stem::Accompaniment) ? 7u : 1u << index;
                if ((output.tracksMask & required) != required)
                    continue;
                std::array<float, Frames * 2> derived;
                const float *samples = nullptr;
                if (index < 5)
                    samples = output.audio.data() + index * Frames * 2;
                else {
                    for (int i = 0; i < output.frames * 2; ++i)
                        derived[i] = output.audio[i] + output.audio[Frames * 2 + i] +
                                     output.audio[Frames * 4 + i];
                    samples = derived.data();
                }
                auto &track = tracks[index];
                if (any(demands[index])) {
                    if (!track.analysis || track.features != demands[index]) {
                        track.reset();
                        track.features = demands[index];
                        track.origin = output.sourceTime;
                        track.analysis =
                            std::make_unique<TrackAnalysis>(track.features, configs[index]);
                        track.configRevision = configRevisions[index];
                    } else if (track.configRevision != configRevisions[index]) {
                        track.analysis->setConfig(configs[index]);
                        track.configRevision = configRevisions[index];
                    }
                    track.analysis->push(samples, output.frames);
                    track.analysis->snapshot(track.snapshot);
                    auto &snapshot = track.snapshot;
                    snapshot.clock = clockAt(stream, end);
                    snapshot.input = {InputState::Running, InputKind::Pcm, {Rate, 2}, true};
                    snapshot.processingEpoch = track.epoch;
                    snapshot.config.revision = track.configRevision;
                    snapshot.approximate = false;
                    snapshot.rhythm.featureTime += track.origin;
                    for (const auto &observation : track.analysis->events()) {
                        const auto clock = clockAt(stream, track.origin + observation.time);
                        RhythmEvent event;
                        if (observation.kind == detail::RhythmEventKind::Onset) {
                            track.onset = OnsetEvent{clock, observation.strength};
                            event = *track.onset;
                        } else if (observation.kind == detail::RhythmEventKind::Accent) {
                            track.accent = AccentEvent{clock, observation.strength};
                            event = *track.accent;
                        } else {
                            track.beat =
                                BeatEvent{clock, observation.bpm, observation.confidence, true};
                            event = *track.beat;
                        }
                        const auto kind = event.index();
                        ++track.eventTotals[kind];
                        ++track.eventSequence;
                        track.history[(track.eventSequence - 1) %
                                      AudioAnalyzer::EventHistoryCapacity] = {track.eventSequence,
                                                                              event};
                        ++track.eventCount;
                    }
                    snapshot.rhythm.onset.latest = track.onset;
                    snapshot.rhythm.accent.latest = track.accent;
                    snapshot.rhythm.beat.latest = track.beat;
                    snapshot.typedEventTotals = true;
                    snapshot.eventTotals = track.eventTotals;
                    snapshot.eventWatermark = track.eventSequence;
                    snapshot.eventCount = std::min<std::size_t>(
                        track.eventCount, AudioAnalyzer::EventHistoryCapacity);
                    for (std::size_t i = 0; i < snapshot.eventCount; ++i)
                        snapshot.events[i] =
                            track.history[(track.eventSequence - snapshot.eventCount + i) %
                                          AudioAnalyzer::EventHistoryCapacity];
                    exchanges[index]->publish(snapshot);
                }
                if (audioDemand[index])
                    if (auto exchange = audioExchange(index))
                        exchange->publish([&](StemAudioBlock &block) {
                            block.clock = clockAt(stream, output.sourceTime);
                            block.epoch = pipeline;
                            block.generation = pipeline;
                            block.inputSampleRate = output.inputSampleRate;
                            block.batchOffsetFrames = output.batchOffsetFrames;
                            block.silent = output.silent;
                            block.inferenceMs = output.inferenceMs;
                            block.queueMs = output.queueMs;
                            block.latencyMs = output.latencyMs;
                            block.resamplerDelayMs = output.resamplerDelayMs;
                            block.stftMs = output.stftMs;
                            block.coreMs = output.coreMs;
                            block.istftMs = output.istftMs;
                            std::copy_n(samples, block.samples.size(), block.samples.begin());
                        });
                track.lastEnd = end;
            }
            lastEnd = end;
            std::lock_guard lock(shared->mutex);
            ++shared->status.outputCount;
            shared->status.lastSourceEndTime = end;
            shared->status.nativeReadyAt = output.readyAt;
            shared->status.outputWaitMs =
                output.readyAt == std::chrono::steady_clock::time_point{}
                    ? 0
                    : std::chrono::duration<double, std::milli>(consumedAt - output.readyAt)
                          .count();
            shared->status.analysisPublishedAt = std::chrono::steady_clock::now();
        };
        try {
            while (true) {
                StemOptions next;
                ConfigRevision revision;
                {
                    std::lock_guard lock(shared->mutex);
                    if (shared->stopping)
                        break;
                    next = shared->options;
                    revision = shared->revision;
                    demands = shared->demand();
                    audioDemand = shared->audioReaders;
                    configs = shared->configs;
                    configRevisions = shared->analysisRevision;
                    exchanges = shared->exchanges;
                }
                bool needed = false;
                for (std::size_t i = 0; i < TrackCount; ++i)
                    if (i != std::size_t(Stem::Mixture) && (any(demands[i]) || audioDemand[i]))
                        needed = true;
                const bool mixtureNeeded = any(demands[4]) || audioDemand[4];
                const auto scheduling = [&](const StemOptions &value) {
                    const auto preset = stems::detail::performancePreset(value.performance);
                    Controller::Scheduling result;
                    result.hops = preset.hops;
                    result.inputQueueLimitMs = preset.inputQueueLimitMs;
                    return result;
                };
                if (revision != applied) {
                    const bool reload = !sameModel(options, next);
                    if (active && reload)
                        stopController();
                    options = next;
                    applied = revision;
                    failedRevision = 0;
                    if (active)
                        controller.configure(scheduling(options));
                    flush(InputState::WaitingForInput);
                }
                if (!needed && active) {
                    stopController();
                    flush(InputState::WaitingForInput);
                }
                if (!needed && failedRevision) {
                    failedRevision = 0;
                    flush(source.state());
                    std::lock_guard lock(shared->mutex);
                    shared->status.error.clear();
                    shared->status.failure.reset();
                }
                std::uint32_t outputs = 0;
                for (std::size_t i = 0; i < 5; ++i)
                    if (any(demands[i]) || audioDemand[i])
                        outputs |= 1u << i;
                if (any(demands[5]) || audioDemand[5])
                    outputs |= 7u;
                controller.setOutputTracks(outputs);
                if (needed && !active && failedRevision != revision) {
                    try {
                        const auto native = resolve(options);
                        controller.configure(scheduling(options));
                        controller.start(native);
                        active = true;
                        flush(InputState::WaitingForInput);
                        std::lock_guard lock(shared->mutex);
                        shared->status.modelPath = native.modelPath;
                        shared->status.error.clear();
                        shared->status.failure.reset();
                        shared->status.state = StemState::Loading;
                    } catch (const std::exception &error) {
                        failedRevision = revision;
                        flush(InputState::Failed,
                              Error{ErrorCode::PreparationFailed, error.what()});
                        std::lock_guard lock(shared->mutex);
                        shared->status.error = error.what();
                        shared->status.failure = Error{ErrorCode::PreparationFailed, error.what()};
                        shared->status.state = StemState::Failed;
                    }
                }
                const auto currentStream = source.streamId();
                const auto input = source.state();
                const bool running = input == InputState::Running;
                if (stream != currentStream || previousInput != input) {
                    stream = currentStream;
                    previousInput = input;
                    if (active)
                        controller.reset();
                    if (failedRevision == revision) {
                        std::string error;
                        {
                            std::lock_guard lock(shared->mutex);
                            error = shared->status.error;
                        }
                        flush(InputState::Failed, Error{ErrorCode::PreparationFailed, error});
                    } else
                        flush(input,
                              input == InputState::Failed
                                  ? std::optional<Error>{{ErrorCode::InputFailure,
                                                          "PCM input failed"}}
                                  : std::nullopt);
                }
                if (input == InputState::Closed)
                    break;
                PcmBlock incoming;
                std::uint64_t drained = 0;
                while (source.read(incoming)) {
                    drained += incoming.frames;
                    if (!transportBaseline)
                        transportBaseline = incoming.droppedFrames;
                    {
                        std::lock_guard lock(shared->mutex);
                        shared->status.transportDroppedFrames =
                            incoming.droppedFrames - *transportBaseline;
                    }
                    if (!running || source.state() != InputState::Running ||
                        incoming.clock.streamId != source.streamId())
                        continue;
                    if (stream != incoming.clock.streamId) {
                        stream = incoming.clock.streamId;
                        if (active)
                            controller.reset();
                        flush(InputState::Running);
                    }
                    if ((needed || any(demands[4]) || audioDemand[4]) &&
                        (incoming.format.channels < 1 || incoming.format.channels > 2))
                        throw std::runtime_error("Stem input only supports mono or stereo");
                    if (active) {
                        if (controller.status().ready)
                            controller.submit(incoming);
                        else {
                            std::lock_guard lock(shared->mutex);
                            shared->status.resetInputFrames += incoming.frames;
                        }
                    } else if (!needed && (any(demands[4]) || audioDemand[4])) {
                        const auto rate = incoming.format.sampleRate,
                                   channels = incoming.format.channels;
                        if (channels < 1 || channels > 2)
                            throw std::runtime_error("Stem input only supports mono or stereo");
                        if (mixtureRate != rate || mixtureChannels != channels ||
                            mixtureExpected != incoming.clock.positionSamples) {
                            mixtureRate = rate;
                            mixtureChannels = channels;
                            mixtureOrigin = incoming.clock.timeSeconds;
                            mixtureEmitted = 0;
                            mixturePending.clear();
                            mixtureResampler.reset(rate, Rate);
                        }
                        mixtureExpected = incoming.clock.positionSamples + incoming.frames;
                        converted.resize(incoming.frames * 2);
                        for (std::size_t i = 0; i < incoming.frames; ++i)
                            for (int ch = 0; ch < 2; ++ch)
                                converted[i * 2 + ch] =
                                    incoming.samples[i * channels + std::min(ch, channels - 1)];
                        mixtureResampled.clear();
                        mixtureResampler.push(converted.data(), incoming.frames, mixtureResampled);
                        mixturePending.append(mixtureResampled.data(), mixtureResampled.size() / 2);
                        while (mixturePending.size() >= Frames) {
                            auto &output = mixtureOutput;
                            output.tracksMask = 16;
                            output.streamId = stream;
                            output.epoch = 1;
                            output.sourceTime = mixtureOrigin + mixtureEmitted / double(Rate);
                            output.inputSampleRate = rate;
                            output.latencyMs = Frames * 1000. / Rate;
                            output.resamplerDelayMs = mixtureResampler.delaySeconds() * 1000;
                            std::copy_n(mixturePending.data(),
                                        Frames * 2,
                                        output.audio.data() + Frames * 8);
                            output.readyAt = std::chrono::steady_clock::now();
                            publish(output);
                            mixturePending.discard(Frames);
                            mixtureEmitted += Frames;
                        }
                    }
                }
                {
                    std::lock_guard lock(shared->mutex);
                    shared->status.maxPcmDrainFrames =
                        std::max(shared->status.maxPcmDrainFrames, drained);
                }
                if (active) {
                    while (controller.take(nativeOutput))
                        if (nativeOutput.generation == controller.status().generation)
                            publish(nativeOutput);
                    const auto native = controller.status();
                    if (native.state == "error") {
                        const auto message = native.error;
                        stopController();
                        failedRevision = revision;
                        flush(InputState::Failed, Error{ErrorCode::PreparationFailed, message});
                        std::lock_guard lock(shared->mutex);
                        shared->status.error = message;
                        shared->status.failure = Error{ErrorCode::PreparationFailed, message};
                        shared->status.state = StemState::Failed;
                    }
                }
                for (std::size_t i = 0; i < TrackCount; ++i)
                    if (!any(demands[i]) && tracks[i].analysis) {
                        tracks[i].reset();
                        tracks[i].snapshot.input = {
                            running ? InputState::Running : input, InputKind::Pcm, {Rate, 2}, true};
                        if (exchanges[i])
                            exchanges[i]->publish(tracks[i].snapshot);
                    }
                const auto native = controller.status();
                {
                    std::lock_guard lock(shared->mutex);
                    auto &status = shared->status;
                    status.targetRevision = shared->revision;
                    status.appliedRevision = applied;
                    status.generation = pipeline;
                    const auto preset = stems::detail::performancePreset(options.performance);
                    status.streamId = stream;
                    status.hops = preset.hops;
                    status.performance = options.performance;
                    status.inputQueueLimitMs = preset.inputQueueLimitMs;
                    status.outputFrames = Frames;
                    status.ready = active ? native.ready : !needed && mixtureNeeded;
                    status.contextFrames = active ? native.contextFrames : 0;
                    status.cpuThreads = active ? native.cpuThreads : 0;
                    status.provider = active ? native.provider : "none";
                    status.modelFamily = active ? native.modelFamily : "";
                    status.inferenceCount = totalInference + (active ? native.inferenceCount : 0);
                    status.skippedInferenceCount =
                        totalSkipped + (active ? native.skippedInferenceCount : 0);
                    status.droppedFrames = totalInputDrop + (active ? native.droppedFrames : 0);
                    status.droppedOutputFrames =
                        totalOutputDrop + (active ? native.droppedOutputFrames : 0);
                    status.inferenceMs = active ? native.inferenceMs : 0;
                    status.queueMs = active ? native.queueMs : 0;
                    status.stftMs = active ? native.stftMs : 0;
                    status.coreMs = active ? native.coreMs : 0;
                    status.istftMs = active ? native.istftMs : 0;
                    status.maxInferenceMs = std::max(status.maxInferenceMs, native.maxInferenceMs);
                    status.maxInputQueueMs =
                        std::max(status.maxInputQueueMs, native.maxInputQueueMs);
                    status.resetOutputFrames = native.resetOutputFrames;
                    if (failedRevision != revision)
                        status.state = !needed ? !mixtureNeeded ? StemState::Idle
                                                 : running      ? StemState::Running
                                                                : StemState::WaitingForInput
                                       : native.state == "warming" ? StemState::Warming
                                       : !native.ready             ? StemState::Loading
                                       : !running                  ? StemState::WaitingForInput
                                       : native.state == "silent"  ? StemState::Silent
                                                                   : StemState::Running;
                    if (failedRevision != revision && input == InputState::Failed) {
                        status.state = StemState::Failed;
                        status.ready = false;
                        status.failure = Error{ErrorCode::InputFailure, "PCM input failed"};
                        status.error = status.failure->message;
                    } else if (status.failure && status.failure->code == ErrorCode::InputFailure) {
                        status.failure.reset();
                        status.error.clear();
                    }
                    for (std::size_t i = 0; i < TrackCount; ++i) {
                        auto &track = status.tracks[i];
                        track.requested = demands[i];
                        track.analysisReaders = shared->analysisReaders[i];
                        track.audioReaders = audioDemand[i];
                        track.work = tracks[i].completedWork;
                        if (tracks[i].analysis)
                            track.work = addWork(track.work, tracks[i].analysis->work());
                    }
                    if (status.outputCount != announcedOutput ||
                        status.generation != announcedGeneration ||
                        status.state != announcedState ||
                        status.appliedRevision != announcedRevision ||
                        status.ready != announcedReady) {
                        announcedOutput = status.outputCount;
                        announcedGeneration = status.generation;
                        announcedState = status.state;
                        announcedRevision = status.appliedRevision;
                        announcedReady = status.ready;
                        shared->publishUpdate();
                    }
                }
                source.waitForData(std::chrono::milliseconds(20));
            }
        } catch (const std::exception &error) {
            stopController();
            flush(InputState::Failed, Error{ErrorCode::PreparationFailed, error.what()});
            std::lock_guard lock(shared->mutex);
            shared->status.error = error.what();
            shared->status.failure = Error{ErrorCode::PreparationFailed, error.what()};
            shared->status.state = StemState::Failed;
        }
        stopController();
        {
            std::lock_guard lock(shared->mutex);
            shared->status.ready = false;
            if (shared->status.state != StemState::Failed)
                shared->status.state = shared->stopping ? StemState::Stopped : StemState::Closed;
        }
        if (source.closed() || source.state() == InputState::Closed)
            flush(InputState::Closed);
        else {
            bool failed;
            {
                std::lock_guard lock(shared->mutex);
                failed = shared->status.state == StemState::Failed;
            }
            if (!failed)
                flush(InputState::Stopped);
        }
        {
            std::lock_guard lock(shared->mutex);
            shared->pipelineSerial = pipeline;
            for (std::size_t i = 0; i < TrackCount; ++i) {
                shared->eventWatermarks[i] = tracks[i].eventSequence;
                shared->eventTotals[i] = tracks[i].eventTotals;
                shared->analysisEpochs[i] = tracks[i].epoch;
            }
            shared->publishUpdate();
        }
    }
};

StemAnalyzer::StemAnalyzer()
    : impl_(std::make_unique<Impl>())
{
}
StemAnalyzer::~StemAnalyzer() = default;
Result<void> StemAnalyzer::start(PcmReader input, const StemOptions &options)
{
    try {
        validateOptions(options);
    } catch (const std::exception &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    std::lock_guard operation(impl_->lifecycle);
    impl_->stopUnlocked();
    {
        std::lock_guard lock(impl_->shared->mutex);
        impl_->shared->stopping = false;
        impl_->shared->options = options;
        ++impl_->shared->revision;
        impl_->shared->status = {};
        impl_->shared->status.state = StemState::Idle;
        impl_->shared->publishUpdate();
    }
    impl_->thread = std::thread([owner = impl_.get(), source = std::move(input)]() mutable {
        owner->run(std::move(source));
    });
    return {};
}
void StemAnalyzer::stop()
{
    impl_->stop();
}
AnalysisReader StemAnalyzer::reader(Stem stem, Feature features)
{
    if (!validFeatures(features) || !any(features))
        throw std::invalid_argument("Select at least one supported analysis feature");
    const auto index = indexOf(stem);
    std::shared_ptr<detail::FrameExchange> exchange;
    {
        std::lock_guard lock(impl_->shared->mutex);
        auto &slot = impl_->shared->exchanges[index];
        if (!slot)
            slot = std::make_shared<detail::FrameExchange>(false, true);
        exchange = slot;
    }
    auto lease = std::make_shared<Lease>(impl_->shared, index, features, false);
    return exchange->reader(features, std::move(lease));
}
StemAudioReader StemAnalyzer::audioReader(Stem stem)
{
    const auto index = indexOf(stem);
    auto state = impl_->shared;
    std::shared_ptr<AudioExchange> exchange;
    {
        std::lock_guard lock(state->mutex);
        exchange = state->audioExchanges[index].lock();
        if (!exchange) {
            exchange = std::make_shared<AudioExchange>();
            state->audioExchanges[index] = exchange;
        }
    }
    auto result = std::make_unique<StemAudioReader::Impl>();
    result->cursor = exchange->attach();
    result->exchange = std::move(exchange);
    result->lease = std::make_shared<Lease>(state, index, Feature::None, true);
    return StemAudioReader(std::move(result));
}
Result<ConfigRevision> StemAnalyzer::configureSeparation(const StemPatch &patch)
{
    auto state = impl_->shared;
    std::lock_guard lock(state->mutex);
    auto next = state->options;
    if (patch.modelBundle)
        next.modelBundle = *patch.modelBundle;
    if (patch.runtimeDirectory)
        next.runtimeDirectory = *patch.runtimeDirectory;
    if (patch.performance)
        next.performance = *patch.performance;
    if (patch.backend)
        next.backend = *patch.backend;
    if (patch.gpuDevice)
        next.gpuDevice = *patch.gpuDevice;
    try {
        validateOptions(next);
    } catch (const std::exception &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    if (!sameModel(state->options, next)) {
        state->options = std::move(next);
        ++state->revision;
        state->notify();
    }
    return state->revision;
}
Result<ConfigRevision> StemAnalyzer::configureAnalysis(const ConfigPatch &patch,
                                                       std::optional<Stem> stem)
{
    auto state = impl_->shared;
    std::lock_guard lock(state->mutex);
    auto configs = state->configs;
    try {
        for (std::size_t i = 0; i < TrackCount; ++i)
            if (!stem || i == indexOf(*stem)) {
                configs[i] = detail::mergeSpectrumPatch(configs[i], patch.spectrum);
                validateAnalysisConfig(configs[i]);
            }
    } catch (const std::exception &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    bool changed = false;
    for (std::size_t i = 0; i < TrackCount; ++i)
        changed |= !detail::sameAnalysisConfig(configs[i], state->configs[i]);
    if (changed) {
        const auto revision = ++state->analysisSerial;
        for (std::size_t i = 0; i < TrackCount; ++i)
            if (!stem || i == indexOf(*stem)) {
                state->configs[i] = configs[i];
                state->analysisRevision[i] = revision;
            }
    }
    state->notify();
    return stem ? state->analysisRevision[indexOf(*stem)] : state->analysisSerial;
}
StemStatus StemAnalyzer::status() const
{
    std::lock_guard lock(impl_->shared->mutex);
    return impl_->shared->status;
}
bool StemAnalyzer::waitForUpdate(std::uint64_t &sequence, std::chrono::milliseconds timeout) const
{
    if (timeout.count() < 0)
        throw std::invalid_argument("Stem update timeout must be nonnegative");
    auto state = impl_->shared;
    std::unique_lock lock(state->mutex);
    if (!state->updates.wait_for(lock, timeout, [&] { return state->updateSequence != sequence; }))
        return false;
    sequence = state->updateSequence;
    return true;
}
void StemAnalyzer::interruptUpdateWait() const
{
    std::lock_guard lock(impl_->shared->mutex);
    impl_->shared->publishUpdate();
}
} // namespace spectrum
