#include <spectrum/Analysis.h>
#include "private/ToneKernelPrivate.h"
#include "private/RhythmTrackerPrivate.h"
#include "private/AnalysisAccessPrivate.h"
#include "private/FftPlanningPrivate.h"
#ifndef SPECTRUM_BUILTIN_FFT
#    include <fftw3.h>
#endif
#include <algorithm>
#include <array>
#include <cmath>
#include <chrono>
#include <mutex>
#include <map>
#include <numeric>
#include <stdexcept>
#include <utility>
#ifdef SPECTRUM_AVX2_BACKEND
#    include <intrin.h>
#endif

namespace spectrum {
namespace detail {
std::mutex &fftPlanningMutex()
{
    static std::mutex mutex;
    return mutex;
}
} // namespace detail
#ifdef _MSC_VER
#    define SPECTRUM_NOINLINE __declspec(noinline)
#else
#    define SPECTRUM_NOINLINE __attribute__((noinline))
#endif
#if defined(SPECTRUM_AVX2_BACKEND) || defined(SPECTRUM_WASM_SIMD_BACKEND)
#    define SPECTRUM_HAS_VECTOR_TONE 1
#endif
namespace {
constexpr double Pi = 3.14159265358979323846;
constexpr int HistorySize = 8192;
#ifdef SPECTRUM_BUILTIN_FFT
struct BuiltinRadix2Fft {
    static constexpr int Size = SpectrumAnalyzer::FftSize;
    static constexpr int Half = Size / 2;
    std::array<int, Size> bitRev{};
    std::array<double, Half> cosTable{};
    std::array<double, Half> sinTable{};
    std::array<double, Size> re{};
    std::array<double, Size> im{};

    BuiltinRadix2Fft() noexcept
    {
        int bits = 0;
        for (int n = Size; n > 1; n >>= 1)
            ++bits;
        for (int i = 0; i < Size; ++i) {
            int x = i, r = 0;
            for (int b = 0; b < bits; ++b) {
                r = (r << 1) | (x & 1);
                x >>= 1;
            }
            bitRev[i] = r;
        }
        for (int i = 0; i < Half; ++i) {
            const double angle = -2.0 * Pi * i / Size;
            cosTable[i] = std::cos(angle);
            sinTable[i] = std::sin(angle);
        }
    }

