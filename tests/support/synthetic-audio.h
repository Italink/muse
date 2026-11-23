#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace test_audio {
constexpr double Pi = 3.14159265358979323846;
inline float sparse(std::uint64_t index, int rate)
{
    const double t = double(index) / rate;
    const double a = std::fmod(t, 1.4);
    const double note = std::array<double, 4>{220, 261.6256, 329.6276, 293.6648}[int(t / 1.4) % 4];
    const double env = (1 - std::exp(-a * 18)) * std::exp(-a * 2.7);
    return float(env *
                 (0.10 * std::sin(2 * Pi * note * t) + 0.045 * std::sin(2 * Pi * note * 2 * t) +
                  0.02 * std::sin(2 * Pi * note * 3 * t)));
}
inline float rock(std::uint64_t index, int rate)
{
    const double t = double(index) / rate;
    const std::uint32_t hash = static_cast<std::uint32_t>(index * 747796405u + 2891336453u);
    const double noise = double((hash ^ (hash >> 13)) & 65535) / 32768 - 1;
    const double period = .43;
    const double beat = std::fmod(t, period);
    const double snare = std::fmod(t + period, period * 2);
    const double hat = std::fmod(t, period / 2);
    const double kick = 0.48 * std::exp(-beat * 25) *
                        std::sin(2 * Pi * (48 * beat + 2.8 * (1 - std::exp(-beat * 30))));
    const double drum = 0.18 * std::exp(-snare * 30) * noise + 0.045 * std::exp(-hat * 100) * noise;
    const double note =
        std::array<double, 4>{110, 130.8128, 146.8324, 98}[int(t / (period * 4)) % 4];
    const double pluck = std::exp(-beat * 5);
    const double tone = std::sin(2 * Pi * note * t) + 0.5 * std::sin(2 * Pi * note * 1.5 * t) +
                        0.25 * std::sin(2 * Pi * note * 2 * t);
    const double musical = 0.07 * std::tanh(tone * 2.5) * pluck;
    const double section = t > 8 && t < 12 ? .32 : 1.0;
    return float(std::clamp(section * (kick + drum + musical), -1.0, 1.0));
}
} // namespace test_audio
