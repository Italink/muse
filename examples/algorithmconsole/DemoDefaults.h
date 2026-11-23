#pragma once

#include <spectrum/Analysis.h>

namespace demo {

inline constexpr double DefaultSpectrumResponse = 1;
inline constexpr int DefaultSpectrumBandCount = 256;

inline spectrum::AnalysisConfig defaultAnalysisConfig()
{
    spectrum::AnalysisConfig config;
    config.bandCount = DefaultSpectrumBandCount;
    config.bandwidthOffset = DefaultSpectrumResponse;
    return config;
}

} // namespace demo