    void accumulatePower(const float *recent,
                         const double *win,
                         double windowPower,
                         int channels,
                         double *power) noexcept
    {
        for (int i = 0; i < Size; ++i) {
            const int rev = bitRev[i];
            re[rev] = double(recent[i]) * win[i];
            im[rev] = 0.0;
        }
        for (int len = 2; len <= Size; len <<= 1) {
            const int half = len >> 1;
            const int step = Size / len;
            for (int i = 0; i < Size; i += len) {
                for (int j = 0; j < half; ++j) {
                    const int k = j * step;
                    const double wr = cosTable[k];
                    const double wi = sinTable[k];
                    const int u = i + j;
                    const int v = u + half;
                    const double tr = wr * re[v] - wi * im[v];
                    const double ti = wr * im[v] + wi * re[v];
                    re[v] = re[u] - tr;
                    im[v] = im[u] - ti;
                    re[u] += tr;
                    im[u] += ti;
                }
            }
        }
        const double denom = double(Size) * windowPower * channels;
        for (int k = 0; k <= Half; ++k) {
            const double side = (k == 0 || k == Half) ? 1.0 : 2.0;
            power[k] += side * (re[k] * re[k] + im[k] * im[k]) / denom;
        }
    }
};
#endif
bool supportsVectorTone() noexcept
{
#ifdef SPECTRUM_WASM_SIMD_BACKEND
    return true;
#elif defined(SPECTRUM_AVX2_BACKEND)
    int cpu[4]{};
    __cpuid(cpu, 0);
    if (cpu[0] < 7)
        return false;
    __cpuid(cpu, 1);
    if ((cpu[2] & ((1 << 27) | (1 << 28))) != ((1 << 27) | (1 << 28)) || (_xgetbv(0) & 6) != 6)
        return false;
    __cpuidex(cpu, 7, 0);
    return (cpu[1] & (1 << 5)) != 0;
#else
    return false;
#endif
}
double unit(double value)
{
    return std::clamp(value, 0.0, 1.0);
}
double ema(double value, double target, double dt, double seconds)
{
    return target + (value - target) * std::exp(-dt / seconds);
}
using Neighbors = std::vector<std::vector<std::pair<int, double>>>;
Neighbors spatialWeights(int count, double width)
{
    Neighbors weights(count);
    const int radius = int(std::ceil(4 * width));
    for (int i = 0; i < count; ++i) {
        const int first = std::max(0, i - radius), last = std::min(count - 1, i + radius);
        weights[i].reserve(last - first + 1);
        for (int j = first; j <= last; ++j) {
            const double distance = (i - j) / width;
            if (std::abs(distance) <= 4)
                weights[i].emplace_back(j, std::exp(-.5 * distance * distance));
        }
    }
    return weights;
}
bool requiresLayoutRebuild(const AnalysisConfig &current, const AnalysisConfig &next) noexcept
{
    return current.bandCount != next.bandCount || current.lowFrequency != next.lowFrequency ||
           current.highFrequency != next.highFrequency ||
           current.bandwidthOffset != next.bandwidthOffset;
}
} // namespace

void validateAnalysisConfig(const AnalysisConfig &config)
{
    if (config.bandCount < AnalysisConfig::MinBandCount ||
        config.bandCount > AnalysisConfig::MaxBandCount || !std::isfinite(config.lowFrequency) ||
        !std::isfinite(config.highFrequency) || config.lowFrequency < 1 ||
        config.highFrequency <= config.lowFrequency || config.highFrequency > 96000 ||
        !std::isfinite(config.gainDb) || std::abs(config.gainDb) > 24)
        throw std::invalid_argument("Invalid spectrum configuration");
    if (!std::isfinite(config.bandwidthOffset) || config.bandwidthOffset < 0 ||
        config.bandwidthOffset > 8 || !std::isfinite(config.peakWidth) || config.peakWidth < .25 ||
        config.peakWidth > 12 || !std::isfinite(config.contrast) || config.contrast < .5 ||
        config.contrast > 3 || !std::isfinite(config.valleyFloor) || config.valleyFloor < 0 ||
        config.valleyFloor > .3 || !std::isfinite(config.toneWeight) || config.toneWeight < 0 ||
        config.toneWeight > 1)
        throw std::invalid_argument("Invalid spectrum response or shaping configuration");
}

struct SpectrumAnalyzer::Impl {
    struct RhythmInput {
        detail::RhythmTracker tracker;
        std::vector<std::vector<float>> history;
        int write = 0, nonzero = 0;
        std::uint64_t samples = 0;
        RhythmInput(int rate, int channels)
            : tracker(rate, FftSize, HopSize),
              history(channels, std::vector<float>(2 * FftSize))
        {
        }
    };
    struct Band {
        double cosine = 0, sine = 0, windowSum = 0;
        int length = 0;
        std::shared_ptr<const detail::ToneWindow> window;
        std::vector<std::pair<int, double>> bins;
    };
    int rate, channels, write = 0;
    int nonzeroSamples = 0;
    AnalysisConfig config;
    std::uint64_t samples = 0;
    std::vector<std::vector<float>> history;
    std::vector<Band> bands;
    Neighbors spatial;
    std::vector<double> window, power, baseline;
    std::vector<double> magnitudes, tones, vectorPower;
    double windowPower = 0, backgroundRms = .03;
    double attackDecay = 0, releaseDecay = 0;
    bool initialized = false;
    bool rhythmEnabled = true;
    std::uint64_t spectrumUpdates = 0;
#ifdef SPECTRUM_BUILTIN_FFT
    BuiltinRadix2Fft builtinFft;
#else
    double *input = nullptr;
    fftw_complex *output = nullptr;
    fftw_plan plan = nullptr;
#endif
    SpectrumFrame frame;
    std::unique_ptr<RhythmInput> rhythm;
    bool vectorized = supportsVectorTone();
    std::vector<detail::ToneBatch> toneBatches;

