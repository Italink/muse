#include <spectrum/Realtime.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <malloc.h>
#include <new>
#include <stdexcept>
#include <thread>

namespace {
thread_local bool tracking = false, testCaller = false;
thread_local std::size_t allocations = 0, deallocations = 0;
std::atomic<bool> rejectForeignAllocation{false};
void allocated()
{
    if (!testCaller && rejectForeignAllocation.exchange(false))
        throw std::bad_alloc();
    if (tracking)
        ++allocations;
}
void released(void *value)
{
    if (value && tracking)
        ++deallocations;
}
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
struct Track {
    Track()
    {
        tracking = true;
    }
    ~Track()
    {
        tracking = false;
    }
};
} // namespace
void *operator new(std::size_t size)
{
    allocated();
    if (void *value = std::malloc(size ? size : 1))
        return value;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size)
{
    return ::operator new(size);
}
void operator delete(void *value) noexcept
{
    released(value);
    std::free(value);
}
void operator delete[](void *value) noexcept
{
    ::operator delete(value);
}
void operator delete(void *value, std::size_t) noexcept
{
    ::operator delete(value);
}
void operator delete[](void *value, std::size_t) noexcept
{
    ::operator delete(value);
}
void *operator new(std::size_t size, std::align_val_t alignment)
{
    allocated();
    if (void *value = _aligned_malloc(size ? size : 1, std::size_t(alignment)))
        return value;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size, std::align_val_t align)
{
    return ::operator new(size, align);
}
void operator delete(void *value, std::align_val_t) noexcept
{
    released(value);
    _aligned_free(value);
}
void operator delete[](void *value, std::align_val_t align) noexcept
{
    ::operator delete(value, align);
}
void operator delete(void *value, std::size_t, std::align_val_t align) noexcept
{
    ::operator delete(value, align);
}
void operator delete[](void *value, std::size_t, std::align_val_t align) noexcept
{
    ::operator delete(value, align);
}

namespace {
void waitPrepared(const spectrum::AudioAnalyzer &analyzer, spectrum::ConfigRevision revision)
{
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (true) {
        const auto status = analyzer.configuration();
        require(!status.error, "Unexpected preparation failure");
        if (status.preparedRevision == revision)
            return;
        require(std::chrono::steady_clock::now() < deadline, "Preparation timed out");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
void steadyAndHotUpdatesDoNotAllocateOrReleaseOnAnalysisThread()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 2});
    auto reader = analyzer.reader();
    std::array<float, 512> block{};
    for (int i = 0; i < 256; ++i)
        block[i * 2] = block[i * 2 + 1] = float(.1 * std::sin(i * .15));
    allocations = 0;
    deallocations = 0;
    for (int hop = 0; hop < 128; ++hop) {
        Track operation;
        analyzer.push(block.data(), 256);
        reader.read();
    }
    for (int index = 0; index < 8; ++index) {
        spectrum::ConfigPatch patch;
        const int bands[] = {96,
                             spectrum::AnalysisConfig::MaxBandCount - 1,
                             spectrum::AnalysisConfig::MaxBandCount,
                             32};
        patch.spectrum.bandCount = bands[index % 4];
        patch.spectrum.peakWidth = index % 2 ? .5 : 2;
        patch.spectrum.gainDb = index % 2 ? -6 : 6;
        const auto submitted = analyzer.configure(patch);
        require(bool(submitted), "Valid hot configuration rejected");
        waitPrepared(analyzer, submitted.value());
        for (int hop = 0; hop < 16; ++hop) {
            Track operation;
            analyzer.push(block.data(), 256);
            reader.read();
        }
    }
    require(allocations == 0 && deallocations == 0,
            "Real-time push/read allocated or released C++ memory during config activation");
}
void preparationFailurePreservesActualConfigurationAndCanRetry()
{
    spectrum::AudioAnalyzer analyzer(spectrum::AudioFormat{48000, 1});
    auto reader = analyzer.reader();
    std::array<float, 4096> silence{};
    analyzer.push(silence.data(), silence.size());
    spectrum::ConfigPatch initial;
    initial.spectrum.gainDb = 1;
    const auto first = analyzer.configure(initial);
    require(bool(first), "Initial target rejected");
    waitPrepared(analyzer, first.value());
    analyzer.push(silence.data(), 256);
    spectrum::ConfigPatch layout;
    layout.spectrum.bandCount = 96;
    rejectForeignAllocation.store(true);
    const auto failed = analyzer.configure(layout);
    require(bool(failed), "Layout not accepted before preparation");
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (analyzer.configuration().state != spectrum::ConfigurationState::Failed) {
        require(std::chrono::steady_clock::now() < deadline, "Allocation failure was not surfaced");
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    const auto status = analyzer.configuration();
    require(status.error && status.error->revision == failed.value() &&
                status.error->error.code == spectrum::ErrorCode::AllocationFailed,
            "Preparation error lost revision or reason");
    analyzer.push(silence.data(), 256);
    require(reader.read().config.revision == first.value(),
            "Failed target replaced actual configuration");
    require(status.target.bandCount == 96, "Preparation failure discarded legal desired target");
    const auto retry = analyzer.configure(layout);
    require(bool(retry) && retry.value() > failed.value(), "Failed target could not be retried");
    waitPrepared(analyzer, retry.value());
    analyzer.push(silence.data(), 256);
    require(reader.read().config.revision == retry.value(), "Preparation retry did not activate");
}
} // namespace
int main()
{
    testCaller = true;
    try {
        steadyAndHotUpdatesDoNotAllocateOrReleaseOnAnalysisThread();
        preparationFailurePreservesActualConfigurationAndCanRetry();
        std::cout << "Steady push/read and hot activation: zero C++ new/delete; preparation "
                     "failure and retry: OK\n";
    } catch (const std::exception &error) {
        tracking = false;
        rejectForeignAllocation = false;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
