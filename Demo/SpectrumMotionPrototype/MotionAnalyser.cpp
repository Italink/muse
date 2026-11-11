#include "MotionAnalyser.h"
#include "SpectralNovelty.h"
#include "BandActivity.h"
#include "CausalToneBank.h"
#include <fftw3.h>
#include <algorithm>
#include <cmath>
#include <numeric>
#include <mutex>
#include <stdexcept>
#include <vector>

namespace {
constexpr double Pi = 3.14159265358979323846;
constexpr int MaxChannels = 8;
std::mutex PlanMutex;
double unit(double x) { return std::clamp(x, 0.0, 1.0); }
double ema(double value, double target, double dt, double seconds)
{ return target + (value - target) * std::exp(-dt / std::max(seconds, 0.001)); }
double follow(double value, double target, double dt, const MotionControls& c)
{ return ema(value, target, dt, (target > value ? c.attackMs : c.releaseMs) / 1000.0); }

void advanceSpring(double& position, double& velocity, double target, double omega, double zeta, double dt)
{
    const double omegaD = omega * std::sqrt(1 - zeta * zeta);
    const double a = position - target;
    const double b = (velocity + zeta * omega * a) / omegaD;
    const double decay = std::exp(-zeta * omega * dt);
    const double co = std::cos(omegaD * dt), si = std::sin(omegaD * dt);
    position = target + decay * (a * co + b * si);
    velocity = decay * (-zeta * omega * (a * co + b * si) + omegaD * (-a * si + b * co));
}

struct DetailSpectrum {
    static constexpr int Size = 8192;
    int rate, count, write = 0;
    std::array<std::vector<float>, MaxChannels> ring;
    std::vector<double> window, power;
    std::array<std::vector<std::pair<int, double>>, MotionBandCapacity> weights;
    std::array<double, MotionBandCapacity + 1> edges{};
    double* input = nullptr;
    fftw_complex* output = nullptr;
    fftw_plan plan = nullptr;
    double windowPower = 0, windowSum = 0, rms = 0;
    MotionBands integrated{}, peak{};

    DetailSpectrum(int sampleRate, const MotionControls& c)
        : rate(sampleRate), count(std::clamp(c.bandCount, 16, MotionBandCapacity)), window(Size), power(Size / 2 + 1)
    {
        for (auto& channel : ring) channel.resize(Size);
        input = static_cast<double*>(fftw_malloc(sizeof(double) * Size));
        output = static_cast<fftw_complex*>(fftw_malloc(sizeof(fftw_complex) * power.size()));
        if (!input || !output) {
            fftw_free(input); fftw_free(output);
            throw std::runtime_error("Detail FFT allocation failed");
        }
        {
            std::lock_guard<std::mutex> guard(PlanMutex);
            plan = fftw_plan_dft_r2c_1d(Size, input, output, FFTW_ESTIMATE);
        }
        if (!plan) {
            fftw_free(input); fftw_free(output);
            throw std::runtime_error("Detail FFT planning failed");
        }
        for (int i = 0; i < Size; ++i) {
            window[i] = 0.5 - 0.5 * std::cos(2 * Pi * i / (Size - 1));
            windowPower += window[i] * window[i]; windowSum += window[i];
        }
        const double low = std::min(c.lowFrequency, rate * 0.45);
        const double high = std::max(low + 1, std::min(c.highFrequency, rate / 2.0));
        const double binWidth = double(rate) / Size;
        for (int i = 0; i <= count; ++i) {
            const double x = double(i) / count;
            edges[i] = c.logFrequency ? low * std::pow(high / low, x) : low + (high - low) * x;
        }
        for (int i = 0; i < count; ++i)
            for (int k = 1; k <= Size / 2; ++k) {
                const double overlap = std::min(edges[i + 1], (k + 0.5) * binWidth) - std::max(edges[i], (k - 0.5) * binWidth);
                if (overlap > 0) weights[i].emplace_back(k, overlap / binWidth);
            }
    }

    ~DetailSpectrum()
    {
        { std::lock_guard<std::mutex> guard(PlanMutex); if (plan) fftw_destroy_plan(plan); }
        fftw_free(input); fftw_free(output);
    }

    void pushFrame(const float* frame, int channels)
    {
        for (int ch = 0; ch < channels; ++ch)
            ring[ch][write] = std::isfinite(frame[ch]) ? std::clamp(frame[ch], -1.0f, 1.0f) : 0;
        write = (write + 1) % Size;
    }

    void analyse(int channels)
    {
        std::fill(power.begin(), power.end(), 0);
        for (int ch = 0; ch < channels; ++ch) {
            for (int i = 0; i < Size; ++i) input[i] = ring[ch][(write + i) % Size] * window[i];
            fftw_execute(plan);
            for (int k = 0; k <= Size / 2; ++k) {
                const double side = k == 0 || k == Size / 2 ? 1 : 2;
                power[k] += side * (output[k][0] * output[k][0] + output[k][1] * output[k][1]) / (Size * windowPower * channels);
            }
        }
        rms = std::sqrt(std::accumulate(power.begin(), power.end(), 0.0));
        const double binWidth = double(rate) / Size;
        const double enbwBins = Size * windowPower / (windowSum * windowSum);
        const auto amplitude = [&](double frequency) {
            const double position = std::clamp(frequency / binWidth, 0.0, double(Size / 2));
            const int left = int(position), right = std::min(left + 1, Size / 2);
            const double fraction = position - left;
            return (left ? std::sqrt(power[left]) : 0) * (1 - fraction) + std::sqrt(power[right]) * fraction;
        };
        for (int i = 0; i < count; ++i) {
            integrated[i] = 0;
            for (const auto& item : weights[i]) integrated[i] += power[item.first] * item.second;
            double maximum = std::max(amplitude(edges[i]), amplitude(edges[i + 1]));
            const int first = std::max(1, int(std::ceil(edges[i] / binWidth)));
            const int last = std::min(Size / 2, int(std::floor(edges[i + 1] / binWidth)));
            for (int k = first; k <= last; ++k) maximum = std::max(maximum, std::sqrt(power[k]));
            peak[i] = maximum * maximum * enbwBins;
        }
    }
};
}

