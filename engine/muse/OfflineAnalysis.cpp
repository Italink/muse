#include <spectrum/Offline.h>
#include "private/FftPlanningPrivate.h"
#include "private/ToneKernelPrivate.h"
#include <fftw3.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <numeric>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>
#ifdef SPECTRUM_AVX2_BACKEND
#    include <intrin.h>
#endif

namespace spectrum {
namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr double TwoPi = 6.28318530717958647692;
constexpr int FftSize = SpectrumAnalyzer::FftSize;
constexpr int HopSize = SpectrumAnalyzer::HopSize;
constexpr int HistorySize = 8192;
constexpr int PadSize = HistorySize;

bool supportsAvx2Offline() noexcept
{
#ifdef SPECTRUM_AVX2_BACKEND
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

double unit(double value) noexcept
{
    return std::clamp(value, 0.0, 1.0);
}

bool cancelledNow(const OfflineCancelCallback &isCancelled)
{
    return isCancelled && isCancelled();
}

void reportProgress(const OfflineProgressCallback &onProgress, double &lastReported, double value)
{
    if (!onProgress)
        return;
    const double clamped = std::clamp(value, 0.0, 1.0);
    if (clamped >= 1.0 || lastReported < 0.0 || clamped - lastReported >= 0.005) {
        lastReported = clamped;
        onProgress(clamped);
    }
}

std::size_t reflectedIndex(std::int64_t index, std::size_t length) noexcept
{
    if (length <= 1)
        return 0;
    const auto period = static_cast<std::int64_t>(2 * (length - 1));
    index %= period;
    if (index < 0)
        index += period;
    if (index >= static_cast<std::int64_t>(length))
        index = period - index;
    return static_cast<std::size_t>(index);
}

std::vector<double> zeroPhaseEma(const std::vector<double> &input, double dt, double tauSeconds)
{
    const std::size_t count = input.size();
    std::vector<double> output(count, 0.0);
    if (count == 0)
        return output;
    if (tauSeconds <= 0.0 || dt <= 0.0 || count == 1)
        return input;

    const double alpha = 1.0 - std::exp(-dt / tauSeconds);
    const std::size_t initSpan =
        std::min<std::size_t>(count, std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil(3.0 * tauSeconds / dt))));

    double num = 0.0;
    double den = 0.0;
    for (std::size_t i = 0; i < initSpan; ++i) {
        const double w = std::exp(-static_cast<double>(i) * dt / tauSeconds);
        num += input[i] * w;
        den += w;
    }
    double state = den > 0.0 ? num / den : input.front();
    std::vector<double> forward(count);
    for (std::size_t i = 0; i < count; ++i) {
        state += alpha * (input[i] - state);
        forward[i] = state;
    }

    num = 0.0;
    den = 0.0;
    for (std::size_t i = 0; i < initSpan; ++i) {
        const double w = std::exp(-static_cast<double>(i) * dt / tauSeconds);
        num += forward[count - 1 - i] * w;
        den += w;
    }
    state = den > 0.0 ? num / den : forward.back();
    for (std::size_t i = count; i-- > 0;) {
        state += alpha * (forward[i] - state);
        output[i] = state;
    }
    return output;
}

using Neighbors = std::vector<std::vector<std::pair<int, double>>>;

Neighbors buildSpatialWeights(int count, double width)
{
    Neighbors weights(static_cast<std::size_t>(count));
    const int radius = static_cast<int>(std::ceil(4.0 * width));
    for (int i = 0; i < count; ++i) {
        const int first = std::max(0, i - radius);
        const int last = std::min(count - 1, i + radius);
        weights[static_cast<std::size_t>(i)].reserve(static_cast<std::size_t>(last - first + 1));
        for (int j = first; j <= last; ++j) {
            const double distance = (i - j) / width;
            if (std::abs(distance) <= 4.0)
                weights[static_cast<std::size_t>(i)].emplace_back(
                    j, std::exp(-0.5 * distance * distance));
        }
    }
    return weights;
}

struct OfflineBand {
    double cosine = 0.0;
    double sine = 0.0;
    double windowSum = 0.0;
    int length = 0;
    std::shared_ptr<const detail::ToneWindow> window;
    std::vector<std::pair<int, double>> bins;
};

struct SpectrumLayout {
    std::vector<OfflineBand> bands;
    std::vector<double> frequencies;
    std::vector<detail::ToneBatch> toneBatches;
    Neighbors spatial;
    double shortestWindowMs = 0.0;
    double longestWindowMs = 0.0;
    bool vectorized = false;

    SpectrumLayout(int rate, int channels, const AnalysisConfig &config)
        : bands(static_cast<std::size_t>(config.bandCount)),
          frequencies(static_cast<std::size_t>(config.bandCount)),
          spatial(buildSpatialWeights(config.bandCount, config.peakWidth)),
          vectorized(supportsAvx2Offline())
    {
        const double low = std::min(config.lowFrequency, rate * 0.45);
        const double high = std::max(low + 1.0, std::min(config.highFrequency, rate / 2.0));
        const auto edge = [&](int i) {
            return low * std::pow(high / low, static_cast<double>(i) / config.bandCount);
        };
        const double binWidth = static_cast<double>(rate) / FftSize;
        std::map<int, std::shared_ptr<const detail::ToneWindow>> windows;
        for (int i = 0; i < config.bandCount; ++i) {
            auto &band = bands[static_cast<std::size_t>(i)];
            const double first = edge(i);
            const double last = edge(i + 1);
            const double frequency = std::sqrt(first * last);
            frequencies[static_cast<std::size_t>(i)] = frequency;
            const double omega = TwoPi * frequency / rate;
            band.cosine = std::cos(omega);
            band.sine = std::sin(omega);
            const double bandwidth =
                last - first + static_cast<double>(rate) / HistorySize * config.bandwidthOffset;
            const double requested = bandwidth > 0.0 ? rate / bandwidth : HistorySize;
            const int length = static_cast<int>(
                std::clamp(requested, static_cast<double>(2 * HopSize), static_cast<double>(HistorySize)));
            auto found = windows.find(length);
            if (found == windows.end()) {
                auto values = std::make_shared<detail::ToneWindow>();
                values->values.resize(static_cast<std::size_t>(length));
                for (int n = 0; n < length; ++n) {
                    values->values[static_cast<std::size_t>(n)] =
                        0.5 - 0.5 * std::cos(TwoPi * n / (length - 1));
                    values->sum += values->values[static_cast<std::size_t>(n)];
                }
                found = windows.emplace(length, std::move(values)).first;
            }
            band.window = found->second;
            band.length = length;
            band.windowSum = band.window->sum;
            for (int bin = 1; bin <= FftSize / 2; ++bin) {
                const double overlap = std::min(last, (bin + 0.5) * binWidth) -
                                       std::max(first, (bin - 0.5) * binWidth);
                if (overlap > 0.0)
                    band.bins.emplace_back(bin, overlap / binWidth);
            }
        }
        shortestWindowMs = bands.back().length * 1000.0 / rate;
        longestWindowMs = bands.front().length * 1000.0 / rate;

        if (vectorized) {
            toneBatches.reserve(static_cast<std::size_t>((config.bandCount + 3) / 4));
            for (int first = 0; first < config.bandCount; first += 4) {
                detail::ToneBatch batch;
                batch.firstBand = first;
                batch.count = std::min(4, config.bandCount - first);
                bool shared = true;
                for (int lane = 0; lane < batch.count; ++lane) {
                    const auto &band = bands[static_cast<std::size_t>(first + lane)];
                    batch.length = std::max(batch.length, band.length);
                    shared = shared && band.length == bands[static_cast<std::size_t>(first)].length;
                    batch.coefficient[static_cast<std::size_t>(lane)] = 2.0 * band.cosine;
                    batch.cosine[static_cast<std::size_t>(lane)] = band.cosine;
                    batch.sine[static_cast<std::size_t>(lane)] = band.sine;
                    batch.denominator[static_cast<std::size_t>(lane)] =
                        band.windowSum * band.windowSum * channels;
                }
                if (shared) {
                    batch.sharedWindow = bands[static_cast<std::size_t>(first)].window;
                } else {
                    batch.paddedWindow.resize(static_cast<std::size_t>(batch.length));
                    const int batchHalf = batch.length / 2;
                    for (int lane = 0; lane < batch.count; ++lane) {
                        const auto &band = bands[static_cast<std::size_t>(first + lane)];
                        const int offset = batchHalf - band.length / 2;
                        for (int n = 0; n < band.length; ++n)
                            batch.paddedWindow[static_cast<std::size_t>(offset + n)]
                                .values[lane] = band.window->values[static_cast<std::size_t>(n)];
                    }
                }
                toneBatches.push_back(std::move(batch));
            }
        }
    }
};

