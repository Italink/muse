#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>

template<std::size_t Capacity>
class BandActivity {
public:
    using Bands = std::array<double, Capacity>;
    struct Frame { Bands residual{}; double relativeEnergy = 0; };

    static double sourceTimeConstant(double alpha)
    { return -1.0 / (60.0 * std::log1p(-alpha)); }

    Frame process(const Bands& amplitude, int count, double dt)
    {
        count = std::clamp(count, 1, int(Capacity));
        const double riseDecay = std::exp(-dt / sourceTimeConstant(0.01));
        const double fallDecay = std::exp(-dt / sourceTimeConstant(0.99));
        Frame frame;
        double inputPower = 0, residualPower = 0;
        for (int i = 0; i < count; ++i) {
            const double input = std::max(0.0, amplitude[i]);
            const double decay = input > background[i] ? riseDecay : fallDecay;
            background[i] = input + (background[i] - input) * decay;
            frame.residual[i] = std::max(0.0, input - background[i]);
            inputPower += input * input;
            residualPower += frame.residual[i] * frame.residual[i];
        }
        frame.relativeEnergy = std::sqrt(residualPower / std::max(inputPower, 1e-20));
        return frame;
    }

private:
    Bands background{};
};
