#pragma once
#include <spectrum/Realtime.h>
#include <array>
#include <atomic>
#include <mutex>

namespace spectrum::detail {
constexpr std::uint32_t NoMetadata = ~std::uint32_t{0};
struct InputStatus {
    InputState state = InputState::WaitingForInput;
    InputKind kind = InputKind::Pcm;
    AudioFormat format{0, 0};
    bool formatReady = false;
};
struct InputDescriptor {
    std::string name;
    std::wstring outputDeviceId, inputDeviceId;
    std::optional<Error> error;
};
struct PublishedEvent {
    std::uint64_t sequence = 0;
    RhythmEvent event;
};
struct AnalysisSnapshotHeader {
    Feature readyFeatures = Feature::None;
    std::uint64_t processingEpoch = 0;
    bool typedEventTotals = false;
    bool approximate = false;
    std::array<std::uint64_t, 3> eventTotals{};
    std::uint64_t sequence = 0, eventWatermark = 0;
    AudioClock clock;
    FrameConfiguration config;
    std::optional<AppliedConfiguration> applied;
    InputStatus input;
    std::optional<PlaybackFrame> playback;
    std::uint32_t metadata = NoMetadata;
    unsigned sourceGeneration = 0;
    LevelFrame level;
    RhythmResult rhythm;
    bool spectrumReady = false;
    std::size_t bands = 0, eventCount = 0;
    double autoGainDb = 0, shortestWindowMs = 0, longestWindowMs = 0, processingMilliseconds = 0;
};
struct AnalysisSnapshot : AnalysisSnapshotHeader {
    std::array<double, AnalysisConfig::MaxBandCount> frequencies{}, heights{};
    std::array<PublishedEvent, AudioAnalyzer::EventHistoryCapacity> events;
};
struct PublishedAnalysisSnapshot : AnalysisSnapshotHeader {
    std::vector<double> frequencies, heights;
    std::vector<PublishedEvent> events;
};

class FrameExchange : public std::enable_shared_from_this<FrameExchange> {
public:
    static constexpr std::uint32_t Empty = 0x7fffffffu;
    struct Subscription {
        std::uint32_t front = Empty;
        std::uint64_t sequence = 0;
        std::size_t channel = 0;
    };
    explicit FrameExchange(bool compatibility = false, bool compact = false);
    ~FrameExchange();
    AnalysisReader reader(Feature features = Feature::All, std::shared_ptr<void> lifetime = {});
    AnalysisReader compatibilityReader();
    std::optional<AppliedConfiguration> appliedConfiguration();
    const PublishedAnalysisSnapshot *poll(Subscription &subscription) noexcept;
    void release(Subscription &subscription) noexcept;
    bool publish(const AnalysisSnapshot &snapshot);
    void setDescriptor(const InputDescriptor &descriptor);
    const InputDescriptor *descriptor(const AnalysisSnapshotHeader &snapshot) const noexcept;
    void close() noexcept
    {
        closed.store(true, std::memory_order_release);
    }
    bool isClosed() const noexcept
    {
        return closed.load(std::memory_order_acquire);
    }

private:
    static constexpr std::size_t Channels = AudioAnalyzer::ReaderCapacity + 2;
    static constexpr std::size_t Cells = 2 * Channels + 2;
    static constexpr std::uint32_t Dirty = 0x80000000u;
    struct alignas(64) Cell {
        std::atomic<std::uint32_t> references{0};
        alignas(64) PublishedAnalysisSnapshot snapshot;
    };
    struct alignas(64) Channel {
        std::atomic<std::uint32_t> mailbox{Empty};
        bool leased = false;
    };
    std::array<Cell, Cells> cells;
    std::array<Channel, Channels> channels;
    struct MetadataSlot {
        std::uint32_t references = 0;
        std::unique_ptr<InputDescriptor> value;
    };
    std::array<MetadataSlot, Cells + 2> metadata;
    std::uint32_t activeMetadata = NoMetadata;
    bool compatibility;
    std::mutex registrationMutex;
    Subscription registration;
    std::atomic<bool> closed{false};
    std::uint64_t sequence = 0;
    void releaseCell(std::uint32_t index) noexcept;
    void releaseMetadata(std::uint32_t index) noexcept;
    AnalysisReader makeReader(std::size_t channel,
                              Feature features = Feature::All,
                              std::shared_ptr<void> lifetime = {});
};
} // namespace spectrum::detail