struct FftWorkspace {
    double *input = nullptr;
    fftw_complex *output = nullptr;
    fftw_plan plan = nullptr;
    std::array<double, FftSize / 2 + 1> power{};

    FftWorkspace()
    {
        input = static_cast<double *>(fftw_malloc(sizeof(double) * FftSize));
        output = static_cast<fftw_complex *>(fftw_malloc(sizeof(fftw_complex) * power.size()));
        if (input && output) {
            std::lock_guard<std::mutex> lock(detail::fftPlanningMutex());
            plan = fftw_plan_dft_r2c_1d(FftSize, input, output, FFTW_ESTIMATE);
        }
        if (!plan) {
            fftw_free(input);
            fftw_free(output);
            input = nullptr;
            output = nullptr;
            throw std::runtime_error("Offline spectrum FFT allocation or planning failed");
        }
    }

    ~FftWorkspace()
    {
        if (plan) {
            std::lock_guard<std::mutex> lock(detail::fftPlanningMutex());
            fftw_destroy_plan(plan);
        }
        fftw_free(input);
        fftw_free(output);
    }

    FftWorkspace(const FftWorkspace &) = delete;
    FftWorkspace &operator=(const FftWorkspace &) = delete;
};

void computeCenteredFftPower(const std::vector<std::vector<float>> &planar,
                             std::size_t centerSample,
                             const std::array<double, FftSize> &fftWindow,
                             double fftWindowPower,
                             FftWorkspace &ws) noexcept
{
    const int channels = static_cast<int>(planar.size());
    ws.power.fill(0.0);
    const std::size_t start = PadSize + centerSample - static_cast<std::size_t>(FftSize / 2);
    const double scale = 1.0 / (static_cast<double>(FftSize) * fftWindowPower * channels);
    for (int ch = 0; ch < channels; ++ch) {
        const float *src = planar[static_cast<std::size_t>(ch)].data() + start;
        for (int i = 0; i < FftSize; ++i)
            ws.input[i] = static_cast<double>(src[i]) * fftWindow[static_cast<std::size_t>(i)];
        fftw_execute(ws.plan);
        for (int k = 0; k <= FftSize / 2; ++k) {
            const double side = (k == 0 || k == FftSize / 2) ? 1.0 : 2.0;
            const double re = ws.output[k][0];
            const double im = ws.output[k][1];
            ws.power[static_cast<std::size_t>(k)] += side * (re * re + im * im) * scale;
        }
    }
}

double computeCenteredTonePowerScalar(const std::vector<std::vector<float>> &planar,
                                      std::size_t centerSample,
                                      const OfflineBand &band) noexcept
{
    const int channels = static_cast<int>(planar.size());
    const std::size_t start =
        PadSize + centerSample - static_cast<std::size_t>(band.length / 2);
    const double *coefficients = band.window->values.data();
    const double denom = band.windowSum * band.windowSum * channels;
    double accumulated = 0.0;
    for (int ch = 0; ch < channels; ++ch) {
        const float *src = planar[static_cast<std::size_t>(ch)].data() + start;
        double first = 0.0;
        double second = 0.0;
        for (int n = 0; n < band.length; ++n) {
            const double next =
                static_cast<double>(src[n]) * coefficients[n] + 2.0 * band.cosine * first - second;
            second = first;
            first = next;
        }
        const double real = first - second * band.cosine;
        const double imag = second * band.sine;
        accumulated += (real * real + imag * imag) / denom;
    }
    return accumulated;
}

struct WindowTempoEstimate {
    double period = 0.0;
    double origin = 0.0;
    double confidence = 0.0;
};

WindowTempoEstimate estimateWindowTempo(const std::vector<double> &odf,
                                        const std::vector<double> &odfTime,
                                        std::size_t begin,
                                        std::size_t end,
                                        double tempoDt,
                                        std::size_t onsetCountInWindow)
{
    WindowTempoEstimate result;
    if (end <= begin)
        return result;
    const std::size_t count = end - begin;
    const double spanSeconds = static_cast<double>(count) * tempoDt;
    if (spanSeconds < 1.5 || onsetCountInWindow < 3)
        return result;

    double mean = 0.0;
    for (std::size_t i = begin; i < end; ++i)
        mean += odf[i];
    mean /= static_cast<double>(count);

    const int first = std::max(2, static_cast<int>(std::floor(60.0 / 240.0 / tempoDt)));
    const int last = std::min({static_cast<int>(std::ceil(60.0 / 40.0 / tempoDt)),
                               static_cast<int>(count / 2) - 1,
                               512});
    if (last <= first)
        return result;

    const int lastCorrelation = std::min<int>(static_cast<int>(count / 2), last * 4 + 2);
    if (lastCorrelation < first)
        return result;

    std::vector<double> correlations(static_cast<std::size_t>(lastCorrelation + 1), 0.0);
    for (int lag = first - 1; lag <= lastCorrelation; ++lag) {
        double product = 0.0;
        double firstEnergy = 0.0;
        double secondEnergy = 0.0;
        for (std::size_t i = static_cast<std::size_t>(lag); i < count; ++i) {
            const double a = odf[begin + i] - mean;
            const double b = odf[begin + i - static_cast<std::size_t>(lag)] - mean;
            product += a * b;
            firstEnergy += a * a;
            secondEnergy += b * b;
        }
        correlations[static_cast<std::size_t>(lag)] =
            std::max(0.0, product / std::max(1e-12, std::sqrt(firstEnergy * secondEnergy)));
    }

    constexpr int Subdivisions = 4;
    const int firstCandidate = first * Subdivisions;
    const int lastCandidate = last * Subdivisions;
    std::vector<double> periodicity(static_cast<std::size_t>(lastCandidate + 2), 0.0);
    double bestPeriodicity = 0.0;
    for (int index = firstCandidate - 1; index <= lastCandidate + 1; ++index) {
        const double lag = static_cast<double>(index) / Subdivisions;
        double combined = 0.0;
        double weightSum = 0.0;
        for (int harmonic = 1; harmonic <= 4; ++harmonic) {
            const double position = lag * harmonic;
            const int bin = static_cast<int>(position);
            if (position > lastCorrelation)
                continue;
            const double fraction = position - bin;
            const double corr = (1.0 - fraction) * correlations[static_cast<std::size_t>(bin)] +
                                fraction * correlations[static_cast<std::size_t>(
                                               std::min(bin + 1, lastCorrelation))];
            const double weight = 1.0 / harmonic;
            combined += corr * weight;
            weightSum += weight;
        }
        periodicity[static_cast<std::size_t>(index)] =
            weightSum > 0.0 ? combined / (1.0 + 0.5 + 1.0 / 3.0 + 0.25) : 0.0;
        if (index >= firstCandidate && index <= lastCandidate)
            bestPeriodicity = std::max(bestPeriodicity, periodicity[static_cast<std::size_t>(index)]);
    }

    if (bestPeriodicity < 0.4) {
        result.confidence = bestPeriodicity * 0.5;
        return result;
    }

    struct Candidate {
        double period = 0.0;
        double origin = 0.0;
        double evidence = 0.0;
    };
    std::vector<Candidate> candidates;
    double bestEvidence = 0.0;
    constexpr int PhaseBins = 64;

    for (int index = firstCandidate; index <= lastCandidate; ++index) {
        const double a = periodicity[static_cast<std::size_t>(index - 1)];
        const double b = periodicity[static_cast<std::size_t>(index)];
        const double c = periodicity[static_cast<std::size_t>(index + 1)];
        if (b < 0.4 || b <= a || b < c)
            continue;
        const double curvature = a - 2.0 * b + c;
        const double offset =
            curvature < -1e-9 ? std::clamp(0.5 * (a - c) / curvature, -0.5, 0.5) : 0.0;
        const double candidate = (index + offset) / Subdivisions * tempoDt;
        if (candidate < 0.25 - tempoDt || candidate > 1.5 + tempoDt)
            continue;
        const double candidatePeriod = std::clamp(candidate, 0.25, 1.5);

        std::array<double, PhaseBins> folded{};
        std::array<double, PhaseBins> exposure{};
        std::array<double, PhaseBins> phases{};
        for (std::size_t i = begin; i < end; ++i) {
            const double strength = std::max(0.0, odf[i] - mean);
            const double cycle = odfTime[i] / candidatePeriod;
            const double position = (cycle - std::floor(cycle)) * PhaseBins;
            const int firstBin = static_cast<int>(position) % PhaseBins;
            const int secondBin = (firstBin + 1) % PhaseBins;
            const double fraction = position - std::floor(position);
            folded[static_cast<std::size_t>(firstBin)] += strength * (1.0 - fraction);
            folded[static_cast<std::size_t>(secondBin)] += strength * fraction;
            exposure[static_cast<std::size_t>(firstBin)] += 1.0 - fraction;
            exposure[static_cast<std::size_t>(secondBin)] += fraction;
        }
        const double sigma = 0.025 / candidatePeriod * PhaseBins;
        const int radius = std::min(PhaseBins / 2 - 1, static_cast<int>(std::ceil(3.0 * sigma)));
        std::array<double, PhaseBins> kernel{};
        for (int distance = 0; distance <= radius; ++distance)
            kernel[static_cast<std::size_t>(distance)] =
                std::exp(-0.5 * distance * distance / (sigma * sigma));

        double peak = 0.0;
        double background = 0.0;
        int peakBin = 0;
        for (int phase = 0; phase < PhaseBins; ++phase) {
            double energy = 0.0;
            double covered = 0.0;
            for (int distance = -radius; distance <= radius; ++distance) {
                const int bin = (phase + distance + PhaseBins) % PhaseBins;
                const double w = kernel[static_cast<std::size_t>(std::abs(distance))];
                energy += folded[static_cast<std::size_t>(bin)] * w;
                covered += exposure[static_cast<std::size_t>(bin)] * w;
            }
            phases[static_cast<std::size_t>(phase)] = energy / std::max(covered, 1e-12);
            background += phases[static_cast<std::size_t>(phase)] / PhaseBins;
            if (phases[static_cast<std::size_t>(phase)] > peak) {
                peak = phases[static_cast<std::size_t>(phase)];
                peakBin = phase;
            }
        }
        const double evidence = b * std::max(0.0, (peak - background) / std::max(peak, 1e-12));
        const double left = phases[static_cast<std::size_t>((peakBin + PhaseBins - 1) % PhaseBins)];
        const double right = phases[static_cast<std::size_t>((peakBin + 1) % PhaseBins)];
        const double curve = left - 2.0 * peak + right;
        const double refined =
            curve < -1e-12 ? std::clamp(0.5 * (left - right) / curve, -0.5, 0.5) : 0.0;
        const double candidateOrigin = (peakBin + refined) / PhaseBins * candidatePeriod;
        candidates.push_back({candidatePeriod, candidateOrigin, evidence});
        bestEvidence = std::max(bestEvidence, evidence);
    }

    if (bestEvidence < 0.2 || candidates.empty()) {
        result.confidence = bestEvidence;
        return result;
    }

    const double spanFactor = std::min(1.0, spanSeconds / 3.0);
    for (const auto &cand : candidates) {
        if (cand.evidence >= bestEvidence * 0.9) {
            result.period = cand.period;
            result.origin = cand.origin;
            result.confidence = std::clamp(cand.evidence * spanFactor, 0.0, 1.0);
            break;
        }
    }
    return result;
}

