#include <spectrum/Session.h>
#include <chrono>
#include <cmath>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <thread>
#include <filesystem>
#include <fstream>
#include <vector>
#include <atomic>
#include <tuple>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
void filePlaybackUsesUnifiedReader(const wchar_t *fixture)
{
    std::optional<spectrum::AnalysisReader> survivor;
    {
        spectrum::AudioSession session;
        auto visual = session.reader();
        auto logic = session.reader();
        require(visual.read().input.state == spectrum::InputState::Stopped,
                "New session did not publish stopped input");
        spectrum::PlaybackOptions options;
        options.audible = false;
        options.loop = false;
        require(bool(session.start(spectrum::Source::file(fixture, options))),
                "Valid file start rejected");
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (true) {
            const auto &frame = visual.read();
            require(!frame.input.error, "File input failed unexpectedly");
            if (frame.spectrum.ready && frame.playback && frame.playback->positionSeconds > .15) {
                require(frame.input.kind == spectrum::InputKind::File && frame.input.formatReady &&
                            frame.clock.sampleRate == 44100,
                        "Unified session lost source or format identity");
                require(std::abs(frame.playback->durationSeconds - 1.2) <= 1.0 / 44100,
                        "Unified playback duration");
                require(frame.rhythm.energy.midPower > 0 && frame.level.ready,
                        "Unified session did not analyze decoded PCM");
                require(!frame.input.name.empty(), "Unified input name missing");
                break;
            }
            require(std::chrono::steady_clock::now() < deadline,
                    "File reader did not become ready");
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        require(logic.read().clock.streamId == visual.read().clock.streamId,
                "Session readers disagree on stream");
        session.stop();
        require(visual.read().input.state == spectrum::InputState::Stopped,
                "Synchronous stop did not reach reader");
        survivor.emplace(std::move(logic));
    }
    require(survivor->read().input.state == spectrum::InputState::Closed,
            "Session reader lifetime is unsafe after destruction");
}
template <class Predicate>
const spectrum::AnalysisFrame &waitFrame(spectrum::AnalysisReader &reader, Predicate accept)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (true) {
        const auto &frame = reader.read();
        if (accept(frame))
            return frame;
        require(std::chrono::steady_clock::now() < deadline,
                "Timed out waiting for unified session state");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
void pausePreparesAndStopKeepsLatestTarget(const wchar_t *fixture)
{
    spectrum::AudioSession session;
    auto reader = session.reader();
    spectrum::PlaybackOptions options;
    options.audible = false;
    options.loop = true;
    require(bool(session.start(spectrum::Source::file(fixture, options))), "File rejected");
    waitFrame(reader, [](const auto &frame) {
        return frame.spectrum.ready && frame.playback->positionSeconds > .15;
    });
    session.setPaused(true);
    const auto &paused = waitFrame(reader, [](const auto &frame) {
        return frame.input.state == spectrum::InputState::Paused;
    });
    const auto stream = paused.clock.streamId, sample = paused.clock.positionSamples,
               oldRevision = paused.config.revision;
    const auto position = paused.playback->positionSeconds;
    spectrum::ConfigPatch patch;
    patch.spectrum.bandCount = 96;
    patch.spectrum.gainDb = 6;
    const auto accepted = session.configure(patch);
    require(bool(accepted), "Paused target rejected");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (session.configuration().preparedRevision != accepted.value()) {
        require(std::chrono::steady_clock::now() < deadline, "Paused configuration not prepared");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    const auto &still = reader.read();
    require(still.clock.positionSamples == sample && still.playback->positionSeconds == position &&
                still.config.revision == oldRevision,
            "Paused target recomputed analysis or advanced playback");
    require(session.configuration().state == spectrum::ConfigurationState::WaitingForInput,
            "Paused target reported applied");
    session.setPaused(false);
    const auto &resumed = waitFrame(reader, [&](const auto &frame) {
        return frame.config.revision == accepted.value() && frame.spectrum.ready;
    });
    require(resumed.clock.streamId == stream && resumed.clock.positionSamples > sample &&
                resumed.spectrum.heights.size() == 96,
            "Resume lost stream or did not apply layout");
    session.stop();
    spectrum::ConfigPatch stopped;
    stopped.spectrum.peakWidth = 2.5;
    const auto latest = session.configure(stopped);
    require(bool(latest), "Stopped target rejected");
    require(session.configuration().target.gainDb == 6 &&
                session.configuration().target.bandCount == 96,
            "Stopped patch overwrote prior fields");
    require(bool(session.start(spectrum::Source::file(fixture, options))), "Restart rejected");
    const auto &fresh = waitFrame(reader, [&](const auto &frame) {
        return frame.config.revision == latest.value() && frame.spectrum.ready;
    });
    require(fresh.clock.streamId != stream &&
                session.configuration().applied->spectrum.peakWidth == 2.5,
            "Stop/restart lost latest target or reused stream identity");
}
void errorsAndMetadataRemainSafe(const wchar_t *fixture)
{
    spectrum::AudioSession session;
    auto reader = session.reader();
    require(!session.start(spectrum::Source::file(L"")), "Empty file request accepted");
    require(reader.read().input.state == spectrum::InputState::Stopped,
            "Invalid request replaced valid input state");
    std::vector<spectrum::AnalysisReader> held;
    std::vector<const spectrum::AnalysisFrame *> caches;
    std::vector<std::string> names;
    for (int index = 0; index < 48; ++index) {
        const auto path = L"muse-unified-missing-" + std::to_wstring(index) + L".ogg";
        require(bool(session.start(spectrum::Source::file(path))),
                "Missing path should be an asynchronous input error");
        const auto &failed = waitFrame(reader, [&](const auto &frame) {
            return frame.input.kind == spectrum::InputKind::File && frame.input.error &&
                   frame.input.name.find(std::to_string(index) + ".ogg") != std::string::npos;
        });
        require(failed.input.state == spectrum::InputState::Failed &&
                    failed.input.error->code == spectrum::ErrorCode::InputFailure,
                "Runtime error lost typed input state");
        if (index < 8) {
            held.push_back(session.reader());
            caches.push_back(&held.back().read());
            names.push_back(caches.back()->input.name);
        }
        for (std::size_t i = 0; i < caches.size(); ++i)
            require(caches[i]->input.name == names[i] && caches[i]->input.error.has_value(),
                    "Publishing replaced a held reader cache");
    }
    for (std::size_t index = 0; index < held.size(); ++index) {
        const auto &latest = held[index].read();
        require(latest.input.error && latest.input.name.find("47.ogg") != std::string::npos,
                "Slow metadata reader did not catch up");
    }
    require(bool(session.start(spectrum::Source::output(L"muse-invalid-endpoint"))),
            "Explicit endpoint request rejected synchronously");
    waitFrame(reader, [](const auto &frame) {
        return frame.input.kind == spectrum::InputKind::SystemOutput &&
               frame.input.error.has_value();
    });
    spectrum::PlaybackOptions options;
    options.audible = false;
    require(bool(session.start(spectrum::Source::file(fixture, options))),
            "Recovery file rejected");
    const auto &recovered = waitFrame(reader, [](const auto &frame) {
        return frame.spectrum.ready && frame.playback.has_value();
    });
    require(!recovered.input.error, "Source recovery retained stale error");
    const auto previousStream = recovered.clock.streamId;
    const std::wstring missingInput = L"muse-invalid-microphone";
    require(bool(session.start(spectrum::Source::microphone(missingInput))),
            "Microphone request rejected synchronously");
    const auto &microphone = waitFrame(reader, [&](const auto &frame) {
        return frame.input.kind == spectrum::InputKind::Microphone && frame.input.error.has_value();
    });
    require(microphone.clock.streamId != previousStream &&
                microphone.input.deviceId == missingInput &&
                microphone.input.inputDeviceId == missingInput &&
                microphone.input.outputDeviceId.empty() && !microphone.playback &&
                !microphone.input.formatReady,
            "Microphone failure lost input identity or retained output/file metadata");
    const auto legacy = session.snapshot();
    require(legacy.source == spectrum::AudioSource::Microphone &&
                legacy.inputDeviceId == missingInput && legacy.outputDeviceId.empty() &&
                !legacy.error.empty(),
            "Legacy microphone adapter mislabeled the source");
    const auto failedStream = microphone.clock.streamId;
    require(bool(session.start(spectrum::Source::file(fixture, options))),
            "File recovery after microphone failure rejected");
    const auto &afterMicrophone = waitFrame(reader, [&](const auto &frame) {
        return frame.input.kind == spectrum::InputKind::File && frame.spectrum.ready &&
               frame.clock.streamId != failedStream;
    });
    require(!afterMicrophone.input.error && afterMicrophone.input.deviceId.empty(),
            "File retained microphone error or endpoint");

    const std::wstring missingOutput = L"muse-invalid-mixed-output";
    require(bool(session.start(spectrum::Source::mixed(missingOutput, missingInput))),
            "Mixed capture request was rejected synchronously");
    const auto &mixed = waitFrame(reader, [](const auto &frame) {
        return frame.input.kind == spectrum::InputKind::Mixed && frame.input.error.has_value();
    });
    require(mixed.input.state == spectrum::InputState::Failed &&
                mixed.input.outputDeviceId == missingOutput && mixed.input.inputDeviceId == missingInput &&
                mixed.input.deviceId.empty() && !mixed.playback,
            "Mixed failure lost one of the endpoints or reported file playback");
    const auto mixedLegacy = session.snapshot();
    require(mixedLegacy.source == spectrum::AudioSource::Mixed &&
                mixedLegacy.outputDeviceId == missingOutput && mixedLegacy.inputDeviceId == missingInput,
            "Legacy mixed capture snapshot lost one of the endpoints");
    session.stop();
    const auto &stopped = reader.read();
    require(stopped.input.state == spectrum::InputState::Stopped &&
                stopped.input.outputDeviceId.empty() && stopped.input.inputDeviceId.empty() &&
                !stopped.input.error,
            "Stopping mixed capture retained an endpoint or error");
}
void loopsAndReplayPreserveConfiguration(const wchar_t *fixture)
{
    spectrum::AudioSession session;
    auto reader = session.reader();
    spectrum::ConfigPatch patch;
    patch.spectrum.gainDb = -3;
    patch.spectrum.bandCount = 32;
    const auto accepted = session.configure(patch);
    require(bool(accepted), "Pre-start target rejected");
    spectrum::PlaybackOptions options;
    options.audible = false;
    options.loop = true;
    options.begin = .2;
    options.end = .5;
    require(bool(session.start(spectrum::Source::file(fixture, options))), "Clip request rejected");
    const auto &first = waitFrame(reader, [](const auto &frame) {
        return frame.spectrum.ready && frame.playback->positionSeconds > .3;
    });
    const auto initialStream = first.clock.streamId;
    require(first.config.revision == accepted.value() && first.spectrum.heights.size() == 32,
            "Pre-start configuration not adopted");
    const auto &looped = waitFrame(reader, [&](const auto &frame) {
        return frame.clock.streamId != initialStream && frame.spectrum.ready;
    });
    require(looped.config.revision == accepted.value() && looped.playback->positionSeconds >= .2 &&
                looped.playback->positionSeconds < .4,
            "Loop lost target or clip-relative playback origin");
    const auto stream = looped.clock.streamId;
    session.restart();
    const auto &replayed = waitFrame(reader, [&](const auto &frame) {
        return frame.clock.streamId != stream && frame.spectrum.ready;
    });
    require(replayed.config.revision == accepted.value(), "Replay reset configuration version");
}
void resumeFramesHaveConsistentPlaybackState(const wchar_t *fixture)
{
    spectrum::AudioSession session;
    auto reader = session.reader(), monitor = session.reader();
    spectrum::PlaybackOptions options;
    options.audible = false;
    require(bool(session.start(spectrum::Source::file(fixture, options))),
            "Resume fixture rejected");
    waitFrame(reader, [](const auto &frame) { return frame.spectrum.ready; });
    std::atomic<bool> done{false}, inconsistent{false};
    std::thread observer([&] {
        while (!done.load(std::memory_order_acquire)) {
            const auto &frame = monitor.read();
            if (frame.input.state == spectrum::InputState::Running && frame.playback &&
                frame.playback->paused)
                inconsistent.store(true, std::memory_order_relaxed);
            std::this_thread::yield();
        }
    });
    struct Join {
        std::atomic<bool> &done;
        std::thread &thread;
        ~Join()
        {
            done.store(true, std::memory_order_release);
            thread.join();
        }
    } join{done, observer};
    for (int index = 0; index < 16; ++index) {
        session.setPaused(true);
        const auto sample = waitFrame(reader, [](const auto &frame) {
                                return frame.input.state == spectrum::InputState::Paused;
                            }).clock.positionSamples;
        session.setPaused(false);
        waitFrame(reader, [&](const auto &frame) {
            return frame.input.state == spectrum::InputState::Running &&
                   frame.clock.positionSamples > sample;
        });
    }
    require(!inconsistent.load(std::memory_order_relaxed),
            "Running analysis frame retained the paused playback flag");
}
struct TemporaryRhythmFile {
    std::filesystem::path path =
        std::filesystem::temp_directory_path() /
        (L"muse-\u97f3\u9891-" +
         std::to_wstring(std::chrono::steady_clock::now().time_since_epoch().count()) + L".wav");
    TemporaryRhythmFile()
    {
        std::ofstream file(path, std::ios::binary);
        const auto write = [&](auto value) {
            file.write(reinterpret_cast<const char *>(&value), sizeof(value));
        };
        file.write("RIFF", 4);
        write(std::uint32_t(36 + 48000 * 4 * 2));
        file.write("WAVEfmt ", 8);
        write(std::uint32_t(16));
        write(std::uint16_t(1));
        write(std::uint16_t(1));
        write(std::uint32_t(48000));
        write(std::uint32_t(96000));
        write(std::uint16_t(2));
        write(std::uint16_t(16));
        file.write("data", 4);
        write(std::uint32_t(48000 * 4 * 2));
        for (int i = 0; i < 48000 * 4; ++i) {
            const double t = double(i % 24000) / 48000;
            write(std::int16_t(t < .015 ? 16000 * std::exp(-t / .004) *
                                              std::sin(6.283185307179586 * 3000 * t)
                                        : 0));
        }
        require(bool(file), "Cannot write temporary rhythm fixture");
    }
    ~TemporaryRhythmFile()
    {
        std::error_code error;
        std::filesystem::remove(path, error);
    }
};
void hostedEventsAndUnicodePaths()
{
    TemporaryRhythmFile fixture;
    spectrum::AudioSession session;
    auto visual = session.reader(), logic = session.reader();
    spectrum::PlaybackOptions options;
    options.audible = false;
    options.loop = false;
    require(bool(session.start(spectrum::Source::file(fixture.path.wstring(), options))),
            "Unicode file request rejected");
    using Event = std::tuple<std::size_t, std::uint64_t, std::uint64_t>;
    std::vector<Event> quick, slow;
    std::atomic<bool> valid{true};
    const auto consume = [&](auto &reader, auto &events, int interval) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(6);
        while (std::chrono::steady_clock::now() < deadline) {
            const auto &frame = reader.read();
            if (frame.input.error || frame.eventsDropped) {
                valid = false;
                return;
            }
            for (const auto &event : frame.events)
                std::visit(
                    [&](const auto &value) {
                        events.emplace_back(
                            event.index(), value.clock.streamId, value.clock.positionSamples);
                    },
                    event);
            if (frame.playback && frame.playback->ended) {
                if (frame.input.name != fixture.path.u8string())
                    valid = false;
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(interval));
        }
        valid = false;
    };
    std::thread background([&] { consume(logic, slow, 37); });
    consume(visual, quick, 5);
    background.join();
    require(valid && quick.size() >= 6 && quick == slow,
            "Hosted readers lost independent event delivery or Unicode input identity");
    require(visual.read().events.empty(), "Hosted events repeated after consumption");
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    try {
        require(argc > 1, "Missing Vorbis fixture");
        filePlaybackUsesUnifiedReader(argv[1]);
        pausePreparesAndStopKeepsLatestTarget(argv[1]);
        errorsAndMetadataRemainSafe(argv[1]);
        loopsAndReplayPreserveConfiguration(argv[1]);
        resumeFramesHaveConsistentPlaybackState(argv[1]);
        hostedEventsAndUnicodePaths();
        std::cout
            << "Unified session sources, pause/configuration, metadata and reader lifetime: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
