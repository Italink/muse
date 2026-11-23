#include "StemTrackAnalysisPrivate.h"
#include <muse/private/FftPlanningPrivate.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>

namespace spectrum::stems::detail {
namespace {
constexpr int Rate = StemAudioBlock::Rate, FftSize = 2048, Hop = 256;
constexpr Feature RhythmFeatures =
    Feature::Energy | Feature::Onset | Feature::Accent | Feature::Beat;
} // namespace
StemTrackAnalysis::StemTrackAnalysis(Feature features, const AnalysisConfig &config)
    : features_(features)
{
    events_.reserve(32);
    if (hasFeature(features, Feature::Spectrum)) {
        spectrum_ = std::make_unique<SpectrumAnalyzer>(Rate, 2, config);
        spectrum::detail::AnalysisAccess::setRhythmFeatures(*spectrum_, features);
    } else if (any(features & RhythmFeatures)) {
        rhythm_ = std::make_unique<spectrum::detail::RhythmTracker>(Rate, FftSize, Hop, features);
        fftOutput_ = static_cast<fftw_complex *>(fftw_malloc(sizeof(fftw_complex) * power_.size()));
        if (fftOutput_) {
            std::lock_guard lock(spectrum::detail::fftPlanningMutex());
            plan_ = fftw_plan_dft_r2c_1d(FftSize, fftInput_.data(), fftOutput_, FFTW_ESTIMATE);
        }
        if (!plan_) {
            fftw_free(fftOutput_);
            throw std::runtime_error("Cannot create stem rhythm FFT");
        }
    }
    for (int i = 0; i < FftSize; ++i) {
        window_[i] = .5 - .5 * std::cos(6.283185307179586 * i / (FftSize - 1));
        windowPower_ += window_[i] * window_[i];
    }
}
StemTrackAnalysis::~StemTrackAnalysis()
{
    if (plan_) {
        std::lock_guard lock(spectrum::detail::fftPlanningMutex());
        fftw_destroy_plan(plan_);
    }
    fftw_free(fftOutput_);
}
void StemTrackAnalysis::setConfig(const AnalysisConfig &config)
{
    if (spectrum_)
        spectrum_->setConfig(config);
}
void StemTrackAnalysis::push(const float *stereo, std::size_t frames)
{
    events_.clear();
    for (std::size_t offset = 0; offset < frames;) {
        const auto count = std::min<std::size_t>(frames - offset, Hop - samples_ % Hop);
        if (spectrum_) {
            const auto before = spectrum::detail::AnalysisAccess::spectrumTicks(*spectrum_);
            const auto tempoBefore = spectrum::detail::AnalysisAccess::tempoTicks(*spectrum_);
            spectrum_->push(stereo + 2 * offset, count);
            work_.spectrumTicks +=
                spectrum::detail::AnalysisAccess::spectrumTicks(*spectrum_) - before;
            work_.tempoTicks +=
                spectrum::detail::AnalysisAccess::tempoTicks(*spectrum_) - tempoBefore;
        }
        if (!spectrum_ || hasFeature(features_, Feature::Level))
            for (std::size_t i = 0; i < count; ++i) {
                for (int channel = 0; channel < 2; ++channel) {
                    const auto raw = stereo[2 * (offset + i) + channel];
                    const auto value = std::isfinite(raw) ? std::clamp(raw, -1.f, 1.f) : 0.f;
                    history_[channel][write_] = history_[channel][write_ + FftSize] = value;
                }
                write_ = (write_ + 1) & (FftSize - 1);
            }
        samples_ += count;
        work_.frames += count;
        offset += count;
        if (samples_ >= FftSize && samples_ % Hop == 0)
            analyse();
    }
}
void StemTrackAnalysis::analyse()
{
    const spectrum::detail::RhythmObservations *observations = nullptr;
    if (spectrum_ && any(features_ & RhythmFeatures))
        observations = &spectrum::detail::AnalysisAccess::events(*spectrum_);
    if (rhythm_) {
        power_.fill(0);
        for (int channel = 0; channel < 2; ++channel) {
            for (int i = 0; i < FftSize; ++i)
                fftInput_[i] = history_[channel][write_ + i] * window_[i];
            fftw_execute(plan_);
            for (int i = 0; i <= FftSize / 2; ++i) {
                const double side = i == 0 || i == FftSize / 2 ? 1 : 2;
                power_[i] +=
                    side *
                    (fftOutput_[i][0] * fftOutput_[i][0] + fftOutput_[i][1] * fftOutput_[i][1]) /
                    (FftSize * windowPower_ * 2);
            }
        }
        const auto before = rhythm_->tempoTicks();
        rhythm_->process(power_.data(), samples_);
        work_.tempoTicks += rhythm_->tempoTicks() - before;
        ++work_.rhythmFftTicks;
        observations = &rhythm_->events();
    }
    if (hasFeature(features_, Feature::Level)) {
        if (rhythm_)
            levelDb_ = rhythm_->snapshot().rmsDb;
        else if (spectrum_ && any(features_ & RhythmFeatures))
            levelDb_ = spectrum_->rhythmSnapshot().rmsDb;
        else {
            double power = 0;
            for (int channel = 0; channel < 2; ++channel)
                for (int i = 0; i < FftSize; ++i) {
                    const auto value = history_[channel][write_ + i] * window_[i];
                    power += value * value;
                }
            levelDb_ = 10 * std::log10(std::max(1e-12, power / (windowPower_ * 2)));
        }
        ++work_.levelTicks;
    }
    if (observations && observations->samples == samples_)
        for (std::size_t i = 0; i < observations->count; ++i)
            events_.push_back(observations->values[i]);
}
void StemTrackAnalysis::snapshot(spectrum::detail::AnalysisSnapshot &result) const
{
    result.readyFeatures = Feature::None;
    result.level = {};
    result.rhythm = {};
    result.spectrumReady = false;
    result.bands = 0;
    if (samples_ >= FftSize) {
        result.readyFeatures =
            features_ & (Feature::Level | Feature::Energy | Feature::Onset | Feature::Accent);
        if (hasFeature(features_, Feature::Level))
            result.level = {true, levelDb_};
    }
    if (spectrum_) {
        const auto &frame = spectrum::detail::AnalysisAccess::spectrum(*spectrum_);
        result.bands = frame.heights.size();
        result.spectrumReady = frame.samples != 0;
        std::copy(frame.heights.begin(), frame.heights.end(), result.heights.begin());
        std::copy(frame.frequencies.begin(), frame.frequencies.end(), result.frequencies.begin());
        result.autoGainDb = frame.autoGainDb;
        result.shortestWindowMs = frame.shortestWindowMs;
        result.longestWindowMs = frame.longestWindowMs;
        result.processingMilliseconds = frame.processingMilliseconds;
        if (result.spectrumReady)
            result.readyFeatures |= Feature::Spectrum;
    }
    const auto rhythm = rhythm_     ? rhythm_->snapshot()
                        : spectrum_ ? spectrum_->rhythmSnapshot()
                                    : RhythmFrame{};
    if (hasFeature(features_, Feature::Energy))
        result.rhythm.energy = {rhythm.bandPower[0], rhythm.bandPower[1], rhythm.bandPower[2]};
    if (hasFeature(features_, Feature::Onset)) {
        result.rhythm.onset.strength = rhythm.onsetStrength;
        result.rhythm.onset.count = rhythm.onsetCount;
    }
    if (hasFeature(features_, Feature::Accent)) {
        result.rhythm.accent.strength = rhythm.accentStrength;
        result.rhythm.accent.count = rhythm.accentCount;
    }
    if (hasFeature(features_, Feature::Beat)) {
        auto &beat = result.rhythm.beat;
        beat.count = rhythm.beatCount;
        beat.confidence = rhythm.confidence;
        beat.state = rhythm.samples == 0      ? BeatState::WaitingForInput
                     : rhythm.rmsDb <= -75    ? BeatState::Silent
                     : rhythm.tempoBpm > 0    ? BeatState::Tracking
                     : rhythm.audioTime < 2.5 ? BeatState::Acquiring
                                              : BeatState::InsufficientEvidence;
        if (rhythm.tempoBpm > 0) {
            beat.estimate = BeatEstimate{rhythm.tempoBpm, rhythm.beatPhase};
            result.readyFeatures |= Feature::Beat;
        }
    }
    result.rhythm.featureTime = rhythm.featureTime;
}
} // namespace spectrum::stems::detail