struct MotionAnalyser::Impl {
    int rate;
    int size;
    int write = 0;
    int channels = 0;
    std::uint64_t samples = 0;
    std::vector<std::vector<float>> ring;
    std::vector<double> window, power;
    double* input = nullptr;
    fftw_complex* output = nullptr;
    fftw_plan plan = nullptr;
    double windowPower = 0;
    std::array<std::vector<std::pair<int, double>>, MotionBandCapacity> weights;
    std::array<MotionBands, MotionVariantCount> shapeStates{};
    std::array<MotionBands, MotionBandCapacity> spatialWeights{};
    int count = MotionShapeBandCount;
    double kernelWidth = -1;
    struct Region {
        double fluxMean = 0;
        double fluxDeviation = 0;
        double energy = 0;
        double lastEvent = -10;
        double interval = 0.4;
        double strength = 0;
        double hitStrength = 0;
        bool armed = true;
    };
    std::array<Region, MotionRegionCount> regions{};
    std::array<int, MotionBandCapacity> bandRegion{};
    MotionBands rhythmHistory{}, rhythmPulse{}, rhythmFollow{}, rhythmSpring{}, rhythmVelocity{};
    MotionBands rhythmBaseline{};
    MotionBands commonShape{};
    double commonFollow = 0, commonFollowVelocity = 0;
    double commonKick = 0, commonKickVelocity = 0;
    double commonSnap = 0, commonSnapVelocity = 0;
    SpectralNovelty<MotionBandCapacity> spectralNovelty;
    BandActivity<MotionBandCapacity> bandActivity;
    std::array<MotionBands, 2> localActivityShape{};
    double unifiedMotion = 0, unifiedVelocity = 0, lastUnified = -10;
    bool unifiedArmed = true;
    double continuousLevel = 0;
    MotionBands rawCommonShape{};
    MotionBands fastCommonShape{};
    std::unique_ptr<DetailSpectrum> detail;
    std::unique_ptr<CausalToneBank<MotionBandCapacity>> tones;
    std::array<MotionBands, 2> toneShape{};
    std::array<MotionBands, 4> detailStates{};
    std::array<MotionBands, MotionBandCapacity> narrowWeights{};
    std::array<double, MaxChannels> bassFilter{};
    double hopEnergy = 0, hopBassEnergy = 0;
    double shortEnergy = 0, shortBassEnergy = 0;
    double energyReference = 0, bassReference = 0;
    double primaryEnvelope = 0, lastPrimary = -10;
    bool primaryArmed = true;
    MotionControls controls;
    MotionFrame result;
    MotionBands ar{}, gravity{}, peaks{}, ages{}, previousFall{}, memory{}, previousLog{};
    MotionBands shared{}, spring{}, velocity{};
    double backgroundRms = 0.03;
    double fastRms = 0;
    double fastBass = 0;
    double fluxMean = 0.01;
    double accentEnvelope = 0;
    double lastAccent = -10;
    bool initialized = false;
    bool accentArmed = true;

    Impl(int sampleRate, int count)
        : rate(sampleRate), size(count), ring(MaxChannels, std::vector<float>(count)),
          window(count), power(count / 2 + 1)
    {
        input = static_cast<double*>(fftw_malloc(sizeof(double) * size));
        output = static_cast<fftw_complex*>(fftw_malloc(sizeof(fftw_complex) * power.size()));
        if (!input || !output) {
            fftw_free(input);
            fftw_free(output);
            throw std::runtime_error("FFT allocation failed");
        }
        {
            std::lock_guard<std::mutex> guard(PlanMutex);
            plan = fftw_plan_dft_r2c_1d(size, input, output, FFTW_ESTIMATE);
        }
        if (!plan) {
            fftw_free(input);
            fftw_free(output);
            throw std::runtime_error("FFT planning failed");
        }
        for (int i = 0; i < size; ++i) {
            window[i] = 0.5 - 0.5 * std::cos(2 * Pi * i / (size - 1));
            windowPower += window[i] * window[i];
        }
        configure(controls);
        result.sampleRate = rate;
        result.fftSize = size;
    }

    void configure(const MotionControls& value)
    {
        const double width = double(rate) / size;
        count = value.shapeStudy ? std::clamp(value.bandCount, 16, MotionBandCapacity) : MotionLegacyBandCount;
        const double lowFreq = std::min(value.shapeStudy ? value.lowFrequency : 40.0, rate * 0.45);
        const double highFreq = std::max(lowFreq + 1, std::min(value.shapeStudy ? value.highFrequency : 16000.0, rate / 2.0));
        const bool logarithmic = !value.shapeStudy || value.logFrequency;
        for (auto& band : weights) band.clear();
        for (int band = 0; band < count; ++band) {
            const auto edge = [&](int index) {
                const double x = double(index) / count;
                return logarithmic ? lowFreq * std::pow(highFreq / lowFreq, x) : lowFreq + (highFreq - lowFreq) * x;
            };
            const double low = edge(band), high = edge(band + 1);
            const double position = std::log(std::sqrt(low * high) / lowFreq) / std::log(highFreq / lowFreq);
            bandRegion[band] = std::clamp(int(position * MotionRegionCount), 0, MotionRegionCount - 1);
            for (int bin = 1; bin <= size / 2; ++bin) {
                const double overlap = std::min(high, (bin + 0.5) * width) - std::max(low, (bin - 0.5) * width);
                if (overlap > 0) weights[band].emplace_back(bin, overlap / width);
            }
        }
        result.shapeStudy = value.shapeStudy;
        result.rhythmStudy = value.rhythmStudy;
        result.bandCount = count;
        result.lowFrequency = lowFreq;
        result.highFrequency = highFreq;
        result.logFrequency = logarithmic;
        if (value.rhythmStudy) detail = std::make_unique<DetailSpectrum>(rate, value);
        else detail.reset();
        if (value.rhythmStudy) {
            tones = std::make_unique<CausalToneBank<MotionBandCapacity>>(rate, size, MotionHop, count, lowFreq, highFreq, logarithmic);
            result.longestToneWindowMs = tones->windowSamples(0, true) * 1000.0 / rate;
            result.shortestToneWindowMs = tones->windowSamples(count - 1, true) * 1000.0 / rate;
            result.shortestCoveredWindowMs = tones->coveredWindowSamples(count - 1) * 1000.0 / rate;
        } else tones.reset();
        kernelWidth = -1;
    }

