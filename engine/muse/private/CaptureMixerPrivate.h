#pragma once

#include <spectrum/Pcm.h>
#include <array>
#include <cstdint>
#include <vector>

namespace spectrum::detail {
struct CaptureLayout {
    AudioFormat format;
    std::uint32_t speakerMask = 0;
};

struct CapturePacketTime {
    std::uint64_t devicePosition;
    std::int64_t timestamp100ns;
    bool discontinuity;
};

enum class CaptureEndpoint { Output, Input };

class CaptureMixer {
public:
    static constexpr std::int64_t TicksPerSecond = 10'000'000;
    static constexpr int Channels = 2;

    CaptureMixer(CaptureLayout output, CaptureLayout input, int rate, std::int64_t origin100ns);
    void push(CaptureEndpoint endpoint,
              const float *samples,
              std::size_t frames,
              CapturePacketTime time,
              std::int64_t receivedAt);
    bool skipBacklog(std::int64_t deadline) noexcept;
    bool read(float *stereo, std::size_t frames, std::int64_t deadline) noexcept;

private:
    using Stereo = std::array<float, Channels>;
    struct Track {
        struct Slot {
            std::int64_t frame = -1;
            Stereo sample{};
        };
        std::vector<Slot> timeline;
        std::array<Stereo, PcmBlock::MaxChannels> weights{};
        int channels;
        double step;
        bool received = false, timed = false;
        std::uint64_t nextDeviceFrame = 0;
        double packetEnd = 0, lastPosition = 0;
        Stereo lastSample{};

        Track(CaptureLayout layout, int rate);
        Stereo stereo(const float *samples) const noexcept;
        void store(std::int64_t frame, const Stereo &sample) noexcept;
        Stereo sampleAt(std::int64_t frame) const noexcept;
    };

    double framePosition(std::int64_t time) const noexcept;

    int rate;
    std::int64_t origin, nextFrame = 0;
    Track output, input;
};
} // namespace spectrum::detail
