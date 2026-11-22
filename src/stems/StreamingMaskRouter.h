#pragma once
#include <fftw3.h>
#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace spectrum::stems::detail {
class StreamingMaskRouter {
public:
    static constexpr int Size = 1024, Hop = 256, Bins = Size / 2 + 1, MaskBins = 2049;
    StreamingMaskRouter();
    ~StreamingMaskRouter();
    StreamingMaskRouter(const StreamingMaskRouter&) = delete;
    void reset();
    void setMasks(const std::vector<float>& masks);
    bool process(const float* stereo, std::uint32_t tracks, float* output, std::size_t trackStride);
    std::uint64_t received() const noexcept { return received_; }
private:
    std::array<std::array<float, Size * 2>, 2> history_{};
    std::array<std::array<double, Size>, 8> overlap_{};
    std::array<std::array<float, Bins>, 8> active_{}, target_{};
    std::array<double, Size> window_{}, input_{};
    std::array<std::array<double, 2>, Bins> spectrum_{};
    fftw_complex* fft_ = nullptr;
    fftw_plan forward_ = nullptr, inverse_ = nullptr;
    std::uint64_t received_ = 0;
    int write_ = 0, overlapWrite_ = 0;
    bool hasMasks_ = false;
    std::uint32_t previousTracks_ = 0;
};
}
