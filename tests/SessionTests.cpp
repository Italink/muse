#include <spectrum/Session.h>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

void writeWave(const std::filesystem::path &path)
{
    std::ofstream file(path, std::ios::binary);
    const auto word = [&](std::uint16_t value) {
        file.write(reinterpret_cast<const char *>(&value), 2);
    };
    const auto dword = [&](std::uint32_t value) {
        file.write(reinterpret_cast<const char *>(&value), 4);
    };
    file.write("RIFF", 4);
    dword(36 + 48000 * 2 * 2);
    file.write("WAVEfmt ", 8);
    dword(16);
    word(1);
    word(1);
    dword(48000);
    dword(96000);
    word(2);
    word(16);
    file.write("data", 4);
    dword(48000 * 2 * 2);
    for (int i = 0; i < 96000; ++i)
        word(std::uint16_t(std::int16_t(5000 * std::sin(i * 6.283185307179586 * 440 / 48000))));
    if (!file)
        throw std::runtime_error("Cannot write audio fixture");
}

int wmain(int argc, wchar_t **argv)
{
    try {
        spectrum::AudioSession session;
        const auto waitFor = [&](const auto &accept) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            while (std::chrono::steady_clock::now() < deadline) {
                const auto status = session.snapshot();
                if (accept(status))
                    return status;
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            }
            throw std::runtime_error("Timed out waiting for session state: " +
                                     session.snapshot().error);
        };
        if (session.snapshot().source != spectrum::AudioSource::Stopped)
            throw std::runtime_error("New sessions must start stopped");
        spectrum::SourceConfig source;
        source.source = spectrum::AudioSource::File;
        source.path = L"muse-nonexistent-audio.ogg";
        session.setSource(source);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (session.snapshot().error.empty() && std::chrono::steady_clock::now() < deadline)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        if (session.snapshot().error.empty())
            throw std::runtime_error("Missing audio file did not report an error");
        session.stop();
        const auto stopped = session.snapshot();
        if (stopped.source != spectrum::AudioSource::Stopped || stopped.ready ||
            !stopped.error.empty())
            throw std::runtime_error("Stop did not cancel and clear the failed source");
        std::cout << "Stopped startup, failed source and synchronous stop: OK\n";
        const auto fixture =
            std::filesystem::temp_directory_path() /
            ("muse-session-" +
             std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".wav");
        struct RemoveFixture {
            std::filesystem::path path;
            ~RemoveFixture()
            {
                std::error_code error;
                std::filesystem::remove(path, error);
            }
        } cleanup{fixture};
        writeWave(fixture);
        source.path = fixture.wstring();
        source.audible = false;
        source.loop = false;
        session.setSource(source);
        auto status =
            waitFor([](const auto &value) { return value.ready && value.position > .15; });
        if (std::abs(status.duration - 2) > 1e-9 || status.spectrum.channels != 1 ||
            status.spectrum.heights.size() != 256)
            throw std::runtime_error("Decoded file format or duration changed");
        if (status.rhythm.samples != status.spectrum.samples || status.rhythm.sampleRate != 48000 ||
            status.rhythm.bandPower[1] <= 0)
            throw std::runtime_error("Audio session did not publish raw rhythm data");
        session.setPaused(true);
        status = waitFor([](const auto &value) { return value.paused; });
        const double pausedAt = status.position;
        const auto pausedRhythm = status.rhythm.samples;
        std::this_thread::sleep_for(std::chrono::milliseconds(80));
        if (session.snapshot().position != pausedAt)
            throw std::runtime_error("Paused audio analysis advanced");
        if (session.snapshot().rhythm.samples != pausedRhythm)
            throw std::runtime_error("Paused rhythm analysis advanced");
        session.setPaused(false);
        waitFor([&](const auto &value) { return value.position > pausedAt + .05; });
        const auto beforeMapping = session.snapshot();
        spectrum::AnalysisConfig mapped;
        mapped.gainDb = -3;
        mapped.peakWidth = .8;
        session.setAnalysisConfig(mapped);
        std::this_thread::sleep_for(std::chrono::milliseconds(60));
        if (session.snapshot().position < beforeMapping.position ||
            session.snapshot().spectrum.samples < beforeMapping.spectrum.samples)
            throw std::runtime_error("Live mapping parameters restarted file playback");
        auto layout = mapped;
        layout.bandCount = 32;
        layout.bandwidthOffset = .5;
        session.setAnalysisConfig(layout);
        waitFor([&](const auto &value) {
            return value.spectrum.heights.size() == 32 && value.position >= beforeMapping.position;
        });
        if (session.snapshot().rhythm.samples < beforeMapping.rhythm.samples)
            throw std::runtime_error("Visual layout tuning reset the session rhythm clock");
        session.setAnalysisConfig({});
        source.begin = .25;
        source.end = .55;
        const auto version = session.snapshot().generation;
        session.setSource(source);
        status =
            waitFor([&](const auto &value) { return value.generation > version && value.ended; });
        if (std::abs(status.position - .55) > 1.0 / 48000 || !status.paused)
            throw std::runtime_error("Clip endpoint or end state changed");
        source.loop = true;
        session.setSource(source);
        status = waitFor(
            [](const auto &value) { return value.ready && !value.ended && value.position > .4; });
        bool repeated = false;
        const auto loopDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        double previous = status.position;
        while (std::chrono::steady_clock::now() < loopDeadline && !repeated) {
            status = session.snapshot();
            repeated = status.position + .05 < previous;
            previous = status.position;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        if (!repeated)
            throw std::runtime_error("File did not loop");
        for (int i = 0; i < 20; ++i)
            session.setSource(source);
        session.stop();
        session.stop();
        if (session.snapshot().source != spectrum::AudioSource::Stopped)
            throw std::runtime_error("Rapid source replacement survived stop");
        std::cout << "File format, pause/resume, clipping, looping and rapid cancellation: OK\n";
        if (argc < 2)
            throw std::runtime_error("Missing Vorbis fixture path");
        source = {};
        source.source = spectrum::AudioSource::File;
        source.path = argv[1];
        source.audible = false;
        session.setSource(source);
        status = waitFor([](const auto &value) { return value.ready && value.position > .1; });
        if (status.spectrum.sampleRate != 44100 || status.spectrum.channels != 1 ||
            std::abs(status.duration - 1.2) > 1.0 / 44100)
            throw std::runtime_error("Vorbis decoding did not preserve the expected format");
        session.stop();
        {
            std::ifstream ogg(std::filesystem::path(argv[1]), std::ios::binary);
            std::ofstream truncated(fixture, std::ios::binary);
            char bytes[128]{};
            ogg.read(bytes, sizeof(bytes));
            truncated.write(bytes, ogg.gcount());
        }
        source.path = fixture.wstring();
        session.setSource(source);
        waitFor([](const auto &value) { return !value.error.empty() && !value.ready; });
        session.stop();
        std::cout << "Built-in Vorbis decoding and truncated-file rejection: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
