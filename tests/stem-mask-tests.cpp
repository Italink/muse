#include "../src/stems/StreamingMaskRouter.h"
#include <algorithm>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace {
using Router = spectrum::stems::detail::StreamingMaskRouter;
void require(bool value, const char* message) { if (!value) throw std::runtime_error(message); }
void reconstruction() {
    Router router;
    std::vector<float> masks(8 * Router::MaskBins);
    for (int channel = 0; channel < 2; ++channel) for (int bin = 0; bin < Router::MaskBins; ++bin) {
        masks[channel * Router::MaskBins + bin] = bin < 200 ? 1.f : 0.f;
        masks[(2 + channel) * Router::MaskBins + bin] = bin >= 200 ? 1.f : 0.f;
    }
    router.setMasks(masks);
    constexpr int Frames = 44100, Stride = Router::Hop * 2;
    std::vector<float> input(Frames * 2);
    for (int i = 0; i < Frames; ++i) {
        input[2 * i] = float(.2 * std::sin(i * .031) + .1 * std::sin(i * .74));
        input[2 * i + 1] = -input[2 * i];
    }
    std::array<float, Stride * 5> output;
    double maximum = 0;
    for (int offset = 0; offset + Router::Hop <= Frames; offset += Router::Hop) {
        if (offset == 8192) { std::fill(masks.begin(), masks.end(), .25f); router.setMasks(masks); }
        if (!router.process(input.data() + offset * 2, 31, output.data(), Stride)) continue;
        const auto source = int(router.received()) - Router::Size;
        require(int(router.received()) - source - Router::Hop == 768, "Fast router added unexpected buffering");
        for (int i = 0; i < Stride; ++i) {
            const auto expected = input[source * 2 + i];
            double sum = 0;
            for (int track = 0; track < 4; ++track) sum += output[track * Stride + i];
            maximum = std::max(maximum, std::abs(sum - expected));
            require(output[4 * Stride + i] == expected, "Fast mixture lost source alignment");
        }
        for (int i = 0; i < Router::Hop; ++i) for (int track = 0; track < 4; ++track)
            require(std::abs(output[track * Stride + 2 * i] + output[track * Stride + 2 * i + 1]) < 1e-6,
                "Fast routing cancelled or mixed antiphase stereo");
    }
    require(maximum < 1e-6, "Fast routing masks failed mixture reconstruction");
    router.reset(); std::array<float, Stride> zeros{};
    for (int i = 0; i < 8; ++i) if (router.process(zeros.data(), 31, output.data(), Stride))
        for (const auto value : output) require(value == 0, "Fast router reset leaked old audio");
    std::cout << "Fast router sum reconstruction maxAbs=" << maximum << ", source lag=768 samples\n";
}
void validation() {
    Router router; bool rejected = false;
    try { router.setMasks({1}); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Malformed masks were accepted");
    std::vector<float> masks(8 * Router::MaskBins, .25f); masks[4] = std::numeric_limits<float>::quiet_NaN(); rejected = false;
    try { router.setMasks(masks); } catch (const std::invalid_argument&) { rejected = true; }
    require(rejected, "Non-finite masks were accepted");
}
}
int main() {
    try { reconstruction(); validation(); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
