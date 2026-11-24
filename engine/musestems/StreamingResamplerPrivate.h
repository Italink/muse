#pragma once
#include "StereoRingBufferPrivate.h"
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spectrum::stems {

class StreamingResampler {
public:
    void reset(int inputRate, int outputRate);
    void push(const float *stereo, std::size_t frames, std::vector<float> &destination);
    double delaySeconds() const noexcept;

private:
    static constexpr int Radius = 32, Taps = 2 * Radius, Phases = 1024;
    int inputRate_ = 44100, outputRate_ = 44100;
    std::uint64_t inputFrames_ = 0, outputFrames_ = 0;
    std::int64_t baseFrame_ = -Radius;
    int coefficientInputRate_ = 0, coefficientOutputRate_ = 0;
    detail::StereoRingBuffer input_;
    std::array<std::array<float, Taps>, Phases> coefficients_{};
};
} // namespace spectrum::stems
