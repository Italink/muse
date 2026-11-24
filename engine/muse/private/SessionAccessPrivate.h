#pragma once
#include "FrameExchangePrivate.h"

namespace spectrum::detail {
struct AnalyzerContext {
    std::shared_ptr<FrameExchange> exchange;
    ConfigRevision revision = 0;
    std::uint64_t streamId = 0, eventWatermark = 0;
    InputKind kind = InputKind::Pcm;
    unsigned sourceGeneration = 0;
    std::optional<PlaybackFrame> playback;
    double playbackStart = 0;
};
struct SessionAccess {
    static std::shared_ptr<AudioAnalyzer>
    create(AudioFormat format, const AnalysisConfig &config, const AnalyzerContext &context);
    static Result<ConfigRevision>
    replace(AudioAnalyzer &analyzer, const AnalysisConfig &config, ConfigRevision revision);
    static const AnalysisSnapshot &snapshot(const AudioAnalyzer &analyzer) noexcept;
    static AudioClock clock(const AudioAnalyzer &analyzer) noexcept;
    static void
    present(AudioAnalyzer &analyzer, InputState state, std::optional<PlaybackFrame> playback);
    static std::uint64_t streamId() noexcept;
    static unsigned sourceGeneration(const AnalysisReader &reader) noexcept;
};
} // namespace spectrum::detail
