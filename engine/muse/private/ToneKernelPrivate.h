#pragma once

#include <array>
#include <cstddef>
#include <memory>
#include <vector>

namespace spectrum::detail {

struct ToneWindow {
    std::vector<double> values;
    double sum = 0;
};

struct alignas(32) WindowRow {
    double values[4]{};
};

struct alignas(32) ToneBatch {
    alignas(32) std::array<double, 4> coefficient{}, cosine{}, sine{}, denominator{{1, 1, 1, 1}};
    std::shared_ptr<const ToneWindow> sharedWindow;
    std::vector<WindowRow> paddedWindow;
    int firstBand = 0, count = 0, length = 0;
};

#ifdef SPECTRUM_AVX2_BACKEND
void analyseToneAvx2(const ToneBatch *batches,
                     std::size_t batchCount,
                     const float *const *historyEnd,
                     int channels,
                     double *powers) noexcept;
#endif
#ifdef SPECTRUM_WASM_SIMD_BACKEND
void analyseToneWasmSimd(const ToneBatch *batches,
                         std::size_t batchCount,
                         const float *const *historyEnd,
                         int channels,
                         double *powers) noexcept;
#endif

} // namespace spectrum::detail