    void updateKernel()
    {
        const double width = std::clamp(controls.peakWidth, 0.25, 12.0);
        if (width == kernelWidth) return;
        kernelWidth = width;
        for (int i = 0; i < count; ++i)
            for (int j = 0; j < count; ++j) {
                const double distance = (i - j) / width;
                spatialWeights[i][j] = std::abs(distance) > 4 ? 0 : std::exp(-0.5 * distance * distance);
                const double narrowDistance = distance / 0.4;
                narrowWeights[i][j] = std::abs(narrowDistance) > 4 ? 0 : std::exp(-0.5 * narrowDistance * narrowDistance);
            }
    }

    void analyseShapes(const MotionBands& bandPower, double gain, double gate, double dt)
    {
        updateKernel();
        constexpr double referenceAmplitude = 0.16;
        const double referenceDb = 20 * std::log10(referenceAmplitude);
        MotionBands magnitude{}, decibels{}, squared{}, average{}, envelope{}, shaped{};
        for (int i = 0; i < count; ++i) {
            magnitude[i] = std::sqrt(bandPower[i]) * gain / referenceAmplitude;
            squared[i] = magnitude[i] * magnitude[i];
            const double db = 10 * std::log10(std::max(bandPower[i] * gain * gain, 1e-12));
            decibels[i] = std::max(0.0, (db - referenceDb + 56) / 56);
        }
        for (int i = 0; i < count; ++i) {
            double totalWeight = 0;
            for (int j = 0; j < count; ++j) {
                const double w = spatialWeights[i][j];
                totalWeight += w;
                average[i] += w * magnitude[j];
                envelope[i] = std::max(envelope[i], w * magnitude[j]);
            }
            average[i] /= std::max(1e-9, totalWeight);
            const double value = std::max(0.0, (envelope[i] - controls.valleyFloor) / (1 - controls.valleyFloor));
            shaped[i] = std::pow(value, controls.contrast);
        }
        const double globalScale = 1 - controls.coupling * 0.55 + controls.coupling * 1.25 * accentEnvelope;
        for (int row = 0; row < MotionLegacyVariantCount; ++row) {
            result.clipped[row] = 0;
            for (int i = 0; i < count; ++i) {
                double target = row == 0 ? decibels[i] : row == 1 ? magnitude[i] : row == 2 ? squared[i] :
                    row == 3 ? average[i] : row == 4 ? envelope[i] : row == 5 ? shaped[i] : shaped[i] * globalScale;
                target *= gate;
                if (target > 1) result.clipped[row] += 1.0 / count;
                shapeStates[row][i] = follow(shapeStates[row][i], unit(target), dt, controls);
                result.bars[row][i] = unit(shapeStates[row][i]);
            }
        }
    }

