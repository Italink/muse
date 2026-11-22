#pragma once
#include "native/NativeSeparator.h"
#include <condition_variable>
#include <mutex>
#include <thread>
#include <vector>

namespace spectrum::stems::detail {
class MaskUpdateWorker {
public:
    struct State {
        std::uint64_t epoch = 0, revision = 0, inputFrame = 0, inferenceCount = 0;
        double milliseconds = 0;
        NativeInferenceTimings timings;
        bool ready = false;
        std::string error;
    };
    explicit MaskUpdateWorker(NativeSeparator& model);
    ~MaskUpdateWorker();
    void reset(std::uint64_t epoch);
    void submit(const float* history, std::uint64_t inputFrame, std::uint64_t epoch);
    bool read(std::uint64_t revision, std::vector<float>& masks, State& state);
private:
    NativeSeparator& model_;
    std::mutex mutex_;
    std::condition_variable condition_;
    std::thread thread_;
    bool stopping_ = false, pending_ = false;
    std::uint64_t epoch_ = 0, jobEpoch_ = 0, jobFrame_ = 0;
    std::vector<float> pendingHistory_, workingHistory_, masks_;
    State state_;
    void run();
};
}
