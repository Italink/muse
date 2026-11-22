#include "NativeStemController.h"
#include "StreamingResampler.h"
#include "ReusableQueue.h"
#include "StreamingMaskRouter.h"
#include "MaskUpdateWorker.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace spectrum::stems {
namespace {
using Clock = std::chrono::steady_clock;
double milliseconds(Clock::duration value) { return std::chrono::duration<double, std::milli>(value).count(); }
void copyOutput(const NativeStemController::Output& source, NativeStemController::Output& target) {
    static_cast<NativeStemController::OutputInfo&>(target) = source;
    for (int track = 0; track < NativeStemController::Tracks; ++track) if (source.tracksMask & (1u << track))
        std::copy_n(source.audio.data() + track * 2 * NativeStemController::Frames, source.frames * 2,
                    target.audio.data() + track * 2 * NativeStemController::Frames);
}
}

struct NativeStemController::Impl {
    mutable std::mutex mutex;
    std::condition_variable condition;
    std::thread worker;
    bool stopping = true;
    Scheduling scheduling;
    Status status;
    struct InputBlock {
        AudioClock clock;
        AudioFormat format;
        std::size_t frames = 0;
        std::array<float, PcmBlock::CapacityFrames * 2> samples;
    };
    detail::ReusableQueue<InputBlock> input;
    detail::ReusableQueue<Output> output;
    std::size_t queuedFrames = 0;
    std::uint32_t selectedTracks = 31;
    std::function<void()> outputNotifier;

    void notifyOutput() {
        std::function<void()> notify;
        { std::lock_guard lock(mutex); if (!stopping) notify = outputNotifier; }
        if (notify) notify();
    }

