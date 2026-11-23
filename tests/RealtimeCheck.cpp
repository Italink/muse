#include <spectrum/Realtime.h>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {
using Clock = std::chrono::steady_clock;
constexpr int Rate = 48000, Hop = 256;
struct Measurement {
    double seconds = 0, p50 = 0, p99 = 0, p999 = 0, maximum = 0;
    std::uint64_t reads = 0, applications = 0, target = 0, actual = 0;
    std::vector<double> finalHeights;
};
void summarize(Measurement &value, std::vector<double> &times)
{
    std::sort(times.begin(), times.end());
    const auto percentile = [&](double fraction) {
        return times[std::min(times.size() - 1, std::size_t(fraction * times.size()))];
    };
    value.p50 = percentile(.5);
    value.p99 = percentile(.99);
    value.p999 = percentile(.999);
    value.maximum = times.back();
}
Measurement legacy(const std::vector<float> &pcm)
{
    spectrum::SpectrumAnalyzer analyzer(Rate, 2);
    std::vector<double> times;
    times.reserve(pcm.size() / (2 * Hop));
    const auto started = Clock::now();
    for (std::size_t offset = 0; offset < pcm.size(); offset += 2 * Hop) {
        const auto before = Clock::now();
        analyzer.push(pcm.data() + offset, Hop);
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - before).count());
    }
    Measurement result;
    result.seconds = std::chrono::duration<double>(Clock::now() - started).count();
    result.finalHeights = analyzer.snapshot().heights;
    summarize(result, times);
    return result;
}
Measurement unified(const std::vector<float> &pcm, unsigned readers, bool hot)
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{Rate, 2});
    auto monitor = analyzer.reader();
    std::atomic<bool> done{false};
    std::atomic<std::size_t> progress{0};
    std::vector<spectrum::AnalysisReader> handles;
    handles.reserve(readers);
    for (unsigned i = 0; i < readers; ++i)
        handles.push_back(analyzer.reader());
    std::vector<std::uint64_t> counts(readers);
    std::vector<std::thread> consumers;
    for (unsigned i = 0; i < readers; ++i)
        consumers.emplace_back([&, i] {
            std::uint64_t count = 0;
            while (!done.load(std::memory_order_acquire)) {
                handles[i].read();
                ++count;
                std::this_thread::yield();
            }
            counts[i] = count;
        });
    std::vector<std::thread> controls;
    if (hot)
        for (int writer = 0; writer < 2; ++writer)
            controls.emplace_back([&, writer] {
                for (int index = 1; index <= 24; ++index) {
                    while (progress.load(std::memory_order_acquire) < std::size_t(index * 128)) {
                        if (done.load(std::memory_order_acquire))
                            return;
                        std::this_thread::yield();
                    }
                    spectrum::ConfigPatch patch;
                    if (writer == 0)
                        patch.spectrum.gainDb = index % 2 ? -3 : 3;
                    else {
                        patch.spectrum.peakWidth = index % 2 ? .75 : 2;
                        patch.spectrum.bandCount = index % 2 ? 64 : 96;
                    }
                    if (!analyzer.configure(patch))
                        std::terminate();
                }
            });
    std::vector<double> times;
    times.reserve(pcm.size() / (2 * Hop));
    Measurement result;
    const auto started = Clock::now();
    for (std::size_t offset = 0; offset < pcm.size(); offset += 2 * Hop) {
        const auto before = Clock::now();
        analyzer.push(pcm.data() + offset, Hop);
        times.push_back(std::chrono::duration<double, std::micro>(Clock::now() - before).count());
        const auto revision = monitor.read().config.revision;
        if (revision != result.actual)
            ++result.applications;
        result.actual = revision;
        progress.fetch_add(1, std::memory_order_release);
    }
    result.seconds = std::chrono::duration<double>(Clock::now() - started).count();
    done.store(true, std::memory_order_release);
    for (auto &thread : controls)
        thread.join();
    for (auto &thread : consumers)
        thread.join();
    for (auto count : counts)
        result.reads += count;
    result.finalHeights = monitor.read().spectrum.heights;
    result.target = analyzer.configuration().targetRevision;
    summarize(result, times);
    return result;
}
void print(const char *name, const Measurement &value)
{
    std::printf("\"%s\":{\"seconds\":%.6f,\"pushMicros\":{\"p50\":%.3f,\"p99\":%.3f,\"p999\":%.3f,"
                "\"max\":%.3f},\"reads\":%llu,\"applications\":%llu,\"targetRevision\":%llu,"
                "\"actualRevision\":%llu}",
                name,
                value.seconds,
                value.p50,
                value.p99,
                value.p999,
                value.maximum,
                static_cast<unsigned long long>(value.reads),
                static_cast<unsigned long long>(value.applications),
                static_cast<unsigned long long>(value.target),
                static_cast<unsigned long long>(value.actual));
}
} // namespace
int main()
{
    try {
        std::vector<float> pcm(Rate * 30 * 2);
        for (int i = 0; i < Rate * 30; ++i) {
            const double t = double(i) / Rate, beat = std::fmod(t, .5);
            const float sample =
                float(.08 * std::sin(6.283185307179586 * 220 * t) +
                      .05 * std::sin(6.283185307179586 * 523.25 * t) +
                      .45 * std::exp(-beat / .008) * std::sin(6.283185307179586 * 3000 * t));
            pcm[i * 2] = sample;
            pcm[i * 2 + 1] = sample * .7f;
        }
        const auto baseline = legacy(pcm), steady = unified(pcm, 0, false),
                   hot = unified(pcm, 4, true);
        double difference = 0;
        for (std::size_t i = 0; i < baseline.finalHeights.size(); ++i)
            difference =
                std::max(difference, std::abs(baseline.finalHeights[i] - steady.finalHeights[i]));
        if (difference > 1e-12)
            throw std::runtime_error("Unified benchmark changed default spectrum");
        std::printf("{\"sampleRate\":48000,\"channels\":2,\"audioSeconds\":30,\"hopSize\":256,"
                    "\"defaultSpectrumMaxDifference\":%.12g,",
                    difference);
        print("legacy", baseline);
        std::printf(",");
        print("unifiedSteady", steady);
        std::printf(",");
        print("unifiedReadersAndHotConfig", hot);
        std::printf("}\n");
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
