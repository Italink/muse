#pragma once
#include <spectrum/Analysis.h>
#include "RhythmTrackerPrivate.h"

namespace spectrum::detail {
struct AnalysisAccess {
    static const SpectrumFrame &spectrum(const SpectrumAnalyzer &analyzer) noexcept;
    static const RhythmObservations &events(const SpectrumAnalyzer &analyzer) noexcept;
    static void prepare(SpectrumAnalyzer &analyzer, const AnalysisConfig &config);
    static void apply(SpectrumAnalyzer &analyzer, SpectrumAnalyzer &prepared) noexcept;
    static void setRhythmEnabled(SpectrumAnalyzer &analyzer, bool enabled) noexcept;
    static void setRhythmFeatures(SpectrumAnalyzer &analyzer, Feature features);
    static std::uint64_t spectrumTicks(const SpectrumAnalyzer &analyzer) noexcept;
    static std::uint64_t tempoTicks(const SpectrumAnalyzer &analyzer) noexcept;
};
} // namespace spectrum::detail
