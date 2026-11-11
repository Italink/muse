#include "SpectralNovelty.h"
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

int main()
{
    constexpr double dt = 0.005;
    SpectralNovelty<4> steady, scaled, changed, silent;
    const std::array<double, 4> noteA{1, 0, 0, 0}, noteB{0, 1, 0, 0}, zero{};
    for (int frame = 0; frame < 200; ++frame) {
        const double amplitude = std::pow(10.0, 2 * std::sin(frame * .03));
        auto input = noteA;
        for (auto& x : input) x *= amplitude * amplitude;
        require(steady.process(input, 4, dt).change < 1e-12, "Level-only change became spectral novelty");
        require(silent.process(zero, 4, dt).strength == 0, "Silence generated novelty");
        changed.process(noteA, 4, dt);
    }
    const auto switchFrame = changed.process(noteB, 4, dt);
    require(switchFrame.change > .99 && switchFrame.strength > .99, "Equal-energy pitch change was missed");
    for (int frame = 0; frame < 500; ++frame) changed.process(noteB, 4, dt);
    require(changed.process(noteB, 4, dt).strength == 0, "Sustained note did not settle");
    SpectralNovelty<4> original;
    double largestDifference = 0;
    for (int frame = 0; frame < 600; ++frame) {
        const std::array<double, 4> input{.2 + .19 * std::sin(frame * .1),
            .3 + .2 * std::sin(frame * .017), frame % 79 < 4 ? .9 : .02, .05};
        auto attenuated = input;
        for (auto& x : attenuated) x *= 1e-6;
        const auto a = original.process(input, 4, dt), b = scaled.process(attenuated, 4, dt);
        largestDifference = std::max({largestDifference, std::abs(a.change - b.change), std::abs(a.strength - b.strength)});
    }
    require(largestDifference < 1e-11, "Gain scaling changed spectral novelty");
    std::cout << "{\"level_only_change\":0,\"silence_strength\":0,\"equal_energy_switch_change\":"
        << switchFrame.change << ",\"gain_scaling_max_difference\":" << largestDifference << "}\n";
}
