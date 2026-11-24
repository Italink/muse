#pragma once

#include <spectrum/Analysis.h>

namespace demo {

inline constexpr double DefaultSpectrumResponse = spectrum::AnalysisConfig{}.bandwidthOffset;
inline constexpr int DefaultSpectrumBandCount = spectrum::AnalysisConfig::DefaultBandCount;

inline spectrum::AnalysisConfig defaultAnalysisConfig()
{
    return {};
}

} // namespace demo
