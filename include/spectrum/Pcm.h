#pragma once
#include "Realtime.h"
#include <array>
#include <chrono>

namespace spectrum {
namespace detail {
class PcmExchange;
}

struct PcmBlock {
    static constexpr std::size_t CapacityFrames = 256;
    static constexpr std::size_t MaxChannels = 8;
    AudioClock clock;
    AudioFormat format;
    std::size_t frames = 0;
    std::uint64_t droppedFrames = 0;
    std::array<float, CapacityFrames * MaxChannels> samples{};
};

class PcmReader {
public:
    ~PcmReader();
    PcmReader(PcmReader &&) noexcept;
    PcmReader &operator=(PcmReader &&) noexcept;
    PcmReader(const PcmReader &) = delete;
    PcmReader &operator=(const PcmReader &) = delete;
    bool read(PcmBlock &destination);
    bool closed() const noexcept;
    InputState state() const noexcept;
    std::uint64_t streamId() const noexcept;
    bool waitForData(std::chrono::milliseconds timeout) const;
    void interruptWait() const noexcept;

private:
    friend class detail::PcmExchange;
    struct Impl;
    explicit PcmReader(std::shared_ptr<detail::PcmExchange> exchange);
    std::unique_ptr<Impl> impl;
};
} // namespace spectrum
