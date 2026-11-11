#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

template<std::size_t Capacity, int MaxChannels = 8>
class CausalToneBank {
public:
    static constexpr int HistorySize = 8192;
    using Bands = std::array<double, Capacity>;
    struct Frame { Bands fixed{}, variable{}, covered{}, continuous{}; };

    CausalToneBank(int sampleRate, int fixedSize, int hopSize, int bandCount, double low, double high, bool logarithmic)
        : rate(sampleRate), count(std::clamp(bandCount, 1, int(Capacity)))
    {
        for (auto& channel : history) channel.resize(HistorySize);
        const int minimumSize = std::clamp(2 * hopSize, 4, HistorySize);
        const auto edge = [&](int index) {
            const double x = double(index) / count;
            return logarithmic ? low * std::pow(high / low, x) : low + (high - low) * x;
        };
        for (int i = 0; i < count; ++i) {
            const double first = edge(i), last = edge(i + 1);
            const double frequency = logarithmic ? std::sqrt(first * last) : (first + last) * .5;
            const double omega = 2 * Pi * frequency / rate;
            for (int variant = 0; variant < 3; ++variant) {
                auto& band = filters[variant][i];
                const double bandwidth = last - first + double(rate) / HistorySize;
                const int variableSize = std::clamp(int(rate / bandwidth), variant == 1 ? 4 : minimumSize, HistorySize);
                const int size = variant == 0 ? std::clamp(fixedSize, minimumSize, HistorySize) : variableSize;
                band.cosine = std::cos(omega); band.sine = std::sin(omega);
                band.window.resize(size);
                for (int n = 0; n < size; ++n) {
                    band.window[n] = .5 - .5 * std::cos(2 * Pi * n / (size - 1));
                    band.windowSum += band.window[n];
                }
            }
            const double center = (filters[2][i].window.size() - 1) * .5;
            resonators[i].decay = center / (center + 2);
        }
    }

    void pushFrame(const float* frame, int channels)
    {
        for (int ch = 0; ch < std::min(channels, MaxChannels); ++ch) {
            const double sample = std::isfinite(frame[ch]) ? std::clamp(frame[ch], -1.0f, 1.0f) : 0;
            history[ch][write] = float(sample);
            for (int i = 0; i < count; ++i) {
                const auto& band = filters[0][i];
                auto& resonator = resonators[i];
                double inputReal = sample, inputImaginary = 0;
                for (auto& state : resonator.states[ch]) {
                    const double nextReal = resonator.decay * (state.real * band.cosine - state.imaginary * band.sine) +
                        (1 - resonator.decay) * inputReal;
                    const double nextImaginary = resonator.decay * (state.real * band.sine + state.imaginary * band.cosine) +
                        (1 - resonator.decay) * inputImaginary;
                    state = {nextReal, nextImaginary};
                    inputReal = nextReal; inputImaginary = nextImaginary;
                }
            }
        }
        write = (write + 1) % HistorySize;
    }

    Frame analyse(int channels) const
    {
        Frame result;
        channels = std::clamp(channels, 1, MaxChannels);
        for (int variant = 0; variant < 3; ++variant)
            for (int i = 0; i < count; ++i) {
                const auto& band = filters[variant][i];
                const int size = int(band.window.size());
                double power = 0;
                for (int ch = 0; ch < channels; ++ch) {
                    double first = 0, second = 0;
                    int index = (write + HistorySize - size) % HistorySize;
                    for (int n = 0; n < size; ++n) {
                        const double next = history[ch][index] * band.window[n] + 2 * band.cosine * first - second;
                        second = first; first = next;
                        if (++index == HistorySize) index = 0;
                    }
                    const double real = first - second * band.cosine, imaginary = second * band.sine;
                    power += (real * real + imaginary * imaginary) / (band.windowSum * band.windowSum * channels);
                }
                (variant == 0 ? result.fixed : variant == 1 ? result.variable : result.covered)[i] = std::sqrt(2 * power);
            }
        for (int i = 0; i < count; ++i) {
            double power = 0;
            for (int ch = 0; ch < channels; ++ch) {
                const auto& state = resonators[i].states[ch].back();
                power += (state.real * state.real + state.imaginary * state.imaginary) / channels;
            }
            result.continuous[i] = std::sqrt(2 * power);
        }
        return result;
    }

    int windowSamples(int band, bool variable) const
    { return int(filters[variable ? 1 : 0][band].window.size()); }

    int coveredWindowSamples(int band) const
    { return int(filters[2][band].window.size()); }

    double resonatorDelaySamples(int band) const
    { const double r = resonators[band].decay; return 2 * r / (1 - r); }

private:
    static constexpr double Pi = 3.14159265358979323846;
    struct Filter { std::vector<double> window; double windowSum = 0, cosine = 0, sine = 0; };
    struct Complex { double real = 0, imaginary = 0; };
    struct Resonator { double decay = 0; std::array<std::array<Complex, 2>, MaxChannels> states{}; };
    int rate, count, write = 0;
    std::array<std::vector<float>, MaxChannels> history;
    std::array<std::array<Filter, Capacity>, 3> filters;
    std::array<Resonator, Capacity> resonators;
};
