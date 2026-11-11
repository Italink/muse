#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

template<std::size_t Capacity>
class SpectralNovelty {
public:
    struct Frame { double change = 0; double strength = 0; };

    Frame process(const std::array<double, Capacity>& power, int count, double dt)
    {
        count = std::clamp(count, 1, int(Capacity));
        double total = 0;
        for (int i = 0; i < count; ++i) total += std::max(0.0, power[i]);
        if (total < 1e-20) {
            ready = false;
            mean = deviation = 0;
            history.fill(0);
            return {};
        }
        std::array<double, Capacity> shape{};
        for (int i = 0; i < count; ++i) shape[i] = std::sqrt(std::max(0.0, power[i]) / total);
        if (!ready) { history = shape; ready = true; return {}; }
        double squaredChange = 0;
        const double historyDecay = std::exp(-dt / 0.032);
        for (int i = 0; i < count; ++i) {
            const double rise = std::max(0.0, shape[i] - history[i]);
            squaredChange += rise * rise;
            history[i] = shape[i] + (history[i] - shape[i]) * historyDecay;
        }
        const double change = std::sqrt(squaredChange);
        const double threshold = std::max(0.04, mean + 1.5 * deviation);
        const double strength = std::clamp((change - threshold) / std::max(0.04, 3 * deviation), 0.0, 1.0);
        const double adaptationDecay = std::exp(-dt / 0.45);
        const double residual = std::abs(change - mean);
        mean = change + (mean - change) * adaptationDecay;
        deviation = residual + (deviation - residual) * adaptationDecay;
        return {change, strength};
    }

private:
    std::array<double, Capacity> history{};
    double mean = 0, deviation = 0;
    bool ready = false;
};
