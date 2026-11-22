#include "MaskUpdateWorker.h"
#include <algorithm>
#include <chrono>

namespace spectrum::stems::detail {
MaskUpdateWorker::MaskUpdateWorker(NativeSeparator& model) : model_(model),
    pendingHistory_(2 * model.contextFrames()), workingHistory_(pendingHistory_.size()), masks_(8 * 2049) {
    thread_ = std::thread([this] { run(); });
}
MaskUpdateWorker::~MaskUpdateWorker() {
    { std::lock_guard lock(mutex_); stopping_ = true; }
    condition_.notify_one(); if (thread_.joinable()) thread_.join();
}
void MaskUpdateWorker::reset(std::uint64_t epoch) {
    std::lock_guard lock(mutex_); epoch_ = epoch; pending_ = false; state_.ready = false;
}
void MaskUpdateWorker::submit(const float* history, std::uint64_t inputFrame, std::uint64_t epoch) {
    { std::lock_guard lock(mutex_);
        if (epoch != epoch_ || stopping_) return;
        std::copy_n(history, pendingHistory_.size(), pendingHistory_.begin());
        jobFrame_ = inputFrame; jobEpoch_ = epoch; pending_ = true;
    }
    condition_.notify_one();
}
bool MaskUpdateWorker::read(std::uint64_t revision, std::vector<float>& masks, State& state) {
    std::lock_guard lock(mutex_); state = state_;
    if (!state_.ready || state_.revision == revision) return false;
    masks = masks_; return true;
}
void MaskUpdateWorker::run() {
    std::vector<float> nextMasks; nextMasks.reserve(8 * 2049);
    std::uint64_t previousEpoch = ~std::uint64_t(0), previousFrame = 0;
    try {
        while (true) {
            std::uint64_t epoch, frame;
            { std::unique_lock lock(mutex_);
                condition_.wait(lock, [&] { return stopping_ || pending_; });
                if (stopping_) return;
                workingHistory_.swap(pendingHistory_); epoch = jobEpoch_; frame = jobFrame_; pending_ = false;
            }
            const auto shift = epoch == previousEpoch ? std::size_t(frame - previousFrame) : model_.contextFrames();
            const auto started = std::chrono::steady_clock::now();
            model_.estimateMasks(workingHistory_.data(), model_.contextFrames(), shift, nextMasks);
            const auto elapsed = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started).count();
            previousEpoch = epoch; previousFrame = frame;
            std::lock_guard lock(mutex_); ++state_.inferenceCount;
            state_.milliseconds = elapsed; state_.timings = model_.lastTimings();
            if (epoch == epoch_ && !stopping_) {
                masks_.swap(nextMasks); state_.epoch = epoch; state_.inputFrame = frame; ++state_.revision; state_.ready = true;
            }
        }
    } catch (const std::exception& error) { std::lock_guard lock(mutex_); state_.error = error.what(); state_.ready = false; }
}
}
