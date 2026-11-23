#pragma once

#include <spectrum/Rhythm.h>
#include <spectrum/Features.h>

namespace spectrum::detail {

enum class RhythmEventKind { Onset, Accent, Beat };
struct RhythmObservation {
    RhythmEventKind kind = RhythmEventKind::Onset;
    double time = 0, strength = 0, bpm = 0, confidence = 0;
};
struct RhythmObservations {
    std::uint64_t samples = 0;
    std::size_t count = 0;
    std::array<RhythmObservation, 8> values{};
};

class RhythmTracker {
public:
    RhythmTracker(int sampleRate, int fftSize, int hopSize, Feature features = Feature::All);
    void process(const double *power, std::uint64_t samples) noexcept;
    RhythmFrame snapshot() const noexcept
    {
        return frame;
    }
    const RhythmObservations &events() const noexcept
    {
        return observations;
    }
    std::uint64_t tempoTicks() const noexcept
    {
        return tempoUpdates;
    }

private:
    int rate, fftSize, hopSize;
    Feature features;
    std::uint64_t tempoUpdates = 0;
    RhythmFrame frame;
    RhythmObservations observations;
    std::array<int, 1025> featureBand{};
    std::array<double, 32> previousMagnitude{};
    double fluxMean = 0, fluxDeviation = 0, levelMean = 0;
    double previousStrength = 0, earlierStrength = 0, previousRms = 0;
    double lastObservedOnsetTime = -1;
    bool initialized = false;
    std::array<double, 1024> envelope{}, envelopeTime{};
    std::array<double, 513> correlations{};
    std::array<double, 1024> periodicity{};
    int tempoStride = 1, tempoStep = 0, envelopeWrite = 0, envelopeCount = 0;
    int maximumEnvelope = 0, estimateStride = 1, sinceEstimate = 0, pendingCount = 0;
    double tempoDt = 0, tempoPeak = 0, tempoPeakTime = 0;
    double tempoFiltered = 0, tempoFilterDecay = 0;
    double period = 0, nextBeat = -1, pendingPeriod = 0;

    void updateTempo(double strength) noexcept;
    void estimateTempo() noexcept;
    void report(RhythmObservation event) noexcept;
};

} // namespace spectrum::detail
