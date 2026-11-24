#include <spectrum/Session.h>
#include <windows.h>
#include <psapi.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>
#include <thread>

using Clock = std::chrono::steady_clock;
std::string utf8(const std::wstring &value)
{
    if (value.empty())
        return {};
    const int size = WideCharToMultiByte(
        CP_UTF8, 0, value.data(), int(value.size()), nullptr, 0, nullptr, nullptr);
    std::string result(size, '\0');
    WideCharToMultiByte(
        CP_UTF8, 0, value.data(), int(value.size()), result.data(), size, nullptr, nullptr);
    return result;
}
std::string json(const std::string &value)
{
    std::string result = "\"";
    for (unsigned char c : value) {
        if (c == '"' || c == '\\') {
            result += '\\';
            result += char(c);
        } else
            result += c < 32 ? ' ' : char(c);
    }
    return result + '"';
}
double cpuTime()
{
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user))
        throw std::runtime_error("Cannot read process CPU time");
    const auto ticks = [](FILETIME t) {
        return (std::uint64_t(t.dwHighDateTime) << 32) | t.dwLowDateTime;
    };
    return double(ticks(kernel) + ticks(user)) / 1e7;
}
double privateMiB()
{
    PROCESS_MEMORY_COUNTERS_EX info{};
    info.cb = sizeof(info);
    if (!GetProcessMemoryInfo(
            GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&info), sizeof(info)))
        throw std::runtime_error("Cannot read process memory");
    return double(info.PrivateUsage) / 1048576;
}

