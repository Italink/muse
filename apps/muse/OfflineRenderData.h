#pragma once

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <json.hpp>
#include <numeric>
#include <spectrum/Offline.h>
#include <string>
#include <vector>

namespace muse::offline {

constexpr std::array<char, 8> kAnalysisMagic = {'M', 'U', 'S', 'E', 'O', 'F', 'A', '1'};
constexpr std::uint32_t kAnalysisFormatVersion = 1;
constexpr std::uint32_t kFrameFlagReady = 1u << 0;

struct AnalysisFileHeader {
    char magic[8]{};
    std::uint32_t version = kAnalysisFormatVersion;
    std::uint32_t maxBands = 0;
    std::uint64_t frameCount = 0;
    double fps = 60.0;
    double totalDurationSeconds = 0.0;
    double clipStartSeconds = 0.0;
    double clipEndSeconds = 0.0;
};
static_assert(sizeof(AnalysisFileHeader) == 56, "AnalysisFileHeader layout must remain compact");

struct AnalysisFrameRecord {
    double timestampSeconds = 0.0;
    double clockTimeSeconds = 0.0;
    std::uint64_t streamId = 0;
    double beatPulse = 0.0;
    double onsetPulse = 0.0;
    double meanEnergy = 0.0;
    std::uint32_t bandCount = 0;
    std::uint32_t flags = 0;
};
static_assert(sizeof(AnalysisFrameRecord) == 56, "AnalysisFrameRecord layout must remain compact");

struct AnalysisSlice {
    AnalysisFileHeader header;
    std::uint64_t startFrame = 0;
    std::uint64_t endFrame = 0;
    std::vector<AnalysisFrameRecord> frames;
    std::vector<float> bands;

