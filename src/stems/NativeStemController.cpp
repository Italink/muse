#include "NativeStemController.h"
#include "StreamingResampler.h"
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>

namespace spectrum::stems {
namespace {
using Clock = std::chrono::steady_clock;
double milliseconds(Clock::duration value) { return std::chrono::duration<double, std::milli>(value).count(); }
}

struct NativeStemController::Impl {
    mutable std::mutex mutex;
    std::condition_variable condition;
    std::thread worker;
    bool stopping = true;
    Scheduling scheduling;
    Status status;
    std::deque<PcmBlock> input;
    std::deque<Output> output;
    std::size_t queuedFrames = 0;
    std::uint32_t selectedTracks = 31;

    void clearLocked() {
        status.resetInputFrames += queuedFrames; queuedFrames = 0; input.clear();
        status.resetOutputFrames += output.size() * Frames; output.clear(); ++status.generation;
    }
    void enqueueLocked(const PcmBlock& block) {
        input.push_back(block); queuedFrames += block.frames;
        status.maxInputQueueMs = std::max(status.maxInputQueueMs, 1000. * queuedFrames / block.format.sampleRate);
        const auto queueSeconds = std::max(.12, 2. * Frames * scheduling.hops / Rate);
        while (queuedFrames > std::size_t(block.format.sampleRate * queueSeconds) && input.size() > 1) {
            status.droppedFrames += input.front().frames;
            queuedFrames -= input.front().frames; input.pop_front();
        }
    }
    void run(NativeSeparator::Options options, std::optional<PcmReader> source) {
        try {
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
            }
            StreamingResampler resampler;
            std::vector<float> converted, pending;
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
                PcmBlock block; Scheduling schedule; std::uint64_t requestedGeneration, dropped; double queueMs; std::uint32_t tracks;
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
                }
                expected = block.clock.positionSamples + block.frames;
                converted.resize(block.frames * 2);
                for (std::size_t i = 0; i < block.frames; ++i) for (int ch = 0; ch < 2; ++ch) {
                    const auto value = block.samples[i * channels + std::min(ch, channels - 1)];
                    converted[i * 2 + ch] = std::isfinite(value) ? value : 0;
                }
                resampler.push(converted.data(), block.frames, pending);
                const auto batch = std::size_t(Frames * schedule.hops);
                const auto delay = batch + Frames * std::size_t(schedule.marginHops);
                if (delay > context) throw std::runtime_error("Readout exceeds model context");
                const auto readout = context - delay;
                std::size_t consumed = 0;
                while (pending.size() - consumed >= batch * 2) {
                    for (int ch = 0; ch < 2; ++ch) {
                        auto* destination = history.data() + ch * context;
                        std::memmove(destination, destination + batch, (context - batch) * sizeof(float));
                        for (std::size_t i = 0; i < batch; ++i) destination[context - batch + i] = pending[consumed + i * 2 + ch];
                    }
                    consumed += batch * 2; emitted += batch;
                    const auto begin = Clock::now();
                    const bool silent = std::all_of(history.begin(), history.end(), [](float value) { return value == 0.f; });
                    NativeSeparator::Timings timings;
                    if (silent) separated.assign(8 * batch, 0.f);
                    else if (tracks & 15u) { model.separateRange(history.data(), context, readout, batch, separated, tracks & 15u); timings = model.lastTimings(); }
                    else separated.assign(8 * batch, 0.f);
                    const auto inferenceMs = milliseconds(Clock::now() - begin);
                    std::lock_guard lock(mutex);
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
                        Output result;
                        result.tracksMask = tracks;
                        result.streamId = stream; result.epoch = epoch; result.generation = generation;
                        result.sourceTime = double(origin) / sampleRate + double(sourceFrame) / Rate;
                        result.inferenceMs = inferenceMs; result.queueMs = queueMs; result.droppedFrames = dropped;
                        result.stftMs = timings.stftMs; result.coreMs = timings.inferenceMs; result.istftMs = timings.istftMs;
                        result.latencyMs = 1000. * delay / Rate; result.inputSampleRate = sampleRate;
                        result.silent = silent;
                        result.batchOffsetFrames = hop * Frames;
                        result.resamplerDelayMs = 1000 * resampler.delaySeconds();
                        for (int track = 0; track < Tracks; ++track) for (int ch = 0; ch < 2; ++ch) for (int frame = 0; frame < Frames; ++frame) {
                            if (!(tracks & (1u << track))) continue;
                            const auto position = readout + hop * Frames + frame;
                            const auto value = track == 4 ? history[ch * context + position] : separated[(track * 2 + ch) * batch + hop * Frames + frame];
                            if (!std::isfinite(value)) throw std::runtime_error("Non-finite native stem output");
                            result.audio[track * 2 * Frames + frame * 2 + ch] = value;
                        }
                        if (output.size() >= 16) { output.pop_front(); status.droppedOutputFrames += Frames; }
                        output.push_back(std::move(result));
                    }
                    status.state = silent ? "silent" : "running";
                }
                if (consumed) pending.erase(pending.begin(), pending.begin() + consumed);
            }
        } catch (const std::exception& error) {
            std::lock_guard lock(mutex); status.state = "error"; status.error = error.what(); status.ready = false;
            input.clear(); output.clear(); queuedFrames = 0;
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
}
void NativeStemController::configure(Scheduling scheduling)
{
    if ((scheduling.hops != 1 && scheduling.hops != 2 && scheduling.hops != 4 && scheduling.hops != 8) ||
        scheduling.marginHops < 0 || scheduling.marginHops > 7) throw std::invalid_argument("Invalid native stem scheduling");
    std::lock_guard lock(impl_->mutex); impl_->scheduling = scheduling; impl_->clearLocked();
}
void NativeStemController::reset() { std::lock_guard lock(impl_->mutex); impl_->clearLocked(); }
void NativeStemController::setOutputTracks(std::uint32_t mask) {
    if (mask & ~31u) throw std::invalid_argument("Invalid stem output selection");
    std::lock_guard lock(impl_->mutex); impl_->selectedTracks = mask;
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
    output = std::move(impl_->output.front()); impl_->output.pop_front(); return true;
}
NativeStemController::Status NativeStemController::status() const { std::lock_guard lock(impl_->mutex); return impl_->status; }
NativeStemController::Scheduling NativeStemController::scheduling() const { std::lock_guard lock(impl_->mutex); return impl_->scheduling; }
}
