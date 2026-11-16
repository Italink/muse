#include "StreamingResampler.h"
#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace spectrum::stems {
void StreamingResampler::reset(int inputRate, int outputRate)
{
    if (inputRate < 8000 || inputRate > 192000 || outputRate < 8000 || outputRate > 192000)
        throw std::invalid_argument("Unsupported resampling rate");
    inputRate_ = inputRate; outputRate_ = outputRate;
    inputFrames_ = outputFrames_ = baseFrame_ = 0; input_.clear();
    if (inputRate == outputRate) return;
    constexpr double pi = 3.14159265358979323846;
    const double cutoff = .94 * std::min(1., double(outputRate) / inputRate);
    for (int phase = 0; phase < Phases; ++phase) {
        double sum = 0;
        for (int tap = 0; tap < Taps; ++tap) {
            const double x = tap - Radius + 1 - double(phase) / Phases;
            const double window = .42 + .5 * std::cos(pi * x / Radius) + .08 * std::cos(2 * pi * x / Radius);
            const double sinc = std::abs(x) < 1e-12 ? cutoff : std::sin(pi * cutoff * x) / (pi * x);
            const auto value = std::abs(x) <= Radius ? window * sinc : 0;
            coefficients_[phase][tap] = float(value); sum += value;
        }
        for (auto& value : coefficients_[phase]) value = float(value / sum);
    }
}

void StreamingResampler::push(const float* stereo, std::size_t frames, std::vector<float>& destination)
{
    if (inputRate_ == outputRate_) {
        destination.insert(destination.end(), stereo, stereo + frames * 2);
        inputFrames_ += frames; outputFrames_ += frames; return;
    }
    input_.insert(input_.end(), stereo, stereo + frames * 2); inputFrames_ += frames;
    while (true) {
        const std::uint64_t numerator = outputFrames_ * std::uint64_t(inputRate_);
        const auto center = std::int64_t(numerator / outputRate_);
        if (center + Radius >= std::int64_t(inputFrames_)) break;
        const auto phase = std::size_t((numerator % outputRate_) * Phases / outputRate_);
        double left = 0, right = 0;
        for (int tap = 0; tap < Taps; ++tap) {
            const auto position = center + tap - Radius + 1;
            if (position < 0) continue;
            const auto index = std::size_t(position - std::int64_t(baseFrame_)) * 2;
            left += input_[index] * coefficients_[phase][tap];
            right += input_[index + 1] * coefficients_[phase][tap];
        }
        destination.push_back(float(left)); destination.push_back(float(right)); ++outputFrames_;
    }
    const auto next = outputFrames_ * std::uint64_t(inputRate_) / outputRate_;
    const auto keepFrom = next > Radius ? next - Radius : 0;
    if (keepFrom > baseFrame_ + 4096) {
        const auto count = std::size_t(keepFrom - baseFrame_) * 2;
        input_.erase(input_.begin(), input_.begin() + count); baseFrame_ = keepFrom;
    }
}

double StreamingResampler::delaySeconds() const noexcept
{
    return inputRate_ == outputRate_ ? 0 : double(Radius) / inputRate_;
}
}
