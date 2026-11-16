#pragma once

#include <spectrum/Analysis.h>

namespace demo {

inline constexpr double DefaultSpectrumResponse = 1;

inline spectrum::AnalysisConfig defaultAnalysisConfig()
{
    spectrum::AnalysisConfig config;
    config.bandwidthOffset = DefaultSpectrumResponse;
    return config;
}

}
