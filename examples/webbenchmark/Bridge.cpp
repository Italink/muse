#include "spectrum/Analysis.h"
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <numeric>
#include <vector>

namespace {
struct Instance {
    spectrum::SpectrumAnalyzer analyzer;
    spectrum::SpectrumFrame frame;
    std::array<float, 256 * 8> input{};
    std::vector<double> output;
    Instance(int rate, int channels, int bands)
        : analyzer(rate, channels, config(bands)),
          output(std::size_t(bands) + 17)
    {
        analyzer.snapshot(frame);
    }
    static spectrum::AnalysisConfig config(int bands)
    {
        spectrum::AnalysisConfig result;
        result.bandCount = bands;
        return result;
    }
    void snapshot()
    {
        analyzer.snapshot(frame);
        std::copy(frame.heights.begin(), frame.heights.end(), output.begin());
        const auto rhythm = analyzer.rhythmSnapshot();
        const double extra[] = {double(frame.samples),
                                frame.audioTime,
                                frame.rmsDb,
                                frame.autoGainDb,
                                frame.shortestWindowMs,
                                frame.longestWindowMs,
                                rhythm.tempoBpm,
                                rhythm.beatPhase,
                                rhythm.confidence,
                                rhythm.onsetStrength,
                                rhythm.accentStrength,
                                double(rhythm.onsetCount),
                                double(rhythm.accentCount),
                                double(rhythm.beatCount),
                                rhythm.bandPower[0],
                                rhythm.bandPower[1],
                                rhythm.bandPower[2]};
        std::copy(std::begin(extra), std::end(extra), output.begin() + frame.heights.size());
    }
};
} // namespace

extern "C" {
Instance *bench_create(int rate, int channels, int bands)
{
    return new Instance(rate, channels, bands);
}
void bench_destroy(Instance *instance)
{
    delete instance;
}
float *bench_input(Instance *instance)
{
    return instance->input.data();
}
double *bench_output(Instance *instance)
{
    return instance->output.data();
}
void bench_push(Instance *instance, int frames)
{
    instance->analyzer.push(instance->input.data(), std::clamp(frames, 0, 256));
}
void bench_snapshot(Instance *instance)
{
    instance->snapshot();
}
}

#ifndef __EMSCRIPTEN__
int main(int argc, char **argv)
{
    try {
        if (argc < 5)
            throw std::runtime_error(
                "Usage: spectrum-bench input.f32 rate channels bands [hop=256] [repeats=5]");
        const int rate = std::stoi(argv[2]), channels = std::stoi(argv[3]),
                  bands = std::stoi(argv[4]);
        const int hop = argc > 5 ? std::stoi(argv[5]) : 256,
                  repeats = argc > 6 ? std::stoi(argv[6]) : 5;
        const bool paced = argc > 7 && std::string(argv[7]) == "realtime";
        if (rate < 8000 || channels < 1 || channels > 8 || hop < 1 || hop > 256 || repeats < 1)
            throw std::runtime_error("Invalid benchmark arguments");
        std::ifstream stream(argv[1], std::ios::binary | std::ios::ate);
        if (!stream || stream.tellg() <= 0 || stream.tellg() % (channels * sizeof(float)))
            throw std::runtime_error("Invalid PCM file");
        const auto bytes = stream.tellg();
        std::vector<float> pcm(static_cast<std::size_t>(bytes) / sizeof(float));
        stream.seekg(0);
        stream.read(reinterpret_cast<char *>(pcm.data()), bytes);
        const std::size_t frames = pcm.size() / channels;
        std::cout << std::setprecision(17) << "{\"runs\":[";
        using Clock = std::chrono::steady_clock;
        for (int trial = -1; trial < repeats; ++trial) {
            Instance instance(rate, channels, bands);
            std::vector<double> timings;
            timings.reserve((frames + hop - 1) / hop);
            if (paced && trial >= 0) {
                const auto warmupFrames = std::min<std::size_t>(frames, std::size_t(rate) * 2);
                for (std::size_t position = 0; position < warmupFrames; position += hop) {
                    const int count =
                        static_cast<int>(std::min<std::size_t>(hop, warmupFrames - position));
                    std::copy_n(
                        pcm.data() + position * channels, count * channels, instance.input.data());
                    bench_push(&instance, count);
                }
            }
            const auto started = Clock::now();
            for (std::size_t position = 0; position < frames; position += hop) {
                const int count = static_cast<int>(std::min<std::size_t>(hop, frames - position));
                if (paced && trial >= 0)
                    std::this_thread::sleep_until(
                        started + std::chrono::duration_cast<Clock::duration>(
                                      std::chrono::duration<double>(double(position) / rate)));
                const auto tick = Clock::now();
                std::copy_n(
                    pcm.data() + position * channels, count * channels, instance.input.data());
                bench_push(&instance, count);
                timings.push_back(
                    std::chrono::duration<double, std::milli>(Clock::now() - tick).count());
            }
            const double wall =
                std::chrono::duration<double, std::milli>(Clock::now() - started).count();
            if (trial < 0)
                continue;
            std::sort(timings.begin(), timings.end());
            if (trial)
                std::cout << ',';
            std::cout << "{\"wallMs\":" << wall
                      << ",\"p95Ms\":" << timings[timings.size() * 95 / 100]
                      << ",\"p99Ms\":" << timings[timings.size() * 99 / 100]
                      << ",\"maxMs\":" << timings.back() << ",\"callbackTotalMs\":"
                      << std::accumulate(timings.begin(), timings.end(), 0.0)
                      << ",\"callbacks\":" << timings.size() << ",\"overBudget\":"
                      << std::count_if(
                             timings.begin(),
                             timings.end(),
                             [&](double value) { return value > double(hop) / rate * 1000; })
                      << '}';
        }
        Instance reference(rate, channels, bands);
        std::cout << "],\"checkpoints\":[";
        bool first = true;
        for (std::size_t position = 0, block = 0; position < frames; position += hop, ++block) {
            const int count = static_cast<int>(std::min<std::size_t>(hop, frames - position));
            std::copy_n(pcm.data() + position * channels, count * channels, reference.input.data());
            bench_push(&reference, count);
            if ((block % 97 != 0) && position + count != frames)
                continue;
            reference.snapshot();
            if (!first)
                std::cout << ',';
            first = false;
            std::cout << '[';
            for (int i = 0; i < bands + 17; ++i) {
                if (i)
                    std::cout << ',';
                std::cout << reference.output[i];
            }
            std::cout << ']';
        }
        std::cout << "]}\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
#endif
