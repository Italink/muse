#include <spectrum/Stems.h>
#include <muse/private/PcmExchangePrivate.h>
#include "StemTrackAnalysisPrivate.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>
#include <future>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
template <class Predicate> void waitFor(Predicate predicate)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!predicate()) {
        if (std::chrono::steady_clock::now() > deadline)
            throw std::runtime_error("Stem subscription state timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
}
constexpr int Rate = 44100;
using namespace spectrum;
void trackFeatures()
{
    stems::detail::StemTrackAnalysis level(Feature::Level, {}),
        rhythm(Feature::Level | Feature::Onset | Feature::Beat, {}),
        spectrum(Feature::Spectrum, {});
    std::array<float, 512> block{};
    for (int position = 0; position < Rate * 5; position += 256) {
        for (int i = 0; i < 256; ++i) {
            const auto sample = position + i;
            const double t = double(sample % 22050) / Rate;
            const auto value = float(
                t < .015 ? .5 * std::exp(-t / .004) * std::sin(6.283185307179586 * 3000 * t) : 0);
            block[2 * i] = block[2 * i + 1] = value;
        }
        level.push(block.data(), 256);
        rhythm.push(block.data(), 256);
        spectrum.push(block.data(), 256);
    }
    detail::AnalysisSnapshot l, r, s;
    level.snapshot(l);
    rhythm.snapshot(r);
    spectrum.snapshot(s);
    require(l.level.ready && std::isfinite(l.level.rmsDbfs) && l.bands == 0 && !l.spectrumReady,
            "Level-only output is incorrect");
    require(level.work().spectrumTicks == 0 && level.work().rhythmFftTicks == 0 &&
                level.work().tempoTicks == 0,
            "Level-only processing performed spectrum or beat work");
    require(r.rhythm.beat.estimate && r.rhythm.beat.estimate->bpm > 115 &&
                r.rhythm.beat.estimate->bpm < 125,
            "Beat subscription did not track known tempo");
    require(rhythm.work().spectrumTicks == 0 && rhythm.work().rhythmFftTicks > 0 &&
                rhythm.work().tempoTicks > 0 && r.bands == 0,
            "Beat subscription generated visual spectrum data");
    require(s.spectrumReady && s.bands == 256 && spectrum.work().tempoTicks == 0 &&
                spectrum.work().levelTicks == 0,
            "Spectrum subscription performed unsolicited tempo or level work");
    require(spectrum.events().empty(), "Spectrum-only processing emitted rhythm events");
    std::cout << "Per-feature DSP: level, spectrum and tempo dependencies passed\n";
}
void subscriptions()
{
    auto source = std::make_shared<detail::PcmExchange>();
    StemAnalyzer analyzer;
    ConfigPatch configuration;
    configuration.spectrum.bandCount = 160;
    const auto firstRevision = analyzer.configureAnalysis(configuration, Stem::Mixture).value();
    configuration.spectrum.bandCount = 80;
    const auto otherRevision = analyzer.configureAnalysis(configuration, Stem::Drums).value();
    configuration.spectrum.bandCount = 48;
    const auto mixtureRevision = analyzer.configureAnalysis(configuration, Stem::Mixture).value();
    require(firstRevision < otherRevision && otherRevision < mixtureRevision,
            "Per-stem configuration revisions are not globally ordered");
    auto level = analyzer.reader(Stem::Mixture, Feature::Level);
    require(level.read().featureState(Feature::Spectrum) == FeatureState::NotRequested,
            "Unrequested feature pretended to be ready");
    require(bool(analyzer.start(source->reader(), {})),
            "Cannot start mixture processing without a model");
    std::uint64_t position = 0;
    const auto feed = [&](int hops) {
        for (int tick = 0; tick < hops * 4; ++tick) {
            PcmBlock block;
            block.frames = 256;
            block.format = {Rate, 2};
            block.clock = {42, position, Rate, double(position) / Rate};
            for (int i = 0; i < 256; ++i) {
                const double t = double((position + i) % 22050) / Rate;
                const auto value = float(t < .015 ? .5 * std::exp(-t / .004) *
                                                        std::sin(6.283185307179586 * 3000 * t)
                                                  : 0);
                block.samples[2 * i] = block.samples[2 * i + 1] = value;
            }
            source->push(block.clock, block.format, block.samples.data(), block.frames);
            position += 256;
            if (tick % 4 == 3)
                std::this_thread::sleep_for(std::chrono::milliseconds(2));
        }
        waitFor([&] {
            return analyzer.status().lastSourceEndTime >= double(position) / Rate - 1. / Rate;
        });
    };
    feed(8);
    const auto first = level.read();
    require(analyzer.status().state == StemState::Running, "Mixture-only processing reported idle");
    require(first.config.revision == mixtureRevision,
            "Returned analysis revision did not reach its target stem");
    require(first.level.ready && first.spectrum.heights.empty() && first.clock.streamId == 42 &&
                first.features.ready == Feature::Level,
            "Mixture feature selection or source clock is incorrect");
    auto duplicate = analyzer.reader(Stem::Mixture, Feature::Level);
    const auto before = analyzer.status().tracks[4].work.frames;
    feed(8);
    require(analyzer.status().tracks[4].work.frames - before == 8192,
            "Two readers duplicated a shared DSP calculation");
    require(duplicate.read().clock.positionSamples == level.read().clock.positionSamples,
            "Readers did not observe the same latest state");
    std::optional<AnalysisReader> beat;
    beat.emplace(analyzer.reader(Stem::Mixture, Feature::Onset | Feature::Beat));
    feed(220);
    waitFor([&] { return beat->read().rhythm.beat.estimate.has_value(); });
    require(beat->read().spectrum.heights.empty() && !beat->read().level.ready,
            "Reader returned features requested only by a different reader");
    require(level.read().events.empty() && level.read().rhythm.beat.count == 0,
            "Level reader received somebody else's rhythm events");
    auto late = analyzer.reader(Stem::Mixture, Feature::Onset);
    require(late.read().events.empty(), "New reader replayed events predating its subscription");
    const auto audio = analyzer.audioReader(Stem::Mixture);
    auto slowAudio = analyzer.audioReader(Stem::Mixture);
    feed(40);
    StemAudioBlock output;
    require(slowAudio.read(output) && output.droppedFrames > 0 && output.clock.streamId == 42,
            "Slow audio reader did not report bounded overflow");
    beat.reset();
    late = analyzer.reader(Stem::Mixture, Feature::Level);
    waitFor([&] { return analyzer.status().tracks[4].requested == Feature::Level; });
    const auto tempo = analyzer.status().tracks[4].work.tempoTicks;
    feed(12);
    require(analyzer.status().tracks[4].work.tempoTicks == tempo,
            "Tempo work continued after the last beat reader was released");
    source->setState(InputState::Paused, 42);
    waitFor([&] { return level.read().input.state == InputState::Paused; });
    require(!level.read().level.ready, "Paused input kept a ready stale level");
    source->setState(InputState::Failed, 42);
    waitFor([&] { return level.read().input.state == InputState::Failed; });
    waitFor([&] {
        return analyzer.status().failure &&
               analyzer.status().failure->code == ErrorCode::InputFailure;
    });
    feed(8);
    require(!analyzer.status().failure, "Input failure was not cleared after recovery");
    require(level.read().processingEpoch > first.processingEpoch,
            "Resume did not expose analysis discontinuity");
    const auto status = analyzer.status();
    require(status.inferenceCount == 0 && status.contextFrames == 0 &&
                status.tracks[4].work.spectrumTicks == 0,
            "Mixture-only demand loaded or invoked a separation model");
    auto restartEvents = analyzer.reader(Stem::Mixture, Feature::Onset);
    feed(60);
    require(!restartEvents.read().events.empty(),
            "Onset fixture did not produce events before restart");
    const auto beforeRestart = level.read().processingEpoch;
    const auto oldAudioGeneration = output.generation;
    analyzer.stop();
    require(level.read().input.state == InputState::Stopped, "Stop kept stale analysis available");
    require(bool(analyzer.start(source->reader(), {})), "Cannot restart with surviving readers");
    feed(40);
    const auto afterRestart = restartEvents.read();
    require(!afterRestart.events.empty() && afterRestart.eventsDropped == 0 &&
                afterRestart.processingEpoch > beforeRestart,
            "Restart lost or replayed event history for an existing reader");
    require(slowAudio.read(output) && output.generation > oldAudioGeneration,
            "Restart reused an audio generation");
    analyzer.stop();
    std::cout << "Subscriptions: shared work, filtering, audio overflow, release, pause and source "
                 "clock passed\n";
}
void updateNotifications()
{
    StemAnalyzer analyzer;
    std::uint64_t first = 0, second = 0;
    auto one = std::async(std::launch::async,
                          [&] { return analyzer.waitForUpdate(first, std::chrono::seconds(1)); });
    auto two = std::async(std::launch::async,
                          [&] { return analyzer.waitForUpdate(second, std::chrono::seconds(1)); });
    analyzer.interruptUpdateWait();
    require(one.get() && two.get() && first == second && first > 0,
            "Update interruption did not wake independent observers");
    require(!analyzer.waitForUpdate(first, std::chrono::milliseconds(2)),
            "Unchanged update sequence caused a busy wake");
    auto source = std::make_shared<detail::PcmExchange>();
    require(bool(analyzer.start(source->reader(), {})), "Cannot start update notification check");
    require(analyzer.waitForUpdate(first, std::chrono::seconds(1)),
            "Start did not notify observers");
    waitFor([&] { return analyzer.status().appliedRevision > 0; });
    first = analyzer.status().updateSequence;
    auto stopped = std::async(
        std::launch::async, [&] { return analyzer.waitForUpdate(first, std::chrono::seconds(1)); });
    analyzer.stop();
    require(stopped.get() && analyzer.status().state == StemState::Stopped,
            "Stop did not release an update waiter");
    first = analyzer.status().updateSequence;
    require(!analyzer.waitForUpdate(first, std::chrono::milliseconds(2)),
            "Stopped module repeatedly notified without changes");
    bool rejected = false;
    try {
        analyzer.waitForUpdate(first, std::chrono::milliseconds(-1));
    } catch (const std::invalid_argument &) {
        rejected = true;
    }
    require(rejected, "Negative update wait timeout was accepted");
}
void performancePresets()
{
    auto source = std::make_shared<detail::PcmExchange>();
    StemAnalyzer analyzer;
    auto level = analyzer.reader(Stem::Mixture, Feature::Level);
    require(bool(analyzer.start(source->reader(), {})), "Cannot start performance preset check");
    waitFor([&] { return analyzer.status().appliedRevision > 0; });
    for (const auto performance :
         {StemPerformance::LowLatency, StemPerformance::Quality, StemPerformance::Balanced}) {
        const auto before = analyzer.status().targetRevision;
        StemPatch patch;
        patch.performance = performance;
        const auto result = analyzer.configureSeparation(patch);
        require(bool(result), "Performance patch was rejected");
        waitFor([&] {
            return analyzer.status().appliedRevision == analyzer.status().targetRevision &&
                   analyzer.status().performance == performance;
        });
        const auto status = analyzer.status();
        require(status.targetRevision == before + 1,
                "Preset did not apply as one configuration revision");
        require(status.hops == (performance == StemPerformance::LowLatency ? 1 : 2) &&
                    status.inputQueueLimitMs ==
                        (performance == StemPerformance::LowLatency ? 60 : 120),
                "Preset scheduling was not applied");
        require(status.contextFrames == 0 && status.tracks[4].analysisReaders == 1,
                "Preset loaded an unrequested model or lost demand");
        require(bool(analyzer.configureSeparation(patch)) &&
                    analyzer.status().targetRevision == status.targetRevision,
                "Identical preset needlessly changed revision");
        patch.performance = static_cast<StemPerformance>(99);
        require(!analyzer.configureSeparation(patch) &&
                    analyzer.status().targetRevision == status.targetRevision,
                "Invalid preset changed the accepted configuration");
    }
    analyzer.stop();
}
void lazyFailureAndLifetime()
{
    auto source = std::make_shared<detail::PcmExchange>();
    StemAnalyzer analyzer;
    require(bool(analyzer.start(source->reader(), {})), "Idle analyzer required a model");
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    require(analyzer.status().state == StemState::Idle && analyzer.status().error.empty(),
            "No-demand analyzer tried loading a model");
    std::optional<AnalysisReader> vocal;
    vocal.emplace(analyzer.reader(Stem::Vocals, Feature::Level));
    waitFor([&] { return analyzer.status().state == StemState::Failed; });
    waitFor([&] { return vocal->read().featureState(Feature::Level) == FeatureState::Failed; });
    vocal.reset();
    waitFor([&] { return analyzer.status().state == StemState::Idle; });
    std::optional<AnalysisReader> survivor;
    std::optional<StemAudioReader> audio;
    {
        StemAnalyzer temporary;
        survivor.emplace(temporary.reader(Stem::Mixture, Feature::Level));
        audio.emplace(temporary.audioReader(Stem::Mixture));
    }
    require(survivor->read().input.state == InputState::Closed && audio->closed(),
            "Readers outlived freed storage without closing");
    std::cout << "Lifecycle: lazy model loading, failure recovery and surviving readers passed\n";
}
} // namespace
int main()
{
    try {
        trackFeatures();
        subscriptions();
        updateNotifications();
        performancePresets();
        lazyFailureAndLifetime();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
