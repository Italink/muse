#pragma once

#include <array>
#include <cstdint>

namespace spectrum {

struct RhythmFrame {
    std::array<double, 3> bandPower{};
    std::uint64_t samples = 0;
    std::uint64_t onsetCount = 0, accentCount = 0, beatCount = 0;
    double audioTime = 0, featureTime = 0;
    double rmsDb = -120;
    double onsetStrength = 0, accentStrength = 0;
    double lastOnsetTime = -1, lastAccentTime = -1, lastBeatTime = -1;
    double tempoBpm = 0, beatPhase = 0, confidence = 0;
    int sampleRate = 0;
};

} // namespace spectrum
