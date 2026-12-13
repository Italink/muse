#pragma once

#include <spectrum/Offline.h>
#include <cstddef>
#include <filesystem>

namespace spectrum::detail {

struct InternalDecodeOptions {
    double maxDurationSeconds = 3600.0;
    std::size_t minFrames = 1;
    bool allowMultichannelVorbis = true;
};

Result<DecodedAudio> decodeAudioFileInternal(const std::filesystem::path &path,
                                             const InternalDecodeOptions &options,
                                             const OfflineProgressCallback &onProgress,
                                             const OfflineCancelCallback &isCancelled);

} // namespace spectrum::detail
