#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace spectrum {

struct AnalysisConfig {
    int bandCount = 64;
    double lowFrequency = 40;
    double highFrequency = 12000;
    double gainDb = 0;
    bool adapt = true;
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
};

class SpectrumAnalyzer {
public:
    static constexpr int HopSize = 256;
    static constexpr int FftSize = 2048;
    SpectrumAnalyzer(int sampleRate, int channels, const AnalysisConfig& config = {});
    ~SpectrumAnalyzer();
    SpectrumAnalyzer(const SpectrumAnalyzer&) = delete;
    SpectrumAnalyzer& operator=(const SpectrumAnalyzer&) = delete;
    void push(const float* interleaved, std::size_t frames);
    SpectrumFrame snapshot() const;
    void reset();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

void validateAnalysisConfig(const AnalysisConfig& config);

}