struct OfflineTimedEvent {
    double time = 0.0;
    double strength = 0.0;
    double bpm = 0.0;
    double confidence = 0.0;
};

struct OfflineRhythmTrack {
    std::vector<double> hopTime;
    std::vector<double> hopRms;
    std::vector<double> hopRmsDb;
    std::vector<std::array<double, 3>> hopBandPower;
    std::vector<double> hopOnsetStrength;
    std::vector<double> hopAccentStrength;
    std::vector<OfflineTimedEvent> onsets;
    std::vector<OfflineTimedEvent> accents;
    std::vector<OfflineTimedEvent> beats;
    std::vector<double> beatAnchorTimes;
    std::vector<double> beatAnchorBpms;
    std::vector<double> beatAnchorConfidences;
    double estimatedBpm = 0.0;
    double averageBeatConfidence = 0.0;
};

double nearestOnsetDistance(const std::vector<OfflineTimedEvent> &onsets, double time) noexcept
{
    if (onsets.empty())
        return 1e9;
    auto it = std::lower_bound(
        onsets.begin(), onsets.end(), time, [](const OfflineTimedEvent &ev, double t) {
            return ev.time < t;
        });
    double dist = 1e9;
    if (it != onsets.end())
        dist = std::min(dist, std::abs(it->time - time));
    if (it != onsets.begin()) {
        --it;
        dist = std::min(dist, std::abs(time - it->time));
    }
    return dist;
}

std::size_t countOnsetsInRange(const std::vector<OfflineTimedEvent> &onsets,
                               double beginTime,
                               double endTime) noexcept
{
    auto first = std::lower_bound(
        onsets.begin(), onsets.end(), beginTime, [](const OfflineTimedEvent &ev, double t) {
            return ev.time < t;
        });
    auto last = std::upper_bound(
        first, onsets.end(), endTime, [](double t, const OfflineTimedEvent &ev) {
            return t < ev.time;
        });
    return static_cast<std::size_t>(last - first);
}