    void analyseRhythm(const MotionBands& bandPower, double gain, double gate, double dt, double time)
    {
        updateKernel();
        MotionBands magnitude{}, compressed{}, shape{}, impulses{}, physicalAmplitude{};
        std::array<double, MotionRegionCount> flux{}, energy{}, regionPeaks{};
        std::array<int, MotionRegionCount> bandCounts{};
        std::array<bool, MotionRegionCount> events{};
        for (int i = 0; i < count; ++i) {
            const int region = bandRegion[i];
            const double amplitude = std::sqrt(bandPower[i]);
            physicalAmplitude[i] = amplitude;
            magnitude[i] = amplitude * gain / 0.16;
            compressed[i] = std::log1p(20 * amplitude / std::max(backgroundRms, 0.004));
            double previous = rhythmHistory[i];
            for (int j = std::max(0, i - 1); j <= std::min(count - 1, i + 1); ++j)
                previous = std::max(previous, rhythmHistory[j]);
            const double rise = std::max(0.0, compressed[i] - previous);
            flux[region] += rise * rise;
            energy[region] += bandPower[i];
            regionPeaks[region] = std::max(regionPeaks[region], magnitude[i]);
            ++bandCounts[region];
        }
        const auto activity = bandActivity.process(physicalAmplitude, count, dt);
        result.bandAmplitude = physicalAmplitude;
        result.bandActivity = activity.residual;
        result.localActivityRatio = activity.relativeEnergy;
        const auto toneFrame = tones->analyse(channels);
        result.toneFixedAmplitude = toneFrame.fixed;
        result.toneVariableAmplitude = toneFrame.variable;
        result.toneCoveredAmplitude = toneFrame.covered;
        result.toneContinuousAmplitude = toneFrame.continuous;
        MotionBands activityMagnitude{}, activityShape{};
        for (int i = 0; i < count; ++i) activityMagnitude[i] = activity.residual[i] * gain / 0.16;
        double strongest = 0;
        const double totalAmplitude = std::sqrt(std::accumulate(bandPower.begin(), bandPower.begin() + count, 0.0));
        const double commonRelease = controls.releaseMs / 1000.0;
        const double commonOmega = 2 * Pi / std::max(0.12, commonRelease * 1.8);
        const double commonZeta = std::clamp(1 - controls.rebound * 3.8, 0.32, 0.9999);
        const double energyAttack = unit((shortEnergy / std::max(energyReference, 0.005) - 1.12) * 1.8);
        const double bassAttack = unit((shortBassEnergy / std::max(bassReference, 0.003) - 1.12) * 1.8);
        const double primaryStrength = unit((controls.accentMode == 0 ? energyAttack :
            controls.accentMode == 1 ? result.flux : std::max(0.75 * energyAttack, 0.65 * bassAttack + 0.35 * energyAttack)) * controls.sensitivity) * gate;
        if (primaryStrength < 0.10) primaryArmed = true;
        const bool commonEvent = initialized && primaryArmed && primaryStrength > 0.24 &&
            shortEnergy > 0.0008 && time - lastPrimary > 0.10;
        primaryEnvelope *= std::exp(-dt / std::max(0.055, commonRelease));
        if (commonEvent) {
            primaryArmed = false;
            lastPrimary = time;
            primaryEnvelope = primaryStrength;
        }
        const double commonTarget = unit(primaryEnvelope * 1.6);
        advanceSpring(commonFollow, commonFollowVelocity, commonTarget, commonOmega, commonZeta, dt);
        if (commonEvent) {
            const double omegaD = commonOmega * std::sqrt(1 - commonZeta * commonZeta);
            const double peakTime = std::atan(omegaD / (commonZeta * commonOmega)) / omegaD;
            const double peakPerVelocity = std::exp(-commonZeta * commonOmega * peakTime) * std::sin(omegaD * peakTime) / omegaD;
            commonKick = std::max(0.0, commonKick);
            commonKickVelocity = std::max(commonKickVelocity, commonTarget / std::max(1e-6, peakPerVelocity));
            ++result.commonEvents;
        }
        advanceSpring(commonKick, commonKickVelocity, 0, commonOmega, commonZeta, dt);
        advanceSpring(commonSnap, commonSnapVelocity, 0, commonOmega, commonZeta, dt);
        if (commonEvent) {
            commonSnap = unit(std::max(0.0, commonSnap) + commonTarget * (1 - unit(commonSnap)));
            commonSnapVelocity = 0;
        }
        result.commonAccent = commonTarget;
        result.commonImpulse = commonEvent ? commonTarget : 0;
        result.commonFollow = commonFollow;
        result.commonKick = commonKick;
        result.commonSnap = commonSnap;
        const auto spectralChange = spectralNovelty.process(bandPower, count, dt);
        const double spectralStrength = spectralChange.strength * controls.sensitivity * gate;
        const double unifiedStrength = controls.accentMode == 0 ? primaryStrength : controls.accentMode == 1 ?
            unit(spectralStrength) : std::max(primaryStrength, unit(spectralStrength));
        if (unifiedStrength < 0.10) unifiedArmed = true;
        const bool unifiedEvent = initialized && unifiedArmed && unifiedStrength > 0.24 &&
            shortEnergy > 0.0008 && time - lastUnified > 0.10;
        advanceSpring(unifiedMotion, unifiedVelocity, 0, commonOmega, commonZeta, dt);
        if (unifiedEvent) {
            unifiedArmed = false;
            lastUnified = time;
            const double target = unit(unifiedStrength * 1.6);
            unifiedMotion = unit(std::max(0.0, unifiedMotion) + target * (1 - unit(unifiedMotion)));
            unifiedVelocity = 0;
            ++result.unifiedEvents;
        }
        result.spectralNovelty = spectralChange.change;
        result.spectralStrength = unit(spectralStrength);
        result.unifiedImpulse = unifiedEvent ? unit(unifiedStrength * 1.6) : 0;
        result.unifiedMotion = unifiedMotion;
        const double levelTarget = unit(shortEnergy / std::max(backgroundRms * 1.5, 0.0225)) * gate;
        continuousLevel = ema(continuousLevel, levelTarget, dt, levelTarget > continuousLevel ? 0.003 : 0.09);
        result.continuousLevel = continuousLevel;
        detail->analyse(channels);
        const double detailGain = std::clamp(shortEnergy / std::max(detail->rms, 0.004), 0.0, 8.0);
        const double detailTrust = unit(detail->rms / std::max(shortEnergy, 0.004)) * (1 - primaryStrength);
        result.detailRms = detail->rms; result.detailTrust = detailTrust; result.detailEnvelopeGain = detailGain;
        MotionBands longMagnitude{}, hybridMagnitude{}, hybridPeak{};
        for (int i = 0; i < count; ++i) {
            longMagnitude[i] = std::sqrt(detail->integrated[i]) * gain / 0.16;
            hybridMagnitude[i] = detailTrust * longMagnitude[i] * detailGain + (1 - detailTrust) * magnitude[i];
            const double peakMagnitude = std::sqrt(detail->peak[i]) * gain / 0.16;
            hybridPeak[i] = detailTrust * peakMagnitude * detailGain + (1 - detailTrust) * magnitude[i];
        }
        for (int region = 0; region < MotionRegionCount; ++region) {
            auto& state = regions[region];
            const double novelty = std::sqrt(flux[region] / std::max(1, bandCounts[region]));
            const double threshold = state.fluxMean + 1.5 * state.fluxDeviation + 0.012;
            const double change = unit((novelty - threshold) / (threshold + 0.035) * controls.sensitivity);
            const double amplitude = std::sqrt(energy[region]);
            const double prominence = unit(amplitude / std::max(0.002, state.energy * 1.4));
            const double strength = change * prominence * gate;
            if (strength < 0.10) state.armed = true;
            const double refractory = std::clamp(state.interval * 0.22, 0.045, 0.10);
            events[region] = initialized && state.armed && strength > 0.24 &&
                amplitude > std::max(0.0004, totalAmplitude * 0.06) && time - state.lastEvent > refractory;
            state.strength *= std::exp(-dt / 0.09);
            if (events[region]) {
                const double interval = time - state.lastEvent;
                if (interval > 0.08 && interval < 1.2)
                    state.interval = std::min(interval, state.interval * 0.65 + interval * 0.35);
                state.lastEvent = time;
                state.armed = false;
                state.strength = strength;
                state.hitStrength = strength;
                ++result.regionEvents[region];
            }
            const double limited = std::min(novelty, threshold * 3 + 0.03);
            state.fluxDeviation = ema(state.fluxDeviation, std::abs(limited - state.fluxMean), dt, 0.55);
            state.fluxMean = ema(state.fluxMean, limited, dt, 0.55);
            state.energy = ema(state.energy, amplitude, dt, 0.35);
            result.regionStrength[region] = state.strength;
            result.regionReleaseMs[region] = std::clamp(state.interval * 0.38, 0.055,
                std::max(0.055, controls.releaseMs / 1000.0)) * 1000;
            strongest = std::max(strongest, state.strength);
        }
        for (int i = 0; i < count; ++i) {
            const int region = bandRegion[i];
            const double release = std::clamp(regions[region].interval * 0.38, 0.055,
                std::max(0.055, controls.releaseMs / 1000.0));
            rhythmPulse[i] *= std::exp(-dt / release);
            if (time - regions[region].lastEvent < 0.032) {
                const double profile = std::pow(magnitude[i] / std::max(regionPeaks[region], 0.08), 0.75);
                const double impact = unit(regionPeaks[region] * 2.2) * (0.4 + 0.6 * regions[region].hitStrength);
                rhythmPulse[i] = std::max(rhythmPulse[i], unit(profile * impact));
            }
        }
        double shapePeak = 0;
        for (int i = 0; i < count; ++i) {
            for (int j = 0; j < count; ++j) {
                shape[i] = std::max(shape[i], spatialWeights[i][j] * magnitude[j]);
                activityShape[i] = std::max(activityShape[i], spatialWeights[i][j] * activityMagnitude[j]);
                impulses[i] = std::max(impulses[i], spatialWeights[i][j] * rhythmPulse[j]);
            }
            shapePeak = std::max(shapePeak, shape[i]);
        }
        for (int i = 0; i < count; ++i) {
            const double base = std::pow(std::max(0.0, (shape[i] - controls.valleyFloor) /
                (1 - controls.valleyFloor)), controls.contrast) * gate;
            rhythmBaseline[i] = follow(rhythmBaseline[i], unit(base), dt, controls);
            rhythmFollow[i] = ema(rhythmFollow[i], impulses[i], dt,
                impulses[i] > rhythmFollow[i] ? controls.attackMs / 1000.0 : 0.012);

            const double release = std::clamp(regions[bandRegion[i]].interval * 0.38, 0.055,
                std::max(0.055, controls.releaseMs / 1000.0));
            const double omega = 2 * Pi / std::max(0.12, release * 1.8);
            const double zeta = std::clamp(1 - controls.rebound * 3.8, 0.32, 0.9999);
            const double omegaD = omega * std::sqrt(1 - zeta * zeta);
            const double a = rhythmSpring[i] - impulses[i];
            const double b = (rhythmVelocity[i] + zeta * omega * a) / omegaD;
            const double decay = std::exp(-zeta * omega * dt);
            const double co = std::cos(omegaD * dt), si = std::sin(omegaD * dt);
            rhythmSpring[i] = impulses[i] + decay * (a * co + b * si);
            rhythmVelocity[i] = decay * (-zeta * omega * (a * co + b * si) + omegaD * (-a * si + b * co));
            result.bars[0][i] = unit(rhythmBaseline[i]);
            if (base > 1) result.clipped[0] += 1.0 / count;
            const double bed = (1 - controls.coupling) * rhythmBaseline[i];
            const double punch = controls.coupling * 1.4;
            const double direct = bed + punch * rhythmFollow[i];
            const double elastic = bed + punch * std::max(0.0, rhythmSpring[i]);
            result.bars[1][i] = unit(direct);
            result.bars[2][i] = unit(elastic);
            if (direct > 1) result.clipped[1] += 1.0 / count;
            if (elastic > 1) result.clipped[2] += 1.0 / count;
            const double relativeShape = std::pow(unit(shape[i] / std::max(shapePeak, 0.025)), controls.contrast);
            commonShape[i] = ema(commonShape[i], relativeShape, dt, relativeShape > commonShape[i] ? 0.035 : 0.16);
            const double coherentBed = (1 - controls.coupling) * rhythmBaseline[i];
            const double following = coherentBed + controls.coupling * commonShape[i] * std::max(0.0, commonFollow);
            const double kicking = coherentBed + controls.coupling * commonShape[i] * std::max(0.0, commonKick);
            result.bars[3][i] = unit(following);
            result.bars[4][i] = unit(kicking);
            if (following > 1) result.clipped[3] += 1.0 / count;
            if (kicking > 1) result.clipped[4] += 1.0 / count;
            const double snapping = coherentBed + controls.coupling * commonShape[i] * std::max(0.0, commonSnap);
            const double absoluteShape = std::pow(std::max(0.0, (shape[i] - controls.valleyFloor) /
                (1 - controls.valleyFloor)), controls.contrast);
            rawCommonShape[i] = ema(rawCommonShape[i], absoluteShape, dt,
                absoluteShape > rawCommonShape[i] ? 0.006 : 0.16);
            const double preserving = coherentBed + controls.coupling * rawCommonShape[i] * (0.15 + 0.85 * continuousLevel);
            result.bars[5][i] = unit(snapping);
            result.bars[6][i] = unit(preserving);
            if (snapping > 1) result.clipped[5] += 1.0 / count;
            if (preserving > 1) result.clipped[6] += 1.0 / count;
            fastCommonShape[i] = ema(fastCommonShape[i], relativeShape, dt,
                relativeShape > fastCommonShape[i] ? 0.006 : 0.16);
            const double fastShaped = coherentBed + controls.coupling * fastCommonShape[i] * std::max(0.0, commonSnap);
            result.bars[7][i] = unit(fastShaped);
            if (fastShaped > 1) result.clipped[7] += 1.0 / count;
            const double noveltyShaped = coherentBed + controls.coupling * fastCommonShape[i] * std::max(0.0, unifiedMotion);
            const double noveltyAmplitude = coherentBed + controls.coupling * rawCommonShape[i] *
                (0.15 + 0.85 * std::max(0.0, unifiedMotion));
            result.bars[12][i] = unit(noveltyShaped);
            result.bars[13][i] = unit(noveltyAmplitude);
            if (noveltyShaped > 1) result.clipped[12] += 1.0 / count;
            if (noveltyAmplitude > 1) result.clipped[13] += 1.0 / count;
            const double localTarget = std::pow(std::max(0.0, (activityShape[i] - controls.valleyFloor) /
                (1 - controls.valleyFloor)), controls.contrast);
            for (int candidate = 0; candidate < 2; ++candidate) {
                auto& state = localActivityShape[candidate][i];
                const double localRelease = candidate == 0 ? 0.16 : BandActivity<MotionBandCapacity>::sourceTimeConstant(0.15);
                state = ema(state, localTarget, dt, localTarget > state ? 0.006 : localRelease);
                const double value = coherentBed + controls.coupling * (0.15 * rawCommonShape[i] + 0.85 * state);
                result.bars[14 + candidate][i] = unit(value);
                if (value > 1) result.clipped[14 + candidate] += 1.0 / count;
            }
            const double continuousBody = coherentBed + controls.coupling * rawCommonShape[i];
            result.bars[16][i] = unit(continuousBody);
            if (continuousBody > 1) result.clipped[16] += 1.0 / count;
            std::array<double, 4> toneEnvelope{};
            for (int j = 0; j < count; ++j) {
                toneEnvelope[0] = std::max(toneEnvelope[0], spatialWeights[i][j] * toneFrame.fixed[j] * gain / .16);
                toneEnvelope[1] = std::max(toneEnvelope[1], spatialWeights[i][j] * toneFrame.variable[j] * gain / .16);
                toneEnvelope[2] = std::max(toneEnvelope[2], spatialWeights[i][j] * toneFrame.covered[j] * gain / .16);
                toneEnvelope[3] = std::max(toneEnvelope[3], spatialWeights[i][j] * toneFrame.continuous[j] * gain / .16);
            }
            for (int candidate = 0; candidate < 2; ++candidate) {
                const double target = std::pow(std::max(0.0, (toneEnvelope[candidate] - controls.valleyFloor) /
                    (1 - controls.valleyFloor)), controls.contrast);
                auto& state = toneShape[candidate][i];
                state = ema(state, target, dt, target > state ? .006 : .16);
                const double value = coherentBed + controls.coupling * state;
                result.bars[17 + candidate][i] = unit(value);
                if (value > 1) result.clipped[17 + candidate] += 1.0 / count;
                if (candidate == 1) {
                    const double nativeValue = coherentBed + controls.coupling * target;
                    result.bars[19][i] = unit(nativeValue);
                    if (nativeValue > 1) result.clipped[19] += 1.0 / count;
                }
            }
            for (int candidate = 2; candidate < 4; ++candidate) {
                const double target = std::pow(std::max(0.0, (toneEnvelope[candidate] - controls.valleyFloor) /
                    (1 - controls.valleyFloor)), controls.contrast);
                const double value = coherentBed + controls.coupling * target;
                result.bars[18 + candidate][i] = unit(value);
                if (value > 1) result.clipped[18 + candidate] += 1.0 / count;
            }
            std::array<double, 4> detailed{};
            for (int j = 0; j < count; ++j) {
                detailed[0] = std::max(detailed[0], spatialWeights[i][j] * longMagnitude[j]);
                detailed[1] = std::max(detailed[1], spatialWeights[i][j] * hybridMagnitude[j]);
                detailed[2] = std::max(detailed[2], narrowWeights[i][j] * hybridMagnitude[j]);
                detailed[3] = std::max(detailed[3], narrowWeights[i][j] * hybridPeak[j]);
            }
            for (int candidate = 0; candidate < 4; ++candidate) {
                const double target = std::pow(std::max(0.0, (detailed[candidate] - controls.valleyFloor) /
                    (1 - controls.valleyFloor)), controls.contrast);
                auto& state = detailStates[candidate][i];
                state = ema(state, target, dt, target > state ? 0.006 : 0.16);
                const double value = coherentBed + controls.coupling * state * (0.15 + 0.85 * continuousLevel);
                result.bars[8 + candidate][i] = unit(value);
                if (value > 1) result.clipped[8 + candidate] += 1.0 / count;
            }
            rhythmHistory[i] = ema(rhythmHistory[i], compressed[i], dt, 0.016);
        }
        result.accent = strongest;
        result.accents = std::accumulate(result.regionEvents.begin(), result.regionEvents.end(), std::uint64_t(0));
    }

