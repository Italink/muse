#include "muse/private/ToneKernelPrivate.h"
#include <wasm_simd128.h>

namespace spectrum::detail {
namespace {
template <int Channels, bool Shared>
void runBatch(const ToneBatch &batch, const float *const *historyEnd, double *powers) noexcept
{
    v128_t first[Channels][2], second[Channels][2];
    const float *source[Channels];
    for (int ch = 0; ch < Channels; ++ch) {
        source[ch] = historyEnd[ch] - batch.length;
        for (int half = 0; half < 2; ++half)
            first[ch][half] = second[ch][half] = wasm_f64x2_splat(0);
    }
    v128_t coefficient[2] = {wasm_v128_load(batch.coefficient.data()),
                             wasm_v128_load(batch.coefficient.data() + 2)};
    for (int n = 0; n < batch.length; ++n) {
        for (int half = 0; half < 2; ++half) {
            const auto window = Shared ? wasm_f64x2_splat(batch.sharedWindow->values[n])
                                       : wasm_v128_load(batch.paddedWindow[n].values + half * 2);
            for (int ch = 0; ch < Channels; ++ch) {
                const auto next = wasm_f64x2_sub(
                    wasm_f64x2_add(wasm_f64x2_mul(wasm_f64x2_splat(source[ch][n]), window),
                                   wasm_f64x2_mul(coefficient[half], first[ch][half])),
                    second[ch][half]);
                second[ch][half] = first[ch][half];
                first[ch][half] = next;
            }
        }
    }
    double values[4];
    for (int half = 0; half < 2; ++half) {
        const auto cosine = wasm_v128_load(batch.cosine.data() + half * 2);
        const auto sine = wasm_v128_load(batch.sine.data() + half * 2);
        const auto denominator = wasm_v128_load(batch.denominator.data() + half * 2);
        auto result = wasm_f64x2_splat(0);
        for (int ch = 0; ch < Channels; ++ch) {
            const auto real =
                wasm_f64x2_sub(first[ch][half], wasm_f64x2_mul(second[ch][half], cosine));
            const auto imaginary = wasm_f64x2_mul(second[ch][half], sine);
            result =
                wasm_f64x2_add(result,
                               wasm_f64x2_div(wasm_f64x2_add(wasm_f64x2_mul(real, real),
                                                             wasm_f64x2_mul(imaginary, imaginary)),
                                              denominator));
        }
        wasm_v128_store(values + half * 2, result);
    }
    for (int lane = 0; lane < batch.count; ++lane)
        powers[batch.firstBand + lane] = values[lane];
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

void analyseToneWasm(const ToneBatch *batches,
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
}
} // namespace spectrum::detail
