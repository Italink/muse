#include "RhythmTrackerPrivate.h"
#include <algorithm>
#include <cmath>
#include <cassert>

namespace spectrum::detail {

RhythmTracker::RhythmTracker(int sampleRate, int size, int hop, Feature requested)
    : rate(sampleRate),
      fftSize(size),
      hopSize(hop),
      features(requested)
{
    frame.sampleRate = rate;
    featureBand.fill(-1);
    if (rate <= 0)
        return;
    tempoStride = std::max(1, int(std::round(double(rate) / hopSize / 100)));
    tempoFilterDecay = std::exp(-double(hopSize) / rate / .025);
    tempoDt = double(tempoStride * hopSize) / rate;
    maximumEnvelope = std::min(1024, int(8 / tempoDt));
    estimateStride = std::max(1, int(std::round(.25 / tempoDt)));
    const double high = std::min(16000.0, rate / 2.0);
    for (int i = 1; i <= fftSize / 2; ++i) {
        const double frequency = double(i) * rate / fftSize;
        if (frequency >= 30 && frequency <= high)
            featureBand[i] = std::min(31, int(32 * std::log(frequency / 30) / std::log(high / 30)));
    }
}

void RhythmTracker::process(const double *power, std::uint64_t samples) noexcept
{
    observations.samples = samples;
    observations.count = 0;
    frame.samples = samples;
    frame.audioTime = double(samples) / rate;
    frame.featureTime = std::max(0.0, frame.audioTime - double(fftSize - 1) / (2 * rate));
    frame.bandPower.fill(0);
    std::array<double, 32> magnitudes{};
    double total = 0;
    if (power)
        for (int i = 0; i <= fftSize / 2; ++i) {
            const double frequency = double(i) * rate / fftSize;
            frame.bandPower[frequency < 250 ? 0 : frequency < 2000 ? 1 : 2] += power[i];
            if (featureBand[i] >= 0)
                magnitudes[featureBand[i]] += power[i];
            total += power[i];
        }
    frame.rmsDb = 10 * std::log10(std::max(total, 1e-12));
    if (!any(features & (Feature::Onset | Feature::Accent | Feature::Beat)))
        return;
    const double dt = double(hopSize) / rate, rms = std::sqrt(total);
    double flux = 0;
    for (int i = 0; i < 32; ++i) {
        magnitudes[i] = std::log1p(1000 * std::sqrt(magnitudes[i]));
        if (initialized)
            flux += std::max(0.0, magnitudes[i] - previousMagnitude[i]) / 32;
    }
    previousMagnitude = magnitudes;
    const double strength = frame.rmsDb > -75
                                ? std::clamp((flux - fluxMean - 1.5 * fluxDeviation - .005) /
                                                 std::max(.025, 3 * fluxDeviation),
                                             0.0,
                                             1.0)
                                : 0;
    frame.onsetStrength = strength;
    frame.accentStrength *= std::exp(-dt / .12);
    const double eventTime = std::max(0.0, frame.featureTime - dt);
    if (previousStrength > .15 && previousStrength >= earlierStrength &&
        previousStrength > strength && eventTime - frame.lastOnsetTime >= .09) {
        ++frame.onsetCount;
        frame.lastOnsetTime = eventTime;
        lastObservedOnsetTime = frame.audioTime;
        report({RhythmEventKind::Onset, eventTime, previousStrength});
        const double accent =
            hasFeature(features, Feature::Accent)
                ? previousStrength *
                      std::clamp((previousRms / std::max(levelMean, 1e-5) - .8) / 1.5, 0.0, 1.0)
                : 0;
        if (accent >= .35) {
            ++frame.accentCount;
            frame.lastAccentTime = eventTime;
            frame.accentStrength = std::max(frame.accentStrength, accent);
            report({RhythmEventKind::Accent, eventTime, accent});
        }
    }
    earlierStrength = previousStrength;
    previousStrength = strength;
    previousRms = rms;
    const double adaptation = 1 - std::exp(-dt / .45);
    const double limited = std::min(flux, fluxMean + 2 * fluxDeviation + .04);
    fluxDeviation += (std::abs(limited - fluxMean) - fluxDeviation) * adaptation;
    fluxMean += (limited - fluxMean) * adaptation;
    levelMean += (rms - levelMean) * (1 - std::exp(-dt));
    initialized = true;
    if (hasFeature(features, Feature::Beat))
        updateTempo(strength);
}

void RhythmTracker::updateTempo(double strength) noexcept
{
    ++tempoUpdates;
    tempoFiltered += (strength - tempoFiltered) * (1 - tempoFilterDecay);
    strength = tempoFiltered;
    if (strength >= tempoPeak) {
        tempoPeak = strength;
        tempoPeakTime = frame.featureTime;
    }
    if (++tempoStep >= tempoStride) {
        tempoStep = 0;
        envelope[envelopeWrite] = tempoPeak;
        envelopeTime[envelopeWrite] = tempoPeakTime;
        envelopeWrite = (envelopeWrite + 1) & 1023;
        envelopeCount = std::min(maximumEnvelope, envelopeCount + 1);
        tempoPeak = 0;
        if (++sinceEstimate >= estimateStride) {
            sinceEstimate = 0;
            estimateTempo();
        }
    }
    if (lastObservedOnsetTime < 0 || frame.audioTime - lastObservedOnsetTime >
                                         std::max(1.5 + 2.0 * hopSize / rate, 3 * period)) {
        period = 0;
        nextBeat = -1;
        frame.confidence = 0;
        envelopeCount = 0;
        pendingCount = 0;
    }
    if (period > 0) {
        while (nextBeat <= frame.audioTime) {
            if (frame.confidence >= .35 &&
                (frame.lastBeatTime < 0 || nextBeat - frame.lastBeatTime > period * .55)) {
                ++frame.beatCount;
                frame.lastBeatTime = nextBeat;
                report({RhythmEventKind::Beat, nextBeat, 0, 60 / period, frame.confidence});
            }
            nextBeat += period;
        }
    }
    const bool valid = period > 0 && frame.confidence >= .35;
    frame.tempoBpm = valid ? 60 / period : 0;
    frame.beatPhase = valid ? std::clamp(1 - (nextBeat - frame.audioTime) / period, 0.0, 1.0) : 0;
}

void RhythmTracker::report(RhythmObservation event) noexcept
{
    const auto requested = event.kind == RhythmEventKind::Onset    ? Feature::Onset
                           : event.kind == RhythmEventKind::Accent ? Feature::Accent
                                                                   : Feature::Beat;
    if (!hasFeature(features, requested))
        return;
    assert(observations.count < observations.values.size());
    if (observations.count < observations.values.size())
        observations.values[observations.count++] = event;
}

void RhythmTracker::estimateTempo() noexcept
{
    if (envelopeCount * tempoDt < 2.5 || frame.onsetCount < 4)
        return;
    const auto value = [&](int i) {
        return envelope[(envelopeWrite + 1024 - envelopeCount + i) & 1023];
    };
    double mean = 0;
    for (int i = 0; i < envelopeCount; ++i)
        mean += value(i) / envelopeCount;
    const int first = std::max(2, int(std::floor(60 / 240.0 / tempoDt)));
    const int last = std::min({254, int(std::ceil(60 / 40.0 / tempoDt)), envelopeCount / 3});
    if (last <= first)
        return;
    correlations.fill(0);
    const int lastCorrelation = envelopeCount / 2;
    for (int lag = first - 1; lag <= lastCorrelation; ++lag) {
        double product = 0, firstEnergy = 0, secondEnergy = 0;
        for (int i = lag; i < envelopeCount; ++i) {
            const double a = value(i) - mean, b = value(i - lag) - mean;
            product += a * b;
            firstEnergy += a * a;
            secondEnergy += b * b;
        }
        correlations[lag] =
            std::max(0.0, product / std::max(1e-12, std::sqrt(firstEnergy * secondEnergy)));
    }
    constexpr int Subdivisions = 4;
    const int firstCandidate = first * Subdivisions, lastCandidate = last * Subdivisions;
    double best = 0;
    for (int index = firstCandidate - 1; index <= lastCandidate + 1; ++index) {
        const double lag = double(index) / Subdivisions;
        double combined = 0;
        for (int harmonic = 1; harmonic <= 4; ++harmonic) {
            const double position = lag * harmonic;
            const int bin = int(position);
            if (position > lastCorrelation)
                continue;
            const double fraction = position - bin;
            combined += ((1 - fraction) * correlations[bin] +
                         fraction * correlations[std::min(bin + 1, lastCorrelation)]) /
                        harmonic;
        }
        periodicity[index] = combined / (1 + .5 + 1.0 / 3 + .25);
        if (index >= firstCandidate && index <= lastCandidate)
            best = std::max(best, periodicity[index]);
    }
    if (best < .4) {
        frame.confidence *= .8;
        return;
    }
    double proposed = 0, origin = 0, bestEvidence = 0;
    struct Candidate {
        double period, origin, evidence;
    };
    // Strict local maxima on the 1024-point grid fit in 512 entries.
    std::array<Candidate, 512> candidates;
    int candidateCount = 0;
    constexpr double TwoPi = 6.28318530717958647692;
    for (int index = firstCandidate; index <= lastCandidate; ++index) {
        const double a = periodicity[index - 1], b = periodicity[index], c = periodicity[index + 1];
        if (b < .4 || b <= a || b < c)
            continue;
        const double curvature = a - 2 * b + c;
        const double offset = curvature < -1e-9 ? std::clamp(.5 * (a - c) / curvature, -.5, .5) : 0;
        const double candidate = (index + offset) / Subdivisions * tempoDt;
        if (candidate < .25 - tempoDt || candidate > 1.5 + tempoDt)
            continue;
        const double candidatePeriod = std::clamp(candidate, .25, 1.5);
        constexpr int PhaseBins = 64;
        std::array<double, PhaseBins> folded{}, exposure{}, phases{};
        for (int i = 0; i < envelopeCount; ++i) {
            const double strength = std::max(0.0, value(i) - mean);
            const double cycle =
                envelopeTime[(envelopeWrite + 1024 - envelopeCount + i) & 1023] / candidatePeriod;
            const double position = (cycle - std::floor(cycle)) * PhaseBins;
            const int firstBin = int(position) % PhaseBins, secondBin = (firstBin + 1) % PhaseBins;
            const double fraction = position - std::floor(position);
            folded[firstBin] += strength * (1 - fraction);
            folded[secondBin] += strength * fraction;
            exposure[firstBin] += 1 - fraction;
            exposure[secondBin] += fraction;
        }
        const double sigma = .025 / candidatePeriod * PhaseBins;
        const int radius = std::min(PhaseBins / 2 - 1, int(std::ceil(3 * sigma)));
        std::array<double, PhaseBins> kernel{};
        for (int distance = 0; distance <= radius; ++distance)
            kernel[distance] = std::exp(-.5 * distance * distance / (sigma * sigma));
        double peak = 0, background = 0;
        int peakBin = 0;
        for (int phase = 0; phase < PhaseBins; ++phase) {
            double energy = 0, covered = 0;
            for (int distance = -radius; distance <= radius; ++distance) {
                const int bin = (phase + distance + PhaseBins) % PhaseBins;
                energy += folded[bin] * kernel[std::abs(distance)];
                covered += exposure[bin] * kernel[std::abs(distance)];
            }
            phases[phase] = energy / std::max(covered, 1e-12);
            background += phases[phase] / PhaseBins;
            if (phases[phase] > peak) {
                peak = phases[phase];
                peakBin = phase;
            }
        }
        const double evidence = b * std::max(0.0, (peak - background) / std::max(peak, 1e-12));
        const double left = phases[(peakBin + PhaseBins - 1) % PhaseBins],
                     right = phases[(peakBin + 1) % PhaseBins];
        const double curve = left - 2 * peak + right;
        const double refined =
            curve < -1e-12 ? std::clamp(.5 * (left - right) / curve, -.5, .5) : 0;
        const double angular = TwoPi / candidatePeriod, hop = double(hopSize) / rate;
        const double delay = std::atan2(tempoFilterDecay * std::sin(angular * hop),
                                        1 - tempoFilterDecay * std::cos(angular * hop)) /
                             angular;
        const double candidateOrigin = (peakBin + refined) / PhaseBins * candidatePeriod - delay;
        candidates[candidateCount++] = {candidatePeriod, candidateOrigin, evidence};
        bestEvidence = std::max(bestEvidence, evidence);
    }
    if (bestEvidence < .2) {
        frame.confidence *= .8;
        return;
    }
    double selectedEvidence = 0;
    for (int i = 0; i < candidateCount; ++i)
        if (candidates[i].evidence >= bestEvidence * .9) {
            proposed = candidates[i].period;
            origin = candidates[i].origin;
            selectedEvidence = candidates[i].evidence;
            break;
        }
    const double evidence = selectedEvidence * std::min(1.0, envelopeCount * tempoDt / 4);
    if (period > 0 && std::abs(proposed / period - 1) > .08) {
        pendingCount = std::abs(proposed - pendingPeriod) < proposed * .03 ? pendingCount + 1 : 1;
        pendingPeriod = proposed;
        if (pendingCount < 3) {
            frame.confidence *= .98;
            return;
        }
        period = 0;
    } else
        pendingCount = 0;
    const double predicted = origin + std::ceil((frame.audioTime - origin) / proposed) * proposed;
    if (period <= 0) {
        period = proposed;
        nextBeat = predicted;
    } else {
        const double remaining = (nextBeat - frame.audioTime) / period;
        period += .25 * (proposed - period);
        nextBeat = frame.audioTime + remaining * period;
        nextBeat += std::clamp(
            .3 * std::remainder(predicted - nextBeat, period), -period * .05, period * .05);
    }
    frame.confidence = std::clamp(frame.confidence + .35 * (evidence - frame.confidence), 0.0, 1.0);
}

} // namespace spectrum::detail
