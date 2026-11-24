#pragma once

#include "NativeInferencePrivate.h"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace spectrum::stems {

class NativeSeparator final {
public:
    using Provider = NativeProvider;
    using Options = NativeInferenceOptions;
    using Timings = NativeInferenceTimings;
    NativeSeparator();
    ~NativeSeparator();
    NativeSeparator(const NativeSeparator &) = delete;
    NativeSeparator &operator=(const NativeSeparator &) = delete;
    void load(const Options &options);
    int sampleRate() const noexcept;
    std::size_t contextFrames() const noexcept;
    const char *providerName() const noexcept;
    const char *modelFamily() const noexcept;
    Timings lastTimings() const noexcept;
    void separate(const float *waveform, std::size_t frames, std::vector<float> &result);
    void separateRange(const float *waveform,
                       std::size_t frames,
                       std::size_t first,
                       std::size_t count,
                       std::vector<float> &result,
                       std::uint32_t sources = 15);

private:
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spectrum::stems
