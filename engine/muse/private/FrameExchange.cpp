#include "FrameExchangePrivate.h"
#include "SessionAccessPrivate.h"
#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <utility>

namespace spectrum {
struct AnalysisReader::Impl {
    std::shared_ptr<detail::FrameExchange> exchange;
    detail::FrameExchange::Subscription subscription;
    AnalysisFrame frame;
    Feature requested;
    std::shared_ptr<void> lifetime;
    std::array<std::uint64_t, 3> consumedByKind{};
    std::uint64_t epoch = 0;
    std::uint64_t consumed = 0, stream = 0;
    unsigned sourceGeneration = 0;

    Impl(std::shared_ptr<detail::FrameExchange> owner,
         std::size_t channel,
         const detail::PublishedAnalysisSnapshot *initial,
         Feature features,
         std::shared_ptr<void> lease)
        : exchange(std::move(owner)),
          requested(features),
          lifetime(std::move(lease))
    {
        subscription.channel = channel;
        frame.features.requested = requested;
        if (hasFeature(requested, Feature::Spectrum)) {
            frame.spectrum.heights.reserve(AnalysisConfig::MaxBandCount);
            frame.spectrum.frequenciesHz.reserve(AnalysisConfig::MaxBandCount);
        }
        if (any(requested & (Feature::Onset | Feature::Accent | Feature::Beat)))
            frame.events.reserve(AudioAnalyzer::EventHistoryCapacity);
        if (initial) {
            subscription.sequence = initial->sequence;
            populate(*initial);
            consumed = initial->eventWatermark;
            stream = initial->clock.streamId;
            frame.events.clear();
            frame.eventsDropped = 0;
            frame.streamChanged = false;
            frame.discontinuity = false;
        }
    }
    ~Impl()
    {
        exchange->release(subscription);
    }
    void populate(const detail::PublishedAnalysisSnapshot &source)
    {
        frame.features = {requested, source.readyFeatures & requested};
        frame.approximate = source.approximate;
        frame.discontinuity = source.processingEpoch != epoch || source.clock.streamId != stream;
        frame.processingEpoch = source.processingEpoch;
        epoch = source.processingEpoch;
        frame.clock = source.clock;
        frame.config = source.config;
        frame.input.state = source.input.state;
        frame.input.kind = source.input.kind;
        frame.input.format = source.input.format;
        frame.input.formatReady = source.input.formatReady;
        frame.playback = source.playback;
        sourceGeneration = source.sourceGeneration;
        if (const auto *metadata = exchange->descriptor(source)) {
            frame.input.name = metadata->name;
            frame.input.outputDeviceId = metadata->outputDeviceId;
            frame.input.inputDeviceId = metadata->inputDeviceId;
            if (source.input.kind == InputKind::SystemOutput)
                frame.input.deviceId = metadata->outputDeviceId;
            else if (source.input.kind == InputKind::Microphone)
                frame.input.deviceId = metadata->inputDeviceId;
            else
                frame.input.deviceId.clear();
            frame.input.error = metadata->error;
        } else {
            frame.input.name.clear();
            frame.input.deviceId.clear();
            frame.input.outputDeviceId.clear();
            frame.input.inputDeviceId.clear();
            frame.input.error.reset();
        }
        frame.level = hasFeature(requested, Feature::Level) ? source.level : LevelFrame{};
        frame.rhythm = {};
        if (hasFeature(requested, Feature::Energy))
            frame.rhythm.energy = source.rhythm.energy;
        if (hasFeature(requested, Feature::Onset))
            frame.rhythm.onset = source.rhythm.onset;
        if (hasFeature(requested, Feature::Accent))
            frame.rhythm.accent = source.rhythm.accent;
        if (hasFeature(requested, Feature::Beat))
            frame.rhythm.beat = source.rhythm.beat;
        if (any(requested & (Feature::Energy | Feature::Onset | Feature::Accent | Feature::Beat)))
            frame.rhythm.featureTime = source.rhythm.featureTime;
        auto &spectrum = frame.spectrum;
        const auto bands = hasFeature(requested, Feature::Spectrum) ? source.bands : 0;
        spectrum.ready = hasFeature(requested, Feature::Spectrum) && source.spectrumReady;
        spectrum.heights.assign(source.heights.begin(), source.heights.begin() + bands);
        spectrum.frequenciesHz.assign(source.frequencies.begin(),
                                      source.frequencies.begin() + bands);
        const bool withSpectrum = hasFeature(requested, Feature::Spectrum);
        spectrum.autoGainDb = withSpectrum ? source.autoGainDb : 0;
        spectrum.shortestWindowMs = withSpectrum ? source.shortestWindowMs : 0;
        spectrum.longestWindowMs = withSpectrum ? source.longestWindowMs : 0;
        spectrum.processingMilliseconds = withSpectrum ? source.processingMilliseconds : 0;
        frame.events.clear();
        frame.eventsDropped = 0;
        frame.streamChanged = source.clock.streamId != stream;
        const auto first =
            source.eventCount ? source.events[0].sequence : source.eventWatermark + 1;
        if (!source.typedEventTotals && consumed + 1 < first)
            frame.eventsDropped = first - consumed - 1;
        constexpr Feature eventFeatures[] = {Feature::Onset, Feature::Accent, Feature::Beat};
        std::array<std::uint64_t, 3> received{};
        for (std::size_t i = 0; i < source.eventCount; ++i)
            if (source.events[i].sequence > consumed) {
                const auto kind = source.events[i].event.index();
                if (kind < 3 && hasFeature(requested, eventFeatures[kind])) {
                    frame.events.push_back(source.events[i].event);
                    ++received[kind];
                }
            }
        if (source.typedEventTotals)
            for (std::size_t kind = 0; kind < 3; ++kind)
                if (hasFeature(requested, eventFeatures[kind])) {
                    const auto delta = source.eventTotals[kind] - consumedByKind[kind];
                    if (delta > received[kind])
                        frame.eventsDropped += delta - received[kind];
                }
        consumedByKind = source.eventTotals;
        consumed = source.eventWatermark;
        stream = source.clock.streamId;
    }
    const AnalysisFrame &read()
    {
        if (const auto *source = exchange->poll(subscription))
            populate(*source);
        else {
            frame.events.clear();
            frame.eventsDropped = 0;
            frame.streamChanged = false;
            frame.discontinuity = false;
        }
        if (exchange->isClosed()) {
            frame.input.state = InputState::Closed;
            frame.features.ready = Feature::None;
            frame.level.ready = false;
            frame.spectrum.ready = false;
            frame.events.clear();
            frame.eventsDropped = 0;
        }
        return frame;
    }
};
AnalysisReader::AnalysisReader(std::unique_ptr<Impl> value)
    : impl(std::move(value))
{
}
AnalysisReader::~AnalysisReader() = default;
AnalysisReader::AnalysisReader(AnalysisReader &&) noexcept = default;
AnalysisReader &AnalysisReader::operator=(AnalysisReader &&) noexcept = default;
const AnalysisFrame &AnalysisReader::read()
{
    if (!impl)
        throw std::logic_error("Cannot read a moved-from AnalysisReader");
    return impl->read();
}
unsigned detail::SessionAccess::sourceGeneration(const AnalysisReader &reader) noexcept
{
    return reader.impl ? reader.impl->sourceGeneration : 0;
}
} // namespace spectrum

