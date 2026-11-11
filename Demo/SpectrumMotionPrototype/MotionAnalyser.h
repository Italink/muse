#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>

constexpr int MotionBandCount = 48;
constexpr int MotionVariantCount = 7;
constexpr int MotionHop = 256;

using MotionBands = std::array<double, MotionBandCount>;

struct MotionControls {
    double gainDb = 0;
    double attackMs = 8;
    double releaseMs = 180;
    double coupling = 0.65;
    double sensitivity = 1.0;
    double rebound = 0.12;
    bool adapt = true;
    int accentMode = 2;
    int fftSize = 2048;
};

struct MotionFrame {
    std::array<MotionBands, MotionVariantCount> bars{};
    std::array<double, MotionVariantCount> means{};
    double audioTime = 0;
    double rmsDb = -120;
    double autoGainDb = 0;
    double accent = 0;
    double flux = 0;
    double relativeEnergy = 0;
    double transient = 0;
    std::uint64_t accents = 0;
    std::uint64_t samples = 0;
    int sampleRate = 48000;
    int fftSize = 2048;
};

class MotionAnalyser {
public:
    explicit MotionAnalyser(int rate = 48000, int fftSize = 2048);
    ~MotionAnalyser();
    MotionAnalyser(const MotionAnalyser&) = delete;
    MotionAnalyser& operator=(const MotionAnalyser&) = delete;
    void setControls(const MotionControls& controls);
    void push(const float* interleaved, std::size_t frames, int channels);
    MotionFrame frame() const;
    static double bandFrequency(int index);

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

enum class MotionSource { Demo, Rock, Sparse, Hit, Tone, Silence, System, File };
float motionSample(MotionSource source, std::uint64_t index, int rate);