    Impl(int sampleRate, int channelCount, const AnalysisConfig &settings)
        : rate(sampleRate),
          channels(channelCount),
          config(settings)
    {
        validateAnalysisConfig(config);
        if (rate < 8000 || rate > 192000 || channels < 1 || channels > 8)
            throw std::invalid_argument("Expected 8000-192000 Hz and 1-8 channels");
        rhythm = std::make_unique<RhythmInput>(rate, channels);
        history.assign(channels, std::vector<float>(2 * HistorySize));
        bands.resize(config.bandCount);
        baseline.resize(config.bandCount);
        magnitudes.resize(config.bandCount);
        tones.resize(config.bandCount);
        if (vectorized)
            vectorPower.resize(config.bandCount);
        spatial = spatialWeights(config.bandCount, config.peakWidth);
        window.resize(FftSize);
        power.resize(FftSize / 2 + 1);
        frame.sampleRate = rate;
        frame.channels = channels;
        frame.hopSize = HopSize;
        attackDecay = std::exp(-(double(HopSize) / rate) / .006);
        releaseDecay = std::exp(-(double(HopSize) / rate) / .180);
        frame.heights.resize(config.bandCount);
        frame.frequencies.resize(config.bandCount);
        for (int i = 0; i < FftSize; ++i) {
            window[i] = .5 - .5 * std::cos(2 * Pi * i / (FftSize - 1));
            windowPower += window[i] * window[i];
        }
        const double low = std::min(config.lowFrequency, rate * .45);
        const double high = std::max(low + 1, std::min(config.highFrequency, rate / 2.0));
        const auto edge = [&](int i) {
            return low * std::pow(high / low, double(i) / config.bandCount);
        };
        const double binWidth = double(rate) / FftSize;
        std::map<int, std::shared_ptr<const detail::ToneWindow>> windows;
        for (int i = 0; i < config.bandCount; ++i) {
            auto &band = bands[i];
            const double first = edge(i), last = edge(i + 1);
            const double frequency = std::sqrt(first * last);
            frame.frequencies[i] = frequency;
            const double omega = 2 * Pi * frequency / rate;
            band.cosine = std::cos(omega);
            band.sine = std::sin(omega);
            const double bandwidth =
                last - first + double(rate) / HistorySize * config.bandwidthOffset;
            const double requested = bandwidth > 0 ? rate / bandwidth : HistorySize;
            const int length = int(std::clamp(requested, double(2 * HopSize), double(HistorySize)));
            auto found = windows.find(length);
            if (found == windows.end()) {
                auto values = std::make_shared<detail::ToneWindow>();
                values->values.resize(length);
                for (int n = 0; n < length; ++n) {
                    values->values[n] = .5 - .5 * std::cos(2 * Pi * n / (length - 1));
                    values->sum += values->values[n];
                }
                found = windows.emplace(length, std::move(values)).first;
            }
            band.window = found->second;
            band.length = length;
            band.windowSum = band.window->sum;
            for (int bin = 1; bin <= FftSize / 2; ++bin) {
                const double overlap =
                    std::min(last, (bin + .5) * binWidth) - std::max(first, (bin - .5) * binWidth);
                if (overlap > 0)
                    band.bins.emplace_back(bin, overlap / binWidth);
            }
        }
        frame.shortestWindowMs = bands.back().length * 1000.0 / rate;
        frame.longestWindowMs = bands.front().length * 1000.0 / rate;
        if (vectorized) {
            toneBatches.reserve((config.bandCount + 3) / 4);
            for (int first = 0; first < config.bandCount; first += 4) {
                detail::ToneBatch batch;
                batch.firstBand = first;
                batch.count = std::min(4, config.bandCount - first);
                bool shared = true;
                for (int lane = 0; lane < batch.count; ++lane) {
                    const auto &band = bands[first + lane];
                    batch.length = std::max(batch.length, band.length);
                    shared = shared && band.length == bands[first].length;
                    batch.coefficient[lane] = 2 * band.cosine;
                    batch.cosine[lane] = band.cosine;
                    batch.sine[lane] = band.sine;
                    batch.denominator[lane] = band.windowSum * band.windowSum * channels;
                }
                if (shared)
                    batch.sharedWindow = bands[first].window;
                else {
                    batch.paddedWindow.resize(batch.length);
                    for (int lane = 0; lane < batch.count; ++lane) {
                        const auto &band = bands[first + lane];
                        const int offset = batch.length - band.length;
                        for (int n = 0; n < band.length; ++n)
                            batch.paddedWindow[offset + n].values[lane] = band.window->values[n];
                    }
                }
                toneBatches.push_back(std::move(batch));
            }
            for (auto &band : bands)
                band.window.reset();
        }
#ifndef SPECTRUM_BUILTIN_FFT
        input = static_cast<double *>(fftw_malloc(sizeof(double) * FftSize));
        output = static_cast<fftw_complex *>(fftw_malloc(sizeof(fftw_complex) * power.size()));
        if (input && output) {
            std::lock_guard<std::mutex> lock(detail::fftPlanningMutex());
            plan = fftw_plan_dft_r2c_1d(FftSize, input, output, FFTW_ESTIMATE);
        }
        if (!plan) {
            fftw_free(input);
            fftw_free(output);
            throw std::runtime_error("Spectrum FFT allocation or planning failed");
        }
#endif
    }