    void clearLocked() {
        status.resetInputFrames += queuedFrames; queuedFrames = 0; input.clear();
        status.resetOutputFrames += output.size() * status.outputFrames; output.clear(); ++status.generation;
    }
    void enqueueLocked(const PcmBlock& block) {
        if (block.format.channels > 2) { status.state = "unsupported"; return; }
        auto& stored = input.emplace_back(); stored.clock = block.clock; stored.format = block.format; stored.frames = block.frames;
        std::copy_n(block.samples.begin(), block.frames * block.format.channels, stored.samples.begin());
        queuedFrames += block.frames;
        status.maxInputQueueMs = std::max(status.maxInputQueueMs, 1000. * queuedFrames / block.format.sampleRate);
        const auto queueSeconds = scheduling.inputQueueLimitMs > 0 ? scheduling.inputQueueLimitMs / 1000. : std::max(.12, 2. * Frames * scheduling.hops / Rate);
        while (queuedFrames > std::size_t(block.format.sampleRate * queueSeconds) && input.size() > 1) {
            status.droppedFrames += input.front().frames;
            queuedFrames -= input.front().frames; input.pop_front();
        }
    }
    void run(NativeSeparator::Options options, std::optional<PcmReader> source) {
        try {
            { std::lock_guard lock(mutex); input.reserve(32); output.reserve(16); }
            NativeSeparator model; model.load(options);
            const auto context = model.contextFrames();
            std::vector<float> history(2 * context), separated;
            {
                std::lock_guard lock(mutex);
                if (stopping) return;
                status.state = "warming"; status.provider = model.providerName();
                status.modelFamily = model.modelFamily();
                status.contextFrames = context;
            }
            const auto warmupFrames = std::min(context, std::size_t(Frames * 8));
            model.separateRange(history.data(), context, context - warmupFrames, warmupFrames, separated);
            bool fastVisualization;
            { std::lock_guard lock(mutex); fastVisualization = scheduling.fastVisualization; }
            if (fastVisualization && std::string(model.modelFamily()) != "SCNet")
                throw std::runtime_error("Fast visualization requires a SCNet model");
            std::unique_ptr<detail::StreamingMaskRouter> router;
            std::unique_ptr<detail::MaskUpdateWorker> maskWorker;
            if (fastVisualization) { router = std::make_unique<detail::StreamingMaskRouter>(); maskWorker = std::make_unique<detail::MaskUpdateWorker>(model); }
            detail::MaskUpdateWorker::State maskState;
            std::vector<float> masks; masks.reserve(8 * 2049);
            std::uint64_t maskRevision = 0, lastMaskSubmit = 0;
            Output routed;
            std::optional<std::uint64_t> sourceDropBaseline;
            if (source) {
                PcmBlock discarded;
                std::uint64_t discardedFrames = 0;
                while (source->read(discarded)) { discardedFrames += discarded.frames; sourceDropBaseline = discarded.droppedFrames; }
                std::lock_guard lock(mutex); status.resetInputFrames += discardedFrames;
            }
            {
                std::lock_guard lock(mutex);
                if (stopping) return;
                status.ready = true; status.state = "ready";
                status.fastVisualization = fastVisualization;
                status.outputFrames = fastVisualization ? detail::StreamingMaskRouter::Hop : Frames;
            }
            notifyOutput();
            StreamingResampler resampler;
            std::vector<float> converted, resampled;
            detail::StereoRingBuffer pending;
            std::uint64_t generation = ~std::uint64_t(0), stream = 0, expected = 0, origin = 0, emitted = 0, epoch = 0;
            int sampleRate = 0, channels = 0;
            while (true) {
                if (source) {
                    PcmBlock incoming;
                    std::uint64_t drainedFrames = 0;
                    while (source->read(incoming)) {
                        std::lock_guard lock(mutex);
                        if (stopping) return;
                        if (!sourceDropBaseline) sourceDropBaseline = incoming.droppedFrames;
                        status.transportDroppedFrames = incoming.droppedFrames - *sourceDropBaseline;
                        drainedFrames += incoming.frames;
                        status.maxPcmDrainFrames = std::max(status.maxPcmDrainFrames, drainedFrames);
                        enqueueLocked(incoming);
                    }
                }
                InputBlock block; Scheduling schedule; std::uint64_t requestedGeneration, dropped; double queueMs; std::uint32_t tracks;
                {
                    std::unique_lock lock(mutex);
                    if (source) condition.wait_for(lock, std::chrono::milliseconds(5), [&] { return stopping || !input.empty(); });
                    else condition.wait(lock, [&] { return stopping || !input.empty(); });
                    if (stopping) return;
                    if (input.empty()) continue;
                    block = std::move(input.front()); input.pop_front(); queuedFrames -= block.frames;
                    requestedGeneration = status.generation; schedule = scheduling; dropped = status.droppedFrames;
                    tracks = selectedTracks;
                    queueMs = 1000. * queuedFrames / block.format.sampleRate; status.queueMs = queueMs;
                }
                if (block.format.channels > 2) {
                    std::lock_guard lock(mutex); status.state = "unsupported"; continue;
                }
                if (generation != requestedGeneration || stream != block.clock.streamId || expected != block.clock.positionSamples ||
                    sampleRate != block.format.sampleRate || channels != block.format.channels) {
                    generation = requestedGeneration; stream = block.clock.streamId; origin = block.clock.positionSamples; emitted = 0; ++epoch;
                    sampleRate = block.format.sampleRate; channels = block.format.channels;
                    std::fill(history.begin(), history.end(), 0.f); pending.clear(); resampler.reset(sampleRate, Rate);
                    if (router) { router->reset(); maskWorker->reset(epoch); maskRevision = lastMaskSubmit = 0; }
                }
                expected = block.clock.positionSamples + block.frames;
                converted.resize(block.frames * 2);
                for (std::size_t i = 0; i < block.frames; ++i) for (int ch = 0; ch < 2; ++ch) {
                    const auto value = block.samples[i * channels + std::min(ch, channels - 1)];
                    converted[i * 2 + ch] = std::isfinite(value) ? value : 0;
                }
                resampled.clear(); resampler.push(converted.data(), block.frames, resampled);
                pending.append(resampled.data(), resampled.size() / 2);
                if (fastVisualization != schedule.fastVisualization) throw std::runtime_error("Changing visualization mode requires a controller restart");
                const auto batch = fastVisualization ? std::size_t(detail::StreamingMaskRouter::Hop) : std::size_t(Frames * schedule.hops);
                const auto delay = batch + Frames * std::size_t(schedule.marginHops);
                if (delay > context) throw std::runtime_error("Readout exceeds model context");
                const auto readout = context - delay;
                while (pending.size() >= batch) {
                    const auto* freshSamples = pending.data();
                    for (int ch = 0; ch < 2; ++ch) {
                        auto* destination = history.data() + ch * context;
                        std::memmove(destination, destination + batch, (context - batch) * sizeof(float));
                        for (std::size_t i = 0; i < batch; ++i) destination[context - batch + i] = pending.data()[i * 2 + ch];
                    }
                    pending.discard(batch); emitted += batch;
                    const auto begin = Clock::now();
                    const bool silent = std::all_of(history.begin(), history.end(), [](float value) { return value == 0.f; });
                    if (fastVisualization) {
                        if (!silent && (lastMaskSubmit == 0 ? emitted >= 2 * Frames : emitted - lastMaskSubmit >= std::uint64_t(schedule.semanticHops) * Frames)) {
                            maskWorker->submit(history.data(), emitted, epoch); lastMaskSubmit = emitted;
                        }
                        if (maskWorker->read(maskRevision, masks, maskState)) { router->setMasks(masks); maskRevision = maskState.revision; }
                        if (!maskState.error.empty()) throw std::runtime_error(maskState.error);
                        const auto routedReady = router->process(freshSamples, tracks, routed.audio.data(), 2 * Frames);
                        const auto routingMs = milliseconds(Clock::now() - begin);
                        const auto observationLag = double(context % Frames) + Frames * 1.5;
                        const auto maskAge = maskState.ready ? std::max(0., (double(emitted) - double(maskState.inputFrame) + observationLag) * 1000. / Rate) : 0;
                        std::unique_lock lock(mutex);
                        status.inferenceCount = maskState.inferenceCount; status.inferenceMs = maskState.milliseconds;
                        status.maxInferenceMs = std::max(status.maxInferenceMs, maskState.milliseconds);
                        status.stftMs = maskState.timings.stftMs; status.coreMs = maskState.timings.inferenceMs; status.istftMs = 0;
                        status.semanticHops = schedule.semanticHops; status.maskAgeMs = maskAge; status.routingMs = routingMs;
                        if (stopping) return;
                        if (generation != status.generation) break;
                        if (silent) ++status.skippedInferenceCount;
                        status.state = silent ? "silent" : maskState.ready ? "running" : "warming";
                        if (!routedReady || (!maskState.ready && !silent)) continue;
                        routed.tracksMask = tracks; routed.streamId = stream; routed.epoch = epoch; routed.generation = generation;
                        routed.frames = int(batch); routed.approximate = true; routed.silent = silent;
                        routed.sourceTime = double(origin) / sampleRate + double(router->received() - detail::StreamingMaskRouter::Size) / Rate;
                        routed.inferenceMs = maskState.milliseconds; routed.queueMs = queueMs; routed.droppedFrames = dropped;
                        routed.stftMs = status.stftMs; routed.coreMs = status.coreMs; routed.istftMs = 0;
                        routed.maskAgeMs = maskAge; routed.routingMs = routingMs; routed.inputSampleRate = sampleRate; routed.batchOffsetFrames = 0;
                        routed.latencyMs = (detail::StreamingMaskRouter::Size - detail::StreamingMaskRouter::Hop) * 1000. / Rate;
                        routed.resamplerDelayMs = 1000 * resampler.delaySeconds();
                        if (output.size() >= 16) { status.droppedOutputFrames += output.front().frames; output.pop_front(); }
                        routed.readyAt = Clock::now();
                        copyOutput(routed, output.emplace_back());
                        lock.unlock(); notifyOutput();
                        continue;
                    }
                    NativeSeparator::Timings timings;
                    if (silent) separated.assign(8 * batch, 0.f);
                    else if (tracks & 15u) { model.separateRange(history.data(), context, readout, batch, separated, tracks & 15u); timings = model.lastTimings(); }
                    else separated.assign(8 * batch, 0.f);
                    const auto inferenceMs = milliseconds(Clock::now() - begin);
                    std::unique_lock lock(mutex);
                    if (silent || !(tracks & 15u)) ++status.skippedInferenceCount; else ++status.inferenceCount;
                    status.inferenceMs = inferenceMs;
                    status.maxInferenceMs = std::max(status.maxInferenceMs, inferenceMs);
                    status.stftMs = timings.stftMs; status.coreMs = timings.inferenceMs; status.istftMs = timings.istftMs;
                    if (stopping) return;
                    if (generation != status.generation) break;
                    const auto outputStart = std::int64_t(emitted) - std::int64_t(delay);
                    for (int hop = 0; hop < schedule.hops; ++hop) {
                        const auto sourceFrame = outputStart + hop * Frames;
                        if (sourceFrame < 0) continue;
                        if (output.size() >= 16) { status.droppedOutputFrames += output.front().frames; output.pop_front(); }
                        auto& result = output.emplace_back();
                        result.frames = Frames; result.approximate = false;
                        result.tracksMask = tracks;
                        result.streamId = stream; result.epoch = epoch; result.generation = generation;
                        result.sourceTime = double(origin) / sampleRate + double(sourceFrame) / Rate;
                        result.inferenceMs = inferenceMs; result.queueMs = queueMs; result.droppedFrames = dropped;
                        result.stftMs = timings.stftMs; result.coreMs = timings.inferenceMs; result.istftMs = timings.istftMs;
                        result.latencyMs = 1000. * delay / Rate; result.inputSampleRate = sampleRate;
                        result.silent = silent;
                        result.batchOffsetFrames = hop * Frames;
                        result.resamplerDelayMs = 1000 * resampler.delaySeconds();
                        for (int track = 0; track < Tracks; ++track) {
                            if (!(tracks & (1u << track))) continue;
                            for (int ch = 0; ch < 2; ++ch) for (int frame = 0; frame < Frames; ++frame) {
                                const auto position = readout + hop * Frames + frame;
                                const auto value = track == 4 ? history[ch * context + position] : separated[(track * 2 + ch) * batch + hop * Frames + frame];
                                if (!std::isfinite(value)) throw std::runtime_error("Non-finite native stem output");
                                result.audio[track * 2 * Frames + frame * 2 + ch] = value;
                            }
                        }
                        result.readyAt = Clock::now();
                    }
                    status.state = silent ? "silent" : "running";
                    lock.unlock(); notifyOutput();
                }
            }
        } catch (const std::exception& error) {
            { std::lock_guard lock(mutex); status.state = "error"; status.error = error.what(); status.ready = false;
                input.clear(); output.clear(); queuedFrames = 0; }
            notifyOutput();
        }
    }
};