OfflineRhythmTrack analyzeWholeTrackRhythm(const std::vector<double> &hopTime,
                                           const std::vector<double> &hopRms,
                                           const std::vector<double> &hopRmsDb,
                                           const std::vector<std::array<double, 3>> &hopBandPower,
                                           const std::vector<double> &hopFlux,
                                           int sampleRate,
                                           double totalDurationSeconds,
                                           Feature features,
                                           const OfflineCancelCallback &isCancelled,
                                           bool &wasCancelled)
{
    OfflineRhythmTrack track;
    track.hopTime = hopTime;
    track.hopRms = hopRms;
    track.hopRmsDb = hopRmsDb;
    track.hopBandPower = hopBandPower;
    const std::size_t H = hopTime.size();
    track.hopOnsetStrength.assign(H, 0.0);
    track.hopAccentStrength.assign(H, 0.0);
    if (H == 0 || !any(features & (Feature::Onset | Feature::Accent | Feature::Beat)))
        return track;

    const double hopDt = static_cast<double>(HopSize) / sampleRate;

    const auto mean0 = zeroPhaseEma(hopFlux, hopDt, 0.45);
    std::vector<double> absDev0(H, 0.0);
    for (std::size_t h = 0; h < H; ++h)
        absDev0[h] = std::abs(hopFlux[h] - mean0[h]);
    const auto dev0 = zeroPhaseEma(absDev0, hopDt, 0.45);

    std::vector<double> limited(H, 0.0);
    for (std::size_t h = 0; h < H; ++h)
        limited[h] = std::min(hopFlux[h], mean0[h] + 2.0 * dev0[h] + 0.04);

    const auto fluxMean = zeroPhaseEma(limited, hopDt, 0.45);
    std::vector<double> absDev(H, 0.0);
    for (std::size_t h = 0; h < H; ++h)
        absDev[h] = std::abs(limited[h] - fluxMean[h]);
    const auto fluxDev = zeroPhaseEma(absDev, hopDt, 0.45);
    const auto levelMean = zeroPhaseEma(hopRms, hopDt, 1.0);

    if (cancelledNow(isCancelled)) {
        wasCancelled = true;
        return track;
    }

    for (std::size_t h = 0; h < H; ++h) {
        track.hopOnsetStrength[h] =
            hopRmsDb[h] > -75.0
                ? std::clamp((hopFlux[h] - fluxMean[h] - 1.5 * fluxDev[h] - 0.005) /
                                 std::max(0.025, 3.0 * fluxDev[h]),
                             0.0,
                             1.0)
                : 0.0;
    }

    double accentEnv = 0.0;
    const double accentDecay = std::exp(-hopDt / 0.12);
    for (std::size_t h = 0; h < H; ++h) {
        accentEnv *= accentDecay;
        const double prev = h > 0 ? track.hopOnsetStrength[h - 1] : 0.0;
        const double curr = track.hopOnsetStrength[h];
        const double next = h + 1 < H ? track.hopOnsetStrength[h + 1] : 0.0;
        if (curr > 0.15 && curr >= prev && curr > next &&
            (track.onsets.empty() || hopTime[h] - track.onsets.back().time >= 0.09)) {
            track.onsets.push_back({hopTime[h], curr, 0.0, 0.0});
            const double accent =
                hasFeature(features, Feature::Accent)
                    ? curr * std::clamp((hopRms[h] / std::max(levelMean[h], 1e-5) - 0.8) / 1.5,
                                        0.0,
                                        1.0)
                    : 0.0;
            if (accent >= 0.35) {
                track.accents.push_back({hopTime[h], accent, 0.0, 0.0});
                accentEnv = std::max(accentEnv, accent);
            }
        }
        track.hopAccentStrength[h] = accentEnv;
    }

    if (!hasFeature(features, Feature::Beat) || track.onsets.size() < 3 ||
        totalDurationSeconds < 1.5)
        return track;

    if (cancelledNow(isCancelled)) {
        wasCancelled = true;
        return track;
    }

    const int tempoStride = std::max(1, static_cast<int>(std::round(static_cast<double>(sampleRate) / HopSize / 100.0)));
    const double tempoDt = static_cast<double>(tempoStride * HopSize) / sampleRate;
    const auto smoothedOnset = zeroPhaseEma(track.hopOnsetStrength, hopDt, 0.020);
    const std::size_t M = (H + static_cast<std::size_t>(tempoStride) - 1) / static_cast<std::size_t>(tempoStride);
    std::vector<double> odf(M, 0.0);
    std::vector<double> odfTime(M, 0.0);
    const std::size_t halfStride = static_cast<std::size_t>(tempoStride / 2);
    for (std::size_t m = 0; m < M; ++m) {
        const std::size_t centerHop = std::min(H - 1, m * static_cast<std::size_t>(tempoStride));
        const std::size_t lo = centerHop > halfStride ? centerHop - halfStride : 0;
        const std::size_t hi = std::min(H, centerHop + halfStride + 1);
        double peak = 0.0;
        for (std::size_t h = lo; h < hi; ++h)
            peak = std::max(peak, smoothedOnset[h]);
        odf[m] = peak;
        odfTime[m] = hopTime[centerHop];
    }

    const auto globalEst =
        estimateWindowTempo(odf, odfTime, 0, M, tempoDt, track.onsets.size());

    const std::size_t windowFrames =
        std::min<std::size_t>(M, std::max<std::size_t>(1, static_cast<std::size_t>(std::round(8.0 / tempoDt))));
    const std::size_t stepFrames =
        std::max<std::size_t>(1, static_cast<std::size_t>(std::round(1.0 / tempoDt)));
    std::vector<double> gridTimes;
    std::vector<WindowTempoEstimate> gridEstimates;
    for (std::size_t center = 0; center < M; center += stepFrames) {
        if (cancelledNow(isCancelled)) {
            wasCancelled = true;
            return track;
        }
        std::size_t winBegin = 0;
        std::size_t winEnd = M;
        if (windowFrames < M) {
            if (center <= windowFrames / 2) {
                winBegin = 0;
                winEnd = windowFrames;
            } else if (center + windowFrames / 2 >= M) {
                winEnd = M;
                winBegin = M - windowFrames;
            } else {
                winBegin = center - windowFrames / 2;
                winEnd = winBegin + windowFrames;
            }
        }
        const std::size_t onsetCount =
            countOnsetsInRange(track.onsets, odfTime[winBegin], odfTime[winEnd - 1]);
        gridTimes.push_back(odfTime[center]);
        gridEstimates.push_back(
            estimateWindowTempo(odf, odfTime, winBegin, winEnd, tempoDt, onsetCount));
    }

    const bool globalValid = globalEst.period > 0.0 && globalEst.confidence >= 0.35;
    std::vector<double> targetPeriod(M, 0.0);
    std::vector<double> targetConf(M, 0.0);
    bool anyValid = false;

    for (std::size_t g = 0; g < gridEstimates.size(); ++g) {
        const auto &est = gridEstimates[g];
        bool useLocal = est.period > 0.0 && est.confidence >= 0.35;
        if (useLocal && globalValid && std::abs(est.period / globalEst.period - 1.0) > 0.08) {
            int consistentNeighbors = 0;
            for (int delta : {-1, 1}) {
                const int neighbor = static_cast<int>(g) + delta;
                if (neighbor >= 0 && neighbor < static_cast<int>(gridEstimates.size())) {
                    const auto &nb = gridEstimates[static_cast<std::size_t>(neighbor)];
                    if (nb.period > 0.0 && nb.confidence >= 0.35 &&
                        std::abs(nb.period / est.period - 1.0) <= 0.08)
                        ++consistentNeighbors;
                }
            }
            if (consistentNeighbors == 0 && est.confidence < globalEst.confidence * 1.15)
                useLocal = false;
        }
        if (!useLocal && globalValid) {
            const double dist = nearestOnsetDistance(track.onsets, gridTimes[g]);
            if (dist <= std::max(1.5, 3.0 * globalEst.period)) {
                gridEstimates[g] = globalEst;
            } else {
                gridEstimates[g] = {0.0, 0.0, 0.0};
            }
        } else if (!useLocal) {
            gridEstimates[g] = {0.0, 0.0, 0.0};
        }
    }

    for (std::size_t m = 0; m < M; ++m) {
        const double t = odfTime[m];
        const std::size_t g = std::min(gridEstimates.size() - 1, m / stepFrames);
        const std::size_t gNext = std::min(gridEstimates.size() - 1, g + 1);
        const auto &a = gridEstimates[g];
        const auto &b = gridEstimates[gNext];
        double period = 0.0;
        double conf = 0.0;
        if (a.period > 0.0 && b.period > 0.0 && std::abs(a.period / b.period - 1.0) <= 0.08) {
            const double span = std::max(1e-9, gridTimes[gNext] - gridTimes[g]);
            const double frac = g == gNext ? 0.0 : std::clamp((t - gridTimes[g]) / span, 0.0, 1.0);
            period = a.period + frac * (b.period - a.period);
            conf = a.confidence + frac * (b.confidence - a.confidence);
        } else if (a.period > 0.0) {
            period = a.period;
            conf = a.confidence;
        } else if (b.period > 0.0) {
            period = b.period;
            conf = b.confidence;
        }
        if (period > 0.0 && nearestOnsetDistance(track.onsets, t) <= std::max(1.5, 3.0 * period)) {
            targetPeriod[m] = period;
            targetConf[m] = conf;
            anyValid = true;
        }
    }

    if (!anyValid)
        return track;

    std::size_t cursor = 0;
    while (cursor < M) {
        while (cursor < M && targetPeriod[cursor] <= 0.0)
            ++cursor;
        if (cursor >= M)
            break;
        const std::size_t regStart = cursor;
        while (cursor < M && targetPeriod[cursor] > 0.0)
            ++cursor;
        const std::size_t regEnd = cursor;
        const std::size_t regLen = regEnd - regStart;
        if (regLen < 4)
            continue;

        std::vector<double> dp(regLen, 0.0);
        std::vector<int> prev(regLen, -1);
        for (std::size_t i = 0; i < regLen; ++i) {
            const std::size_t m = regStart + i;
            const double tau = targetPeriod[m] / tempoDt;
            const int minStep = std::max(1, static_cast<int>(std::round(0.5 * tau)));
            const int maxStep = std::max(minStep + 1, static_cast<int>(std::round(2.0 * tau)));
            double bestScore = -1e18;
            int bestPrev = -1;
            if (static_cast<int>(i) >= minStep) {
                const int pBegin = std::max(0, static_cast<int>(i) - maxStep);
                const int pEnd = static_cast<int>(i) - minStep;
                for (int p = pBegin; p <= pEnd; ++p) {
                    const double ratio = static_cast<double>(static_cast<int>(i) - p) / tau;
                    const double logErr = std::log(std::max(1e-6, ratio));
                    const double score = dp[static_cast<std::size_t>(p)] - 100.0 * logErr * logErr;
                    if (score > bestScore) {
                        bestScore = score;
                        bestPrev = p;
                    }
                }
            }
            const bool canStart = static_cast<int>(i) < static_cast<int>(std::round(1.5 * tau));
            if (bestPrev < 0 || (canStart && 0.0 > bestScore)) {
                dp[i] = odf[m];
                prev[i] = -1;
            } else {
                dp[i] = odf[m] + bestScore;
                prev[i] = bestPrev;
            }
        }

        const double endTau = targetPeriod[regEnd - 1] / tempoDt;
        const std::size_t tailWindow = std::min<std::size_t>(
            regLen, std::max<std::size_t>(1, static_cast<std::size_t>(std::round(1.5 * endTau))));
        std::size_t bestEnd = regLen - 1;
        double bestEndScore = dp[bestEnd];
        for (std::size_t i = regLen - tailWindow; i < regLen; ++i) {
            if (dp[i] > bestEndScore) {
                bestEndScore = dp[i];
                bestEnd = i;
            }
        }

        std::vector<std::size_t> chain;
        for (int p = static_cast<int>(bestEnd); p >= 0; p = prev[static_cast<std::size_t>(p)])
            chain.push_back(regStart + static_cast<std::size_t>(p));
        std::reverse(chain.begin(), chain.end());
        if (chain.empty())
            continue;

        std::vector<double> regionBeats;
        regionBeats.reserve(chain.size() + 4);
        const std::size_t searchHalfHops = static_cast<std::size_t>(std::max(1, tempoStride));
        for (const std::size_t m : chain) {
            const std::size_t approxHop = std::min(H - 1, m * static_cast<std::size_t>(tempoStride));
            const std::size_t hLo = approxHop > searchHalfHops ? approxHop - searchHalfHops : 0;
            const std::size_t hHi = std::min(H - 1, approxHop + searchHalfHops);
            std::size_t bestH = approxHop;
            for (std::size_t h = hLo; h <= hHi; ++h)
                if (smoothedOnset[h] > smoothedOnset[bestH])
                    bestH = h;

            double beatTime = hopTime[bestH];
            if (bestH > 0 && bestH + 1 < H && smoothedOnset[bestH] > 0.05 &&
                smoothedOnset[bestH] >= smoothedOnset[bestH - 1] &&
                smoothedOnset[bestH] >= smoothedOnset[bestH + 1]) {
                const double a = smoothedOnset[bestH - 1];
                const double b = smoothedOnset[bestH];
                const double c = smoothedOnset[bestH + 1];
                const double curve = a - 2.0 * b + c;
                if (curve < -1e-9) {
                    const double delta = std::clamp(0.5 * (a - c) / curve, -0.5, 0.5);
                    beatTime = std::clamp(beatTime + delta * hopDt, 0.0, totalDurationSeconds);
                }
            }
            if (regionBeats.empty() || beatTime > regionBeats.back() + 0.1)
                regionBeats.push_back(beatTime);
        }

        const double startPeriod = targetPeriod[chain.front()];
        const double endPeriod = targetPeriod[chain.back()];
        const double regStartTime = odfTime[regStart];
        const double regEndTime = odfTime[regEnd - 1];
        while (regionBeats.front() - startPeriod >= regStartTime - 1e-6) {
            const double earlier = regionBeats.front() - startPeriod;
            if (earlier < 0.0)
                break;
            regionBeats.insert(regionBeats.begin(), earlier);
        }
        while (regionBeats.back() + endPeriod <= regEndTime + 1e-6) {
            const double later = regionBeats.back() + endPeriod;
            if (later > totalDurationSeconds)
                break;
            regionBeats.push_back(later);
        }

        const auto confAtTime = [&](double t) {
            const std::size_t m = std::min<std::size_t>(
                M - 1, static_cast<std::size_t>(std::llround(std::max(0.0, t) / tempoDt)));
            return targetConf[m] > 0.0 ? targetConf[m] : targetConf[regStart];
        };
        const auto periodAtTime = [&](double t) {
            const std::size_t m = std::min<std::size_t>(
                M - 1, static_cast<std::size_t>(std::llround(std::max(0.0, t) / tempoDt)));
            return targetPeriod[m] > 0.0 ? targetPeriod[m] : startPeriod;
        };

        for (std::size_t b = 0; b < regionBeats.size(); ++b) {
            const double bt = regionBeats[b];
            const std::size_t spanLo = b >= 2 ? b - 2 : 0;
            const std::size_t spanHi = std::min(regionBeats.size() - 1, b + 2);
            double localPeriod = periodAtTime(bt);
            if (spanHi > spanLo) {
                const double avgInterval =
                    (regionBeats[spanHi] - regionBeats[spanLo]) / static_cast<double>(spanHi - spanLo);
                if (std::abs(avgInterval / localPeriod - 1.0) <= 0.15)
                    localPeriod = avgInterval;
            }
            localPeriod = std::clamp(localPeriod, 0.25, 1.5);
            const double conf = std::clamp(confAtTime(bt), 0.35, 1.0);
            track.beats.push_back({bt, 0.0, 60.0 / localPeriod, conf});
        }
    }

    if (track.beats.empty())
        return track;

    std::vector<double> bpms;
    bpms.reserve(track.beats.size());
    double confSum = 0.0;
    for (const auto &beat : track.beats) {
        bpms.push_back(beat.bpm);
        confSum += beat.confidence;
    }
    std::sort(bpms.begin(), bpms.end());
    track.estimatedBpm = bpms[bpms.size() / 2];
    track.averageBeatConfidence = confSum / static_cast<double>(track.beats.size());

    const double firstPeriod = 60.0 / track.beats.front().bpm;
    const double lastPeriod = 60.0 / track.beats.back().bpm;
    track.beatAnchorTimes.reserve(track.beats.size() + 2);
    track.beatAnchorBpms.reserve(track.beats.size() + 2);
    track.beatAnchorConfidences.reserve(track.beats.size() + 2);
    track.beatAnchorTimes.push_back(track.beats.front().time - firstPeriod);
    track.beatAnchorBpms.push_back(track.beats.front().bpm);
    track.beatAnchorConfidences.push_back(track.beats.front().confidence);
    for (const auto &beat : track.beats) {
        track.beatAnchorTimes.push_back(beat.time);
        track.beatAnchorBpms.push_back(beat.bpm);
        track.beatAnchorConfidences.push_back(beat.confidence);
    }
    track.beatAnchorTimes.push_back(track.beats.back().time + lastPeriod);
    track.beatAnchorBpms.push_back(track.beats.back().bpm);
    track.beatAnchorConfidences.push_back(track.beats.back().confidence);

    return track;
}

