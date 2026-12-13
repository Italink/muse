#pragma once

#include "Realtime.h"
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <vector>

namespace spectrum {

using OfflineProgressCallback = std::function<void(double progress)>;
using OfflineCancelCallback = std::function<bool()>;

struct DecodedAudio {
    int sampleRate = 0;
    int channels = 0;
    std::vector<float> samples;

    std::size_t frames() const noexcept
    {
        return channels > 0 ? samples.size() / static_cast<std::size_t>(channels) : 0;
    }

    double durationSeconds() const noexcept
    {
        return sampleRate > 0 ? static_cast<double>(frames()) / sampleRate : 0.0;
    }
};

struct DecodeAudioOptions {
    double maxDurationSeconds = 3600.0;
};

Result<DecodedAudio> decodeAudioFile(const std::filesystem::path &path,
                                     const DecodeAudioOptions &options = {},
                                     OfflineProgressCallback onProgress = {},
                                     OfflineCancelCallback isCancelled = {});

struct OfflineAnalysisOptions {
    AnalysisConfig analysis;
    double fps = 60.0;
    double startSeconds = 0.0;
    std::optional<double> endSeconds;
    Feature features = Feature::All;
    std::uint64_t streamId = 1;
};

struct OfflineFrame {
    double timestampSeconds = 0.0;
    AnalysisFrame frame;
};

struct OfflineAnalysisResult {
    int sampleRate = 0;
    int channels = 0;
    double fps = 0.0;
    double totalDurationSeconds = 0.0;
    double clipStartSeconds = 0.0;
    double clipEndSeconds = 0.0;
    double estimatedBpm = 0.0;
    double averageBeatConfidence = 0.0;
    double referenceRmsDb = -120.0;
    std::vector<OfflineFrame> frames;
};

Result<OfflineAnalysisResult> analyzeAudioOffline(const DecodedAudio &audio,
                                                  const OfflineAnalysisOptions &options = {},
                                                  OfflineProgressCallback onProgress = {},
                                                  OfflineCancelCallback isCancelled = {});

Result<OfflineAnalysisResult> analyzeAudioFileOffline(const std::filesystem::path &path,
                                                      const OfflineAnalysisOptions &options = {},
                                                      const DecodeAudioOptions &decodeOptions = {},
                                                      OfflineProgressCallback onProgress = {},
                                                      OfflineCancelCallback isCancelled = {});

} // namespace spectrum
