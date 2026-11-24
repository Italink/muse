#pragma once

#include "Rhythm.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace spectrum {
namespace detail {
struct AnalysisAccess;
}

struct AnalysisConfig {
    static constexpr int MinBandCount = 16;
    static constexpr int MaxBandCount = 2048;
    static constexpr int DefaultBandCount = 256;
    int bandCount = DefaultBandCount;
    double lowFrequency = 40;
    double highFrequency = 12000;
    double gainDb = 0;
    bool adapt = true;
    double bandwidthOffset = 1;
    double peakWidth = 1.5;
    double contrast = 1.2;
    double valleyFloor = .02;
    double toneWeight = .85;
};

struct SpectrumFrame {
    std::vector<double> heights;
    std::vector<double> frequencies;
    std::uint64_t samples = 0;
    double audioTime = 0;
    double rmsDb = -120;
    double autoGainDb = 0;
    double shortestWindowMs = 0;
    double longestWindowMs = 0;
    int sampleRate = 0;
    int channels = 0;
    int hopSize = 256;
    double processingMilliseconds = 0;
};

class SpectrumAnalyzer {
public:
    static constexpr int HopSize = 256;
    static constexpr int FftSize = 2048;
    SpectrumAnalyzer(int sampleRate, int channels, const AnalysisConfig &config = {});
    ~SpectrumAnalyzer();
    SpectrumAnalyzer(const SpectrumAnalyzer &) = delete;
    SpectrumAnalyzer &operator=(const SpectrumAnalyzer &) = delete;
    void push(const float *interleaved, std::size_t frames);
    SpectrumFrame snapshot() const;
    RhythmFrame rhythmSnapshot() const;
    void snapshot(SpectrumFrame &destination) const;
    void reset();
    void setConfig(const AnalysisConfig &config);

private:
    friend struct detail::AnalysisAccess;
    struct Impl;
    std::unique_ptr<Impl> impl;
};

void validateAnalysisConfig(const AnalysisConfig &config);

} // namespace spectrum
