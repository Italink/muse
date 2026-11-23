#pragma once
#include <spectrum/Realtime.h>
#include <array>
#include <atomic>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace spectrum::detail {
AnalysisConfig mergeSpectrumPatch(const AnalysisConfig &target,
                                  const SpectrumPatch &patch) noexcept;
bool sameAnalysisConfig(const AnalysisConfig &first, const AnalysisConfig &second) noexcept;
class ConfigurationControl {
public:
    ConfigurationControl(AudioFormat format,
                         const AnalysisConfig &config,
                         ConfigRevision initial = 0);
    ~ConfigurationControl();
    Result<ConfigRevision> configure(const ConfigPatch &patch);
    Result<ConfigRevision> replace(const AnalysisConfig &config, ConfigRevision revision);
    ConfigurationStatus status(std::optional<AppliedConfiguration> applied) const;
    struct Applied {
        ConfigRevision revision;
        AnalysisConfig config;
    };
    std::optional<Applied> apply(SpectrumAnalyzer &analyzer) noexcept;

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
    void run(ConfigRevision initial);
};
} // namespace spectrum::detail
