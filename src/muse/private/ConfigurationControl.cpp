#include "ConfigurationControlPrivate.h"
#include "AnalysisAccessPrivate.h"
#include <cassert>
#include <tuple>
#include <stdexcept>

namespace spectrum::detail {
namespace {
auto fields(const AnalysisConfig &config)
{
    return std::tie(config.bandCount,
                    config.lowFrequency,
                    config.highFrequency,
                    config.gainDb,
                    config.adapt,
                    config.bandwidthOffset,
                    config.peakWidth,
                    config.contrast,
                    config.valleyFloor,
                    config.toneWeight);
}
} // namespace
bool sameAnalysisConfig(const AnalysisConfig &first, const AnalysisConfig &second) noexcept
{
    return fields(first) == fields(second);
}
ConfigurationControl::ConfigurationControl(AudioFormat value,
                                           const AnalysisConfig &config,
                                           ConfigRevision initial)
    : format(value),
      target(config),
      targetRevision(initial),
      preparedRevision(initial),
      builder([this, initial] { run(initial); })
{
}
ConfigurationControl::~ConfigurationControl()
{
    {
        std::lock_guard<std::mutex> guard(mutex);
        stopping = true;
    }
    changed.notify_one();
    builder.join();
}
AnalysisConfig mergeSpectrumPatch(const AnalysisConfig &target, const SpectrumPatch &value) noexcept
{
    auto candidate = target;
    if (value.bandCount)
        candidate.bandCount = *value.bandCount;
    if (value.lowFrequency)
        candidate.lowFrequency = *value.lowFrequency;
    if (value.highFrequency)
        candidate.highFrequency = *value.highFrequency;
    if (value.gainDb)
        candidate.gainDb = *value.gainDb;
    if (value.adapt)
        candidate.adapt = *value.adapt;
    if (value.bandwidthOffset)
        candidate.bandwidthOffset = *value.bandwidthOffset;
    if (value.peakWidth)
        candidate.peakWidth = *value.peakWidth;
    if (value.contrast)
        candidate.contrast = *value.contrast;
    if (value.valleyFloor)
        candidate.valleyFloor = *value.valleyFloor;
    if (value.toneWeight)
        candidate.toneWeight = *value.toneWeight;
    return candidate;
}
Result<ConfigRevision> ConfigurationControl::configure(const ConfigPatch &patch)
{
    std::lock_guard<std::mutex> guard(mutex);
    auto candidate = mergeSpectrumPatch(target, patch.spectrum);
    try {
        validateAnalysisConfig(candidate);
    } catch (const std::invalid_argument &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    if (fields(candidate) == fields(target) && !failure)
        return targetRevision;
    target = candidate;
    ++targetRevision;
    failure.reset();
    changed.notify_one();
    return targetRevision;
}
Result<ConfigRevision> ConfigurationControl::replace(const AnalysisConfig &config,
                                                     ConfigRevision revision)
{
    std::lock_guard<std::mutex> guard(mutex);
    try {
        validateAnalysisConfig(config);
    } catch (const std::invalid_argument &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    if (revision == targetRevision && sameAnalysisConfig(config, target))
        return revision;
    if (revision <= targetRevision)
        return Error{ErrorCode::InvalidConfiguration, "Configuration revision must advance"};
    target = config;
    targetRevision = revision;
    failure.reset();
    changed.notify_one();
    return revision;
}
ConfigurationStatus ConfigurationControl::status(std::optional<AppliedConfiguration> applied) const
{
    std::lock_guard<std::mutex> guard(mutex);
    ConfigurationStatus result;
    result.target = target;
    result.targetRevision = targetRevision;
    result.preparedRevision = preparedRevision;
    result.applied = std::move(applied);
    result.error = failure;
    if (failure && failure->revision == targetRevision)
        result.state = ConfigurationState::Failed;
    else if (result.applied && result.applied->revision == targetRevision)
        result.state = ConfigurationState::Applied;
    else if (preparedRevision && *preparedRevision == targetRevision)
        result.state =
            result.applied ? ConfigurationState::ReadyForTick : ConfigurationState::WaitingForInput;
    else
        result.state = ConfigurationState::Preparing;
    return result;
}
void ConfigurationControl::run(ConfigRevision initial)
{
    ConfigRevision seen = initial;
    while (true) {
        AnalysisConfig next;
        ConfigRevision revision;
        {
            std::unique_lock<std::mutex> guard(mutex);
            changed.wait(guard, [&] { return stopping || targetRevision > seen; });
            if (stopping)
                return;
            next = target;
            revision = targetRevision;
            seen = revision;
        }
        int index = -1;
        for (int i = 0; i < int(slots.size()); ++i) {
            bool available = true;
            if (slots[i].free.compare_exchange_strong(
                    available, false, std::memory_order_acq_rel)) {
                index = i;
                break;
            }
        }
        assert(index >= 0);
        if (index < 0)
            continue;
        auto &slot = slots[index];
        try {
            if (slot.analyzer)
                AnalysisAccess::prepare(*slot.analyzer, next);
            else
                slot.analyzer =
                    std::make_unique<SpectrumAnalyzer>(format.sampleRate, format.channels, next);
            slot.config = next;
            slot.revision = revision;
            const auto previous = pending.exchange(index, std::memory_order_acq_rel);
            if (previous >= 0)
                slots[previous].free.store(true, std::memory_order_release);
            std::lock_guard<std::mutex> guard(mutex);
            preparedRevision = revision;
        } catch (const std::exception &error) {
            Error description{ErrorCode::PreparationFailed, "Prepare failed"};
            if (dynamic_cast<const std::bad_alloc *>(&error))
                description.code = ErrorCode::AllocationFailed;
            try {
                description.message = error.what();
            } catch (...) {
            }
            {
                std::lock_guard<std::mutex> guard(mutex);
                if (targetRevision == revision)
                    failure = ConfigurationFailure{revision, std::move(description)};
            }
            slot.free.store(true, std::memory_order_release);
        }
    }
}
std::optional<ConfigurationControl::Applied>
ConfigurationControl::apply(SpectrumAnalyzer &analyzer) noexcept
{
    const auto index = pending.exchange(-1, std::memory_order_acq_rel);
    if (index < 0)
        return std::nullopt;
    auto &slot = slots[index];
    AnalysisAccess::apply(analyzer, *slot.analyzer);
    const Applied result{slot.revision, slot.config};
    slot.free.store(true, std::memory_order_release);
    return result;
}
} // namespace spectrum::detail
