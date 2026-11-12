#include "ToneKernel.h"
#include <immintrin.h>

namespace spectrum::detail {
namespace {
template<int Channels, bool Shared>
void runBatch(const ToneBatch& batch, const float* const* __restrict historyEnd, double* __restrict powers) noexcept
{
    __m256d first[Channels], second[Channels];
    const float* source[Channels];
    for (int ch = 0; ch < Channels; ++ch) {
        first[ch] = second[ch] = _mm256_setzero_pd(); source[ch] = historyEnd[ch] - batch.length;
    }
    const __m256d coefficient = _mm256_load_pd(batch.coefficient.data());
    for (int n = 0; n < batch.length; ++n) {
        const __m256d window = Shared ? _mm256_set1_pd(batch.sharedWindow->values[n]) : _mm256_load_pd(batch.paddedWindow[n].values);
        for (int ch = 0; ch < Channels; ++ch) {
            const __m256d sample = _mm256_set1_pd(double(source[ch][n]));
            const __m256d next = _mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(sample, window),
                _mm256_mul_pd(coefficient, first[ch])), second[ch]);
            second[ch] = first[ch]; first[ch] = next;
        }
    }
    const __m256d cosine = _mm256_load_pd(batch.cosine.data()), sine = _mm256_load_pd(batch.sine.data());
    const __m256d denominator = _mm256_load_pd(batch.denominator.data());
    __m256d result = _mm256_setzero_pd();
    for (int ch = 0; ch < Channels; ++ch) {
        const __m256d real = _mm256_sub_pd(first[ch], _mm256_mul_pd(second[ch], cosine));
        const __m256d imaginary = _mm256_mul_pd(second[ch], sine);
        result = _mm256_add_pd(result, _mm256_div_pd(_mm256_add_pd(_mm256_mul_pd(real, real),
            _mm256_mul_pd(imaginary, imaginary)), denominator));
    }
    alignas(32) double values[4]; _mm256_store_pd(values, result);
    for (int lane = 0; lane < batch.count; ++lane) powers[batch.firstBand + lane] = values[lane];
}

template<int Channels>
void run(const ToneBatch* batches, std::size_t count, const float* const* historyEnd, double* powers) noexcept
{
    for (std::size_t i = 0; i < count; ++i) {
        if (batches[i].sharedWindow) runBatch<Channels, true>(batches[i], historyEnd, powers);
        else runBatch<Channels, false>(batches[i], historyEnd, powers);
    }
}
}

__declspec(noinline) void analyseToneAvx2(const ToneBatch* batches, std::size_t count, const float* const* historyEnd,
    int channels, double* powers) noexcept
{
    switch (channels) {
    case 1: run<1>(batches, count, historyEnd, powers); break;
    case 2: run<2>(batches, count, historyEnd, powers); break;
    case 3: run<3>(batches, count, historyEnd, powers); break;
    case 4: run<4>(batches, count, historyEnd, powers); break;
    case 5: run<5>(batches, count, historyEnd, powers); break;
    case 6: run<6>(batches, count, historyEnd, powers); break;
    case 7: run<7>(batches, count, historyEnd, powers); break;
    case 8: run<8>(batches, count, historyEnd, powers); break;
    }
    _mm256_zeroupper();
}
}
