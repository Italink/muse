#pragma once

#include "NativeInferencePrivate.h"

#include <cstddef>
#include <filesystem>
#include <memory>
#include <vector>

namespace spectrum::stems {

namespace detail {
class OrtRuntimeSession;
}
class NativeSeparator;

class NativeDemucs final {
public:
    using Provider = NativeProvider;
    using Options = NativeInferenceOptions;
    using Timings = NativeInferenceTimings;

    NativeDemucs();
    ~NativeDemucs();
    NativeDemucs(const NativeDemucs &) = delete;
    NativeDemucs &operator=(const NativeDemucs &) = delete;

    void load(const Options &options);
    int sampleRate() const noexcept;
    std::size_t contextFrames() const noexcept;
    const char *providerName() const noexcept;
    Timings lastTimings() const noexcept;

    // Input [2, N], output [4, 2, N]; drums, bass, other, vocals.
    // Call only from the owning worker thread, never an audio callback.
    void separate(const float *planarStereo, std::size_t frames, std::vector<float> &planarStems);
    void separateRange(const float *planarStereo,
                       std::size_t frames,
                       std::size_t first,
                       std::size_t count,
                       std::vector<float> &planarStems,
                       std::uint32_t sources = 15);

private:
    friend class NativeSeparator;
    void loadSession(std::shared_ptr<detail::OrtRuntimeSession> session);
    class Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace spectrum::stems
