#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class FfmpegMuxer final {
public:
    static constexpr std::size_t defaultFramePoolSlots = 8;
    static constexpr std::size_t maxFramePoolSlots = 8;

    struct EncoderInfo {
        std::string videoEncoder;
        std::string videoPreset;
        bool hardwareAccelerated = false;
    };

    struct Config {
        std::filesystem::path ffmpegPath;
        std::filesystem::path audioPath;
        std::filesystem::path outputPath;
        std::filesystem::path tempPath;
        bool overwrite = false;
        int width = 1920;
        int height = 1080;
        double fps = 60.0;
        double clipStartSeconds = 0.0;
        double clipDurationSeconds = 0.0;
        std::string pixelFormat = "bgra";
        std::size_t framePoolSlots = defaultFramePoolSlots;
        bool videoOnly = false;
        int videoThreads = 0;
        std::optional<EncoderInfo> preselectedEncoder;
    };

    struct ConcatConfig {
        std::filesystem::path ffmpegPath;
        std::filesystem::path concatListPath;
        std::vector<std::filesystem::path> segmentPaths;
        std::filesystem::path audioPath;
        std::filesystem::path outputPath;
        std::filesystem::path tempPath;
        bool overwrite = false;
        double clipStartSeconds = 0.0;
        double clipDurationSeconds = 0.0;
        std::function<bool(void*)> assignToJob;
    };

    struct ConcatResult {
        bool ok = false;
        bool cancelled = false;
        std::string error;
        std::string stderrText;
        std::uint64_t outputFileSize = 0;
    };

    struct FrameBuffer {
        std::vector<std::uint8_t> bytes;
        std::size_t sizeBytes = 0;

        bool empty() const { return sizeBytes == 0 || bytes.size() < sizeBytes; }
        std::uint8_t* data() { return bytes.data(); }
        const std::uint8_t* data() const { return bytes.data(); }
        std::size_t size() const { return sizeBytes; }
    };

    enum class AcquireStatus {
        Acquired,
        PoolExhausted,
        Failed,
    };

    enum class PushStatus {
        Enqueued,
        QueueFull,
        Failed,
    };

    FfmpegMuxer() = default;
    ~FfmpegMuxer();

    FfmpegMuxer(const FfmpegMuxer&) = delete;
    FfmpegMuxer& operator=(const FfmpegMuxer&) = delete;

    static std::optional<std::filesystem::path> findFfmpeg(const std::filesystem::path& appDirectory,
                                                           std::string* errorOut = nullptr);
    static EncoderInfo selectVideoEncoder(const std::filesystem::path& ffmpegPath, int width, int height);
    static ConcatResult concatSegmentsWithAudio(const ConcatConfig& config,
                                                const std::atomic<bool>& cancelFlag);

    bool start(const Config& config, std::string& error);
    AcquireStatus tryAcquireFrameBuffer(FrameBuffer& outBuffer, std::string& error);
    PushStatus submitFrameBuffer(FrameBuffer&& buffer, std::string& error);
    void releaseFrameBuffer(FrameBuffer&& buffer);
    void finishInput();
    void cancelAndCleanup();

    bool isRunning() const;
    bool isMuxing() const;
    bool isFinished() const;
    bool succeeded() const;
    bool hasFailed() const;
    std::string error() const;
    std::string stderrText() const;
    std::uint64_t outputFileSize() const;
    EncoderInfo encoderInfo() const;
    std::size_t frameByteSize() const;
    std::size_t poolSlotCount() const;

private:
    void workerMain();
    void terminateProcessLocked();
    void cleanupTempFile() const;

    Config config;
    mutable std::mutex mutex;
    std::condition_variable queueCv;
    std::deque<FrameBuffer> freeSlots;
    std::deque<FrameBuffer> readySlots;
    std::size_t frameBytesPerSlot = 0;
    std::size_t allocatedSlotCount = 0;
    EncoderInfo activeEncoder;
    bool started = false;
    bool inputFinished = false;
    bool muxing = false;
    bool finished = false;
    bool ok = false;
    bool failed = false;
    std::atomic<bool> cancelled{false};
    std::string errorText;
    std::string stderrBuffer;
    std::uint64_t committedSize = 0;

    std::mutex processMutex;
    void* processHandle = nullptr;
    void* stdinHandle = nullptr;
    void* stderrHandle = nullptr;

    std::thread writerThread;
};
