#include "MotionAnalyser.h"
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
            for (int bin = 1; bin <= size / 2; ++bin) {
                const double overlap = std::min(high, (bin + 0.5) * width) - std::max(low, (bin - 0.5) * width);
                if (overlap > 0) weights[band].emplace_back(bin, overlap / width);
            }
        }
        result.shapeStudy = value.shapeStudy;
        result.bandCount = count;
        result.lowFrequency = lowFreq;
        result.highFrequency = highFreq;
        result.logFrequency = logarithmic;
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
        for (int row = 0; row < MotionVariantCount; ++row) {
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
        if (controls.shapeStudy) {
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
        result.accent = accentEnvelope;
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
    if (old.shapeStudy != value.shapeStudy || old.bandCount != value.bandCount ||
        old.lowFrequency != value.lowFrequency || old.highFrequency != value.highFrequency || old.logFrequency != value.logFrequency)
        impl->configure(value);
    impl->controls = value;
}
MotionFrame MotionAnalyser::frame() const { return impl->result; }

void MotionAnalyser::push(const float* values, std::size_t frames, int channels)
{
    if (!values || channels < 1) return;
    impl->channels = std::min(channels, MaxChannels);
    for (std::size_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < impl->channels; ++ch) {
            const float x = values[i * channels + ch];
            impl->ring[ch][impl->write] = std::isfinite(x) ? std::clamp(x, -1.0f, 1.0f) : 0;
        }
        impl->write = (impl->write + 1) % impl->size;
        ++impl->samples;
        if (impl->samples >= static_cast<std::uint64_t>(impl->size) && impl->samples % MotionHop == 0) impl->analyse();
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