template <class Predicate>
spectrum::SessionSnapshot waitFor(spectrum::AudioSession &session, const Predicate &predicate)
{
    const auto end = Clock::now() + std::chrono::seconds(8);
    while (Clock::now() < end) {
        const auto value = session.snapshot();
        if (predicate(value))
            return value;
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    throw std::runtime_error("Session timed out: " + session.snapshot().error);
}

void hardware(int seconds)
{
    const auto devices = spectrum::audioOutputDevices();
    const auto defaultDevice = std::find_if(
        devices.begin(), devices.end(), [](const auto &value) { return value.isDefault; });
    if (defaultDevice == devices.end())
        throw std::runtime_error("Hardware check needs an active default output");
    spectrum::AudioSession session;
    spectrum::SourceConfig request;
    request.source = spectrum::AudioSource::Output;
    request.outputDeviceId = L"{muse-invalid-endpoint}";
    session.setSource(request);
    auto status =
        waitFor(session, [](const auto &value) { return !value.error.empty() && !value.ready; });
    std::cout << "{\"invalidEndpointRejected\":true}\n";
    for (const auto &device : devices) {
        const unsigned previous = status.generation;
        request.outputDeviceId = device.id;
        session.setSource(request);
        status = waitFor(session, [&](const auto &value) {
            return value.generation > previous && value.ready && value.error.empty() &&
                   value.outputDeviceId == device.id && value.spectrum.samples >= 2048;
        });
        if (status.rhythm.samples != status.spectrum.samples ||
            status.rhythm.sampleRate != status.spectrum.sampleRate)
            throw std::runtime_error("Output capture did not publish matching raw rhythm frames");
        std::cout << "{\"device\":" << json(device.name) << ",\"id\":" << json(utf8(device.id))
                  << ",\"sampleRate\":" << status.spectrum.sampleRate << "}\n";
    }
    const unsigned previous = status.generation;
    request.outputDeviceId.clear();
    session.setSource(request);
    status = waitFor(session, [&](const auto &value) {
        return value.generation > previous && value.ready &&
               value.outputDeviceId == defaultDevice->id;
    });
    const auto start = Clock::now();
    const double startCpu = cpuTime(), startMemory = privateMiB();
    double peakMemory = startMemory, maximum = 0;
    int nextReport = 0;
    while (std::chrono::duration<double>(Clock::now() - start).count() < seconds) {
        status = session.snapshot();
        if (!status.error.empty())
            throw std::runtime_error("Capture failed during soak: " + status.error);
        const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
        if (!status.spectrum.heights.empty())
            maximum = std::max(
                maximum,
                *std::max_element(status.spectrum.heights.begin(), status.spectrum.heights.end()));
        if (elapsed >= nextReport) {
            peakMemory = std::max(peakMemory, privateMiB());
            nextReport += 10;
            std::cout << "{\"elapsed\":" << elapsed << ",\"cpuSeconds\":" << cpuTime() - startCpu
                      << ",\"privateMiB\":" << privateMiB()
                      << ",\"samples\":" << status.spectrum.samples << "}" << std::endl;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    session.stop();
    if (session.snapshot().source != spectrum::AudioSource::Stopped)
        throw std::runtime_error("Hardware capture did not stop");
    std::cout << "{\"soakSeconds\":" << seconds << ",\"cpuSeconds\":" << cpuTime() - startCpu
              << ",\"startPrivateMiB\":" << startMemory << ",\"endPrivateMiB\":" << privateMiB()
              << ",\"peakPrivateMiB\":" << peakMemory << ",\"maximumHeight\":" << maximum
              << ",\"onsets\":" << status.rhythm.onsetCount
              << ",\"tempoBpm\":" << status.rhythm.tempoBpm
              << ",\"confidence\":" << status.rhythm.confidence << "}\n";
    spectrum::AnalysisConfig pressure;
    pressure.bandCount = 160;
    pressure.lowFrequency = 1;
    pressure.highFrequency = 2;
    session.setAnalysisConfig(pressure);
    session.setSource(request);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    const auto stopStart = Clock::now();
    session.stop();
    const double stopMs =
        std::chrono::duration<double, std::milli>(Clock::now() - stopStart).count();
    std::cout << "{\"loadedStopMs\":" << stopMs << "}\n";
    if (stopMs > 2000)
        throw std::runtime_error("Loaded capture did not promptly cancel");
}

void benchmark(int rate, bool silent = false, bool rhythmic = false, int bands = 64)
{
    constexpr int seconds = 30;
    std::vector<float> pcm(std::size_t(rate) * seconds * 2);
    for (int i = 0; !silent && i < rate * seconds; ++i) {
        const double t = double(i) / rate;
        if (rhythmic) {
            const double phase = std::fmod(t, .5);
            pcm[i * 2] = phase < .015 ? float(.5 * std::exp(-phase / .004) *
                                              std::sin(6.283185307179586 * 3000 * phase))
                                      : 0;
            pcm[i * 2 + 1] = -pcm[i * 2];
        } else {
            pcm[i * 2] = float(.12 * std::sin(6.283185307179586 * 120 * t) *
                               (.5 + .5 * std::sin(6.283185307179586 * 2 * t)));
            pcm[i * 2 + 1] = float(.08 * std::sin(6.283185307179586 * 1600 * t));
        }
    }
    spectrum::AnalysisConfig config;
    config.bandCount = bands;
    const auto constructionStart = Clock::now();
    const double memoryBefore = privateMiB();
    spectrum::SpectrumAnalyzer analyser(rate, 2, config);
    const double constructionMs =
        std::chrono::duration<double, std::milli>(Clock::now() - constructionStart).count();
    const double analyzerMiB = privateMiB() - memoryBefore;
    std::vector<double> hops;
    hops.reserve(pcm.size() / 512);
    const auto start = Clock::now();
    const double cpu = cpuTime();
    for (std::size_t offset = 0; offset + 256 <= pcm.size() / 2; offset += 256) {
        const auto hopStart = Clock::now();
        analyser.push(pcm.data() + offset * 2, 256);
        hops.push_back(std::chrono::duration<double, std::milli>(Clock::now() - hopStart).count());
    }
    const double wall = std::chrono::duration<double>(Clock::now() - start).count();
    std::sort(hops.begin(), hops.end());
    const auto rhythm = analyser.rhythmSnapshot();
    std::cout << "{\"rate\":" << rate << ",\"bands\":" << bands
              << ",\"constructionMs\":" << constructionMs
              << ",\"analyzerPrivateMiB\":" << analyzerMiB
              << ",\"silent\":" << (silent ? "true" : "false")
              << ",\"rhythmic\":" << (rhythmic ? "true" : "false")
              << ",\"tempoBpm\":" << rhythm.tempoBpm << ",\"confidence\":" << rhythm.confidence
              << ",\"channels\":2,\"audioSeconds\":30,\"wallSeconds\":" << wall
              << ",\"cpuSeconds\":" << cpuTime() - cpu << ",\"realTimeFactor\":" << wall / seconds
              << ",\"hopP95Ms\":" << hops[hops.size() * 95 / 100]
              << ",\"hopMaximumMs\":" << hops.back() << "}\n";
    if (wall >= seconds)
        throw std::runtime_error("Configured analysis is slower than realtime");
}

void captureClock()
{
    spectrum::AudioSession session;
    spectrum::SourceConfig source;
    source.source = spectrum::AudioSource::Output;
    session.setSource(source);
    auto status = waitFor(
        session, [](const auto &value) { return value.ready && value.spectrum.samples >= 2048; });
    const auto start = Clock::now();
    const auto initialTime = status.spectrum.audioTime;
    std::this_thread::sleep_for(std::chrono::seconds(2));
    status = session.snapshot();
    const double elapsed = std::chrono::duration<double>(Clock::now() - start).count();
    const double audioElapsed = status.spectrum.audioTime - initialTime;
    std::cout << "{\"wallElapsed\":" << elapsed << ",\"audioElapsed\":" << audioElapsed << "}\n";
    if (!status.error.empty() || std::abs(audioElapsed - elapsed) > .2)
        throw std::runtime_error("Live capture clock drifted from wall time");
}

void traceRhythm(int seconds, const std::filesystem::path &path)
{
    std::ofstream output(path);
    if (!output)
        throw std::runtime_error("Cannot create rhythm trace");
    output << "wallTime,audioTime,samples,rmsDb,onsets,accents,bpm,phase,confidence,beats\n"
           << std::setprecision(12);
    spectrum::AudioSession session;
    spectrum::SourceConfig source;
    source.source = spectrum::AudioSource::Output;
    session.setSource(source);
    auto status =
        waitFor(session, [](const auto &value) { return value.ready && value.rhythm.samples > 0; });
    const auto start = Clock::now();
    std::uint64_t previous = 0;
    int observations = 0, locked = 0;
    while (std::chrono::duration<double>(Clock::now() - start).count() < seconds) {
        session.snapshot(status);
        if (!status.error.empty())
            throw std::runtime_error(status.error);
        const auto &frame = status.rhythm;
        if (frame.samples != previous) {
            previous = frame.samples;
            ++observations;
            if (frame.tempoBpm > 0)
                ++locked;
            output << std::chrono::duration<double>(Clock::now() - start).count() << ','
                   << frame.audioTime << ',' << frame.samples << ',' << frame.rmsDb << ','
                   << frame.onsetCount << ',' << frame.accentCount << ',' << frame.tempoBpm << ','
                   << frame.beatPhase << ',' << frame.confidence << ',' << frame.beatCount << '\n';
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    session.stop();
    if (!output)
        throw std::runtime_error("Cannot write rhythm trace");
    std::cout << "{\"observations\":" << observations << ",\"locked\":" << locked << "}\n";
}

int wmain(int argc, wchar_t **argv)
{
    try {
        std::cout << std::setprecision(12);
        const std::wstring mode = argc > 1 ? argv[1] : L"";
        if (mode == L"--clock")
            captureClock();
        else if (mode == L"--rhythm-live" && argc == 4)
            traceRhythm(std::clamp(std::stoi(argv[2]), 1, 60), argv[3]);
        else if (mode == L"--benchmark-silence") {
            benchmark(44100, true);
            benchmark(48000, true);
        } else if (mode == L"--benchmark-rhythm") {
            benchmark(44100, false, true);
            benchmark(48000, false, true);
        } else if (mode == L"--benchmark") {
            const int bands = argc > 2 ? std::stoi(argv[2]) : 64;
            benchmark(44100, false, false, bands);
            benchmark(48000, false, false, bands);
        } else if (mode == L"--hardware")
            hardware(argc > 2 ? std::clamp(std::stoi(argv[2]), 1, 3600) : 5);
        else if (mode == L"--devices") {
            for (const auto &device : spectrum::audioOutputDevices())
                std::cout << "{\"id\":" << json(utf8(device.id))
                          << ",\"name\":" << json(device.name)
                          << ",\"default\":" << (device.isDefault ? "true" : "false") << "}\n";
        } else if (mode == L"--reference" && argc == 6) {
            const int rate = std::stoi(argv[4]), channels = std::stoi(argv[5]);
            std::ifstream input(std::filesystem::path(argv[2]), std::ios::binary | std::ios::ate);
            if (!input)
                throw std::runtime_error("Cannot open reference PCM");
            const auto size = input.tellg();
            if (size <= 0 || size > 128 * 1024 * 1024 || channels < 1 || channels > 8 ||
                size % (channels * sizeof(float)))
                throw std::runtime_error("Invalid reference PCM size");
            std::vector<float> pcm(std::size_t(size) / sizeof(float));
            input.seekg(0);
            input.read(reinterpret_cast<char *>(pcm.data()), size);
            std::ofstream output{std::filesystem::path(argv[3])};
            output << std::setprecision(9) << "time";
            for (int i = 0; i < 64; ++i)
                output << ",b" << i;
            output << '\n';
            spectrum::AnalysisConfig referenceConfig;
            referenceConfig.bandCount = 64;
            spectrum::SpectrumAnalyzer analyser(rate, channels, referenceConfig);
            for (std::size_t offset = 0; offset + 256 <= pcm.size() / channels; offset += 256) {
                analyser.push(pcm.data() + offset * channels, 256);
                const auto frame = analyser.snapshot();
                if (!frame.samples)
                    continue;
                output << frame.audioTime;
                for (double value : frame.heights)
                    output << ',' << value;
                output << '\n';
            }
            if (!output)
                throw std::runtime_error("Cannot write reference spectrum");
        } else
            throw std::runtime_error(
                "Use --benchmark [bands], --benchmark-silence, --benchmark-rhythm, --clock, "
                "--rhythm-live seconds csv, --hardware [seconds], --devices, or --reference pcm "
                "csv rate channels");
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