    ~Impl()
    {
        {
            std::lock_guard<std::mutex> guard(PlanMutex);
            fftw_destroy_plan(plan);
        }
        fftw_free(input);
        fftw_free(output);
    }

    void analyse()
    {
        const double dt = double(MotionHop) / rate;
        const double time = double(samples) / rate;
        std::fill(power.begin(), power.end(), 0.0);
        for (int ch = 0; ch < channels; ++ch) {
            for (int i = 0; i < size; ++i) input[i] = ring[ch][(write + i) % size] * window[i];
            fftw_execute(plan);
            for (int k = 0; k <= size / 2; ++k) {
                const double oneSided = k == 0 || k == size / 2 ? 1 : 2;
                power[k] += oneSided * (output[k][0] * output[k][0] + output[k][1] * output[k][1])
                    / (size * windowPower * channels);
            }
        }
        const double rms = std::sqrt(std::accumulate(power.begin(), power.end(), 0.0));
        const double rmsDb = 20 * std::log10(std::max(rms, 1e-6));
        const double gate = unit((rmsDb + 78) / 14);
        if (!initialized && rms > 0.001) backgroundRms = std::max(rms, 0.025);
        const double adaptation = controls.adapt ? std::clamp(0.12 / std::max(backgroundRms, 0.004), 0.25, 16.0) : 1;
        const double gain = adaptation * std::pow(10.0, controls.gainDb / 20);
        MotionBands levels{}, compressed{}, bandPower{};
        double flux = 0;
        double bassPower = 0;
        for (int k = 1; k <= size / 2 && k * double(rate) / size < 180; ++k) bassPower += power[k];
        const double bass = std::sqrt(bassPower);
        for (int band = 0; band < count; ++band) {
            double value = 0;
            for (const auto& item : weights[band]) value += power[item.first] * item.second;
            bandPower[band] = value;
            const double db = 10 * std::log10(std::max(value * gain * gain, 1e-12));
            levels[band] = unit((db + 64) / 56) * gate;
            compressed[band] = std::log1p(100 * std::sqrt(value) / std::max(backgroundRms, 0.004));
            flux += std::max(0.0, compressed[band] - previousLog[band]) / count;
        }
        const double relative = unit(std::max(0.0, std::log2(std::max(rms / std::max(backgroundRms, 0.004), 1.0))) / 2);
        const double energyRise = unit((rms - fastRms) / std::max(fastRms, 0.015));
        const double bassRise = unit((bass - fastBass) / std::max(fastBass, 0.008));
        const double fluxStrength = unit((flux - 1.5 * fluxMean - 0.006) / (fluxMean * 3 + 0.035));
        double strength = controls.accentMode == 0 ? energyRise * 0.8 + relative * 0.2 :
            controls.accentMode == 1 ? fluxStrength : std::max(fluxStrength, 0.65 * energyRise + 0.35 * bassRise);
        strength = unit(strength * controls.sensitivity) * gate;
        if (strength < 0.10) accentArmed = true;
        const bool event = initialized && accentArmed && strength > 0.18 && time - lastAccent > 0.085;
        if (event) {
            accentArmed = false;
            lastAccent = time;
            accentEnvelope = std::max(accentEnvelope, strength);
            ++result.accents;
        } else accentEnvelope *= std::exp(-dt / (controls.releaseMs / 1000.0));

        const double release = controls.releaseMs / 1000.0;
        const double alpha = std::exp(-dt / std::max(0.012, release * 0.32));
        const double maxLevel = std::max(0.1, *std::max_element(levels.begin(), levels.end()));
        if (controls.rhythmStudy) {
            result.clipped.fill(0);
            result.flux = fluxStrength;
            analyseRhythm(bandPower, gain, gate, dt, time);
        } else if (controls.shapeStudy) {
            analyseShapes(bandPower, gain, gate, dt);
        } else {
        for (int i = 0; i < count; ++i) {
            ar[i] = follow(ar[i], levels[i], dt, controls);
            gravity[i] = std::max(0.0, std::max(levels[i], gravity[i]) - dt / release);
            double falling = levels[i];
            if (levels[i] < previousFall[i]) {
                falling = std::max(0.0, peaks[i] * (1 - ages[i] * ages[i] / (release * release)));
                ages[i] += dt;
            } else {
                peaks[i] = levels[i];
                ages[i] = 0;
            }
            previousFall[i] = falling;
            memory[i] = (1 - alpha) * falling + alpha * memory[i];
            const double shape = 0.22 + 0.78 * levels[i] / maxLevel;
            const double target = ((1 - controls.coupling) * levels[i]
                + controls.coupling * shape * (0.10 + 0.90 * accentEnvelope)) * gate;
            shared[i] = follow(shared[i], target, dt, controls);

            const double zeta = std::clamp(0.94 - controls.rebound * 2.8, 0.48, 0.94);
            const double omega = 2 * Pi / std::max(0.09, release * 0.8);
            const double omegaD = omega * std::sqrt(1 - zeta * zeta);
            const double a = spring[i] - target;
            const double b = (velocity[i] + zeta * omega * a) / omegaD;
            const double decay = std::exp(-zeta * omega * dt);
            const double co = std::cos(omegaD * dt), si = std::sin(omegaD * dt);
            spring[i] = target + decay * (a * co + b * si);
            velocity[i] = decay * (-zeta * omega * (a * co + b * si) + omegaD * (-a * si + b * co));

            result.bars[0][i] = levels[i];
            result.bars[1][i] = unit(ar[i]);
            result.bars[2][i] = unit(gravity[i]);
            result.bars[3][i] = unit(memory[i]);
            result.bars[5][i] = unit(shared[i]);
            result.bars[6][i] = unit(spring[i]);
        }
        for (int i = 0; i < count; ++i) {
            double spread = ar[i];
            for (int j = 0; j < count; ++j)
                spread = std::max(spread, ar[j] * std::pow(1.8, -std::abs(i - j)));
            result.bars[4][i] = unit(ar[i] * (1 - controls.coupling) + spread * controls.coupling);
        }
        }
        for (int row = 0; row < MotionVariantCount; ++row) {
            result.means[row] = std::accumulate(result.bars[row].begin(), result.bars[row].begin() + count, 0.0) / count;
            result.maxima[row] = *std::max_element(result.bars[row].begin(), result.bars[row].begin() + count);
        }
        previousLog = compressed;
        if (rms > 0.0002) backgroundRms = ema(backgroundRms, rms, dt, rms > backgroundRms ? 0.7 : 7.0);
        fastRms = ema(fastRms, rms, dt, 0.075);
        fastBass = ema(fastBass, bass, dt, 0.065);
        fluxMean = ema(fluxMean, flux, dt, 0.45);
        initialized = true;
        result.audioTime = time;
        result.samples = samples;
        result.rmsDb = rmsDb;
        result.autoGainDb = 20 * std::log10(adaptation);
        if (!controls.rhythmStudy) result.accent = accentEnvelope;
        result.flux = fluxStrength;
        result.relativeEnergy = relative;
        result.transient = event ? strength : 0;
    }
};

