#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace spectrum::demo {
class StemLoadMonitor {
public:
    struct Sample {
        double nowMs = 0, processingMs = 0, batchMs = 0, queueMs = 0;
        std::uint64_t generation = 0, inferenceCount = 0, droppedFrames = 0;
        bool active = false;
    };
    bool update(const Sample &sample)
    {
        if (!sample.active || sample.batchMs <= 0) {
            reset();
            return false;
        }
        if (!initialized_ || sample.generation != generation_ || sample.batchMs != batchMs_ ||
            sample.inferenceCount < inferenceCount_ || sample.nowMs < lastSampleMs_) {
            reset();
            initialized_ = true;
            generation_ = sample.generation;
            batchMs_ = sample.batchMs;
            inferenceCount_ = sample.inferenceCount;
            droppedFrames_ = sample.droppedFrames;
            lastSampleMs_ = sample.nowMs;
            return false;
        }
        if (sample.inferenceCount == inferenceCount_)
            return overloaded_;
        const auto elapsed = std::clamp(sample.nowMs - lastSampleMs_, 1., 250.);
        const auto weight = 1. - std::exp(-elapsed / 600.);
        if (!hasAverage_) {
            averageMs_ = sample.processingMs;
            hasAverage_ = true;
        } else
            averageMs_ += weight * (sample.processingMs - averageMs_);
        if (sample.droppedFrames > droppedFrames_)
            dropUntilMs_ = sample.nowMs + 500;
        inferenceCount_ = sample.inferenceCount;
        droppedFrames_ = sample.droppedFrames;
        lastSampleMs_ = sample.nowMs;
        const bool droppedRecently = sample.nowMs < dropUntilMs_;
        const bool pressured = averageMs_ > batchMs_ * 1.03 ||
                               sample.queueMs > std::max(60., batchMs_ * 2) || droppedRecently;
        const bool recovered =
            averageMs_ < batchMs_ && sample.queueMs < std::max(30., batchMs_) && !droppedRecently;
        if (!overloaded_) {
            healthySinceMs_ = -1;
            if (!pressured)
                pressuredSinceMs_ = -1;
            else if (pressuredSinceMs_ < 0)
                pressuredSinceMs_ = sample.nowMs;
            else if (sample.nowMs - pressuredSinceMs_ >= 1000)
                overloaded_ = true;
        } else {
            pressuredSinceMs_ = -1;
            if (!recovered)
                healthySinceMs_ = -1;
            else if (healthySinceMs_ < 0)
                healthySinceMs_ = sample.nowMs;
            else if (sample.nowMs - healthySinceMs_ >= 1500)
                overloaded_ = false;
        }
        return overloaded_;
    }
    void reset()
    {
        *this = StemLoadMonitor{};
    }
    bool overloaded() const
    {
        return overloaded_;
    }
    double averageMs() const
    {
        return averageMs_;
    }

private:
    bool overloaded_ = false, initialized_ = false, hasAverage_ = false;
    std::uint64_t generation_ = 0, inferenceCount_ = 0, droppedFrames_ = 0;
    double batchMs_ = 0, lastSampleMs_ = 0, averageMs_ = 0, dropUntilMs_ = -1;
    double pressuredSinceMs_ = -1, healthySinceMs_ = -1;
};
} // namespace spectrum::demo