namespace spectrum::detail {
static_assert(std::atomic<std::uint32_t>::is_always_lock_free,
              "Frame ownership requires lock-free words");
FrameExchange::FrameExchange(bool compatibility, bool compact)
    : compatibility(compatibility)
{
    if (!compact)
        for (auto &cell : cells) {
            cell.snapshot.heights.reserve(AnalysisConfig::MaxBandCount);
            cell.snapshot.frequencies.reserve(AnalysisConfig::MaxBandCount);
            cell.snapshot.events.reserve(AudioAnalyzer::EventHistoryCapacity);
        }
}
void FrameExchange::releaseCell(std::uint32_t index) noexcept
{
    if (index != Empty) {
        const auto before = cells[index].references.fetch_sub(1, std::memory_order_acq_rel);
        assert(before > 0);
        (void)before;
    }
}
FrameExchange::~FrameExchange()
{
    releaseCell(registration.front);
    for (auto &channel : channels)
        releaseCell(channel.mailbox.load() & Empty);
}
const PublishedAnalysisSnapshot *FrameExchange::poll(Subscription &subscription) noexcept
{
    auto &mailbox = channels[subscription.channel].mailbox;
    if ((mailbox.load(std::memory_order_acquire) & Dirty) == 0)
        return nullptr;
    subscription.front = mailbox.exchange(subscription.front, std::memory_order_acq_rel) & Empty;
    assert(subscription.front != Empty);
    const auto &snapshot = cells[subscription.front].snapshot;
    if (snapshot.sequence <= subscription.sequence)
        return nullptr;
    subscription.sequence = snapshot.sequence;
    return &snapshot;
}
AnalysisReader FrameExchange::reader(Feature features, std::shared_ptr<void> lifetime)
{
    std::lock_guard<std::mutex> guard(registrationMutex);
    for (std::size_t i = 1; i <= AudioAnalyzer::ReaderCapacity; ++i)
        if (!channels[i].leased)
            return makeReader(i, features, std::move(lifetime));
    throw std::length_error("muse reader capacity (16) exceeded");
}
AnalysisReader
FrameExchange::makeReader(std::size_t channel, Feature features, std::shared_ptr<void> lifetime)
{
    poll(registration);
    const auto *initial =
        registration.front != Empty ? &cells[registration.front].snapshot : nullptr;
    auto result = std::make_unique<AnalysisReader::Impl>(
        shared_from_this(), channel, initial, features, std::move(lifetime));
    channels[channel].leased = true;
    return AnalysisReader(std::move(result));
}
AnalysisReader FrameExchange::compatibilityReader()
{
    std::lock_guard<std::mutex> guard(registrationMutex);
    constexpr auto channel = Channels - 1;
    if (!compatibility || channels[channel].leased)
        throw std::length_error("Compatibility reader unavailable");
    return makeReader(channel);
}
std::optional<AppliedConfiguration> FrameExchange::appliedConfiguration()
{
    std::lock_guard<std::mutex> guard(registrationMutex);
    poll(registration);
    if (registration.front == Empty)
        return std::nullopt;
    return cells[registration.front].snapshot.applied;
}
void FrameExchange::release(Subscription &subscription) noexcept
{
    releaseCell(subscription.front);
    std::lock_guard<std::mutex> guard(registrationMutex);
    channels[subscription.channel].leased = false;
}
bool FrameExchange::publish(const AnalysisSnapshot &source)
{
    std::uint32_t index = Empty;
    const auto channelCount = compatibility ? Channels : Channels - 1;
    const auto cellCount = 2 * channelCount + 2;
    for (std::uint32_t i = 0; i < cellCount; ++i) {
        std::uint32_t empty = 0;
        if (cells[i].references.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) {
            index = i;
            break;
        }
    }
    assert(index != Empty);
    if (index == Empty)
        return false;
    auto &snapshot = cells[index].snapshot;
    try {
        snapshot.heights.assign(source.heights.begin(), source.heights.begin() + source.bands);
        snapshot.frequencies.assign(source.frequencies.begin(),
                                    source.frequencies.begin() + source.bands);
        snapshot.events.assign(source.events.begin(), source.events.begin() + source.eventCount);
    } catch (...) {
        releaseCell(index);
        throw;
    }
    releaseMetadata(snapshot.metadata);
    static_cast<AnalysisSnapshotHeader &>(snapshot) = source;
    snapshot.sequence = ++sequence;
    snapshot.metadata = activeMetadata;
    if (activeMetadata != NoMetadata)
        ++metadata[activeMetadata].references;
    for (std::size_t i = 0; i < channelCount; ++i) {
        auto &channel = channels[i];
        cells[index].references.fetch_add(1, std::memory_order_relaxed);
        releaseCell(channel.mailbox.exchange(index | Dirty, std::memory_order_acq_rel) & Empty);
    }
    releaseCell(index);
    return true;
}
void FrameExchange::releaseMetadata(std::uint32_t index) noexcept
{
    if (index != NoMetadata) {
        assert(metadata[index].references > 0);
        --metadata[index].references;
    }
}
void FrameExchange::setDescriptor(const InputDescriptor &descriptor)
{
    for (auto &cell : cells)
        if (cell.references.load(std::memory_order_acquire) == 0) {
            releaseMetadata(cell.snapshot.metadata);
            cell.snapshot.metadata = NoMetadata;
        }
    for (std::uint32_t i = 0; i < metadata.size(); ++i)
        if (metadata[i].references == 0 && i != activeMetadata)
            metadata[i].value.reset();
    auto candidate = std::make_unique<InputDescriptor>(descriptor);
    for (std::uint32_t i = 0; i < metadata.size(); ++i)
        if (metadata[i].references == 0 && i != activeMetadata) {
            metadata[i].value = std::move(candidate);
            activeMetadata = i;
            return;
        }
    throw std::length_error("Input metadata capacity invariant failed");
}
const InputDescriptor *
FrameExchange::descriptor(const AnalysisSnapshotHeader &snapshot) const noexcept
{
    return snapshot.metadata == NoMetadata ? nullptr : metadata[snapshot.metadata].value.get();
}
} // namespace spectrum::detail
