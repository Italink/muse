#include <spectrum/Analysis.h>
#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <malloc.h>
#include <new>
#include <stdexcept>

namespace {
thread_local bool tracking = false;
thread_local std::size_t allocations = 0;
} // namespace

void *operator new(std::size_t size)
{
    if (tracking)
        ++allocations;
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
    std::free(value);
}
void operator delete[](void *value) noexcept
{
    std::free(value);
}
void operator delete(void *value, std::size_t) noexcept
{
    std::free(value);
}
void operator delete[](void *value, std::size_t) noexcept
{
    std::free(value);
}

void *operator new(std::size_t size, std::align_val_t alignment)
{
    if (tracking)
        ++allocations;
    if (void *value = _aligned_malloc(size ? size : 1, std::size_t(alignment)))
        return value;
    throw std::bad_alloc();
}
void *operator new[](std::size_t size, std::align_val_t alignment)
{
    return ::operator new(size, alignment);
}
void operator delete(void *value, std::align_val_t) noexcept
{
    _aligned_free(value);
}
void operator delete[](void *value, std::align_val_t) noexcept
{
    _aligned_free(value);
}
void operator delete(void *value, std::size_t, std::align_val_t) noexcept
{
    _aligned_free(value);
}
void operator delete[](void *value, std::size_t, std::align_val_t) noexcept
{
    _aligned_free(value);
}

int main()
{
    try {
        for (int channels : {1, 2, 8}) {
            for (int bands : {17,
                              64,
                              160,
                              spectrum::AnalysisConfig::MaxBandCount - 1,
                              spectrum::AnalysisConfig::MaxBandCount}) {
                spectrum::AnalysisConfig config;
                config.bandCount = bands;
                spectrum::SpectrumAnalyzer analyser(48000, channels, config);
                spectrum::SpectrumFrame frame;
                std::array<float, 256 * 8> block{};
                for (int i = 0; i < 256 * channels; ++i)
                    block[i] = float(.1 * std::sin(i * .19));
                analyser.snapshot(frame);
                allocations = 0;
                tracking = true;
                for (int hop = 0; hop < 64; ++hop) {
                    analyser.push(block.data(), 256);
                    analyser.snapshot(frame);
                }
                block.fill(0);
                for (int hop = 0; hop < 64; ++hop) {
                    analyser.push(block.data(), 256);
                    analyser.snapshot(frame);
                }
                tracking = false;
                if (allocations)
                    throw std::runtime_error(
                        "Steady-state analysis or reusable snapshot allocated C++ heap memory");
                if (frame.heights.size() != std::size_t(bands) || frame.samples != 32768 ||
                    !std::isfinite(frame.heights[0]))
                    throw std::runtime_error("Allocation check did not process the expected audio");
            }
        }
        std::vector<float> pulses(48000 * 8);
        for (std::size_t i = 0; i < pulses.size(); ++i) {
            const double t = double(i % 24000) / 48000;
            pulses[i] =
                t < .015 ? float(.5 * std::exp(-t / .004) * std::sin(6.283185307179586 * 3000 * t))
                         : 0;
        }
        spectrum::SpectrumAnalyzer tempo(48000, 1);
        spectrum::SpectrumFrame reused;
        tempo.snapshot(reused);
        allocations = 0;
        tracking = true;
        for (std::size_t offset = 0; offset < pulses.size(); offset += 256) {
            tempo.push(pulses.data() + offset, 256);
            tempo.snapshot(reused);
        }
        tracking = false;
        if (allocations || tempo.rhythmSnapshot().tempoBpm == 0)
            throw std::runtime_error(
                "Tempo acquisition allocated C++ memory or did not exercise tracking");
        std::cout << "Active audio, silence and reusable snapshots: zero C++ heap allocations\n";
    } catch (const std::exception &error) {
        tracking = false;
        std::cerr << error.what() << '\n';
        return 1;
    }
}
