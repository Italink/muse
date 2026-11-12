#include "Realtime.h"
#include "detail/AnalysisAccess.h"
#include "detail/FrameExchange.h"
#include "detail/ConfigurationControl.h"
#include <algorithm>
#include <atomic>
#include <cmath>
#include <stdexcept>

namespace spectrum {
namespace { std::atomic<std::uint64_t> nextStream{1}; }
struct AudioAnalyzer::Impl {
    AudioFormat format;
    SpectrumAnalyzer analyzer;
    detail::ConfigurationControl control;
    std::shared_ptr<detail::FrameExchange> exchange = std::make_shared<detail::FrameExchange>();
    detail::AnalysisSnapshot snapshot;
    std::array<detail::PublishedEvent, AudioAnalyzer::EventHistoryCapacity> history;
    std::uint64_t samples = 0, eventSequence = 0, streamEvents = 0;
    AnalysisConfig currentConfig;
    Impl(AudioFormat value, const AnalysisConfig& config) : format(value), analyzer(value.sampleRate, value.channels, config),
        control(value, config), currentConfig(config) {
        snapshot.clock.streamId = nextStream.fetch_add(1, std::memory_order_relaxed);
        snapshot.clock.sampleRate = format.sampleRate; snapshot.input.format = format;
        publish();
    }
    ~Impl() { exchange->close(); }
    void publish() {
        const auto& spectrum = detail::AnalysisAccess::spectrum(analyzer);
        const auto rhythm = analyzer.rhythmSnapshot();
        snapshot.clock.positionSamples = samples; snapshot.clock.timeSeconds = double(samples) / format.sampleRate;
        snapshot.input.state = samples ? InputState::Running : InputState::WaitingForInput;
        snapshot.bands = spectrum.heights.size(); snapshot.spectrumReady = spectrum.samples != 0;
        std::copy(spectrum.heights.begin(), spectrum.heights.end(), snapshot.heights.begin());
        std::copy(spectrum.frequencies.begin(), spectrum.frequencies.end(), snapshot.frequencies.begin());
        snapshot.autoGainDb = spectrum.autoGainDb; snapshot.shortestWindowMs = spectrum.shortestWindowMs;
        snapshot.longestWindowMs = spectrum.longestWindowMs; snapshot.processingMilliseconds = spectrum.processingMilliseconds;
        snapshot.level = {rhythm.samples != 0, rhythm.rmsDb};
        auto& result = snapshot.rhythm;
        result.energy = {rhythm.bandPower[0], rhythm.bandPower[1], rhythm.bandPower[2]};
        result.onset.strength = rhythm.onsetStrength; result.onset.count = rhythm.onsetCount;
        result.accent.strength = rhythm.accentStrength; result.accent.count = rhythm.accentCount;
        result.beat.count = rhythm.beatCount; result.beat.confidence = rhythm.confidence;
        result.featureTime = rhythm.featureTime;
        result.beat.estimate.reset();
        if (!rhythm.samples) result.beat.state = BeatState::WaitingForInput;
        else if (rhythm.tempoBpm > 0) {
            result.beat.state = BeatState::Tracking; result.beat.estimate = BeatEstimate{rhythm.tempoBpm, rhythm.beatPhase};
        } else if (rhythm.rmsDb <= -75) result.beat.state = BeatState::Silent;
        else result.beat.state = rhythm.audioTime < 2.5 ? BeatState::Acquiring : BeatState::InsufficientEvidence;
        snapshot.eventWatermark = eventSequence;
        snapshot.eventCount = static_cast<std::size_t>(std::min<std::uint64_t>(AudioAnalyzer::EventHistoryCapacity, streamEvents));
        for (std::size_t i = 0; i < snapshot.eventCount; ++i)
            snapshot.events[i] = history[(eventSequence - snapshot.eventCount + i) % AudioAnalyzer::EventHistoryCapacity];
        exchange->publish(snapshot);
    }
    void collectEvents() {
        const auto& batch = detail::AnalysisAccess::events(analyzer);
        if (batch.samples != samples) return;
        for (std::size_t i = 0; i < batch.count; ++i) {
            const auto& observed = batch.values[i];
            AudioClock clock;
            clock.streamId = snapshot.clock.streamId; clock.sampleRate = format.sampleRate;
            clock.timeSeconds = observed.time;
            clock.positionSamples = static_cast<std::uint64_t>(std::llround(observed.time * format.sampleRate));
            RhythmEvent event;
            switch (observed.kind) {
            case detail::RhythmEventKind::Onset: {
                const OnsetEvent value{clock, observed.strength}; event = value; snapshot.rhythm.onset.latest = value; break;
            }
            case detail::RhythmEventKind::Accent: {
                const AccentEvent value{clock, observed.strength}; event = value; snapshot.rhythm.accent.latest = value; break;
            }
            case detail::RhythmEventKind::Beat: {
                const BeatEvent value{clock, observed.bpm, observed.confidence, true}; event = value; snapshot.rhythm.beat.latest = value; break;
            }
            }
            ++eventSequence; ++streamEvents;
            history[(eventSequence - 1) % AudioAnalyzer::EventHistoryCapacity] = {eventSequence, event};
        }
    }
    void push(const float* values, std::size_t count) {
        if (!values && count) throw std::invalid_argument("PCM pointer is null");
        while (count) {
            if (samples % SpectrumAnalyzer::HopSize == 0) {
                const auto applied = control.apply(analyzer);
                if (applied) { snapshot.config.revision = applied->revision; currentConfig = applied->config; }
                if (applied || !snapshot.applied) {
                    auto position = snapshot.clock;
                    position.positionSamples = samples; position.timeSeconds = double(samples) / format.sampleRate;
                    snapshot.applied = AppliedConfiguration{snapshot.config.revision, position, currentConfig};
                }
            }
            const auto length = std::min<std::size_t>(count, SpectrumAnalyzer::HopSize - samples % SpectrumAnalyzer::HopSize);
            analyzer.push(values, length); samples += length;
            values += length * format.channels; count -= length;
            if (samples % SpectrumAnalyzer::HopSize == 0) { collectEvents(); publish(); }
        }
    }
    void reset() {
        analyzer.reset(); samples = 0;
        streamEvents = 0;
        snapshot.clock.streamId = nextStream.fetch_add(1, std::memory_order_relaxed);
        snapshot.rhythm = {}; snapshot.eventCount = 0;
        snapshot.applied.reset();
        publish();
    }
};
AudioAnalyzer::AudioAnalyzer(AudioFormat format, const AnalysisConfig& config) : impl(std::make_unique<Impl>(format, config)) {}
AudioAnalyzer::~AudioAnalyzer() = default;
AnalysisReader AudioAnalyzer::reader() const { return impl->exchange->reader(); }
void AudioAnalyzer::push(const float* values, std::size_t count) { impl->push(values, count); }
void AudioAnalyzer::reset() { impl->reset(); }
Result<ConfigRevision> AudioAnalyzer::configure(const ConfigPatch& patch) { return impl->control.configure(patch); }
ConfigurationStatus AudioAnalyzer::configuration() const { return impl->control.status(impl->exchange->appliedConfiguration()); }
}