double interpolateHopSeries(const std::vector<double> &values,
                            double timeSeconds,
                            int sampleRate) noexcept
{
    if (values.empty())
        return 0.0;
    const double hopPos = timeSeconds * static_cast<double>(sampleRate) / static_cast<double>(HopSize);
    if (hopPos <= 0.0)
        return values.front();
    const auto idx = static_cast<std::size_t>(hopPos);
    if (idx + 1 >= values.size())
        return values.back();
    const double frac = hopPos - static_cast<double>(idx);
    return values[idx] * (1.0 - frac) + values[idx + 1] * frac;
}

std::array<double, 3> interpolateBandPower(const std::vector<std::array<double, 3>> &values,
                                           double timeSeconds,
                                           int sampleRate) noexcept
{
    if (values.empty())
        return {0.0, 0.0, 0.0};
    const double hopPos = timeSeconds * static_cast<double>(sampleRate) / static_cast<double>(HopSize);
    if (hopPos <= 0.0)
        return values.front();
    const auto idx = static_cast<std::size_t>(hopPos);
    if (idx + 1 >= values.size())
        return values.back();
    const double frac = hopPos - static_cast<double>(idx);
    std::array<double, 3> out{};
    for (std::size_t b = 0; b < 3; ++b)
        out[b] = values[idx][b] * (1.0 - frac) + values[idx + 1][b] * frac;
    return out;
}

AudioClock makeClock(std::uint64_t streamId, double timeSeconds, int sampleRate) noexcept
{
    AudioClock clock;
    clock.streamId = streamId;
    clock.sampleRate = sampleRate;
    clock.timeSeconds = std::max(0.0, timeSeconds);
    clock.positionSamples =
        static_cast<std::uint64_t>(std::llround(clock.timeSeconds * static_cast<double>(sampleRate)));
    return clock;
}

} // namespace