    ~Impl()
    {
#ifndef SPECTRUM_BUILTIN_FFT
        {
            std::lock_guard<std::mutex> lock(detail::fftPlanningMutex());
            fftw_destroy_plan(plan);
        }
        fftw_free(input);
        fftw_free(output);
#endif
    }

    template <int ChannelCount> double tonePower(const Band &band, int start) const noexcept
    {
        std::array<double, ChannelCount> first{}, second{};
        std::array<const float *, ChannelCount> source{};
        for (int ch = 0; ch < ChannelCount; ++ch)
            source[ch] = history[ch].data() + start;
        const auto *coefficients = band.window->values.data();
        for (int n = 0; n < band.length; ++n)
            for (int ch = 0; ch < ChannelCount; ++ch) {
                const double next =
                    source[ch][n] * coefficients[n] + 2 * band.cosine * first[ch] - second[ch];
                second[ch] = first[ch];
                first[ch] = next;
            }
        double accumulatedPower = 0;
        for (int ch = 0; ch < ChannelCount; ++ch) {
            const double real = first[ch] - second[ch] * band.cosine,
                         imaginary = second[ch] * band.sine;
            accumulatedPower += (real * real + imaginary * imaginary) /
                                (band.windowSum * band.windowSum * channels);
        }
        return accumulatedPower;
    }

    void transform(const std::vector<std::vector<float>> &source, int position, int size) noexcept
    {
        std::fill(power.begin(), power.end(), 0);
        for (int ch = 0; ch < channels; ++ch) {
            const auto *recent = source[ch].data() + position + size - FftSize;
#ifdef SPECTRUM_BUILTIN_FFT
            builtinFft.accumulatePower(recent, window.data(), windowPower, channels, power.data());
#else
            for (int i = 0; i < FftSize; ++i)
                input[i] = recent[i] * window[i];
            fftw_execute(plan);
            for (int k = 0; k <= FftSize / 2; ++k) {
                const double side = k == 0 || k == FftSize / 2 ? 1 : 2;
                power[k] += side * (output[k][0] * output[k][0] + output[k][1] * output[k][1]) /
                            (FftSize * windowPower * channels);
            }
#endif
        }
    }

