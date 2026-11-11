#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

constexpr int MotionLegacyBandCount = 48;
constexpr int MotionShapeBandCount = 116;
constexpr int MotionBandCapacity = 160;
constexpr int MotionLegacyVariantCount = 7;
constexpr int MotionVariantCount = 22;
constexpr int MotionRhythmVariantCount = 22;
constexpr int MotionRegionCount = 12;
constexpr int MotionHop = 256;

using MotionBands = std::array<double, MotionBandCapacity>;

struct MotionControls {
    double gainDb = 0;
    double attackMs = 6;
    double releaseMs = 110;
    double coupling = 0.65;
    double sensitivity = 1.0;
    double rebound = 0.12;
    bool adapt = true;
    int accentMode = 2;
    int fftSize = 4096;
    bool shapeStudy = true;
    bool rhythmStudy = false;
    int bandCount = MotionShapeBandCount;
    double lowFrequency = 20;
    double highFrequency = 1900;
    bool logFrequency = false;
    double peakWidth = 3.2;
    double contrast = 1.3;
    double valleyFloor = 0.02;
};

struct MotionFrame {
    std::array<MotionBands, MotionVariantCount> bars{};
    std::array<double, MotionVariantCount> means{};
    std::array<double, MotionVariantCount> clipped{};
    std::array<double, MotionVariantCount> maxima{};
    double audioTime = 0;
    double rmsDb = -120;
    double autoGainDb = 0;
    double accent = 0;
    double flux = 0;
    double relativeEnergy = 0;
    double transient = 0;
    double commonAccent = 0;
    double commonImpulse = 0;
    double commonFollow = 0;
    double commonKick = 0;
    double commonSnap = 0;
    double continuousLevel = 0;
    double detailRms = 0;
    double detailTrust = 0;
    double detailEnvelopeGain = 0;
    double spectralNovelty = 0;
    double spectralStrength = 0;
    double unifiedImpulse = 0;
    double unifiedMotion = 0;
    double localActivityRatio = 0;
    MotionBands bandAmplitude{}, bandActivity{};
    MotionBands toneFixedAmplitude{}, toneVariableAmplitude{}, toneCoveredAmplitude{}, toneContinuousAmplitude{};
    double shortestToneWindowMs = 0, longestToneWindowMs = 0;
    double shortestCoveredWindowMs = 0;
    std::uint64_t unifiedEvents = 0;
    std::uint64_t commonEvents = 0;
    std::array<double, MotionRegionCount> regionStrength{};
    std::array<double, MotionRegionCount> regionReleaseMs{};
    std::array<std::uint64_t, MotionRegionCount> regionEvents{};
    std::uint64_t accents = 0;
    std::uint64_t samples = 0;
    int sampleRate = 48000;
    int fftSize = 4096;
    bool shapeStudy = true;
    bool rhythmStudy = false;
    int bandCount = MotionShapeBandCount;
    double lowFrequency = 20;
    double highFrequency = 1900;
    bool logFrequency = false;
};

class MotionAnalyser {
public:
    explicit MotionAnalyser(int rate = 48000, int fftSize = 4096);
    ~MotionAnalyser();
    MotionAnalyser(const MotionAnalyser&) = delete;
    MotionAnalyser& operator=(const MotionAnalyser&) = delete;
    void setControls(const MotionControls& controls);
    void push(const float* interleaved, std::size_t frames, int channels);
    MotionFrame frame() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

enum class MotionSource { Demo, Rock, Sparse, Hit, Tone, Silence, System, File, Clusters };
float motionSample(MotionSource source, std::uint64_t index, int rate);
