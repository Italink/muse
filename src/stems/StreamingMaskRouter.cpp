#include "StreamingMaskRouter.h"
#include <spectrum/detail/FftPlanning.h>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <stdexcept>

namespace spectrum::stems::detail {
StreamingMaskRouter::StreamingMaskRouter() {
    fft_ = static_cast<fftw_complex*>(fftw_malloc(sizeof(fftw_complex) * Bins));
    if (fft_) {
        std::lock_guard lock(spectrum::detail::fftPlanningMutex());
        forward_ = fftw_plan_dft_r2c_1d(Size, input_.data(), fft_, FFTW_ESTIMATE);
        inverse_ = fftw_plan_dft_c2r_1d(Size, fft_, input_.data(), FFTW_ESTIMATE);
    }
    if (!forward_ || !inverse_) {
        std::lock_guard lock(spectrum::detail::fftPlanningMutex());
        if (forward_) fftw_destroy_plan(forward_);
        if (inverse_) fftw_destroy_plan(inverse_);
        fftw_free(fft_); throw std::runtime_error("Cannot create fast visualization FFT plans");
    }
    for (int i = 0; i < Size; ++i) window_[i] = .5 - .5 * std::cos(6.283185307179586 * i / Size);
    reset();
}
StreamingMaskRouter::~StreamingMaskRouter() {
    std::lock_guard lock(spectrum::detail::fftPlanningMutex());
    fftw_destroy_plan(forward_); fftw_destroy_plan(inverse_); fftw_free(fft_);
}
void StreamingMaskRouter::reset() {
    for (auto& channel : history_) channel.fill(0);
    for (auto& channel : overlap_) channel.fill(0);
    for (auto& mask : active_) mask.fill(.25f);
    target_ = active_; received_ = 0; write_ = overlapWrite_ = 0; hasMasks_ = false; previousTracks_ = 0;
}
void StreamingMaskRouter::setMasks(const std::vector<float>& masks) {
    if (masks.size() != 8 * MaskBins) throw std::invalid_argument("Unexpected fast visualization mask size");
    for (int channel = 0; channel < 2; ++channel) for (int bin = 0; bin < Bins; ++bin) {
        double total = 0;
        for (int source = 0; source < 4; ++source) {
            const auto value = masks[(source * 2 + channel) * MaskBins + bin * 4];
            if (!std::isfinite(value) || value < 0) throw std::invalid_argument("Invalid fast visualization mask");
            target_[source * 2 + channel][bin] = value; total += value;
        }
        for (int source = 0; source < 4; ++source) {
            auto& value = target_[source * 2 + channel][bin]; value = total > 1e-20 ? float(value / total) : .25f;
        }
    }
    if (!hasMasks_) active_ = target_;
    hasMasks_ = true;
}
bool StreamingMaskRouter::process(const float* stereo, std::uint32_t tracks, float* output, std::size_t trackStride) {
    for (int source = 0; source < 4; ++source) if ((previousTracks_ & (1u << source)) && !(tracks & (1u << source))) {
        overlap_[source * 2].fill(0); overlap_[source * 2 + 1].fill(0);
    }
    previousTracks_ = tracks;
    for (int i = 0; i < Hop; ++i) {
        for (int channel = 0; channel < 2; ++channel) {
            const auto value = stereo[i * 2 + channel];
            history_[channel][write_] = history_[channel][write_ + Size] = value;
        }
        write_ = (write_ + 1) & (Size - 1);
    }
    received_ += Hop;
    for (int source = 0; source < 4; ++source) for (int channel = 0; channel < 2; ++channel)
        for (int bin = 0; bin < Bins; ++bin) active_[source * 2 + channel][bin] += .25f * (target_[source * 2 + channel][bin] - active_[source * 2 + channel][bin]);
    for (int channel = 0; channel < 2; ++channel) {
        if (tracks & 16u) for (int i = 0; i < Hop; ++i) output[4 * trackStride + i * 2 + channel] = history_[channel][write_ + i];
        for (int i = 0; i < Size; ++i) input_[i] = history_[channel][write_ + i] * window_[i];
        fftw_execute(forward_);
        for (int bin = 0; bin < Bins; ++bin) spectrum_[bin] = {fft_[bin][0], fft_[bin][1]};
        for (int source = 0; source < 4; ++source) {
            if (!(tracks & (1u << source))) continue;
            const auto index = source * 2 + channel;
            for (int bin = 0; bin < Bins; ++bin) {
                fft_[bin][0] = spectrum_[bin][0] * active_[index][bin];
                fft_[bin][1] = spectrum_[bin][1] * active_[index][bin];
            }
            fftw_execute(inverse_);
            auto& overlap = overlap_[index];
            for (int i = 0; i < Size; ++i) overlap[(overlapWrite_ + i) & (Size - 1)] += input_[i] * window_[i] / (Size * 1.5);
            for (int i = 0; i < Hop; ++i) {
                const auto offset = (overlapWrite_ + i) & (Size - 1);
                output[source * trackStride + i * 2 + channel] = float(overlap[offset]); overlap[offset] = 0;
            }
        }
    }
    overlapWrite_ = (overlapWrite_ + Hop) & (Size - 1);
    return received_ >= Size;
}
}