    SPECTRUM_NOINLINE void analyseActive() noexcept
    {
        transform(history, write, HistorySize);
        const double rms = std::sqrt(std::accumulate(power.begin(), power.end(), 0.0));
        if (rhythmEnabled && rhythm->samples % HopSize == 0)
            rhythm->tracker.process(power.data(), rhythm->samples);
        const double rmsDb = 20 * std::log10(std::max(rms, 1e-6));
        const double gate = unit((rmsDb + 78) / 14);
        if (!initialized && rms > .001)
            backgroundRms = std::max(rms, .025);
        const double adaptation =
            config.adapt ? std::clamp(.12 / std::max(backgroundRms, .004), .25, 16.0) : 1;
        const double gain = adaptation * std::pow(10.0, config.gainDb / 20);
#ifdef SPECTRUM_HAS_VECTOR_TONE
        if (nonzeroSamples && vectorized) {
            std::array<const float *, 8> historyEnd{};
            for (int ch = 0; ch < channels; ++ch)
                historyEnd[ch] = history[ch].data() + write + HistorySize;
#    ifdef SPECTRUM_WASM_SIMD_BACKEND
            detail::analyseToneWasmSimd(toneBatches.data(),
                                        toneBatches.size(),
                                        historyEnd.data(),
                                        channels,
                                        vectorPower.data());
#    else
            detail::analyseToneAvx2(toneBatches.data(),
                                    toneBatches.size(),
                                    historyEnd.data(),
                                    channels,
                                    vectorPower.data());
#    endif
        }
#endif
        for (int i = 0; nonzeroSamples && i < config.bandCount; ++i) {
            const auto &band = bands[i];
            double integrated = 0;
            for (const auto &bin : band.bins)
                integrated += power[bin.first] * bin.second;
            magnitudes[i] = std::sqrt(integrated) * gain / .16;
#ifdef SPECTRUM_HAS_VECTOR_TONE
            if (vectorized) {
                tones[i] = std::sqrt(2 * vectorPower[i]);
                continue;
            }
#endif
            double tonePower = 0;
            const int length = band.length;
            const int start = write + HistorySize - length;
            if (channels == 1)
                tonePower = this->tonePower<1>(band, start);
            else if (channels == 2)
                tonePower = this->tonePower<2>(band, start);
            else
                for (int ch = 0; ch < channels; ++ch) {
                    double first = 0, second = 0;
                    const auto *source = history[ch].data() + start;
                    const auto *coefficients = band.window->values.data();
                    for (int n = 0; n < length; ++n) {
                        const double next =
                            source[n] * coefficients[n] + 2 * band.cosine * first - second;
                        second = first;
                        first = next;
                    }
                    const double real = first - second * band.cosine,
                                 imaginary = second * band.sine;
                    tonePower += (real * real + imaginary * imaginary) /
                                 (band.windowSum * band.windowSum * channels);
                }
            tones[i] = std::sqrt(2 * tonePower);
        }
        const double dt = double(HopSize) / rate;
        for (int i = 0; i < config.bandCount; ++i) {
            double shape = 0, tone = 0;
            for (const auto &neighbor : spatial[i]) {
                shape = std::max(shape, neighbor.second * magnitudes[neighbor.first]);
                tone = std::max(tone, neighbor.second * tones[neighbor.first] * gain / .16);
            }
            const double base =
                std::pow(std::max(0.0, (shape - config.valleyFloor) / (1 - config.valleyFloor)),
                         config.contrast) *
                gate;
            baseline[i] = unit(base) + (baseline[i] - unit(base)) *
                                           (base > baseline[i] ? attackDecay : releaseDecay);
            const double target =
                std::pow(std::max(0.0, (tone - config.valleyFloor) / (1 - config.valleyFloor)),
                         config.contrast);
            frame.heights[i] =
                unit((1 - config.toneWeight) * baseline[i] + config.toneWeight * target);
        }
        if (rms > .0002)
            backgroundRms = ema(backgroundRms, rms, dt, rms > backgroundRms ? .7 : 7.0);
        initialized = true;
        frame.samples = samples;
        frame.audioTime = double(samples) / rate;
        frame.rmsDb = rmsDb;
        frame.autoGainDb = 20 * std::log10(adaptation);
    }

