#include "NativeSeparatorPrivate.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
using Model = spectrum::stems::NativeSeparator;
using Clock = std::chrono::steady_clock;
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
double difference(const std::vector<float> &first, const std::vector<float> &second)
{
    require(first.size() == second.size(), "Stream graph changed the output size");
    double maximum = 0;
    for (std::size_t i = 0; i < first.size(); ++i) {
        require(std::isfinite(first[i]) && std::isfinite(second[i]), "Non-finite stream output");
        maximum = std::max(maximum, double(std::abs(first[i] - second[i])));
    }
    return maximum;
}
void sample(const char *name, double elapsed, const Model::Timings &timings)
{
    std::cout << "{\"kind\":\"sample\",\"name\":\"" << name << "\",\"totalMs\":" << elapsed
              << ",\"stftMs\":" << timings.stftMs << ",\"coreMs\":" << timings.inferenceMs
              << ",\"istftMs\":" << timings.istftMs
              << ",\"computed\":" << timings.stftFramesComputed
              << ",\"reused\":" << timings.stftFramesReused << "}\n";
}
} // namespace

int wmain(int argc, wchar_t **argv)
{
    try {
        std::map<std::wstring, std::wstring> args;
        for (int i = 1; i + 1 < argc; i += 2)
            args[argv[i]] = argv[i + 1];
        const auto mode = args.at(L"--mode");
        require(mode == L"parity" || mode == L"fft" || mode == L"slice" || mode == L"sources",
                "Unknown stream check mode");
        Model::Options options;
        options.modelPath = args.at(L"--model");
        options.runtimeDirectory = args.at(L"--runtime");
        const auto provider = args.at(L"--provider");
        require(provider == L"cpu" || provider == L"dml", "Unknown stream check provider");
        options.provider = provider == L"dml" ? Model::Provider::DirectML : Model::Provider::Cpu;
        options.reuseInputTransforms = mode == L"slice";
        Model reference, candidate;
        reference.load(options);
        options.reuseInputTransforms = true;
        if (mode != L"fft" && mode != L"sources")
            options.modelPath = args.at(L"--tail");
        candidate.load(options);
        const auto frames = reference.contextFrames();
        require(candidate.contextFrames() == frames, "Stream graph changed the history length");
        const auto path = std::filesystem::path(args.at(L"--input"));
        require(std::filesystem::file_size(path) == 2 * frames * sizeof(float),
                "Unexpected stream fixture size");
        std::ifstream file(path, std::ios::binary);
        std::vector<float> waveform(2 * frames), first, second;
        file.read(reinterpret_cast<char *>(waveform.data()),
                  static_cast<std::streamsize>(waveform.size() * sizeof(float)));
        require(bool(file), "Cannot read stream fixture");
        std::size_t position = 0;
        const auto advance = [&](std::size_t count, bool reset = false) {
            for (std::size_t channel = 0; channel < 2; ++channel) {
                auto *audio = waveform.data() + channel * frames;
                if (!reset)
                    std::memmove(audio, audio + count, (frames - count) * sizeof(float));
                for (std::size_t i = reset ? 0 : frames - count; i < frames; ++i)
                    audio[i] = float(.07 * std::sin((position + i) * (.031 + channel * .017) +
                                                    (reset ? .61 : 0)));
            }
            position += count;
        };
        if (mode == L"parity" || mode == L"sources") {
            reference.separateRange(waveform.data(), frames, frames - 2048, 2048, first);
            candidate.separateRange(waveform.data(), frames, frames - 2048, 2048, second, 8);
            for (std::size_t i = 0; i < first.size(); ++i)
                require(i < 6 * 2048 ? second[i] == 0 : std::abs(first[i] - second[i]) <= 1e-6,
                        "Selective vocal reconstruction changed samples or returned an unrequested "
                        "stem");
            std::cout << "{\"kind\":\"vocal-readout\",\"parity\":true,\"unrequestedSourcesEmpty\":"
                         "true}\n";
            if (mode == L"sources")
                return 0;
            for (const int hops : {1, 2, 4, 8})
                for (const int margin : {0, 3, 7}) {
                    const auto count = std::size_t(hops * 1024),
                               begin = frames - count - margin * 1024;
                    reference.separateRange(waveform.data(), frames, begin, count, first);
                    candidate.separateRange(waveform.data(), frames, begin, count, second);
                    const auto error = difference(first, second);
                    require(error <= 1e-6, "Tail graph changed the requested audio range");
                    std::cout << "{\"kind\":\"range\",\"hops\":" << hops << ",\"margin\":" << margin
                              << ",\"maxAbs\":" << error << "}\n";
                }
            for (const std::size_t shift : {1024, 2048, 8192, 4096, 1024}) {
                advance(shift);
                reference.separateRange(waveform.data(), frames, frames - shift, shift, first);
                candidate.separateRange(waveform.data(), frames, frames - shift, shift, second);
                const auto error = difference(first, second);
                require(error <= 1e-6, "FFT reuse changed the audio output");
                require(candidate.lastTimings().stftFramesReused > 0,
                        "Overlapping audio did not reuse any FFT frames");
                std::cout << "{\"kind\":\"overlap\",\"shift\":" << shift << ",\"maxAbs\":" << error
                          << ",\"reused\":" << candidate.lastTimings().stftFramesReused << "}\n";
            }
            advance(2048, true);
            reference.separateRange(waveform.data(), frames, frames - 2048, 2048, first);
            candidate.separateRange(waveform.data(), frames, frames - 2048, 2048, second);
            require(difference(first, second) <= 1e-6 &&
                        candidate.lastTimings().stftFramesReused == 0,
                    "Discontinuity reused stale FFT data");
            bool rejected = false;
            try {
                candidate.separateRange(waveform.data(), frames, 0, 1024, second);
            } catch (const std::invalid_argument &) {
                rejected = true;
            }
            require(rejected, "Tail model silently accepted unavailable history output");
            std::cout << "{\"kind\":\"complete\",\"discontinuityPassed\":true,\"rangeGuardPassed\":"
                         "true}\n";
            return 0;
        }
        const int iterations =
            args.count(L"--iterations") ? std::stoi(args.at(L"--iterations")) : 16;
        require(iterations > 0 && iterations <= 100, "Invalid short-check iteration count");
        for (int iteration = -4; iteration < iterations; ++iteration) {
            advance(2048);
            const auto started = Clock::now();
            for (int order = 0; order < 2; ++order) {
                const bool alternative = ((iteration & 1) != 0) != (order != 0);
                auto &model = alternative ? candidate : reference;
                const auto before = Clock::now();
                model.separateRange(
                    waveform.data(), frames, frames - 2048, 2048, alternative ? second : first);
                const auto elapsed =
                    std::chrono::duration<double, std::milli>(Clock::now() - before).count();
                if (iteration >= 0)
                    sample(alternative ? "candidate" : "reference", elapsed, model.lastTimings());
            }
            require(difference(first, second) <= 1e-6,
                    "Paired optimization changed the audio output");
            std::this_thread::sleep_until(started + std::chrono::milliseconds(93));
        }
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
