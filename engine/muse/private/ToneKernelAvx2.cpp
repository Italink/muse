#include "ToneKernelPrivate.h"
#include <immintrin.h>

namespace spectrum::detail {
namespace {
template <int Channels>
void finishBatch(const ToneBatch &batch,
                 const __m256d (&first)[Channels],
                 const __m256d (&second)[Channels],
                 double *__restrict powers) noexcept
{
    const __m256d cosine = _mm256_load_pd(batch.cosine.data()),
                  sine = _mm256_load_pd(batch.sine.data());
    const __m256d denominator = _mm256_load_pd(batch.denominator.data());
    __m256d result = _mm256_setzero_pd();
    for (int ch = 0; ch < Channels; ++ch) {
        const __m256d real = _mm256_sub_pd(first[ch], _mm256_mul_pd(second[ch], cosine));
        const __m256d imaginary = _mm256_mul_pd(second[ch], sine);
        result = _mm256_add_pd(result,
                               _mm256_div_pd(_mm256_add_pd(_mm256_mul_pd(real, real),
                                                           _mm256_mul_pd(imaginary, imaginary)),
                                             denominator));
    }
    alignas(32) double values[4];
    _mm256_store_pd(values, result);
    for (int lane = 0; lane < batch.count; ++lane)
        powers[batch.firstBand + lane] = values[lane];
}

template <int Channels, bool Shared>
void runBatch(const ToneBatch &batch,
              const float *const *__restrict historyEnd,
              double *__restrict powers) noexcept
{
    __m256d first[Channels], second[Channels];
    const float *source[Channels];
    for (int ch = 0; ch < Channels; ++ch) {
        first[ch] = second[ch] = _mm256_setzero_pd();
        source[ch] = historyEnd[ch] - batch.length;
    }
    const __m256d coefficient = _mm256_load_pd(batch.coefficient.data());
    for (int n = 0; n < batch.length; ++n) {
        const __m256d window = Shared ? _mm256_set1_pd(batch.sharedWindow->values[n])
                                      : _mm256_load_pd(batch.paddedWindow[n].values);
        for (int ch = 0; ch < Channels; ++ch) {
            const __m256d sample = _mm256_set1_pd(double(source[ch][n]));
            const __m256d next = _mm256_sub_pd(
                _mm256_add_pd(_mm256_mul_pd(sample, window), _mm256_mul_pd(coefficient, first[ch])),
                second[ch]);
            second[ch] = first[ch];
            first[ch] = next;
        }
    }
    finishBatch(batch, first, second, powers);
}

template <int Channels, bool SharedA, bool SharedB>
void runBatchPair(const ToneBatch &a,
                  const ToneBatch &b,
                  const float *const *__restrict historyEnd,
                  double *__restrict powers) noexcept
{
    __m256d firstA[Channels], secondA[Channels], firstB[Channels], secondB[Channels];
    const float *sourceA[Channels];
    const float *sourceB[Channels];
    for (int ch = 0; ch < Channels; ++ch) {
        firstA[ch] = secondA[ch] = firstB[ch] = secondB[ch] = _mm256_setzero_pd();
        sourceA[ch] = historyEnd[ch] - a.length;
        sourceB[ch] = historyEnd[ch] - b.length;
    }
    const __m256d coefficientA = _mm256_load_pd(a.coefficient.data()),
                  coefficientB = _mm256_load_pd(b.coefficient.data());
    const int common = a.length < b.length ? a.length : b.length;
    for (int n = 0; n < common; ++n) {
        const __m256d windowA = SharedA ? _mm256_set1_pd(a.sharedWindow->values[n])
                                        : _mm256_load_pd(a.paddedWindow[n].values);
        const __m256d windowB = SharedB ? _mm256_set1_pd(b.sharedWindow->values[n])
                                        : _mm256_load_pd(b.paddedWindow[n].values);
        for (int ch = 0; ch < Channels; ++ch) {
            const __m256d sampleA = _mm256_set1_pd(double(sourceA[ch][n]));
            const __m256d nextA =
                _mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(sampleA, windowA),
                                            _mm256_mul_pd(coefficientA, firstA[ch])),
                              secondA[ch]);
            secondA[ch] = firstA[ch];
            firstA[ch] = nextA;
            const __m256d sampleB = _mm256_set1_pd(double(sourceB[ch][n]));
            const __m256d nextB =
                _mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(sampleB, windowB),
                                            _mm256_mul_pd(coefficientB, firstB[ch])),
                              secondB[ch]);
            secondB[ch] = firstB[ch];
            firstB[ch] = nextB;
        }
    }
    for (int n = common; n < a.length; ++n) {
        const __m256d window = SharedA ? _mm256_set1_pd(a.sharedWindow->values[n])
                                       : _mm256_load_pd(a.paddedWindow[n].values);
        for (int ch = 0; ch < Channels; ++ch) {
            const __m256d sample = _mm256_set1_pd(double(sourceA[ch][n]));
            const __m256d next =
                _mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(sample, window),
                                            _mm256_mul_pd(coefficientA, firstA[ch])),
                              secondA[ch]);
            secondA[ch] = firstA[ch];
            firstA[ch] = next;
        }
    }
    for (int n = common; n < b.length; ++n) {
        const __m256d window = SharedB ? _mm256_set1_pd(b.sharedWindow->values[n])
                                       : _mm256_load_pd(b.paddedWindow[n].values);
        for (int ch = 0; ch < Channels; ++ch) {
            const __m256d sample = _mm256_set1_pd(double(sourceB[ch][n]));
            const __m256d next =
                _mm256_sub_pd(_mm256_add_pd(_mm256_mul_pd(sample, window),
                                            _mm256_mul_pd(coefficientB, firstB[ch])),
                              secondB[ch]);
            secondB[ch] = firstB[ch];
            firstB[ch] = next;
        }
    }
    finishBatch(a, firstA, secondA, powers);
    finishBatch(b, firstB, secondB, powers);
}

