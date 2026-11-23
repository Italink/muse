#include "StreamingResamplerPrivate.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>
#if defined(_M_X64) || defined(__SSE2__)
#    include <emmintrin.h>
#endif

namespace spectrum::stems {
void StreamingResampler::reset(int inputRate, int outputRate)
{
    if (inputRate < 8000 || inputRate > 192000 || outputRate < 8000 || outputRate > 192000)
        throw std::invalid_argument("Unsupported resampling rate");
    inputRate_ = inputRate;
    outputRate_ = outputRate;
    inputFrames_ = outputFrames_ = 0;
    baseFrame_ = -Radius;
    input_.clear();
    if (inputRate == outputRate)
        return;
    input_.reserve(512);
    input_.appendZeros(Radius);
    if (coefficientInputRate_ == inputRate && coefficientOutputRate_ == outputRate)
        return;
    constexpr double pi = 3.14159265358979323846;
    const double cutoff = .94 * std::min(1., double(outputRate) / inputRate);
    for (int phase = 0; phase < Phases; ++phase) {
        double sum = 0;
        for (int tap = 0; tap < Taps; ++tap) {
            const double x = tap - Radius + 1 - double(phase) / Phases;
            const double window =
                .42 + .5 * std::cos(pi * x / Radius) + .08 * std::cos(2 * pi * x / Radius);
            const double sinc = std::abs(x) < 1e-12 ? cutoff : std::sin(pi * cutoff * x) / (pi * x);
            const auto value = std::abs(x) <= Radius ? window * sinc : 0;
            coefficients_[phase][tap] = float(value);
            sum += value;
        }
        for (auto &value : coefficients_[phase])
            value = float(value / sum);
    }
    coefficientInputRate_ = inputRate;
    coefficientOutputRate_ = outputRate;
}

void StreamingResampler::push(const float *stereo,
                              std::size_t frames,
                              std::vector<float> &destination)
{
    if (inputRate_ == outputRate_) {
        destination.insert(destination.end(), stereo, stereo + frames * 2);
        inputFrames_ += frames;
        outputFrames_ += frames;
        return;
    }
    input_.append(stereo, frames);
    inputFrames_ += frames;
    const auto totalOutput =
        inputFrames_ > Radius
            ? ((inputFrames_ - Radius) * outputRate_ + inputRate_ - 1) / inputRate_
            : 0;
    const auto firstOutput = destination.size();
    destination.resize(firstOutput + std::size_t(totalOutput - outputFrames_) * 2);
    auto *output = destination.data() + firstOutput;
    while (outputFrames_ < totalOutput) {
        const std::uint64_t numerator = outputFrames_ * std::uint64_t(inputRate_);
        const auto center = std::int64_t(numerator / outputRate_);
        const auto phase = std::size_t((numerator % outputRate_) * Phases / outputRate_);
        const auto *input = input_.data() + std::size_t(center - Radius + 1 - baseFrame_) * 2;
#if defined(_M_X64) || defined(__SSE2__)
        auto sum = _mm_setzero_pd();
        for (int tap = 0; tap < Taps; ++tap) {
            const auto product =
                _mm_mul_ps(_mm_loadu_ps(input + tap * 2), _mm_set1_ps(coefficients_[phase][tap]));
            sum = _mm_add_pd(sum, _mm_cvtps_pd(product));
        }
        double stereoSum[2];
        _mm_storeu_pd(stereoSum, sum);
        *output++ = float(stereoSum[0]);
        *output++ = float(stereoSum[1]);
#else
        double left = 0, right = 0;
        for (int tap = 0; tap < Taps; ++tap) {
            left += input[tap * 2] * coefficients_[phase][tap];
            right += input[tap * 2 + 1] * coefficients_[phase][tap];
        }
        *output++ = float(left);
        *output++ = float(right);
#endif
        ++outputFrames_;
    }
    const auto next = outputFrames_ * std::uint64_t(inputRate_) / outputRate_;
    const auto keepFrom = std::int64_t(next) - Radius;
    input_.discard(std::size_t(keepFrom - baseFrame_));
    baseFrame_ = keepFrom;
}

double StreamingResampler::delaySeconds() const noexcept
{
    return inputRate_ == outputRate_ ? 0 : double(Radius) / inputRate_;
}
} // namespace spectrum::stems
