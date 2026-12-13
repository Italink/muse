#pragma once

#include "Offline.h"
#include "Stems.h"
#include <cstddef>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace spectrum {

struct OfflineStemOptions {
    std::filesystem::path modelBundle;
    std::filesystem::path runtimeDirectory;
    StemBackend backend = StemBackend::DirectML;
    int gpuDevice = 0;
    int cpuThreads = 0;
    std::vector<Stem> stems = {Stem::Vocals};
};

struct OfflineStemResult {
    std::filesystem::path modelPath;
    std::string modelFamily;
    std::string provider;
    std::size_t contextFrames = 0;
    std::size_t chunkCount = 0;
    std::map<Stem, DecodedAudio> stems;
};

Result<OfflineStemResult> separateStemsOffline(const DecodedAudio &audio,
                                               const OfflineStemOptions &options,
                                               OfflineProgressCallback onProgress = {},
                                               OfflineCancelCallback isCancelled = {});

Result<DecodedAudio> separateStemOffline(const DecodedAudio &audio,
                                         Stem stem,
                                         const OfflineStemOptions &options,
                                         OfflineProgressCallback onProgress = {},
                                         OfflineCancelCallback isCancelled = {});

} // namespace spectrum
