#include "StreamingResamplerPrivate.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool valid, const char *text)
{
    if (!valid)
        throw std::runtime_error(text);
}
std::vector<float>
convert(const std::vector<float> &input, int sourceRate, int targetRate, std::size_t chunk)
{
    spectrum::stems::StreamingResampler resampler;
    resampler.reset(sourceRate, targetRate);
    std::vector<float> result;
    for (std::size_t first = 0; first < input.size() / 2; first += chunk)
        resampler.push(input.data() + first * 2, std::min(chunk, input.size() / 2 - first), result);
    return result;
}
std::vector<float> tone(int rate, double frequency)
{
    std::vector<float> result(rate * 2);
    for (int i = 0; i < rate; ++i)
        result[i * 2] = float(.5 * std::sin(6.283185307179586 * frequency * i / rate));
    return result;
}
double rms(const std::vector<float> &signal)
{
    double total = 0;
    const auto frames = signal.size() / 2;
    for (std::size_t i = 256; i < frames; ++i)
        total += double(signal[i * 2]) * signal[i * 2];
    return std::sqrt(total / (frames - 256));
}
} // namespace
int main()
{
    try {
        const auto original = tone(44100, 1000);
        require(convert(original, 44100, 44100, 251) == original,
                "Identity resampling modified samples");
        for (int rate : {8000, 32000, 48000, 96000, 192000}) {
            const auto input = tone(rate, 1000);
            const auto first = convert(input, rate, 44100, 256);
            require(first == convert(input, rate, 44100, 997),
                    "Chunk boundaries changed resampling output");
            require(std::abs(double(first.size() / 2) - (rate - 32.) * 44100 / rate) < 2,
                    "Resampler lost the sample clock");
            require(std::abs(rms(first) - std::sqrt(.125)) < .002, "Passband level changed");
            for (std::size_t i = 0; i < first.size() / 2; ++i)
                require(first[i * 2 + 1] == 0 && std::isfinite(first[i * 2]),
                        "Stereo leakage or non-finite samples");
        }
        const auto stopband = convert(tone(96000, 30000), 96000, 44100, 256);
        require(rms(stopband) < .001, "Ultrasonic input aliased into the audible band");
        std::vector<float> impulse(48000 * 2);
        impulse[1000 * 2] = 1;
        const auto output = convert(impulse, 48000, 44100, 256);
        std::size_t peak = 0;
        for (std::size_t i = 1; i < output.size() / 2; ++i)
            if (std::abs(output[i * 2]) > std::abs(output[peak * 2]))
                peak = i;
        require(std::abs(double(peak) - 1000. * 44100 / 48000) < 1,
                "Resampling shifted source timestamps");
        std::cout
            << "Streaming resampler: clock, chunks, stereo, passband and alias rejection passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