MotionAnalyser::MotionAnalyser(int rate, int size) : impl(std::make_unique<Impl>(rate, size)) {}
MotionAnalyser::~MotionAnalyser() = default;
void MotionAnalyser::setControls(const MotionControls& value)
{
    const auto& old = impl->controls;
    if (old.shapeStudy != value.shapeStudy || old.rhythmStudy != value.rhythmStudy || old.bandCount != value.bandCount ||
        old.lowFrequency != value.lowFrequency || old.highFrequency != value.highFrequency || old.logFrequency != value.logFrequency)
        impl->configure(value);
    impl->controls = value;
}
MotionFrame MotionAnalyser::frame() const { return impl->result; }

void MotionAnalyser::push(const float* values, std::size_t frames, int channels)
{
    if (!values || channels < 1) return;
    impl->channels = std::min(channels, MaxChannels);
    const double bassAlpha = 1 - std::exp(-2 * Pi * 180 / impl->rate);
    for (std::size_t i = 0; i < frames; ++i) {
        if (impl->detail) impl->detail->pushFrame(values + i * channels, impl->channels);
        if (impl->tones) impl->tones->pushFrame(values + i * channels, impl->channels);
        double energy = 0, bassEnergy = 0;
        for (int ch = 0; ch < impl->channels; ++ch) {
            const float x = values[i * channels + ch];
            const float sample = std::isfinite(x) ? std::clamp(x, -1.0f, 1.0f) : 0;
            impl->ring[ch][impl->write] = sample;
            impl->bassFilter[ch] += bassAlpha * (sample - impl->bassFilter[ch]);
            energy += sample * sample / impl->channels;
            bassEnergy += impl->bassFilter[ch] * impl->bassFilter[ch] / impl->channels;
        }
        impl->hopEnergy += energy;
        impl->hopBassEnergy += bassEnergy;
        impl->write = (impl->write + 1) % impl->size;
        ++impl->samples;
        if (impl->samples % MotionHop == 0) {
            const double dt = double(MotionHop) / impl->rate;
            impl->shortEnergy = ema(impl->shortEnergy, std::sqrt(impl->hopEnergy / MotionHop), dt, 0.008);
            impl->shortBassEnergy = ema(impl->shortBassEnergy, std::sqrt(impl->hopBassEnergy / MotionHop), dt, 0.008);
            if (impl->samples >= static_cast<std::uint64_t>(impl->size)) impl->analyse();
            impl->energyReference = ema(impl->energyReference, impl->shortEnergy, dt, 0.065);
            impl->bassReference = ema(impl->bassReference, impl->shortBassEnergy, dt, 0.065);
            impl->hopEnergy = impl->hopBassEnergy = 0;
        }
    }
}

