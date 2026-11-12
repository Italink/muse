#pragma once
#include "../Analysis.h"
#include "RhythmTracker.h"

namespace spectrum::detail {
struct AnalysisAccess {
    static const SpectrumFrame& spectrum(const SpectrumAnalyzer& analyzer) noexcept;
    static const RhythmObservations& events(const SpectrumAnalyzer& analyzer) noexcept;
    static void prepare(SpectrumAnalyzer& analyzer, const AnalysisConfig& config);
    static void apply(SpectrumAnalyzer& analyzer, SpectrumAnalyzer& prepared) noexcept;
};
}
