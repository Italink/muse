#include "Analysis.h"
#include <fftw3.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <utility>

namespace spectrum {
namespace {
constexpr double Pi = 3.14159265358979323846;
constexpr int HistorySize = 8192;
std::mutex planMutex;
double unit(double value) { return std::clamp(value, 0.0, 1.0); }
double ema(double value, double target, double dt, double seconds)
{ return target + (value - target) * std::exp(-dt / seconds); }
}

void validateAnalysisConfig(const AnalysisConfig& config)
{
    if (config.bandCount < 16 || config.bandCount > 160 ||
        !std::isfinite(config.lowFrequency) || !std::isfinite(config.highFrequency) ||
        config.lowFrequency < 1 || config.highFrequency <= config.lowFrequency ||
        config.highFrequency > 96000 || !std::isfinite(config.gainDb) || std::abs(config.gainDb) > 24)
        throw std::invalid_argument("Invalid spectrum configuration");
}

struct SpectrumAnalyzer::Impl {
    struct Band {
        double cosine = 0, sine = 0, windowSum = 0;
        std::vector<double> window;
        std::vector<std::pair<int, double>> bins;
    };
    int rate, channels, write = 0;
    AnalysisConfig config;
    std::uint64_t samples = 0;
    std::vector<std::vector<float>> history;
    std::vector<Band> bands;
    std::vector<std::vector<double>> spatial;
    std::vector<double> window, power, baseline;
    double windowPower = 0, backgroundRms = .03;
    bool initialized = false;
    double* input = nullptr;
    fftw_complex* output = nullptr;
    fftw_plan plan = nullptr;
    SpectrumFrame frame;

    Impl(int sampleRate, int channelCount, const AnalysisConfig& settings)
        : rate(sampleRate), channels(channelCount), config(settings)
    {
        validateAnalysisConfig(config);
        if (rate < 8000 || rate > 192000 || channels < 1 || channels > 8)
            throw std::invalid_argument("Expected 8000-192000 Hz and 1-8 channels");
        history.assign(channels, std::vector<float>(HistorySize));
        bands.resize(config.bandCount);
        baseline.resize(config.bandCount);
        spatial.assign(config.bandCount, std::vector<double>(config.bandCount));
        window.resize(FftSize); power.resize(FftSize / 2 + 1);
        frame.sampleRate = rate; frame.channels = channels;
        frame.heights.resize(config.bandCount); frame.frequencies.resize(config.bandCount);
        for (int i = 0; i < FftSize; ++i) {
            window[i] = .5 - .5 * std::cos(2 * Pi * i / (FftSize - 1));
            windowPower += window[i] * window[i];
        }
        const double low = std::min(config.lowFrequency, rate * .45);
        const double high = std::max(low + 1, std::min(config.highFrequency, rate / 2.0));
        const auto edge = [&](int i) { return low * std::pow(high / low, double(i) / config.bandCount); };
        const double binWidth = double(rate) / FftSize;
        for (int i = 0; i < config.bandCount; ++i) {
            auto& band = bands[i];
            const double first = edge(i), last = edge(i + 1);
            const double frequency = std::sqrt(first * last);
            frame.frequencies[i] = frequency;
            const double omega = 2 * Pi * frequency / rate;
            band.cosine = std::cos(omega); band.sine = std::sin(omega);
            const double bandwidth = last - first + double(rate) / HistorySize;
            const int length = std::clamp(int(rate / bandwidth), 2 * HopSize, HistorySize);
            band.window.resize(length);
            for (int n = 0; n < length; ++n) {
                band.window[n] = .5 - .5 * std::cos(2 * Pi * n / (length - 1));
                band.windowSum += band.window[n];
            }
            for (int bin = 1; bin <= FftSize / 2; ++bin) {
                const double overlap = std::min(last, (bin + .5) * binWidth) - std::max(first, (bin - .5) * binWidth);
                if (overlap > 0) band.bins.emplace_back(bin, overlap / binWidth);
            }
            for (int j = 0; j < config.bandCount; ++j) {
                const double distance = (i - j) / 1.5;
                spatial[i][j] = std::abs(distance) > 4 ? 0 : std::exp(-.5 * distance * distance);
            }
        }
        frame.shortestWindowMs = bands.back().window.size() * 1000.0 / rate;
        frame.longestWindowMs = bands.front().window.size() * 1000.0 / rate;
        input = static_cast<double*>(fftw_malloc(sizeof(double) * FftSize));
        output = static_cast<fftw_complex*>(fftw_malloc(sizeof(fftw_complex) * power.size()));
        if (input && output) {
            std::lock_guard<std::mutex> lock(planMutex);
            plan = fftw_plan_dft_r2c_1d(FftSize, input, output, FFTW_ESTIMATE);
        }
        if (!plan) {
            fftw_free(input); fftw_free(output);
            throw std::runtime_error("Spectrum FFT allocation or planning failed");
        }
    }