float motionSample(MotionSource source, std::uint64_t index, int rate)
{
    const double t = double(index) / rate;
    if (source == MotionSource::Tone) return float(0.13 * std::sin(2 * Pi * 440 * t));
    if (source == MotionSource::Silence || source == MotionSource::System || source == MotionSource::File) return 0;
    if (source == MotionSource::Clusters) {
        const double a = std::fmod(t, 0.7);
        const double env = (1 - std::exp(-a * 250)) * std::exp(-a * 12);
        const std::array<double, 5> frequencies{250, 590, 850, 1320, 1680};
        const std::array<double, 5> amplitudes{1.0, 0.85, 0.65, 0.9, 0.7};
        double value = 0;
        for (int i = 0; i < 5; ++i) value += amplitudes[i] * std::sin(2 * Pi * frequencies[i] * t);
        return float(0.055 * env * value);
    }
    const std::uint32_t hash = static_cast<std::uint32_t>(index * 747796405u + 2891336453u);
    const double noise = double((hash ^ (hash >> 13)) & 65535) / 32768 - 1;
    if (source == MotionSource::Hit) {
        const double a = t - 1.0;
        return a >= 0 && a < 0.7 ? float(0.65 * std::exp(-a * 23) * (std::sin(2 * Pi * 90 * a) + 0.2 * noise)) : 0;
    }
    if (source == MotionSource::Sparse) {
        const double a = std::fmod(t, 1.4);
        const double note = std::array<double, 4>{220, 261.6256, 329.6276, 293.6648}[int(t / 1.4) % 4];
        const double env = (1 - std::exp(-a * 18)) * std::exp(-a * 2.7);
        return float(env * (0.10 * std::sin(2 * Pi * note * t) + 0.045 * std::sin(2 * Pi * note * 2 * t)
            + 0.02 * std::sin(2 * Pi * note * 3 * t)));
    }
    const double period = source == MotionSource::Rock ? 0.43 : 0.5;
    const double beat = std::fmod(t, period);
    const double snare = std::fmod(t + period, period * 2);
    const double hat = std::fmod(t, period / 2);
    const double kick = 0.48 * std::exp(-beat * 25) * std::sin(2 * Pi * (48 * beat + 2.8 * (1 - std::exp(-beat * 30))));
    const double drum = 0.18 * std::exp(-snare * 30) * noise + 0.045 * std::exp(-hat * 100) * noise;
    const double note = std::array<double, 4>{110, 130.8128, 146.8324, 98}[int(t / (period * 4)) % 4];
    const double pluck = std::exp(-beat * 5);
    const double tone = std::sin(2 * Pi * note * t) + 0.5 * std::sin(2 * Pi * note * 1.5 * t)
        + 0.25 * std::sin(2 * Pi * note * 2 * t);
    const double musical = source == MotionSource::Rock ? 0.07 * std::tanh(tone * 2.5) * pluck :
        0.055 * tone * pluck + 0.018 * std::sin(2 * Pi * note * 4 * t);
    const double section = t > 8 && t < 12 ? 0.32 : 1.0;
    return float(std::clamp(section * (kick + drum + musical), -1.0, 1.0));
}