    void analyse() noexcept
    {
        ++spectrumUpdates;
        const auto started = std::chrono::steady_clock::now();
        if (nonzeroSamples)
            analyseActive();
        else {
            if (rhythmEnabled && rhythm->samples % HopSize == 0)
                rhythm->tracker.process(nullptr, rhythm->samples);
            const double adaptation =
                config.adapt ? std::clamp(.12 / std::max(backgroundRms, .004), .25, 16.0) : 1;
            for (int i = 0; i < config.bandCount; ++i) {
                baseline[i] *= releaseDecay;
                frame.heights[i] = unit((1 - config.toneWeight) * baseline[i]);
            }
            initialized = true;
            frame.samples = samples;
            frame.audioTime = double(samples) / rate;
            frame.rmsDb = -120;
            frame.autoGainDb = 20 * std::log10(adaptation);
        }
        frame.processingMilliseconds =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
                .count();
    }

    void analyseRhythm() noexcept
    {
        if (rhythm->nonzero)
            transform(rhythm->history, rhythm->write, FftSize);
        rhythm->tracker.process(rhythm->nonzero ? power.data() : nullptr, rhythm->samples);
    }
};

SpectrumAnalyzer::SpectrumAnalyzer(int sampleRate, int channels, const AnalysisConfig &config)
    : impl(std::make_unique<Impl>(sampleRate, channels, config))
{
}
SpectrumAnalyzer::~SpectrumAnalyzer() = default;
const SpectrumFrame &detail::AnalysisAccess::spectrum(const SpectrumAnalyzer &analyzer) noexcept
{
    return analyzer.impl->frame;
}
void detail::AnalysisAccess::setRhythmEnabled(SpectrumAnalyzer &analyzer, bool enabled) noexcept
{
    analyzer.impl->rhythmEnabled = enabled;
}
void detail::AnalysisAccess::setRhythmFeatures(SpectrumAnalyzer &analyzer, Feature features)
{
    analyzer.impl->rhythmEnabled =
        any(features & (Feature::Energy | Feature::Onset | Feature::Accent | Feature::Beat));
    analyzer.impl->rhythm->tracker = detail::RhythmTracker(
        analyzer.impl->rate, SpectrumAnalyzer::FftSize, SpectrumAnalyzer::HopSize, features);
}
std::uint64_t detail::AnalysisAccess::spectrumTicks(const SpectrumAnalyzer &analyzer) noexcept
{
    return analyzer.impl->spectrumUpdates;
}
std::uint64_t detail::AnalysisAccess::tempoTicks(const SpectrumAnalyzer &analyzer) noexcept
{
    return analyzer.impl->rhythm->tracker.tempoTicks();
}
const detail::RhythmObservations &
detail::AnalysisAccess::events(const SpectrumAnalyzer &analyzer) noexcept
{
    return analyzer.impl->rhythm->tracker.events();
}
void detail::AnalysisAccess::prepare(SpectrumAnalyzer &analyzer, const AnalysisConfig &config)
{
    analyzer.setConfig(config);
    auto &value = *analyzer.impl;
    value.write = 0;
    value.samples = 0;
    value.nonzeroSamples = 0;
    value.initialized = false;
    value.backgroundRms = .03;
    for (auto &channel : value.history)
        std::fill(channel.begin(), channel.end(), 0);
    std::fill(value.baseline.begin(), value.baseline.end(), 0);
    std::fill(value.power.begin(), value.power.end(), 0);
    std::fill(value.frame.heights.begin(), value.frame.heights.end(), 0);
    value.frame.samples = 0;
    value.frame.audioTime = 0;
    value.frame.rmsDb = -120;
    value.frame.autoGainDb = 0;
    value.frame.processingMilliseconds = 0;
    auto &rhythm = *value.rhythm;
    rhythm.write = 0;
    rhythm.samples = 0;
    rhythm.nonzero = 0;
    for (auto &channel : rhythm.history)
        std::fill(channel.begin(), channel.end(), 0);
    rhythm.tracker =
        detail::RhythmTracker(value.rate, SpectrumAnalyzer::FftSize, SpectrumAnalyzer::HopSize);
}
void detail::AnalysisAccess::apply(SpectrumAnalyzer &analyzer, SpectrumAnalyzer &prepared) noexcept
{
    const auto &current = analyzer.impl->config;
    const auto &next = prepared.impl->config;
    if (requiresLayoutRebuild(current, next)) {
        analyzer.impl.swap(prepared.impl);
        analyzer.impl->rhythm.swap(prepared.impl->rhythm);
    } else {
        std::swap(analyzer.impl->config, prepared.impl->config);
        analyzer.impl->spatial.swap(prepared.impl->spatial);
    }
}
SpectrumFrame SpectrumAnalyzer::snapshot() const
{
    return impl->frame;
}
RhythmFrame SpectrumAnalyzer::rhythmSnapshot() const
{
    return impl->rhythm->tracker.snapshot();
}
void SpectrumAnalyzer::snapshot(SpectrumFrame &destination) const
{
    destination = impl->frame;
}
void SpectrumAnalyzer::reset()
{
    impl = std::make_unique<Impl>(impl->rate, impl->channels, impl->config);
}
void SpectrumAnalyzer::setConfig(const AnalysisConfig &config)
{
    validateAnalysisConfig(config);
    const auto &old = impl->config;
    if (requiresLayoutRebuild(old, config)) {
        auto replacement = std::make_unique<Impl>(impl->rate, impl->channels, config);
        replacement->rhythmEnabled = impl->rhythmEnabled;
        replacement->rhythm = std::move(impl->rhythm);
        impl = std::move(replacement);
    } else {
        if (old.peakWidth != config.peakWidth)
            impl->spatial = spatialWeights(config.bandCount, config.peakWidth);
        impl->config = config;
    }
}
void SpectrumAnalyzer::push(const float *values, std::size_t frames)
{
    if (!values && frames)
        throw std::invalid_argument("PCM pointer is null");
    for (std::size_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < impl->channels; ++ch) {
            const float x = values[i * impl->channels + ch];
            const float sample = std::isfinite(x) ? std::clamp(x, -1.0f, 1.0f) : 0;
            impl->nonzeroSamples += int(sample != 0) - int(impl->history[ch][impl->write] != 0);
            impl->history[ch][impl->write] = sample;
            impl->history[ch][impl->write + HistorySize] = sample;
            auto &rhythm = *impl->rhythm;
            if (impl->rhythmEnabled) {
                rhythm.nonzero += int(sample != 0) - int(rhythm.history[ch][rhythm.write] != 0);
                rhythm.history[ch][rhythm.write] = sample;
                rhythm.history[ch][rhythm.write + FftSize] = sample;
            }
        }
        impl->write = (impl->write + 1) & (HistorySize - 1);
        if (impl->rhythmEnabled) {
            impl->rhythm->write = (impl->rhythm->write + 1) & (FftSize - 1);
            ++impl->rhythm->samples;
        }
        if (++impl->samples >= FftSize && impl->samples % HopSize == 0)
            impl->analyse();
        else if (impl->rhythmEnabled && impl->rhythm->samples >= FftSize &&
                 impl->rhythm->samples % HopSize == 0)
            impl->analyseRhythm();
    }
}
} // namespace spectrum