    std::size_t count() const noexcept { return frames.size(); }
    const float* bandsFor(std::size_t localIndex) const noexcept
    {
        if (header.maxBands == 0) return nullptr;
        return bands.data() + localIndex * static_cast<std::size_t>(header.maxBands);
    }
};

inline double computeFrameMeanEnergy(const spectrum::AnalysisFrame& frame)
{
    const auto& heights = frame.spectrum.heights;
    if (heights.empty()) return 0.0;
    const double sum = std::accumulate(heights.begin(), heights.end(), 0.0);
    return sum / static_cast<double>(heights.size());
}

inline bool writeAnalysisFile(const std::filesystem::path& filePath,
                              const spectrum::OfflineAnalysisResult& result,
                              std::uint64_t* representativeFrameOut,
                              std::string& error)
{
    std::uint32_t maxBands = 0;
    for (const auto& entry : result.frames) {
        const auto sz = static_cast<std::uint32_t>(entry.frame.spectrum.heights.size());
        if (sz > maxBands) maxBands = sz;
    }

    AnalysisFileHeader header;
    std::memcpy(header.magic, kAnalysisMagic.data(), kAnalysisMagic.size());
    header.version = kAnalysisFormatVersion;
    header.maxBands = maxBands;
    header.frameCount = static_cast<std::uint64_t>(result.frames.size());
    header.fps = result.fps;
    header.totalDurationSeconds = result.totalDurationSeconds;
    header.clipStartSeconds = result.clipStartSeconds;
    header.clipEndSeconds = result.clipEndSeconds;

    const std::size_t recordStride = sizeof(AnalysisFrameRecord)
        + static_cast<std::size_t>(maxBands) * sizeof(float);
    const std::size_t bodyBytes = recordStride * result.frames.size();

    std::vector<std::uint8_t> buffer;
    try {
        buffer.resize(sizeof(AnalysisFileHeader) + bodyBytes, 0);
    } catch (const std::bad_alloc&) {
        error = "Out of memory while serializing offline analysis data";
        return false;
    }

    std::memcpy(buffer.data(), &header, sizeof(header));

    const std::uint64_t total = header.frameCount;
    const std::uint64_t windowStart = total < 5 ? 0 : total / 5;
    const std::uint64_t windowEnd = total < 5 ? (total > 0 ? total - 1 : 0) : (total * 85) / 100;
    double bestEnergy = -1.0;
    std::uint64_t bestIdx = windowStart;

    std::uint8_t* cursor = buffer.data() + sizeof(AnalysisFileHeader);
    for (std::size_t i = 0; i < result.frames.size(); ++i) {
        const auto& offlineFrame = result.frames[i];
        const auto& frame = offlineFrame.frame;
        const auto& clock = frame.clock;
        const bool ready = frame.input.state != spectrum::InputState::Failed && frame.spectrum.ready;
        const auto& beat = frame.rhythm.beat;
        const auto& onset = frame.rhythm.onset.latest;
        const double age = onset ? clock.timeSeconds - onset->clock.timeSeconds : 0.0;
        const double beatPulse = beat.estimate && beat.state == spectrum::BeatState::Tracking
            ? std::clamp(1.0 - beat.estimate->phase * 5.0, 0.0, 1.0) : 0.0;
        const double onsetPulse = onset && onset->clock.streamId == clock.streamId && age >= 0.0 && age < 0.12
            ? std::clamp(onset->strength, 0.0, 1.0) * std::exp(-age / 0.045) : 0.0;
        const double energy = computeFrameMeanEnergy(frame);

        if (i >= windowStart && i <= windowEnd && energy > bestEnergy) {
            bestEnergy = energy;
            bestIdx = static_cast<std::uint64_t>(i);
        }

        AnalysisFrameRecord rec;
        rec.timestampSeconds = offlineFrame.timestampSeconds;
        rec.clockTimeSeconds = clock.timeSeconds;
        rec.streamId = clock.streamId;
        rec.beatPulse = beatPulse;
        rec.onsetPulse = onsetPulse;
        rec.meanEnergy = energy;
        rec.bandCount = ready ? static_cast<std::uint32_t>(std::min<std::size_t>(frame.spectrum.heights.size(), maxBands)) : 0u;
        rec.flags = ready ? kFrameFlagReady : 0u;

        std::memcpy(cursor, &rec, sizeof(rec));
        if (rec.bandCount > 0) {
            float* bandDst = reinterpret_cast<float*>(cursor + sizeof(rec));
            for (std::uint32_t b = 0; b < rec.bandCount; ++b) {
                bandDst[b] = static_cast<float>(frame.spectrum.heights[b]);
            }
        }
        cursor += recordStride;
    }

    if (representativeFrameOut) *representativeFrameOut = bestIdx;

    std::ofstream stream(filePath, std::ios::binary | std::ios::trunc);
    if (!stream) {
        error = "Failed to open temporary offline analysis file for writing";
        return false;
    }
    stream.write(reinterpret_cast<const char*>(buffer.data()), static_cast<std::streamsize>(buffer.size()));
    stream.flush();
    if (!stream) {
        error = "Failed writing temporary offline analysis file";
        return false;
    }
    return true;
}

inline bool readAnalysisSlice(const std::filesystem::path& filePath,
                              std::uint64_t startFrame,
                              std::uint64_t endFrame,
                              AnalysisSlice& out,
                              std::string& error)
{
    std::ifstream stream(filePath, std::ios::binary);
    if (!stream) {
        error = "Failed to open offline analysis file";
        return false;
    }

    AnalysisFileHeader header;
    if (!stream.read(reinterpret_cast<char*>(&header), sizeof(header))) {
        error = "Failed reading offline analysis header";
        return false;
    }
    if (std::memcmp(header.magic, kAnalysisMagic.data(), kAnalysisMagic.size()) != 0
        || header.version != kAnalysisFormatVersion) {
        error = "Unsupported or corrupted offline analysis file format";
        return false;
    }
    if (header.maxBands > 4096) {
        error = "Offline analysis band count exceeds safe limit";
        return false;
    }

    const std::uint64_t clampedStart = std::min(startFrame, header.frameCount);
    const std::uint64_t clampedEnd = endFrame == 0 || endFrame > header.frameCount
        ? header.frameCount : std::max(clampedStart, endFrame);
    const std::uint64_t count = clampedEnd - clampedStart;

    const std::size_t recordStride = sizeof(AnalysisFrameRecord)
        + static_cast<std::size_t>(header.maxBands) * sizeof(float);
    const std::uint64_t byteOffset = sizeof(AnalysisFileHeader)
        + clampedStart * static_cast<std::uint64_t>(recordStride);
    const std::size_t bytesToRead = static_cast<std::size_t>(count) * recordStride;

    out.header = header;
    out.startFrame = clampedStart;
    out.endFrame = clampedEnd;
    out.frames.resize(static_cast<std::size_t>(count));
    out.bands.resize(static_cast<std::size_t>(count) * static_cast<std::size_t>(header.maxBands), 0.0f);

    if (count == 0) return true;

    std::vector<std::uint8_t> raw;
    try {
        raw.resize(bytesToRead);
    } catch (const std::bad_alloc&) {
        error = "Out of memory while reading offline analysis slice";
        return false;
    }

    stream.seekg(static_cast<std::streamoff>(byteOffset), std::ios::beg);
    if (!stream || !stream.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(bytesToRead))) {
        error = "Truncated offline analysis data file";
        return false;
    }

