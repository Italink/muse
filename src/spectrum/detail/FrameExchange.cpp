#include "FrameExchange.h"
#include "SessionAccess.h"
#include <algorithm>
#include <cassert>
#include <stdexcept>
#include <utility>

namespace spectrum {
struct AnalysisReader::Impl {
    std::shared_ptr<detail::FrameExchange> exchange;
    detail::FrameExchange::Subscription subscription;
    AnalysisFrame frame;
    std::uint64_t consumed = 0, stream = 0;
    unsigned sourceGeneration = 0;

    Impl(std::shared_ptr<detail::FrameExchange> owner, std::size_t channel, const detail::AnalysisSnapshot* initial)
        : exchange(std::move(owner)) {
        subscription.channel = channel;
        frame.spectrum.heights.reserve(AnalysisConfig::MaxBandCount);
        frame.spectrum.frequenciesHz.reserve(AnalysisConfig::MaxBandCount);
        frame.events.reserve(AudioAnalyzer::EventHistoryCapacity);
        if (initial) {
            subscription.sequence = initial->sequence;
            populate(*initial);
            consumed = initial->eventWatermark; stream = initial->clock.streamId;
            frame.events.clear(); frame.eventsDropped = 0; frame.streamChanged = false;
        }
    }
    ~Impl() { exchange->release(subscription); }
    void populate(const detail::AnalysisSnapshot& source) {
        frame.clock = source.clock; frame.config = source.config;
        frame.input.state = source.input.state; frame.input.kind = source.input.kind;
        frame.input.format = source.input.format; frame.input.formatReady = source.input.formatReady;
        frame.playback = source.playback; sourceGeneration = source.sourceGeneration;
        if (const auto* metadata = exchange->descriptor(source)) {
            frame.input.name = metadata->name; frame.input.deviceId = metadata->deviceId;
            if (source.input.kind == InputKind::SystemOutput) frame.input.outputDeviceId = metadata->deviceId;
            else frame.input.outputDeviceId.clear();
            frame.input.error = metadata->error;
        } else { frame.input.name.clear(); frame.input.deviceId.clear(); frame.input.outputDeviceId.clear(); frame.input.error.reset(); }
        frame.level = source.level; frame.rhythm = source.rhythm;
        auto& spectrum = frame.spectrum;
        spectrum.ready = source.spectrumReady;
        spectrum.heights.assign(source.heights.begin(), source.heights.begin() + source.bands);
        spectrum.frequenciesHz.assign(source.frequencies.begin(), source.frequencies.begin() + source.bands);
        spectrum.autoGainDb = source.autoGainDb; spectrum.shortestWindowMs = source.shortestWindowMs;
        spectrum.longestWindowMs = source.longestWindowMs; spectrum.processingMilliseconds = source.processingMilliseconds;
        frame.events.clear(); frame.eventsDropped = 0;
        frame.streamChanged = source.clock.streamId != stream;
        const auto first = source.eventCount ? source.events[0].sequence : source.eventWatermark + 1;
        if (consumed + 1 < first) frame.eventsDropped = first - consumed - 1;
        for (std::size_t i = 0; i < source.eventCount; ++i)
            if (source.events[i].sequence > consumed) frame.events.push_back(source.events[i].event);
        consumed = source.eventWatermark; stream = source.clock.streamId;
    }
    const AnalysisFrame& read() {
        if (const auto* source = exchange->poll(subscription)) populate(*source);
        else { frame.events.clear(); frame.eventsDropped = 0; frame.streamChanged = false; }
        if (exchange->isClosed()) frame.input.state = InputState::Closed;
        return frame;
    }
};
AnalysisReader::AnalysisReader(std::unique_ptr<Impl> value) : impl(std::move(value)) {}
AnalysisReader::~AnalysisReader() = default;
AnalysisReader::AnalysisReader(AnalysisReader&&) noexcept = default;
AnalysisReader& AnalysisReader::operator=(AnalysisReader&&) noexcept = default;
const AnalysisFrame& AnalysisReader::read() {
    if (!impl) throw std::logic_error("Cannot read a moved-from AnalysisReader");
    return impl->read();
}
unsigned detail::SessionAccess::sourceGeneration(const AnalysisReader& reader) noexcept {
    return reader.impl ? reader.impl->sourceGeneration : 0;
}
}

