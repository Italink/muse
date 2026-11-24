#pragma once
#include <spectrum/Stems.h>
#include <muse/private/AnalysisAccessPrivate.h>
#include <muse/private/FrameExchangePrivate.h>
#include <fftw3.h>
#include <vector>

namespace spectrum::stems::detail {
class StemTrackAnalysis {
public:
    explicit StemTrackAnalysis(Feature features, const AnalysisConfig &config);
    ~StemTrackAnalysis();
    void setConfig(const AnalysisConfig &config);
    void push(const float *stereo, std::size_t frames);
    void snapshot(spectrum::detail::AnalysisSnapshot &destination) const;
    const std::vector<spectrum::detail::RhythmObservation> &events() const noexcept
    {
        return events_;
    }
    const StemWork &work() const noexcept
    {
        return work_;
    }

private:
    Feature features_;
    std::unique_ptr<SpectrumAnalyzer> spectrum_;
    std::unique_ptr<spectrum::detail::RhythmTracker> rhythm_;
    std::array<std::array<float, 4096>, 2> history_{};
    std::array<double, 2048> window_{}, fftInput_{};
    std::array<double, 1025> power_{};
    fftw_complex *fftOutput_ = nullptr;
    fftw_plan plan_ = nullptr;
    int write_ = 0;
    double windowPower_ = 0, levelDb_ = -120;
    std::uint64_t samples_ = 0;
    StemWork work_;
    std::vector<spectrum::detail::RhythmObservation> events_;
    void analyse();
};
} // namespace spectrum::stems::detail