    const std::uint8_t* cursor = raw.data();
    const std::size_t bandBytes = static_cast<std::size_t>(header.maxBands) * sizeof(float);
    for (std::size_t i = 0; i < static_cast<std::size_t>(count); ++i) {
        std::memcpy(&out.frames[i], cursor, sizeof(AnalysisFrameRecord));
        if (bandBytes > 0) {
            std::memcpy(out.bands.data() + i * static_cast<std::size_t>(header.maxBands),
                        cursor + sizeof(AnalysisFrameRecord), bandBytes);
        }
        cursor += recordStride;
    }
    return true;
}

inline void appendDoubleJson(std::string& out, double value)
{
    if (!std::isfinite(value)) {
        out.append("0");
        return;
    }
    char buf[64];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc()) {
        out.append(buf, static_cast<std::size_t>(res.ptr - buf));
    } else {
        out.append("0");
    }
}

inline void appendFloatJson(std::string& out, float value)
{
    if (!std::isfinite(value)) {
        out.append("0");
        return;
    }
    char buf[48];
    const auto res = std::to_chars(buf, buf + sizeof(buf), value);
    if (res.ec == std::errc()) {
        out.append(buf, static_cast<std::size_t>(res.ptr - buf));
    } else {
        out.append("0");
    }
}

inline void formatAudioFrameJson(const AnalysisFrameRecord& rec,
                                 const float* bands,
                                 const std::string& escapedSourceJson,
                                 const std::string& sourcePrefix,
                                 std::string& out)
{
    out.clear();
    if (out.capacity() < 4096) out.reserve(4096);
    out.append("{\"type\":\"audio\",\"version\":1,\"source\":");
    out.append(escapedSourceJson);
    out.append(",\"streamId\":\"");
    out.append(sourcePrefix);
    out.push_back(':');
    char idBuf[32];
    const auto idRes = std::to_chars(idBuf, idBuf + sizeof(idBuf), rec.streamId);
    if (idRes.ec == std::errc()) out.append(idBuf, static_cast<std::size_t>(idRes.ptr - idBuf));
    out.append("\",\"timeSeconds\":");
    appendDoubleJson(out, rec.clockTimeSeconds);
    out.append(",\"beatPulse\":");
    appendDoubleJson(out, rec.beatPulse);
    out.append(",\"onsetPulse\":");
    appendDoubleJson(out, rec.onsetPulse);
    out.append(",\"bands\":[");
    if ((rec.flags & kFrameFlagReady) != 0 && bands != nullptr && rec.bandCount > 0) {
        for (std::uint32_t i = 0; i < rec.bandCount; ++i) {
            if (i > 0) out.push_back(',');
            appendFloatJson(out, bands[i]);
        }
    }
    out.append("]}");
}

inline void formatMediaPositionJson(double positionSeconds, double durationSeconds, std::string& out)
{
    out.clear();
    if (out.capacity() < 160) out.reserve(160);
    out.append("{\"type\":\"mediaPosition\",\"version\":1,\"position\":");
    appendDoubleJson(out, positionSeconds);
    out.append(",\"duration\":");
    appendDoubleJson(out, durationSeconds);
    out.append(",\"playing\":true,\"rate\":1}");
}

} // namespace muse::offline
