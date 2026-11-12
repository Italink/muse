#include <Spectrum/Analysis.h>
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
}

void* operator new(std::size_t size)
{
    if (tracking) ++allocations;
    if (void* value = std::malloc(size ? size : 1)) return value;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size) { return ::operator new(size); }
void operator delete(void* value) noexcept { std::free(value); }
void operator delete[](void* value) noexcept { std::free(value); }
void operator delete(void* value, std::size_t) noexcept { std::free(value); }
void operator delete[](void* value, std::size_t) noexcept { std::free(value); }

void* operator new(std::size_t size, std::align_val_t alignment)
{
    if (tracking) ++allocations;
    if (void* value = _aligned_malloc(size ? size : 1, std::size_t(alignment))) return value;
    throw std::bad_alloc();
}
void* operator new[](std::size_t size, std::align_val_t alignment) { return ::operator new(size, alignment); }
void operator delete(void* value, std::align_val_t) noexcept { _aligned_free(value); }
void operator delete[](void* value, std::align_val_t) noexcept { _aligned_free(value); }
void operator delete(void* value, std::size_t, std::align_val_t) noexcept { _aligned_free(value); }
void operator delete[](void* value, std::size_t, std::align_val_t) noexcept { _aligned_free(value); }

int main()
{
    try {
        for (int channels : {1, 2, 8}) {
            for (int bands : {17, 64, 160}) {
                spectrum::AnalysisConfig config; config.bandCount = bands;
                spectrum::SpectrumAnalyzer analyser(48000, channels, config);
                spectrum::SpectrumFrame frame;
                std::array<float, 256 * 8> block{};
                for (int i = 0; i < 256 * channels; ++i) block[i] = float(.1 * std::sin(i * .19));
                analyser.snapshot(frame);
                allocations = 0; tracking = true;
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
                if (allocations) throw std::runtime_error("Steady-state analysis or reusable snapshot allocated C++ heap memory");
                if (frame.heights.size() != std::size_t(bands) || frame.samples != 32768 || !std::isfinite(frame.heights[0]))
                    throw std::runtime_error("Allocation check did not process the expected audio");
            }
        }
        std::cout << "Active audio, silence and reusable snapshots: zero C++ heap allocations\n";
    } catch (const std::exception& error) {
        tracking = false; std::cerr << error.what() << '\n'; return 1;
    }
}