NativeStemController::NativeStemController() : impl_(std::make_unique<Impl>()) {}
NativeStemController::~NativeStemController() { stop(); }
void NativeStemController::start(const NativeSeparator::Options& options, std::optional<PcmReader> source)
{
    stop();
    {
        std::lock_guard lock(impl_->mutex); impl_->status = {}; impl_->status.state = "loading";
        impl_->status.cpuThreads = options.cpuThreads;
        impl_->stopping = false; impl_->clearLocked();
    }
    impl_->worker = std::thread([this, options, source = std::move(source)]() mutable { impl_->run(options, std::move(source)); });
}
void NativeStemController::stop()
{
    {
        std::lock_guard lock(impl_->mutex); impl_->stopping = true; impl_->clearLocked();
    }
    impl_->condition.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
    std::lock_guard lock(impl_->mutex); impl_->status.ready = false; impl_->status.state = "disabled";
    impl_->input.release(); impl_->output.release();
}
void NativeStemController::configure(Scheduling scheduling)
{
    if ((scheduling.hops != 1 && scheduling.hops != 2 && scheduling.hops != 4 && scheduling.hops != 8) ||
        scheduling.marginHops < 0 || scheduling.marginHops > 7 || !std::isfinite(scheduling.inputQueueLimitMs) ||
        scheduling.inputQueueLimitMs < 0 || scheduling.inputQueueLimitMs > 10000 ||
        (scheduling.semanticHops != 4 && scheduling.semanticHops != 8 && scheduling.semanticHops != 16)) throw std::invalid_argument("Invalid native stem scheduling");
    std::lock_guard lock(impl_->mutex); impl_->scheduling = scheduling; impl_->clearLocked();
}
void NativeStemController::reset() { std::lock_guard lock(impl_->mutex); impl_->clearLocked(); }
void NativeStemController::setOutputTracks(std::uint32_t mask) {
    if (mask & ~31u) throw std::invalid_argument("Invalid stem output selection");
    std::lock_guard lock(impl_->mutex); impl_->selectedTracks = mask;
}
void NativeStemController::setOutputNotifier(std::function<void()> notifier) {
    std::lock_guard lock(impl_->mutex); impl_->outputNotifier = std::move(notifier);
}
void NativeStemController::submit(const PcmBlock& block)
{
    if (!block.frames || block.frames > PcmBlock::CapacityFrames || !block.clock.streamId || block.format.channels < 1 ||
        block.format.channels > 8 || block.format.sampleRate < 8000 || block.format.sampleRate > 192000) return;
    {
        std::lock_guard lock(impl_->mutex); if (impl_->stopping || !impl_->status.ready) return;
        impl_->enqueueLocked(block);
    }
    impl_->condition.notify_one();
}
bool NativeStemController::take(Output& output)
{
    std::lock_guard lock(impl_->mutex); if (impl_->output.empty()) return false;
    copyOutput(impl_->output.front(), output); impl_->output.pop_front(); return true;
}
NativeStemController::Status NativeStemController::status() const { std::lock_guard lock(impl_->mutex); return impl_->status; }
NativeStemController::Scheduling NativeStemController::scheduling() const { std::lock_guard lock(impl_->mutex); return impl_->scheduling; }
}
