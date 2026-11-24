#include <spectrum/Realtime.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <chrono>
#include <thread>
#include <atomic>
#include <mutex>
#include <string_view>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
void unifiedPcmMatchesConfirmedSpectrum()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 2});
    spectrum::SpectrumAnalyzer reference(48000, 2);
    auto reader = analyzer.reader();
    std::array<float, 512> block{};
    for (int hop = 0; hop < 16; ++hop) {
        for (int i = 0; i < 256; ++i) {
            const auto sample = float(.1 * std::sin((hop * 256 + i) * .12));
            block[i * 2] = sample;
            block[i * 2 + 1] = -sample;
        }
        analyzer.push(block.data(), 256);
        reference.push(block.data(), 256);
    }
    const auto &frame = reader.read();
    const auto expected = reference.snapshot();
    require(frame.spectrum.ready, "Unified spectrum did not become ready");
    require(frame.clock.positionSamples == 4096 && frame.clock.sampleRate == 48000,
            "Unified sample clock");
    require(frame.spectrum.heights == expected.heights, "Unified entry changed confirmed spectrum");
    require(frame.spectrum.frequenciesHz == expected.frequencies,
            "Unified entry changed frequency layout");
    require(frame.rhythm.energy.bassPower == reference.rhythmSnapshot().bandPower[0],
            "Unified rhythm power");
}
void readerSurvivesResetWithoutOldSpectrum()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto reader = analyzer.reader();
    std::array<float, 4096> tone{};
    for (std::size_t i = 0; i < tone.size(); ++i)
        tone[i] = float(.2 * std::sin(i * .15));
    analyzer.push(tone.data(), tone.size());
    const auto stream = reader.read().clock.streamId;
    analyzer.reset();
    const auto &reset = reader.read();
    require(reset.streamChanged && reset.clock.streamId != stream,
            "Reset did not identify new stream");
    require(reset.clock.positionSamples == 0 && !reset.spectrum.ready,
            "Reset retained old analysis state");
    require(!reset.rhythm.beat.estimate &&
                reset.rhythm.beat.state == spectrum::BeatState::WaitingForInput,
            "Reset returned a fabricated tempo estimate");
    require(!reader.read().streamChanged, "Stream change repeated on the same publication");
    std::array<float, 2048> silence{};
    analyzer.push(silence.data(), silence.size());
    const auto &fresh = reader.read();
    require(fresh.clock.positionSamples == 2048 && fresh.spectrum.ready,
            "Reader did not follow new stream");
    require(*std::max_element(fresh.spectrum.heights.begin(), fresh.spectrum.heights.end()) == 0,
            "New stream retained old tone history");
}
std::vector<float> pulseAudio(double seconds, double interval = .5)
{
    constexpr int rate = 48000;
    std::vector<float> pcm(static_cast<std::size_t>(rate * seconds));
    const auto period = static_cast<std::size_t>(rate * interval);
    for (std::size_t i = 0; i < pcm.size(); ++i) {
        const double t = double(i % period) / rate;
        pcm[i] =
            t < .014 ? float(.7 * std::exp(-t / .004) * std::sin(6.283185307179586 * 3000 * t)) : 0;
    }
    return pcm;
}
void readersConsumeAllReportedEventsIndependently()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto visual = analyzer.reader();
    auto logic = analyzer.reader();
    const auto pcm = pulseAudio(8);
    analyzer.push(pcm.data(), pcm.size());
    const auto &frame = visual.read();
    const auto total =
        frame.rhythm.onset.count + frame.rhythm.accent.count + frame.rhythm.beat.count;
    require(frame.rhythm.onset.count > 8, "Pulse fixture did not exercise onset detection");
    require(frame.events.size() == total, "Batch input lost individual rhythm events");
    require(frame.rhythm.onset.latest.has_value(), "Missing latest onset event");
    const auto events = frame.events;
    std::array<std::uint64_t, 3> counts{};
    for (const auto &event : events) {
        ++counts[event.index()];
        std::visit(
            [&](const auto &value) {
                require(value.clock.streamId == frame.clock.streamId,
                        "Event belongs to another stream");
                require(value.clock.positionSamples <= frame.clock.positionSamples,
                        "Event lies beyond publication");
            },
            event);
    }
    require(counts[0] == frame.rhythm.onset.count && counts[1] == frame.rhythm.accent.count &&
                counts[2] == frame.rhythm.beat.count,
            "Event kinds disagree with detector reports");
    require(visual.read().events.empty(), "Repeated read duplicated events");
    require(logic.read().events.size() == events.size(),
            "Visual reader consumed logic reader events");
    auto newlyCreated = analyzer.reader();
    require(newlyCreated.read().events.empty(),
            "New reader replayed events reported before its creation");
}
void parametersApplyTogetherAtNextAnalysisTick()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto reader = analyzer.reader();
    std::array<float, 4096> tone{};
    for (std::size_t i = 0; i < tone.size(); ++i)
        tone[i] = float(.1 * std::sin(i * .12));
    analyzer.push(tone.data(), tone.size());
    const auto before = reader.read().config.revision;
    spectrum::ConfigPatch gain;
    gain.spectrum.gainDb = 6;
    const auto first = analyzer.configure(gain);
    require(bool(first), "Valid gain rejected");
    spectrum::ConfigPatch width;
    width.spectrum.peakWidth = 2;
    const auto last = analyzer.configure(width);
    require(bool(last), "Valid width rejected");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (analyzer.configuration().preparedRevision != last.value()) {
        require(std::chrono::steady_clock::now() < deadline, "Configuration preparation timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    require(reader.read().config.revision == before,
            "Preparing changed the published configuration without audio");
    const auto target = analyzer.configuration();
    require(target.target.gainDb == 6 && target.target.peakWidth == 2,
            "Separate patches overwrote each other");
    analyzer.push(tone.data(), 256);
    const auto &frame = reader.read();
    require(frame.config.revision == last.value() && frame.clock.positionSamples == 4352,
            "Tick did not apply complete target");
    require(frame.spectrum.ready, "Mapping-only update reset spectrum history");
    const auto applied = analyzer.configuration().applied;
    require(applied && applied->revision == last.value() && applied->clock.positionSamples == 4096,
            "Missing actual application location");
    spectrum::ConfigPatch invalid;
    invalid.spectrum.gainDb = 100;
    require(!analyzer.configure(invalid), "Invalid target accepted");
    require(analyzer.configuration().targetRevision == last.value(),
            "Invalid patch polluted target");
}
void layoutKeepsRhythmAndContinuousClock()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    spectrum::SpectrumAnalyzer reference(48000, 1);
    auto reader = analyzer.reader();
    const auto pcm = pulseAudio(4);
    analyzer.push(pcm.data(), pcm.size());
    reference.push(pcm.data(), pcm.size());
    const auto before = reader.read().clock;
    spectrum::ConfigPatch patch;
    patch.spectrum.bandCount = 96;
    patch.spectrum.gainDb = 6;
    const auto submitted = analyzer.configure(patch);
    require(bool(submitted), "Layout target rejected");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (analyzer.configuration().preparedRevision != submitted.value()) {
        require(std::chrono::steady_clock::now() < deadline, "Layout preparation timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    analyzer.push(pcm.data(), 256);
    reference.push(pcm.data(), 256);
    const auto &warming = reader.read();
    require(warming.clock.streamId == before.streamId &&
                warming.clock.positionSamples == before.positionSamples + 256,
            "Layout changed the stream clock");
    require(!warming.spectrum.ready && warming.spectrum.heights.size() == 96 &&
                warming.spectrum.frequenciesHz.size() == 96,
            "New layout used stale ready state or arrays");
    const auto expected = reference.rhythmSnapshot();
    require(warming.rhythm.onset.count == expected.onsetCount &&
                warming.rhythm.accent.count == expected.accentCount,
            "Layout reset rhythm history");
    require(std::abs(warming.rhythm.energy.bassPower - expected.bandPower[0]) < 1e-12 &&
                std::abs(warming.rhythm.onset.strength - expected.onsetStrength) < 1e-12,
            "Display parameters affected rhythm input");
    analyzer.push(pcm.data() + 256, 1792);
    require(reader.read().spectrum.ready, "New layout did not finish warmup");
}
void overflowAndFragmentationAreObservable()
{
    const auto pcm = pulseAudio(8);
    spectrum::AudioAnalyzer whole(spectrum::AudioFormat{48000, 1}),
        fragmented(spectrum::AudioFormat{48000, 1});
    auto first = whole.reader();
    auto second = fragmented.reader();
    whole.push(pcm.data(), pcm.size());
    for (std::size_t offset = 0; offset < pcm.size();) {
        const auto count = std::min<std::size_t>(137, pcm.size() - offset);
        fragmented.push(pcm.data() + offset, count);
        offset += count;
    }
    const auto &a = first.read();
    const auto &b = second.read();
    require(a.events.size() == b.events.size() && a.spectrum.heights == b.spectrum.heights,
            "PCM fragmentation changed result");
    for (std::size_t i = 0; i < a.events.size(); ++i) {
        require(a.events[i].index() == b.events[i].index(), "Fragmentation changed event type");
        const auto position =
            std::visit([](const auto &event) { return event.clock.positionSamples; }, a.events[i]);
        const auto other =
            std::visit([](const auto &event) { return event.clock.positionSamples; }, b.events[i]);
        require(position == other, "Fragmentation changed event audio time");
    }
    spectrum::AudioAnalyzer delayed(spectrum::AudioFormat{48000, 1});
    auto slow = delayed.reader();
    const auto dense = pulseAudio(20, .125);
    delayed.push(dense.data(), dense.size());
    const auto &frame = slow.read();
    const auto total =
        frame.rhythm.onset.count + frame.rhythm.accent.count + frame.rhythm.beat.count;
    require(total > spectrum::AudioAnalyzer::EventHistoryCapacity,
            "Fixture did not overflow event history");
    require(frame.events.size() == spectrum::AudioAnalyzer::EventHistoryCapacity &&
                frame.eventsDropped == total - frame.events.size(),
            "Event overflow accounting disagreed with detector reports");
}
void readersRemainIndependentDuringConcurrentLayoutChanges()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    std::vector<spectrum::AnalysisReader> readers;
    for (int i = 0; i < 16; ++i)
        readers.push_back(analyzer.reader());
    bool rejected = false;
    try {
        auto excess = analyzer.reader();
    } catch (const std::length_error &) {
        rejected = true;
    }
    require(rejected, "Reader budget exhaustion was not reported");
    readers.pop_back();
    readers.push_back(analyzer.reader());
    const auto &held = readers[0].read();
    const auto heldClock = held.clock;
    std::atomic<bool> done{false};
    std::exception_ptr error;
    std::mutex errorMutex;
    std::vector<std::thread> consumers;
    for (std::size_t i = 1; i < readers.size(); ++i)
        consumers.emplace_back([&, i] {
            try {
                std::uint64_t position = 0, revision = 0;
                while (!done.load(std::memory_order_acquire)) {
                    const auto &frame = readers[i].read();
                    require(frame.clock.positionSamples >= position &&
                                frame.config.revision >= revision,
                            "Concurrent reader regressed");
                    require(frame.spectrum.heights.size() == frame.spectrum.frequenciesHz.size() &&
                                (frame.spectrum.heights.size() == 256 || frame.spectrum.heights.size() == 64 ||
                                 frame.spectrum.heights.size() == 96),
                            "Concurrent layout tore");
                    for (const auto &event : frame.events)
                        std::visit(
                            [&](const auto &value) {
                                require(value.clock.streamId == frame.clock.streamId &&
                                            value.clock.positionSamples <=
                                                frame.clock.positionSamples,
                                        "Concurrent event and frame watermarks disagree");
                            },
                            event);
                    position = frame.clock.positionSamples;
                    revision = frame.config.revision;
                    std::this_thread::yield();
                }
            } catch (...) {
                std::lock_guard<std::mutex> guard(errorMutex);
                error = std::current_exception();
            }
        });
    std::thread controls([&] {
        for (int i = 0; i < 40; ++i) {
            spectrum::ConfigPatch patch;
            patch.spectrum.bandCount = i % 2 ? 64 : 96;
            patch.spectrum.gainDb = i % 2 ? -3 : 3;
            require(bool(analyzer.configure(patch)), "Concurrent layout patch rejected");
            std::this_thread::yield();
        }
    });
    std::thread shaping([&] {
        for (int i = 0; i < 40; ++i) {
            spectrum::ConfigPatch patch;
            patch.spectrum.peakWidth = i % 2 ? 2.5 : .5;
            patch.spectrum.adapt = i % 2 == 0;
            require(bool(analyzer.configure(patch)), "Concurrent shaping patch rejected");
            std::this_thread::yield();
        }
    });
    std::array<float, 256> block{};
    for (std::size_t i = 0; i < block.size(); ++i)
        block[i] = float(.1 * std::sin(i * .15));
    for (int i = 0; i < 1500; ++i)
        analyzer.push(block.data(), block.size());
    controls.join();
    shaping.join();
    done.store(true, std::memory_order_release);
    for (auto &consumer : consumers)
        consumer.join();
    if (error)
        std::rethrow_exception(error);
    require(held.clock.positionSamples == heldClock.positionSamples &&
                held.clock.streamId == heldClock.streamId,
            "Background publication overwrote borrowed reader cache");
    require(readers[0].read().clock.positionSamples == 384000,
            "Pinned readers prevented analysis progress");
    const auto target = analyzer.configuration();
    require(target.target.bandCount == 64 && target.target.gainDb == -3 &&
                target.target.peakWidth == 2.5 && !target.target.adapt,
            "Concurrent writers lost independent fields or false boolean value");
    std::optional<spectrum::AnalysisReader> survivor;
    {
        spectrum::AudioAnalyzer temporary(spectrum::AudioFormat{48000, 1});
        survivor.emplace(temporary.reader());
    }
    require(survivor->read().input.state == spectrum::InputState::Closed,
            "Reader outlived analyzer unsafely");
}
} // namespace
void resetReportsUnconsumedOldStreamEvents()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto slow = analyzer.reader();
    const auto pcm = pulseAudio(4);
    analyzer.push(pcm.data(), pcm.size());
    auto observer = analyzer.reader();
    const auto &previous = observer.read();
    const auto total =
        previous.rhythm.onset.count + previous.rhythm.accent.count + previous.rhythm.beat.count;
    require(total > 0, "Old stream fixture did not report events");
    analyzer.reset();
    const auto &reset = slow.read();
    require(reset.streamChanged && reset.events.empty() && reset.eventsDropped == total,
            "Stream reset did not account for unconsumed old events");
    require(slow.read().eventsDropped == 0, "Old-stream event loss repeated");
}
void sameFieldUsesAcceptanceOrderAcrossControlThreads()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    std::array<spectrum::ConfigRevision, 2> revisions{};
    std::atomic<bool> accepted{true};
    std::thread first([&] {
        spectrum::ConfigPatch patch;
        patch.spectrum.gainDb = 3;
        const auto submitted = analyzer.configure(patch);
        if (submitted)
            revisions[0] = submitted.value();
        else
            accepted = false;
    });
    std::thread second([&] {
        spectrum::ConfigPatch patch;
        patch.spectrum.gainDb = -6;
        const auto submitted = analyzer.configure(patch);
        if (submitted)
            revisions[1] = submitted.value();
        else
            accepted = false;
    });
    first.join();
    second.join();
    require(accepted && revisions[0] != revisions[1],
            "Concurrent writes did not receive distinct accepted revisions");
    const auto expected = revisions[0] > revisions[1] ? 3 : -6;
    const auto status = analyzer.configuration();
    require(status.targetRevision == std::max(revisions[0], revisions[1]) &&
                status.target.gainDb == expected,
            "Same-field winner did not follow accepted revision order");
}
void largeLayoutsMatchDirectAnalysisAcrossReaders()
{
    const auto pcm = pulseAudio(1);
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto first = analyzer.reader(), second = analyzer.reader();
    analyzer.push(pcm.data(), 8192);
    const auto stream = first.read().clock.streamId;
    auto samples = first.read().clock.positionSamples;
    for (const int bands : {2048, 2047, 16}) {
        spectrum::AnalysisConfig config;
        config.bandCount = bands;
        spectrum::SpectrumAnalyzer reference(48000, 1, config);
        spectrum::ConfigPatch patch;
        patch.spectrum.bandCount = bands;
        const auto accepted = analyzer.configure(patch);
        require(bool(accepted), "Extended band count was rejected");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (analyzer.configuration().preparedRevision != accepted.value()) {
            require(std::chrono::steady_clock::now() < deadline,
                    "Extended layout preparation timed out");
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        analyzer.push(pcm.data(), 8192);
        reference.push(pcm.data(), 8192);
        samples += 8192;
        const auto &frame = first.read();
        const auto &other = second.read();
        const auto expected = reference.snapshot();
        require(frame.spectrum.ready && frame.config.revision == accepted.value() &&
                    frame.clock.streamId == stream && frame.clock.positionSamples == samples,
                "Extended layout lost readiness, configuration or stream continuity");
        require(frame.spectrum.heights == expected.heights &&
                    frame.spectrum.frequenciesHz == expected.frequencies &&
                    other.spectrum.heights == expected.heights &&
                    other.spectrum.frequenciesHz == expected.frequencies,
                "Extended layout was truncated or differed between readers and direct analysis");
        for (double height : frame.spectrum.heights)
            require(std::isfinite(height) && height >= 0 && height <= 1,
                    "Extended layout produced an invalid height");
    }
    const auto revision = analyzer.configuration().targetRevision;
    for (const int bands : {15, 2049}) {
        spectrum::ConfigPatch invalid;
        invalid.spectrum.bandCount = bands;
        require(!analyzer.configure(invalid) && analyzer.configuration().targetRevision == revision,
                "Out-of-range band count changed the target configuration");
    }
}

int main(int argc, char **argv)
{
    const char *current = "startup";
    try {
        struct Case {
            const char *name;
            void (*run)();
        };
        const Case cases[] = {{"pcm", unifiedPcmMatchesConfirmedSpectrum},
                              {"reset", readerSurvivesResetWithoutOldSpectrum},
                              {"events", readersConsumeAllReportedEventsIndependently},
                              {"config", parametersApplyTogetherAtNextAnalysisTick},
                              {"layout", layoutKeepsRhythmAndContinuousClock},
                              {"overflow", overflowAndFragmentationAreObservable},
                              {"concurrent", readersRemainIndependentDuringConcurrentLayoutChanges},
                              {"reset-events", resetReportsUnconsumedOldStreamEvents},
                              {"same-field", sameFieldUsesAcceptanceOrderAcrossControlThreads},
                              {"large-layouts", largeLayoutsMatchDirectAnalysisAcrossReaders}};
        bool selected = false;
        for (const auto &test : cases)
            if (argc == 1 || std::string_view(argv[1]) == test.name) {
                selected = true;
                current = test.name;
                std::cerr << "Running " << current << '\n';
                test.run();
            }
        require(selected, "Unknown real-time test case");
        std::cout
            << "Unified PCM, independent events, hot configuration and concurrent readers: OK\n";
    } catch (const std::exception &error) {
        std::cerr << current << ": " << error.what() << '\n';
        return 1;
    }
}