    ~Impl()
    {
        { std::lock_guard<std::mutex> lock(planMutex); fftw_destroy_plan(plan); }
        fftw_free(input); fftw_free(output);
    }

    void analyse()
    {
        std::fill(power.begin(), power.end(), 0);
        for (int ch = 0; ch < channels; ++ch) {
            for (int i = 0; i < FftSize; ++i)
                input[i] = history[ch][(write + HistorySize - FftSize + i) % HistorySize] * window[i];
            fftw_execute(plan);
            for (int k = 0; k <= FftSize / 2; ++k) {
                const double side = k == 0 || k == FftSize / 2 ? 1 : 2;
                power[k] += side * (output[k][0] * output[k][0] + output[k][1] * output[k][1]) /
                    (FftSize * windowPower * channels);
            }
        }
        const double rms = std::sqrt(std::accumulate(power.begin(), power.end(), 0.0));
        const double rmsDb = 20 * std::log10(std::max(rms, 1e-6));
        const double gate = unit((rmsDb + 78) / 14);
        if (!initialized && rms > .001) backgroundRms = std::max(rms, .025);
        const double adaptation = config.adapt ? std::clamp(.12 / std::max(backgroundRms, .004), .25, 16.0) : 1;
        const double gain = adaptation * std::pow(10.0, config.gainDb / 20);
        std::array<double, 160> magnitudes{}, tones{};
        for (int i = 0; i < config.bandCount; ++i) {
            const auto& band = bands[i];
            double integrated = 0;
            for (const auto& bin : band.bins) integrated += power[bin.first] * bin.second;
            magnitudes[i] = std::sqrt(integrated) * gain / .16;
            double tonePower = 0;
            const int length = int(band.window.size());
            for (int ch = 0; ch < channels; ++ch) {
                double first = 0, second = 0;
                int index = (write + HistorySize - length) % HistorySize;
                for (int n = 0; n < length; ++n) {
                    const double next = history[ch][index] * band.window[n] + 2 * band.cosine * first - second;
                    second = first; first = next;
                    if (++index == HistorySize) index = 0;
                }
                const double real = first - second * band.cosine, imaginary = second * band.sine;
                tonePower += (real * real + imaginary * imaginary) / (band.windowSum * band.windowSum * channels);
            }
            tones[i] = std::sqrt(2 * tonePower);
        }
        const double dt = double(HopSize) / rate;
        for (int i = 0; i < config.bandCount; ++i) {
            double shape = 0, tone = 0;
            for (int j = 0; j < config.bandCount; ++j) {
                shape = std::max(shape, spatial[i][j] * magnitudes[j]);
                tone = std::max(tone, spatial[i][j] * tones[j] * gain / .16);
            }
            const double base = std::pow(std::max(0.0, (shape - .02) / (1 - .02)), 1.2) * gate;
            baseline[i] = ema(baseline[i], unit(base), dt, base > baseline[i] ? .006 : .180);
            const double target = std::pow(std::max(0.0, (tone - .02) / (1 - .02)), 1.2);
            frame.heights[i] = unit((1 - .85) * baseline[i] + .85 * target);
        }
        if (rms > .0002) backgroundRms = ema(backgroundRms, rms, dt, rms > backgroundRms ? .7 : 7.0);
        initialized = true;
        frame.samples = samples; frame.audioTime = double(samples) / rate;
        frame.rmsDb = rmsDb; frame.autoGainDb = 20 * std::log10(adaptation);
    }
};

SpectrumAnalyzer::SpectrumAnalyzer(int sampleRate, int channels, const AnalysisConfig& config)
    : impl(std::make_unique<Impl>(sampleRate, channels, config)) {}
SpectrumAnalyzer::~SpectrumAnalyzer() = default;
SpectrumFrame SpectrumAnalyzer::snapshot() const { return impl->frame; }
void SpectrumAnalyzer::reset() { impl = std::make_unique<Impl>(impl->rate, impl->channels, impl->config); }
void SpectrumAnalyzer::push(const float* values, std::size_t frames)
{
    if (!values && frames) throw std::invalid_argument("PCM pointer is null");
    for (std::size_t i = 0; i < frames; ++i) {
        for (int ch = 0; ch < impl->channels; ++ch) {
            const float x = values[i * impl->channels + ch];
            impl->history[ch][impl->write] = std::isfinite(x) ? std::clamp(x, -1.0f, 1.0f) : 0;
        }
        impl->write = (impl->write + 1) % HistorySize;
        if (++impl->samples >= FftSize && impl->samples % HopSize == 0) impl->analyse();
    }
}
}