Result<OfflineAnalysisResult> analyzeAudioOffline(const DecodedAudio &audio,
                                                  const OfflineAnalysisOptions &options,
                                                  OfflineProgressCallback onProgress,
                                                  OfflineCancelCallback isCancelled)
{
    try {
        validateAnalysisConfig(options.analysis);
    } catch (const std::invalid_argument &error) {
        return Error{ErrorCode::InvalidConfiguration, error.what()};
    }
    if (!validFeatures(options.features))
        return Error{ErrorCode::InvalidConfiguration, "Invalid feature selection"};
    if (audio.sampleRate < 8000 || audio.sampleRate > 192000 || audio.channels < 1 ||
        audio.channels > 8)
        return Error{ErrorCode::InvalidSource, "Expected 8000-192000 Hz and 1-8 channels"};
    const std::size_t totalSamples = audio.frames();
    if (totalSamples == 0 ||
        audio.samples.size() != totalSamples * static_cast<std::size_t>(audio.channels))
        return Error{ErrorCode::InvalidSource, "Decoded audio buffer is empty or malformed"};
    if (!std::isfinite(options.fps) || options.fps <= 0.0 || options.fps > 1000.0)
        return Error{ErrorCode::InvalidConfiguration, "Offline analysis fps must be in (0, 1000]"};

    const double totalDuration = audio.durationSeconds();
    if (!std::isfinite(options.startSeconds) || options.startSeconds < 0.0 ||
        options.startSeconds >= totalDuration)
        return Error{ErrorCode::InvalidConfiguration,
                     "Invalid clip startSeconds for offline analysis"};
    double clipEnd = totalDuration;
    if (options.endSeconds) {
        if (!std::isfinite(*options.endSeconds) || *options.endSeconds <= options.startSeconds)
            return Error{ErrorCode::InvalidConfiguration,
                         "Invalid clip endSeconds for offline analysis"};
        clipEnd = std::min(*options.endSeconds, totalDuration);
        if (clipEnd <= options.startSeconds)
            return Error{ErrorCode::InvalidConfiguration,
                         "Clip endSeconds must be greater than startSeconds"};
    }

    if (cancelledNow(isCancelled))
        return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};

    try {
        double lastProgress = -1.0;
        reportProgress(onProgress, lastProgress, 0.0);

        const int rate = audio.sampleRate;
        const int channels = audio.channels;
        const auto &config = options.analysis;

        std::vector<std::vector<float>> planar(
            static_cast<std::size_t>(channels),
            std::vector<float>(totalSamples + static_cast<std::size_t>(2 * PadSize), 0.0f));
        for (std::size_t i = 0; i < totalSamples; ++i) {
            for (int ch = 0; ch < channels; ++ch) {
                const float raw = audio.samples[i * static_cast<std::size_t>(channels) +
                                                static_cast<std::size_t>(ch)];
                planar[static_cast<std::size_t>(ch)][static_cast<std::size_t>(PadSize) + i] =
                    std::isfinite(raw) ? std::clamp(raw, -1.0f, 1.0f) : 0.0f;
            }
        }
        for (int ch = 0; ch < channels; ++ch) {
            auto &buf = planar[static_cast<std::size_t>(ch)];
            for (int p = 1; p <= PadSize; ++p) {
                const std::size_t leftRef =
                    reflectedIndex(-static_cast<std::int64_t>(p), totalSamples);
                buf[static_cast<std::size_t>(PadSize - p)] =
                    buf[static_cast<std::size_t>(PadSize) + leftRef];
                const std::size_t rightRef = reflectedIndex(
                    static_cast<std::int64_t>(totalSamples) + static_cast<std::int64_t>(p - 1),
                    totalSamples);
                buf[static_cast<std::size_t>(PadSize) + totalSamples +
                    static_cast<std::size_t>(p - 1)] =
                    buf[static_cast<std::size_t>(PadSize) + rightRef];
            }
        }

        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};

        std::array<double, FftSize> fftWindow{};
        double fftWindowPower = 0.0;
        for (int i = 0; i < FftSize; ++i) {
            fftWindow[static_cast<std::size_t>(i)] = 0.5 - 0.5 * std::cos(TwoPi * i / (FftSize - 1));
            fftWindowPower +=
                fftWindow[static_cast<std::size_t>(i)] * fftWindow[static_cast<std::size_t>(i)];
        }

        std::array<int, FftSize / 2 + 1> featureBand{};
        featureBand.fill(-1);
        const double rhythmHigh = std::min(16000.0, rate / 2.0);
        for (int i = 1; i <= FftSize / 2; ++i) {
            const double frequency = static_cast<double>(i) * rate / FftSize;
            if (frequency >= 30.0 && frequency <= rhythmHigh)
                featureBand[static_cast<std::size_t>(i)] = std::min(
                    31,
                    static_cast<int>(32.0 * std::log(frequency / 30.0) /
                                     std::log(rhythmHigh / 30.0)));
        }

        const std::size_t hopCount =
            std::max<std::size_t>(1, (totalSamples + static_cast<std::size_t>(HopSize) - 1) /
                                         static_cast<std::size_t>(HopSize));
        std::vector<double> hopTime(hopCount, 0.0);
        std::vector<double> hopRms(hopCount, 0.0);
        std::vector<double> hopRmsDb(hopCount, -120.0);
        std::vector<std::array<double, 3>> hopBandPower(hopCount);
        std::vector<double> hopFlux(hopCount, 0.0);

        {
            FftWorkspace ws;
            std::array<double, 32> previousLogMag{};
            bool hasPrevious = false;
            for (std::size_t h = 0; h < hopCount; ++h) {
                if ((h & 63u) == 0u) {
                    if (cancelledNow(isCancelled))
                        return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};
                    reportProgress(
                        onProgress, lastProgress, 0.25 * static_cast<double>(h) / hopCount);
                }
                const std::size_t centerSample =
                    std::min(totalSamples - 1, h * static_cast<std::size_t>(HopSize));
                hopTime[h] = static_cast<double>(centerSample) / rate;
                computeCenteredFftPower(planar, centerSample, fftWindow, fftWindowPower, ws);

                std::array<double, 32> bandMag{};
                double totalPower = 0.0;
                std::array<double, 3> triBand{};
                for (int i = 0; i <= FftSize / 2; ++i) {
                    const double p = ws.power[static_cast<std::size_t>(i)];
                    const double freq = static_cast<double>(i) * rate / FftSize;
                    triBand[freq < 250.0 ? 0 : (freq < 2000.0 ? 1 : 2)] += p;
                    const int fb = featureBand[static_cast<std::size_t>(i)];
                    if (fb >= 0)
                        bandMag[static_cast<std::size_t>(fb)] += p;
                    totalPower += p;
                }
                hopBandPower[h] = triBand;
                hopRms[h] = std::sqrt(totalPower);
                hopRmsDb[h] = 10.0 * std::log10(std::max(totalPower, 1e-12));

                double flux = 0.0;
                for (std::size_t b = 0; b < 32; ++b) {
                    bandMag[b] = std::log1p(1000.0 * std::sqrt(bandMag[b]));
                    if (hasPrevious)
                        flux += std::max(0.0, bandMag[b] - previousLogMag[b]) / 32.0;
                }
                previousLogMag = bandMag;
                hasPrevious = true;
                hopFlux[h] = flux;
            }
        }

        if (cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};
        reportProgress(onProgress, lastProgress, 0.25);

        double activeSumSq = 0.0;
        std::size_t activeCount = 0;
        for (std::size_t h = 0; h < hopCount; ++h) {
            if (hopRms[h] > 0.0005) {
                activeSumSq += hopRms[h] * hopRms[h];
                ++activeCount;
            }
        }
        const double globalRefRms =
            activeCount > 0 ? std::sqrt(activeSumSq / static_cast<double>(activeCount)) : 0.03;
        const double referenceRmsDb = 20.0 * std::log10(std::max(globalRefRms, 1e-6));

        const double hopDt = static_cast<double>(HopSize) / rate;
        const double globalRefLog = std::log(std::max(globalRefRms, 1e-6));
        std::vector<double> gatedLogRms(hopCount, globalRefLog);
        for (std::size_t h = 0; h < hopCount; ++h) {
            const double w = unit((hopRmsDb[h] + 74.0) / 10.0);
            const double sampleLog = std::log(std::max(hopRms[h], 1e-6));
            gatedLogRms[h] = w * sampleLog + (1.0 - w) * globalRefLog;
        }
        const auto smoothLogRms = zeroPhaseEma(gatedLogRms, hopDt, 0.8);
        std::vector<double> hopAdaptation(hopCount, 1.0);
        if (config.adapt) {
            for (std::size_t h = 0; h < hopCount; ++h) {
                const double bgRms = std::exp(0.5 * globalRefLog + 0.5 * smoothLogRms[h]);
                hopAdaptation[h] = std::clamp(0.12 / std::max(bgRms, 0.004), 0.25, 16.0);
            }
        }

        reportProgress(onProgress, lastProgress, 0.30);

        bool rhythmCancelled = false;
        const auto rhythm = analyzeWholeTrackRhythm(hopTime,
                                                    hopRms,
                                                    hopRmsDb,
                                                    hopBandPower,
                                                    hopFlux,
                                                    rate,
                                                    totalDuration,
                                                    options.features,
                                                    isCancelled,
                                                    rhythmCancelled);
        if (rhythmCancelled || cancelledNow(isCancelled))
            return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};

        reportProgress(onProgress, lastProgress, 0.42);

        const double fps = options.fps;
        const std::size_t totalFrames = std::max<std::size_t>(
            1, static_cast<std::size_t>(std::ceil(totalDuration * fps - 1e-9)));
        const std::size_t firstIndex = std::min<std::size_t>(
            totalFrames - 1, static_cast<std::size_t>(std::llround(options.startSeconds * fps)));
        const std::size_t endIndex =
            options.endSeconds
                ? std::clamp<std::size_t>(
                      static_cast<std::size_t>(std::llround(clipEnd * fps)),
                      firstIndex + 1,
                      totalFrames)
                : totalFrames;
        const std::size_t outputCount = endIndex - firstIndex;

        const bool computeSpectrum = hasFeature(options.features, Feature::Spectrum);
        std::unique_ptr<SpectrumLayout> layout;
        if (computeSpectrum)
            layout = std::make_unique<SpectrumLayout>(rate, channels, config);

        OfflineAnalysisResult result;
        result.sampleRate = rate;
        result.channels = channels;
        result.fps = fps;
        result.totalDurationSeconds = totalDuration;
        result.clipStartSeconds = static_cast<double>(firstIndex) / fps;
        result.clipEndSeconds = std::min(totalDuration, static_cast<double>(endIndex) / fps);
        result.estimatedBpm = rhythm.estimatedBpm;
        result.averageBeatConfidence = rhythm.averageBeatConfidence;
        result.referenceRmsDb = referenceRmsDb;
        result.frames.reserve(outputCount);

        const double gainFactor = std::pow(10.0, config.gainDb / 20.0);
        const double frameDt = 1.0 / fps;
        const double attackDecay = std::exp(-frameDt / 0.006);
        const double releaseDecay = std::exp(-frameDt / 0.180);
        const int bandCount = config.bandCount;

        std::vector<double> baseline(computeSpectrum ? static_cast<std::size_t>(bandCount) : 0, 0.0);

        const std::size_t blockSize = 256;
        struct FrameRawSpectrum {
            double rmsDb = -120.0;
            double autoGainDb = 0.0;
            double processingMs = 0.0;
            std::vector<double> rawBase;
            std::vector<double> rawTarget;
        };
        std::vector<FrameRawSpectrum> blockData(blockSize);
        if (computeSpectrum) {
            for (auto &entry : blockData) {
                entry.rawBase.resize(static_cast<std::size_t>(bandCount));
                entry.rawTarget.resize(static_cast<std::size_t>(bandCount));
            }
        }

        const unsigned hwThreads = std::max(1u, std::thread::hardware_concurrency());
        const std::size_t workerCount =
            computeSpectrum && endIndex >= 128 ? std::min<std::size_t>(8, hwThreads) : 1;

        std::vector<std::unique_ptr<FftWorkspace>> workspaces(workerCount);
        for (std::size_t w = 0; w < workerCount; ++w)
            workspaces[w] = std::make_unique<FftWorkspace>();

        std::size_t onsetCursor = 0;
        std::size_t accentCursor = 0;
        std::size_t beatCursor = 0;
        std::optional<OnsetEvent> latestOnset;
        std::optional<AccentEvent> latestAccent;
        std::optional<BeatEvent> latestBeat;
        std::size_t anchorCursor = 0;

        auto computeSingleFrameRaw = [&](std::size_t frameIdx,
                                         std::size_t localIdx,
                                         FftWorkspace &ws,
                                         std::vector<double> &magnitudes,
                                         std::vector<double> &tones,
                                         std::vector<double> &vectorPower) {
            const auto started = std::chrono::steady_clock::now();
            const double t = static_cast<double>(frameIdx) / fps;
            const std::size_t centerSample = std::min<std::size_t>(
                totalSamples - 1, static_cast<std::size_t>(std::llround(t * rate)));
            computeCenteredFftPower(planar, centerSample, fftWindow, fftWindowPower, ws);
            const double totalPower =
                std::accumulate(ws.power.begin(), ws.power.end(), 0.0);
            const double rms = std::sqrt(totalPower);
            const double rmsDb = 20.0 * std::log10(std::max(rms, 1e-6));
            const double gate = unit((rmsDb + 78.0) / 14.0);
            const double adaptation =
                config.adapt ? interpolateHopSeries(hopAdaptation, t, rate) : 1.0;
            const double gain = adaptation * gainFactor;

            auto &dst = blockData[localIdx];
            dst.rmsDb = rmsDb;
            dst.autoGainDb = 20.0 * std::log10(adaptation);

            if (!computeSpectrum) {
                dst.processingMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                              started)
                        .count();
                return;
            }

            if (gate <= 0.0) {
                std::fill(dst.rawBase.begin(), dst.rawBase.end(), 0.0);
                std::fill(dst.rawTarget.begin(), dst.rawTarget.end(), 0.0);
                dst.processingMs =
                    std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() -
                                                              started)
                        .count();
                return;
            }

