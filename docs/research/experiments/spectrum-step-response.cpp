#include <spectrum/Analysis.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iomanip>
#include <iostream>
#include <vector>

struct Sample { double time, height, level; };
double mean(const std::vector<Sample>& trace, double first, double last, bool level) {
    double total = 0; int count = 0;
    for (const auto& sample : trace) if (sample.time >= first && sample.time <= last) {
        total += level ? sample.level : sample.height; ++count;
    }
    return count ? total / count : 0;
}
double crossing(const std::vector<Sample>& trace, double first, double threshold, bool level) {
    for (const auto& sample : trace) if (sample.time >= first && (level ? sample.level : sample.height) >= threshold)
        return (sample.time - first) * 1000;
    return -1;
}
int main() {
    constexpr int Rate = 44100, Hop = spectrum::SpectrumAnalyzer::HopSize;
    std::cout << "bands,frequencyHz,centerHz,longestWindowMs,heightT10Ms,heightT50Ms,heightT90Ms,rmsAmplitudeT50Ms,halfPeakBands\n";
    std::cout << std::fixed << std::setprecision(3);
    for (const int bands : {64, 160, 256}) for (const double frequency : {50., 80., 220., 1000.}) {
        spectrum::AnalysisConfig config; config.bandCount = bands; config.adapt = false;
        spectrum::SpectrumAnalyzer analyzer(Rate, 2, config);
        auto frame = analyzer.snapshot();
        int selected = 0;
        for (int band = 1; band < bands; ++band)
            if (std::abs(std::log(frame.frequencies[band] / frequency)) < std::abs(std::log(frame.frequencies[selected] / frequency))) selected = band;
        std::vector<Sample> trace;
        std::array<float, Hop * 2> samples;
        for (int start = 0; start < 2 * Rate; start += Hop) {
            const auto count = std::min(Hop, 2 * Rate - start);
            for (int i = 0; i < count; ++i) {
                const auto position = start + i;
                const auto amplitude = position < Rate ? .02 : .08;
                samples[2 * i] = samples[2 * i + 1] = float(amplitude * std::sin(6.283185307179586 * frequency * position / Rate));
            }
            analyzer.push(samples.data(), count); frame = analyzer.snapshot();
            const auto rhythm = analyzer.rhythmSnapshot();
            trace.push_back({frame.audioTime, frame.heights[selected], std::pow(10., rhythm.rmsDb / 20.)});
        }
        const auto before = mean(trace, .75, .95, false), after = mean(trace, 1.75, 1.95, false);
        const auto levelBefore = mean(trace, .75, .95, true), levelAfter = mean(trace, 1.75, 1.95, true);
        const auto maximum = *std::max_element(frame.heights.begin(), frame.heights.end());
        const auto width = std::count_if(frame.heights.begin(), frame.heights.end(), [&](double value) { return value >= maximum * .5; });
        std::cout << bands << ',' << frequency << ',' << frame.frequencies[selected] << ',' << frame.longestWindowMs << ','
            << crossing(trace, 1, before + (after - before) * .1, false) << ','
            << crossing(trace, 1, before + (after - before) * .5, false) << ','
            << crossing(trace, 1, before + (after - before) * .9, false) << ','
            << crossing(trace, 1, levelBefore + (levelAfter - levelBefore) * .5, true) << ',' << width << '\n';
    }
}
