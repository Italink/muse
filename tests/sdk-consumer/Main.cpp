#include <spectrum/Session.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
template <class Predicate>
const spectrum::AnalysisFrame &waitFor(spectrum::AnalysisReader &reader, Predicate accept)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (true) {
        const auto &frame = reader.read();
        if (frame.input.error)
            throw std::runtime_error(frame.input.error->message);
        if (accept(frame))
            return frame;
        require(std::chrono::steady_clock::now() < deadline, "SDK consumer timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}
void pcm()
{
    spectrum::AudioAnalyzer analyzer({48000, 1});
    auto reader = analyzer.reader();
    std::array<float, 2048> values{};
    analyzer.push(values.data(), values.size());
    const auto &frame = reader.read();
    require(frame.spectrum.ready && frame.clock.positionSamples == values.size() &&
                !frame.rhythm.beat.estimate,
            "Installed PCM interface returned invalid data");
    spectrum::SpectrumAnalyzer legacy(48000, 1);
    legacy.push(values.data(), values.size());
    require(legacy.snapshot().heights == frame.spectrum.heights,
            "Installed legacy analyzer changed default output");
}
void file(const wchar_t *path)
{
    spectrum::AudioSession session;
    auto reader = session.reader();
    spectrum::PlaybackOptions options;
    options.audible = false;
    options.loop = false;
    require(bool(session.start(spectrum::Source::file(path, options))),
            "Installed file source rejected");
    const auto &frame = waitFor(reader, [](const auto &value) {
        return value.spectrum.ready && value.clock.timeSeconds > .15;
    });
    require(frame.playback && frame.input.formatReady &&
                frame.input.kind == spectrum::InputKind::File,
            "Installed file metadata missing");
    const auto previousStream = frame.clock.streamId;
    session.stop();
    spectrum::SourceConfig legacy;
    legacy.source = spectrum::AudioSource::File;
    legacy.path = path;
    legacy.audible = false;
    session.setAnalysisConfig({});
    session.setSource(legacy);
    waitFor(reader, [&](const auto &value) {
        return value.clock.streamId != previousStream &&
               value.input.state == spectrum::InputState::Running && value.spectrum.ready;
    });
    const spectrum::SessionSnapshot snapshot = session.snapshot();
    require(snapshot.ready && !snapshot.spectrum.heights.empty(),
            "Installed session adapter failed");
    std::cout << "Installed SDK PCM, file and legacy consumers: OK\n";
}
void capture(const wchar_t *path)
{
    spectrum::AudioSession session;
    auto reader = session.reader();
    require(bool(session.start(spectrum::Source::systemOutput())),
            "Default output request rejected");
    const auto &ready = waitFor(
        reader, [](const auto &value) { return value.input.formatReady && value.spectrum.ready; });
    const auto endpoint = ready.input.outputDeviceId;
    require(!endpoint.empty(), "Default capture endpoint identity missing");
    spectrum::AudioSession player;
    require(bool(player.start(spectrum::Source::file(path))), "Audible fixture rejected");
    spectrum::ConfigPatch patch;
    patch.spectrum.bandCount = 96;
    patch.spectrum.peakWidth = 2;
    const auto accepted = session.configure(patch);
    require(bool(accepted), "Live effect patch rejected");
    const auto &active = waitFor(reader, [&](const auto &value) {
        return value.config.revision == accepted.value() && value.spectrum.ready &&
               value.level.rmsDbfs > -60;
    });
    const auto oldStream = active.clock.streamId;
    require(active.spectrum.heights.size() == 96 && active.rhythm.energy.midPower > 1e-8,
            "Real loopback did not analyze the audible fixture");
    const double rms = active.level.rmsDbfs;
    require(bool(session.start(spectrum::Source::output(endpoint))), "Specified endpoint rejected");
    const auto &selected = waitFor(reader, [&](const auto &value) {
        return value.clock.streamId != oldStream && value.spectrum.ready;
    });
    require(selected.config.revision == accepted.value() &&
                selected.input.outputDeviceId == endpoint,
            "Endpoint change lost configuration or stream identity");
    const auto clock = selected.clock;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto &later = reader.read();
    require(later.clock.timeSeconds > clock.timeSeconds && !later.input.error,
            "Loopback clock stopped");
    std::cout << "{\"systemOutput\":true,\"explicitEndpoint\":true,\"sampleRate\":"
              << later.input.format.sampleRate << ",\"channels\":" << later.input.format.channels
              << ",\"rmsDbfs\":" << rms << ",\"configRevision\":" << later.config.revision
              << ",\"bands\":" << later.spectrum.heights.size() << "}\n";
    player.stop();
    session.stop();
}
void microphone()
{
    const auto inputs = spectrum::audioInputDevices();
    require(!inputs.empty(), "No active microphone endpoints");
    spectrum::AudioSession session;
    auto reader = session.reader();
    require(bool(session.start(spectrum::Source::microphone())),
            "Default microphone request rejected");
    const auto &first = waitFor(reader, [](const auto &value) {
        return value.input.kind == spectrum::InputKind::Microphone && value.spectrum.ready &&
               value.clock.timeSeconds > .15;
    });
    const auto endpoint = first.input.deviceId;
    require(!endpoint.empty() && first.input.outputDeviceId.empty() && !first.playback,
            "Microphone metadata is inconsistent");
    require(std::any_of(inputs.begin(),
                        inputs.end(),
                        [&](const auto &entry) { return entry.id == endpoint; }),
            "Default microphone is missing from enumeration");
    spectrum::ConfigPatch patch;
    patch.spectrum.bandCount = 96;
    patch.spectrum.peakWidth = 2;
    const auto accepted = session.configure(patch);
    require(bool(accepted), "Microphone hot configuration rejected");
    const auto &active = waitFor(reader, [&](const auto &value) {
        return value.config.revision == accepted.value() && value.spectrum.ready;
    });
    const auto stream = active.clock.streamId;
    require(bool(session.start(spectrum::Source::microphone(endpoint))),
            "Specified microphone rejected");
    const auto &selected = waitFor(reader, [&](const auto &value) {
        return value.clock.streamId != stream && value.spectrum.ready;
    });
    require(selected.config.revision == accepted.value() && selected.input.deviceId == endpoint &&
                selected.spectrum.heights.size() == 96,
            "Microphone switch lost configuration or endpoint identity");
    const auto initial = selected.clock;
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto &later = reader.read();
    require(!later.input.error && later.clock.timeSeconds > initial.timeSeconds + .1 &&
                later.level.ready,
            "Microphone did not deliver advancing audio samples");
    const auto legacy = session.snapshot();
    require(legacy.source == spectrum::AudioSource::Microphone &&
                legacy.inputDeviceId == endpoint && legacy.outputDeviceId.empty(),
            "Microphone legacy adapter lost endpoint identity");
    std::cout << "{\"microphone\":true,\"explicitEndpoint\":true,\"enumeratedInputs\":"
              << inputs.size() << ",\"sampleRate\":" << later.input.format.sampleRate
              << ",\"channels\":" << later.input.format.channels
              << ",\"rmsDbfs\":" << later.level.rmsDbfs
              << ",\"audioSeconds\":" << later.clock.timeSeconds
              << ",\"configRevision\":" << later.config.revision
              << ",\"bands\":" << later.spectrum.heights.size() << "}\n";
    const auto selectedStream = later.clock.streamId;
    session.stop();
    require(reader.read().input.state == spectrum::InputState::Stopped,
            "Microphone stop did not reach the reader");
    require(bool(session.start(spectrum::Source::output(endpoint))),
            "Cross-direction endpoint request rejected synchronously");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!reader.read().input.error) {
        require(std::chrono::steady_clock::now() < deadline,
                "Input endpoint was accepted for loopback capture");
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
    require(reader.read().input.error->message == "Selected device is not an audio output",
            "Endpoint direction error was not clear");
    session.stop();
    require(bool(session.start(spectrum::Source::microphone(endpoint))),
            "Microphone recovery request rejected");
    waitFor(reader, [&](const auto &value) {
        return value.clock.streamId != selectedStream &&
               value.input.kind == spectrum::InputKind::Microphone && value.spectrum.ready;
    });
    session.stop();
}
} // namespace
int wmain(int argc, wchar_t **argv)
{
    try {
        pcm();
        if (argc == 2 && std::wstring(argv[1]) == L"--microphone")
            microphone();
        else if (argc == 3 && std::wstring(argv[1]) == L"--capture")
            capture(argv[2]);
        else if (argc == 2)
            file(argv[1]);
        else
            throw std::runtime_error(
                "Use: SpectrumSdkConsumer [--capture] audio-fixture, or --microphone");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
