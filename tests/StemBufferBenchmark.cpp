#include <muse/private/FrameExchangePrivate.h>
#include "../engine/musestems/StreamingResamplerPrivate.h"
#include "../engine/musestems/StemAudioExchangePrivate.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <deque>
#include <iostream>
#include <malloc.h>
#include <new>

namespace {
thread_local bool tracking = false;
thread_local std::size_t allocatedBytes = 0, allocationCount = 0;
void account(std::size_t size)
{
    if (tracking) {
        allocatedBytes += size;
        ++allocationCount;
    }
}
using Clock = std::chrono::steady_clock;
std::uint64_t cycles()
{
    ULONG64 result = 0;
    QueryThreadCycleTime(GetCurrentThread(), &result);
    return result;
}
struct Measurement {
    Clock::time_point started;
    std::uint64_t firstCycle;
    Measurement()
        : started(Clock::now()),
          firstCycle(cycles())
    {
        allocatedBytes = allocationCount = 0;
        tracking = true;
    }
    void report(const char *name, double checksum = 0)
    {
        tracking = false;
        const auto milliseconds =
            std::chrono::duration<double, std::milli>(Clock::now() - started).count();
        std::cout << "{\"case\":\"" << name << "\",\"ms\":" << milliseconds
                  << ",\"cycles\":" << cycles() - firstCycle
                  << ",\"allocatedBytes\":" << allocatedBytes
                  << ",\"allocations\":" << allocationCount << ",\"checksum\":" << checksum
                  << "}\n";
    }
};
void exchangeBenchmark(int bands)
{
    Measurement memory;
    auto exchange = std::make_shared<spectrum::detail::FrameExchange>(false, true);
    auto reader = exchange->reader(bands ? spectrum::Feature::Spectrum : spectrum::Feature::Level);
    spectrum::detail::AnalysisSnapshot frame;
    frame.bands = bands;
    frame.spectrumReady = bands != 0;
    frame.level = {true, -12};
    for (int i = 0; i < bands; ++i) {
        frame.heights[i] = double(i) / bands;
        frame.frequencies[i] = 40 + i * 10.;
    }
    for (int i = 0; i < 64; ++i) {
        exchange->publish(frame);
        reader.read();
    }
    memory.report(bands ? "exchange-spectrum-storage" : "exchange-level-storage");
    Measurement work;
    double checksum = 0;
    for (int i = 0; i < 30000; ++i) {
        frame.clock.positionSamples = i;
        exchange->publish(frame);
        checksum += reader.read().clock.positionSamples;
    }
    work.report(bands ? "exchange-spectrum-30000" : "exchange-level-30000", checksum);
}
void resamplerBenchmark()
{
    spectrum::stems::StreamingResampler resampler;
    resampler.reset(48000, 44100);
    std::array<float, 512> block;
    for (int i = 0; i < 256; ++i) {
        block[2 * i] = float(.2 * std::sin(i * .031));
        block[2 * i + 1] = -block[2 * i];
    }
    std::vector<float> output;
    output.reserve(512);
    for (int i = 0; i < 64; ++i) {
        output.clear();
        resampler.push(block.data(), 256, output);
    }
    Measurement work;
    double checksum = 0;
    for (int i = 0; i < 3000; ++i) {
        output.clear();
        resampler.push(block.data(), 256, output);
        for (std::size_t k = 0; k < output.size(); k += 2)
            checksum += output[k];
    }
    work.report("resample-16s-stereo", checksum);
}
void audioBenchmark(bool pooled)
{
    using Block = spectrum::StemAudioBlock;
    constexpr int Readers = 4;
    auto exchange = std::make_unique<spectrum::stems::detail::StemAudioExchange>();
    std::array<std::size_t, Readers> cursors;
    for (auto &cursor : cursors)
        cursor = exchange->attach();
    std::array<std::deque<std::shared_ptr<const Block>>, Readers> legacy;
    Block result;
    Measurement work;
    double checksum = 0;
    for (int i = 0; i < 3000; ++i) {
        if (pooled) {
            exchange->publish([&](Block &block) {
                block.generation = i;
                block.samples.fill(float(i));
            });
            for (auto cursor : cursors) {
                exchange->read(cursor, result);
                checksum += result.samples.back();
            }
        } else {
            auto block = std::make_shared<Block>();
            block->generation = i;
            block->samples.fill(float(i));
            for (auto &queue : legacy)
                queue.push_back(block);
            for (auto &queue : legacy) {
                result = *queue.front();
                queue.pop_front();
                checksum += result.samples.back();
            }
        }
    }
    work.report(pooled ? "audio-ring-3000x4" : "audio-previous-3000x4", checksum);
}
} // namespace
void *operator new(std::size_t size)
{
    account(size);
    if (auto *p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size)
{
    return ::operator new(size);
}
void operator delete(void *p) noexcept
{
    std::free(p);
}
void operator delete[](void *p) noexcept
{
    std::free(p);
}
void operator delete(void *p, std::size_t) noexcept
{
    std::free(p);
}
void operator delete[](void *p, std::size_t) noexcept
{
    std::free(p);
}
void *operator new(std::size_t size, std::align_val_t alignment)
{
    account(size);
    if (auto *p = _aligned_malloc(size ? size : 1, std::size_t(alignment)))
        return p;
    throw std::bad_alloc();
}
void operator delete(void *p, std::align_val_t) noexcept
{
    _aligned_free(p);
}
void operator delete(void *p, std::size_t, std::align_val_t) noexcept
{
    _aligned_free(p);
}
int main()
{
    for (int run = 0; run < 3; ++run) {
        exchangeBenchmark(0);
        exchangeBenchmark(160);
        resamplerBenchmark();
        audioBenchmark(false);
        audioBenchmark(true);
    }
}
