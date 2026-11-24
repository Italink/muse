#include <muse/private/CaptureMixerPrivate.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
using spectrum::detail::CaptureEndpoint;
using spectrum::detail::CaptureMixer;
constexpr int rate = 48000;
constexpr auto origin = 5 * CaptureMixer::TicksPerSecond;

void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}

void alignsDifferentRatesAndFillsGaps()
{
    CaptureMixer mixer({{rate, 2}}, {{16000, 1}}, rate, origin);
    std::array<float, 960 * 2> output;
    for (std::size_t i = 0; i < output.size(); i += 2) {
        output[i] = 0.6f;
        output[i + 1] = -0.2f;
    }
    std::array<float, 640> input;
    for (std::size_t i = 0; i < input.size(); ++i)
        input[i] = float(i) / 1000.0f;
    mixer.push(CaptureEndpoint::Output, output.data(), 960, {1000, origin, false}, origin + 200'000);
    mixer.push(CaptureEndpoint::Input,
               input.data(),
               input.size(),
               {500, origin + 100'000, false},
               origin + 500'000);
    mixer.push(CaptureEndpoint::Output,
               output.data(),
               960,
               {3000, origin + 400'000, true},
               origin + 600'000);

    std::array<float, 2880 * 2> stereo;
    require(!mixer.read(stereo.data(), 2880, origin + 599'999), "Mixed clock ran ahead of its deadline");
    require(mixer.read(stereo.data(), 2880, origin + 600'000), "Mixed clock did not emit both sources");
    const auto expect = [&](std::size_t frame, float left, float right, const char *message) {
        require(std::abs(stereo[2 * frame] - left) < 1e-5f &&
                    std::abs(stereo[2 * frame + 1] - right) < 1e-5f,
                message);
    };
    expect(100, .3f, -.1f, "Input started before its timestamp or output stereo was lost");
    expect(721, .3f + .241f / 6, -.1f + .241f / 6, "Both sources did not reach interpolated stereo");
    expect(1500, .17f, .17f, "Input did not continue during a loopback gap");
    expect(2010, .555f, .155f, "Resumed output did not align to the continuing input");
    expect(2500, .3f, -.1f, "Output did not continue after input stopped");

    const auto later = origin + CaptureMixer::TicksPerSecond;
    require(mixer.skipBacklog(later), "A stalled mixer did not skip stale time");
    require(mixer.read(stereo.data(), 480, later + 100'000), "Silent mix did not advance");
    require(std::all_of(stereo.begin(), stereo.begin() + 960, [](float sample) { return sample == 0; }),
            "Expired packets leaked into the mix");
}

void followsDeviceClockDrift()
{
    CaptureMixer mixer({{rate, 2}}, {{44100, 1}}, rate, origin);
    constexpr int actualRate = 44188;
    constexpr int packetFrames = 441;
    constexpr int stepPacket = 350;
    std::array<float, packetFrames> input;
    std::array<float, 480 * 2> mixed;
    std::int64_t nextFrame = 0;
    std::int64_t transition = -1;
    for (int packet = 0; packet < stepPacket + 10; ++packet) {
        const auto position = std::uint64_t(packet) * packetFrames;
        const auto timestamp = origin + std::int64_t(position) * CaptureMixer::TicksPerSecond / actualRate;
        input.fill(packet >= stepPacket ? .8f : .2f);
        mixer.push(CaptureEndpoint::Input,
                   input.data(),
                   input.size(),
                   {position, packet == stepPacket ? 0 : timestamp, false},
                   timestamp + 100'000);
        while (mixer.read(mixed.data(), 480, timestamp - 200'000)) {
            if (transition < 0) {
                for (int i = 0; i < 480; ++i) {
                    if (mixed[2 * i] > .25f) {
                        transition = nextFrame + i;
                        break;
                    }
                }
            }
            nextFrame += 480;
        }
    }
    const auto expected = std::int64_t(stepPacket) * packetFrames * rate / actualRate;
    require(std::abs(transition - expected) < 48,
            "Device clock drift or one missing timestamp moved input by over 1 ms");
}
} // namespace

int main()
{
    try {
        alignsDifferentRatesAndFillsGaps();
        followsDeviceClockDrift();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
