#include "BandActivity.h"
#include <iomanip>
#include <iostream>
#include <stdexcept>

void require(bool condition, const char* message)
{ if (!condition) throw std::runtime_error(message); }

int main()
{
    using Detector = BandActivity<4>;
    Detector reference, added, scaled;
    double gainError = 0, localityError = 0;
    for (int i = 0; i < 5000; ++i) {
        const double pulse = i % 100 < 30 ? 0.2 : 0.0;
        const Detector::Bands input{.3, pulse, .05 + .04 * std::sin(i * .007), 0};
        auto other = input, quieter = input;
        other[3] = i % 170 < 20 ? .6 : 0;
        for (auto& x : quieter) x *= .001;
        const auto a = reference.process(input, 4, .005);
        const auto b = added.process(other, 4, .005);
        const auto c = scaled.process(quieter, 4, .005);
        for (int band = 0; band < 4; ++band) {
            require(a.residual[band] >= 0 && a.residual[band] <= input[band], "Activity exceeded input amplitude");
            gainError = std::max(gainError, std::abs(a.residual[band] - c.residual[band] * 1000));
            if (band != 3) localityError = std::max(localityError, std::abs(a.residual[band] - b.residual[band]));
        }
    }
    require(gainError < 1e-12, "Gain scaling broke residual amplitude scaling");
    require(localityError == 0, "A new band changed unrelated band activity");
    Detector fine, coarse, steady;
    Detector::Bands constant{.2, .4, .6, .8};
    Detector::Frame end;
    for (int i = 0; i < 100; ++i) end = fine.process(constant, 4, .005);
    const auto single = coarse.process(constant, 4, .5);
    double splitError = 0;
    for (int band = 0; band < 4; ++band) splitError = std::max(splitError, std::abs(end.residual[band] - single.residual[band]));
    require(splitError < 1e-12, "Constant-target time subdivision changed background state");
    for (int i = 0; i < 5000; ++i) end = steady.process(constant, 4, .005);
    require(end.relativeEnergy < 1e-6, "Sustained activity did not settle");
    const auto silence = steady.process({}, 4, .005);
    require(silence.relativeEnergy == 0, "Silence generated activity");
    std::cout << std::setprecision(12) << "{\"gain_scaling_error\":" << gainError
        << ",\"unrelated_band_error\":" << localityError << ",\"time_subdivision_error\":" << splitError
        << ",\"steady_relative_activity\":" << end.relativeEnergy << "}\n";
}
