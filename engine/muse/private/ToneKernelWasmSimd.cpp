#include "ToneKernelPrivate.h"
#include <wasm_simd128.h>

namespace spectrum::detail {
namespace {

template <int Channels>
void finishBatch(const ToneBatch &batch,
                 const v128_t (&firstLo)[Channels],
                 const v128_t (&secondLo)[Channels],
                 const v128_t (&firstHi)[Channels],
                 const v128_t (&secondHi)[Channels],
                 double *__restrict powers) noexcept
{
    const v128_t cosLo = wasm_v128_load(batch.cosine.data());
    const v128_t cosHi = wasm_v128_load(batch.cosine.data() + 2);
    const v128_t sinLo = wasm_v128_load(batch.sine.data());
    const v128_t sinHi = wasm_v128_load(batch.sine.data() + 2);
    const v128_t denomLo = wasm_v128_load(batch.denominator.data());
    const v128_t denomHi = wasm_v128_load(batch.denominator.data() + 2);

    v128_t resLo = wasm_f64x2_splat(0.0);
    v128_t resHi = wasm_f64x2_splat(0.0);
    for (int ch = 0; ch < Channels; ++ch) {
        const v128_t realLo = wasm_f64x2_sub(firstLo[ch], wasm_f64x2_mul(secondLo[ch], cosLo));
        const v128_t imagLo = wasm_f64x2_mul(secondLo[ch], sinLo);
        const v128_t magLo = wasm_f64x2_add(wasm_f64x2_mul(realLo, realLo), wasm_f64x2_mul(imagLo, imagLo));
        resLo = wasm_f64x2_add(resLo, wasm_f64x2_div(magLo, denomLo));

        const v128_t realHi = wasm_f64x2_sub(firstHi[ch], wasm_f64x2_mul(secondHi[ch], cosHi));
        const v128_t imagHi = wasm_f64x2_mul(secondHi[ch], sinHi);
        const v128_t magHi = wasm_f64x2_add(wasm_f64x2_mul(realHi, realHi), wasm_f64x2_mul(imagHi, imagHi));
        resHi = wasm_f64x2_add(resHi, wasm_f64x2_div(magHi, denomHi));
    }
    alignas(16) double values[4];
    wasm_v128_store(values, resLo);
    wasm_v128_store(values + 2, resHi);
    for (int lane = 0; lane < batch.count; ++lane)
        powers[batch.firstBand + lane] = values[lane];
}

template <int Channels, bool Shared>
void runBatch(const ToneBatch &batch,
              const float *const *__restrict historyEnd,
              double *__restrict powers) noexcept
{
    v128_t firstLo[Channels], secondLo[Channels], firstHi[Channels], secondHi[Channels];
    const float *source[Channels];
    for (int ch = 0; ch < Channels; ++ch) {
        firstLo[ch] = secondLo[ch] = firstHi[ch] = secondHi[ch] = wasm_f64x2_splat(0.0);
        source[ch] = historyEnd[ch] - batch.length;
    }
    const v128_t coeffLo = wasm_v128_load(batch.coefficient.data());
    const v128_t coeffHi = wasm_v128_load(batch.coefficient.data() + 2);
    for (int n = 0; n < batch.length; ++n) {
        v128_t winLo, winHi;
        if constexpr (Shared) {
            winLo = winHi = wasm_f64x2_splat(batch.sharedWindow->values[n]);
        } else {
            winLo = wasm_v128_load(batch.paddedWindow[n].values);
            winHi = wasm_v128_load(batch.paddedWindow[n].values + 2);
        }
        for (int ch = 0; ch < Channels; ++ch) {
            const v128_t sample = wasm_f64x2_splat(double(source[ch][n]));
            const v128_t nextLo = wasm_f64x2_sub(
                wasm_f64x2_add(wasm_f64x2_mul(sample, winLo), wasm_f64x2_mul(coeffLo, firstLo[ch])),
                secondLo[ch]);
            secondLo[ch] = firstLo[ch];
            firstLo[ch] = nextLo;

            const v128_t nextHi = wasm_f64x2_sub(
                wasm_f64x2_add(wasm_f64x2_mul(sample, winHi), wasm_f64x2_mul(coeffHi, firstHi[ch])),
                secondHi[ch]);
            secondHi[ch] = firstHi[ch];
            firstHi[ch] = nextHi;
        }
    }
    finishBatch(batch, firstLo, secondLo, firstHi, secondHi, powers);
}

template <int Channels>
void run(const ToneBatch *batches,
         std::size_t count,
         const float *const *historyEnd,
         double *powers) noexcept
{
    for (std::size_t i = 0; i < count; ++i) {
        if (batches[i].sharedWindow)
            runBatch<Channels, true>(batches[i], historyEnd, powers);
        else
            runBatch<Channels, false>(batches[i], historyEnd, powers);
    }
}

} // namespace

void analyseToneWasmSimd(const ToneBatch *batches,
                         std::size_t count,
                         const float *const *historyEnd,
                         int channels,
                         double *powers) noexcept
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
}

} // namespace spectrum::detail
