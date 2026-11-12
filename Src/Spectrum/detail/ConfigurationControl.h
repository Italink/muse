#pragma once
#include "../Realtime.h"
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace spectrum::detail {
class ConfigurationControl {
public:
    ConfigurationControl(AudioFormat format, const AnalysisConfig& config);
    ~ConfigurationControl();
    Result<ConfigRevision> configure(const ConfigPatch& patch);
    ConfigurationStatus status(std::optional<AppliedConfiguration> applied) const;
    struct Applied { ConfigRevision revision; AnalysisConfig config; };
    std::optional<Applied> apply(SpectrumAnalyzer& analyzer) noexcept;
private:
    struct Slot {
        std::atomic<bool> free{true};
        std::unique_ptr<SpectrumAnalyzer> analyzer;
        AnalysisConfig config;
        ConfigRevision revision = 0;
    };
    AudioFormat format;
    std::array<Slot, 4> slots;
    std::atomic<int> pending{-1};
    mutable std::mutex mutex;
    std::condition_variable changed;
    AnalysisConfig target;
    ConfigRevision targetRevision = 0;
    std::optional<ConfigRevision> preparedRevision{0};
    std::optional<ConfigurationFailure> failure;
    bool stopping = false;
    std::thread builder;
    void run();
};
}