template <int Channels>
void run(const ToneBatch *batches,
         std::size_t count,
         const float *const *historyEnd,
         double *powers) noexcept
{
    std::size_t i = 0;
    if constexpr (Channels <= 2) {
        for (; i + 1 < count; i += 2) {
            const auto &a = batches[i];
            const auto &b = batches[i + 1];
            if (a.sharedWindow) {
                if (b.sharedWindow)
                    runBatchPair<Channels, true, true>(a, b, historyEnd, powers);
                else
                    runBatchPair<Channels, true, false>(a, b, historyEnd, powers);
            } else {
                if (b.sharedWindow)
                    runBatchPair<Channels, false, true>(a, b, historyEnd, powers);
                else
                    runBatchPair<Channels, false, false>(a, b, historyEnd, powers);
            }
        }
    }
    for (; i < count; ++i) {
        if (batches[i].sharedWindow)
            runBatch<Channels, true>(batches[i], historyEnd, powers);
        else
            runBatch<Channels, false>(batches[i], historyEnd, powers);
    }
}
} // namespace

__declspec(noinline) void analyseToneAvx2(const ToneBatch *batches,
                                          std::size_t count,
                                          const float *const *historyEnd,
                                          int channels,
                                          double *powers) noexcept
{
    switch (channels) {
    case 1:
        run<1>(batches, count, historyEnd, powers);
        break;
    case 2:
        run<2>(batches, count, historyEnd, powers);
        break;
    case 3:
        run<3>(batches, count, historyEnd, powers);
        break;
    case 4:
        run<4>(batches, count, historyEnd, powers);
        break;
    case 5:
        run<5>(batches, count, historyEnd, powers);
        break;
    case 6:
        run<6>(batches, count, historyEnd, powers);
        break;
    case 7:
        run<7>(batches, count, historyEnd, powers);
        break;
    case 8:
        run<8>(batches, count, historyEnd, powers);
        break;
    }
    _mm256_zeroupper();
}
} // namespace spectrum::detail