namespace spectrum::detail {
static_assert(std::atomic<std::uint32_t>::is_always_lock_free, "Frame ownership requires lock-free words");
void FrameExchange::releaseCell(std::uint32_t index) noexcept {
    if (index != Empty) {
        const auto before = cells[index].references.fetch_sub(1, std::memory_order_acq_rel);
        assert(before > 0); (void)before;
    }
}
FrameExchange::~FrameExchange() {
    releaseCell(registration.front);
    for (auto& channel : channels) releaseCell(channel.mailbox.load() & Empty);
}
const AnalysisSnapshot* FrameExchange::poll(Subscription& subscription) noexcept {
    auto& mailbox = channels[subscription.channel].mailbox;
    if ((mailbox.load(std::memory_order_acquire) & Dirty) == 0) return nullptr;
    subscription.front = mailbox.exchange(subscription.front, std::memory_order_acq_rel) & Empty;
    assert(subscription.front != Empty);
    const auto& snapshot = cells[subscription.front].snapshot;
    if (snapshot.sequence <= subscription.sequence) return nullptr;
    subscription.sequence = snapshot.sequence;
    return &snapshot;
}
AnalysisReader FrameExchange::reader() {
    std::lock_guard<std::mutex> guard(registrationMutex);
    for (std::size_t i = 1; i <= AudioAnalyzer::ReaderCapacity; ++i)
        if (!channels[i].leased) return makeReader(i);
    throw std::length_error("SpectrumEngine reader capacity (16) exceeded");
}
AnalysisReader FrameExchange::makeReader(std::size_t channel) {
    poll(registration);
    const auto* initial = registration.front != Empty ? &cells[registration.front].snapshot : nullptr;
    auto result = std::make_unique<AnalysisReader::Impl>(shared_from_this(), channel, initial);
    channels[channel].leased = true;
    return AnalysisReader(std::move(result));
}
AnalysisReader FrameExchange::compatibilityReader() {
    std::lock_guard<std::mutex> guard(registrationMutex);
    constexpr auto channel = Channels - 1;
    if (!compatibility || channels[channel].leased) throw std::length_error("Compatibility reader unavailable");
    return makeReader(channel);
}
std::optional<AppliedConfiguration> FrameExchange::appliedConfiguration() {
    std::lock_guard<std::mutex> guard(registrationMutex);
    poll(registration);
    if (registration.front == Empty) return std::nullopt;
    return cells[registration.front].snapshot.applied;
}
void FrameExchange::release(Subscription& subscription) noexcept {
    releaseCell(subscription.front);
    std::lock_guard<std::mutex> guard(registrationMutex);
    channels[subscription.channel].leased = false;
}
bool FrameExchange::publish(const AnalysisSnapshot& source) noexcept {
    std::uint32_t index = Empty;
    const auto channelCount = compatibility ? Channels : Channels - 1;
    const auto cellCount = 2 * channelCount + 2;
    for (std::uint32_t i = 0; i < cellCount; ++i) {
        std::uint32_t empty = 0;
        if (cells[i].references.compare_exchange_strong(empty, 1, std::memory_order_acq_rel)) { index = i; break; }
    }
    assert(index != Empty);
    if (index == Empty) return false;
    auto& snapshot = cells[index].snapshot;
    releaseMetadata(snapshot.metadata);
    snapshot = source; snapshot.sequence = ++sequence; snapshot.metadata = activeMetadata;
    if (activeMetadata != NoMetadata) ++metadata[activeMetadata].references;
    for (std::size_t i = 0; i < channelCount; ++i) {
        auto& channel = channels[i];
        cells[index].references.fetch_add(1, std::memory_order_relaxed);
        releaseCell(channel.mailbox.exchange(index | Dirty, std::memory_order_acq_rel) & Empty);
    }
    releaseCell(index);
    return true;
}
void FrameExchange::releaseMetadata(std::uint32_t index) noexcept {
    if (index != NoMetadata) { assert(metadata[index].references > 0); --metadata[index].references; }
}
void FrameExchange::setDescriptor(const InputDescriptor& descriptor) {
    for (auto& cell : cells) if (cell.references.load(std::memory_order_acquire) == 0) {
        releaseMetadata(cell.snapshot.metadata); cell.snapshot.metadata = NoMetadata;
    }
    for (std::uint32_t i = 0; i < metadata.size(); ++i)
        if (metadata[i].references == 0 && i != activeMetadata) metadata[i].value.reset();
    auto candidate = std::make_unique<InputDescriptor>(descriptor);
    for (std::uint32_t i = 0; i < metadata.size(); ++i) if (metadata[i].references == 0 && i != activeMetadata) {
        metadata[i].value = std::move(candidate); activeMetadata = i; return;
    }
    throw std::length_error("Input metadata capacity invariant failed");
}
const InputDescriptor* FrameExchange::descriptor(const AnalysisSnapshot& snapshot) const noexcept {
    return snapshot.metadata == NoMetadata ? nullptr : metadata[snapshot.metadata].value.get();
}
}