#ifdef SPECTRUM_AVX2_BACKEND
            if (layout->vectorized) {
                std::array<const float *, 8> batchEnd{};
                for (const auto &batch : layout->toneBatches) {
                    const int batchHalf = batch.length / 2;
                    const std::size_t endOffset =
                        static_cast<std::size_t>(PadSize) + centerSample -
                        static_cast<std::size_t>(batchHalf) +
                        static_cast<std::size_t>(batch.length);
                    for (int ch = 0; ch < channels; ++ch)
                        batchEnd[static_cast<std::size_t>(ch)] =
                            planar[static_cast<std::size_t>(ch)].data() + endOffset;
                    detail::analyseToneAvx2(&batch, 1, batchEnd.data(), channels, vectorPower.data());
                }
            }
#endif
            for (int i = 0; i < bandCount; ++i) {
                const auto &band = layout->bands[static_cast<std::size_t>(i)];
                double integrated = 0.0;
                for (const auto &bin : band.bins)
                    integrated += ws.power[static_cast<std::size_t>(bin.first)] * bin.second;
                magnitudes[static_cast<std::size_t>(i)] = std::sqrt(integrated) * gain / 0.16;
                if (layout->vectorized) {
                    tones[static_cast<std::size_t>(i)] =
                        std::sqrt(2.0 * vectorPower[static_cast<std::size_t>(i)]);
                } else {
                    const double tp = computeCenteredTonePowerScalar(planar, centerSample, band);
                    tones[static_cast<std::size_t>(i)] = std::sqrt(2.0 * tp);
                }
            }

            const double denomFloor = 1.0 - config.valleyFloor;
            for (int i = 0; i < bandCount; ++i) {
                double shape = 0.0;
                double tone = 0.0;
                for (const auto &neighbor : layout->spatial[static_cast<std::size_t>(i)]) {
                    const auto idx = static_cast<std::size_t>(neighbor.first);
                    shape = std::max(shape, neighbor.second * magnitudes[idx]);
                    tone = std::max(tone, neighbor.second * tones[idx] * gain / 0.16);
                }
                const double base =
                    std::pow(std::max(0.0, (shape - config.valleyFloor) / denomFloor),
                             config.contrast) *
                    gate;
                const double target =
                    std::pow(std::max(0.0, (tone - config.valleyFloor) / denomFloor),
                             config.contrast) *
                    gate;
                dst.rawBase[static_cast<std::size_t>(i)] = unit(base);
                dst.rawTarget[static_cast<std::size_t>(i)] = unit(target);
            }

            dst.processingMs =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - started)
                    .count();
        };

        std::vector<std::vector<double>> workerMagnitudes(
            workerCount, std::vector<double>(computeSpectrum ? static_cast<std::size_t>(bandCount) : 0));
        std::vector<std::vector<double>> workerTones(
            workerCount, std::vector<double>(computeSpectrum ? static_cast<std::size_t>(bandCount) : 0));
        std::vector<std::vector<double>> workerVectorPower(
            workerCount, std::vector<double>(computeSpectrum ? static_cast<std::size_t>(bandCount) : 0));

        for (std::size_t blockBegin = 0; blockBegin < endIndex; blockBegin += blockSize) {
            if (cancelledNow(isCancelled))
                return Error{ErrorCode::Cancelled, "Offline audio analysis cancelled"};

            const std::size_t blockEnd = std::min(endIndex, blockBegin + blockSize);
            const std::size_t count = blockEnd - blockBegin;

            if (workerCount == 1 || count < 16) {
                for (std::size_t local = 0; local < count; ++local) {
                    computeSingleFrameRaw(blockBegin + local,
                                          local,
                                          *workspaces[0],
                                          workerMagnitudes[0],
                                          workerTones[0],
                                          workerVectorPower[0]);
                }
            } else {
                std::atomic<std::size_t> nextLocal{0};
                std::vector<std::thread> threads;
                threads.reserve(workerCount);
                for (std::size_t w = 0; w < workerCount; ++w) {
                    threads.emplace_back([&, w] {
                        while (true) {
                            const std::size_t local =
                                nextLocal.fetch_add(1, std::memory_order_relaxed);
                            if (local >= count)
                                break;
                            computeSingleFrameRaw(blockBegin + local,
                                                  local,
                                                  *workspaces[w],
                                                  workerMagnitudes[w],
                                                  workerTones[w],
                                                  workerVectorPower[w]);
                        }
                    });
                }
                for (auto &t : threads)
                    t.join();
            }

            for (std::size_t local = 0; local < count; ++local) {
                const std::size_t frameIdx = blockBegin + local;
                const auto &raw = blockData[local];
                const double t = static_cast<double>(frameIdx) / fps;

                if (computeSpectrum) {
                    for (int i = 0; i < bandCount; ++i) {
                        const auto idx = static_cast<std::size_t>(i);
                        const double b = raw.rawBase[idx];
                        baseline[idx] =
                            b + (baseline[idx] - b) * (b > baseline[idx] ? attackDecay : releaseDecay);
                    }
                }

                std::vector<RhythmEvent> frameEvents;
                if (hasFeature(options.features, Feature::Onset)) {
                    while (onsetCursor < rhythm.onsets.size() && rhythm.onsets[onsetCursor].time <= t) {
                        const auto &ev = rhythm.onsets[onsetCursor++];
                        const OnsetEvent value{makeClock(options.streamId, ev.time, rate), ev.strength};
                        latestOnset = value;
                        if (frameIdx >= firstIndex)
                            frameEvents.emplace_back(value);
                    }
                }
                if (hasFeature(options.features, Feature::Accent)) {
                    while (accentCursor < rhythm.accents.size() &&
                           rhythm.accents[accentCursor].time <= t) {
                        const auto &ev = rhythm.accents[accentCursor++];
                        const AccentEvent value{makeClock(options.streamId, ev.time, rate), ev.strength};
                        latestAccent = value;
                        if (frameIdx >= firstIndex)
                            frameEvents.emplace_back(value);
                    }
                }
                if (hasFeature(options.features, Feature::Beat)) {
                    while (beatCursor < rhythm.beats.size() && rhythm.beats[beatCursor].time <= t) {
                        const auto &ev = rhythm.beats[beatCursor++];
                        const BeatEvent value{
                            makeClock(options.streamId, ev.time, rate), ev.bpm, ev.confidence, false};
                        latestBeat = value;
                        if (frameIdx >= firstIndex)
                            frameEvents.emplace_back(value);
                    }
                }

                if (frameIdx < firstIndex)
                    continue;

                OfflineFrame entry;
                entry.timestampSeconds = t;
                auto &frame = entry.frame;
                frame.clock = makeClock(options.streamId, t, rate);
                frame.input.state = InputState::Running;
                frame.input.kind = InputKind::File;
                frame.input.format = {rate, channels};
                frame.input.formatReady = true;
                frame.playback = PlaybackFrame{t, totalDuration, false, false};
                frame.features.requested = options.features;
                frame.features.ready = Feature::None;

                if (hasFeature(options.features, Feature::Level)) {
                    frame.level.ready = true;
                    frame.level.rmsDbfs = raw.rmsDb;
                    frame.features.ready |= Feature::Level;
                }

                if (computeSpectrum) {
                    frame.spectrum.ready = true;
                    frame.spectrum.frequenciesHz = layout->frequencies;
                    frame.spectrum.heights.resize(static_cast<std::size_t>(bandCount));
                    for (int i = 0; i < bandCount; ++i) {
                        const auto idx = static_cast<std::size_t>(i);
                        frame.spectrum.heights[idx] =
                            unit((1.0 - config.toneWeight) * baseline[idx] +
                                 config.toneWeight * raw.rawTarget[idx]);
                    }
                    frame.spectrum.autoGainDb = raw.autoGainDb;
                    frame.spectrum.shortestWindowMs = layout->shortestWindowMs;
                    frame.spectrum.longestWindowMs = layout->longestWindowMs;
                    frame.spectrum.processingMilliseconds = raw.processingMs;
                    frame.features.ready |= Feature::Spectrum;
                }

                frame.rhythm.featureTime = t;
                if (hasFeature(options.features, Feature::Energy)) {
                    const auto bp = interpolateBandPower(rhythm.hopBandPower, t, rate);
                    frame.rhythm.energy = {bp[0], bp[1], bp[2]};
                    frame.features.ready |= Feature::Energy;
                }
                if (hasFeature(options.features, Feature::Onset)) {
                    frame.rhythm.onset.strength =
                        interpolateHopSeries(rhythm.hopOnsetStrength, t, rate);
                    frame.rhythm.onset.count = onsetCursor;
                    frame.rhythm.onset.latest = latestOnset;
                    frame.features.ready |= Feature::Onset;
                }
                if (hasFeature(options.features, Feature::Accent)) {
                    frame.rhythm.accent.strength =
                        interpolateHopSeries(rhythm.hopAccentStrength, t, rate);
                    frame.rhythm.accent.count = accentCursor;
                    frame.rhythm.accent.latest = latestAccent;
                    frame.features.ready |= Feature::Accent;
                }
                if (hasFeature(options.features, Feature::Beat)) {
                    auto &beat = frame.rhythm.beat;
                    beat.count = beatCursor;
                    beat.latest = latestBeat;
                    bool tracking = false;
                    if (rhythm.beatAnchorTimes.size() >= 2) {
                        while (anchorCursor + 2 < rhythm.beatAnchorTimes.size() &&
                               rhythm.beatAnchorTimes[anchorCursor + 1] <= t)
                            ++anchorCursor;
                        const double lo = rhythm.beatAnchorTimes[anchorCursor];
                        const double hi = rhythm.beatAnchorTimes[anchorCursor + 1];
                        const double period = hi - lo;
                        if (period >= 0.2 && period <= 1.6 && t >= lo - 1e-9 && t <= hi + 1e-9) {
                            const double dist = nearestOnsetDistance(rhythm.onsets, t);
                            if (dist <= std::max(1.5, 3.0 * period)) {
                                beat.state = BeatState::Tracking;
                                beat.confidence = rhythm.beatAnchorConfidences[anchorCursor];
                                const double phase = std::clamp((t - lo) / period, 0.0, 1.0);
                                const double bpm =
                                    rhythm.beatAnchorBpms[anchorCursor] * (1.0 - phase) +
                                    rhythm.beatAnchorBpms[anchorCursor + 1] * phase;
                                beat.estimate = BeatEstimate{bpm, phase};
                                frame.features.ready |= Feature::Beat;
                                tracking = true;
                            }
                        }
                    }
                    if (!tracking) {
                        beat.confidence = 0.0;
                        beat.estimate.reset();
                        beat.state = raw.rmsDb <= -75.0 ? BeatState::Silent
                                                        : BeatState::InsufficientEvidence;
                    }
                }

                frame.events = std::move(frameEvents);
                result.frames.push_back(std::move(entry));
            }

            reportProgress(
                onProgress, lastProgress, 0.42 + 0.58 * static_cast<double>(blockEnd) / endIndex);
        }

        reportProgress(onProgress, lastProgress, 1.0);
        return result;
    } catch (const std::bad_alloc &) {
        return Error{ErrorCode::AllocationFailed, "Out of memory during offline audio analysis"};
    } catch (const std::exception &error) {
        return Error{ErrorCode::PreparationFailed, error.what()};
    }
}

Result<OfflineAnalysisResult> analyzeAudioFileOffline(const std::filesystem::path &path,
                                                      const OfflineAnalysisOptions &options,
                                                      const DecodeAudioOptions &decodeOptions,
                                                      OfflineProgressCallback onProgress,
                                                      OfflineCancelCallback isCancelled)
{
    auto decodeProgress = [&](double p) {
        if (onProgress)
            onProgress(0.2 * std::clamp(p, 0.0, 1.0));
    };
    auto decoded = decodeAudioFile(path, decodeOptions, decodeProgress, isCancelled);
    if (!decoded)
        return decoded.error();

    auto analyzeProgress = [&](double p) {
        if (onProgress)
            onProgress(0.2 + 0.8 * std::clamp(p, 0.0, 1.0));
    };
    return analyzeAudioOffline(decoded.value(), options, analyzeProgress, isCancelled);
}

} // namespace spectrum
