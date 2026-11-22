#pragma once
#include "native/NativeSeparator.h"
#include <spectrum/Pcm.h>
#include <array>
#include <chrono>
#include <cstdint>
#include <memory>
#include <functional>
#include <optional>
#include <string>

namespace spectrum::stems {

class NativeStemController {
public:
    static constexpr int Frames = 1024, Rate = 44100, Tracks = 5;
    struct Scheduling {
        int hops = 2;
        int marginHops = 0;
        bool fastVisualization = false;
        int semanticHops = 8;
        double inputQueueLimitMs = 0;
    };
    struct OutputInfo {
        std::chrono::steady_clock::time_point readyAt{};
        std::uint32_t tracksMask = 31;
        std::uint64_t streamId = 0, epoch = 0, generation = 0, droppedFrames = 0;
        double sourceTime = 0, inferenceMs = 0, queueMs = 0, latencyMs = 0, resamplerDelayMs = 0;
        double stftMs = 0, coreMs = 0, istftMs = 0;
        int inputSampleRate = Rate;
        int batchOffsetFrames = 0;
        int frames = Frames;
        bool silent = false;
        bool approximate = false;
        double maskAgeMs = 0, routingMs = 0;
    };
    struct Output : OutputInfo {
        std::array<float, Tracks * 2 * Frames> audio{};
    };
    struct Status {
        std::string state = "disabled", error, provider, modelFamily;
        bool ready = false;
        int cpuThreads = 0;
        std::size_t contextFrames = 0;
        std::uint64_t generation = 0, inferenceCount = 0, droppedFrames = 0, droppedOutputFrames = 0;
        std::uint64_t skippedInferenceCount = 0;
        std::uint64_t resetInputFrames = 0, resetOutputFrames = 0;
        std::uint64_t transportDroppedFrames = 0;
        std::uint64_t maxPcmDrainFrames = 0;
        double inferenceMs = 0, queueMs = 0;
        double maxInferenceMs = 0, maxInputQueueMs = 0;
        double stftMs = 0, coreMs = 0, istftMs = 0;
        bool fastVisualization = false;
        int outputFrames = Frames, semanticHops = 8;
        double maskAgeMs = 0, routingMs = 0;
    };

    NativeStemController();
    ~NativeStemController();
    void start(const NativeSeparator::Options& options, std::optional<PcmReader> source = std::nullopt);
    void stop();
    void configure(Scheduling scheduling);
    void setOutputTracks(std::uint32_t mask);
    void setOutputNotifier(std::function<void()> notifier);
    void reset();
    void submit(const PcmBlock& block);
    bool take(Output& output);
    Status status() const;
    Scheduling scheduling() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
