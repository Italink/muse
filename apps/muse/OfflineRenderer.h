#pragma once

#include "FfmpegMuxer.h"
#include "Packages.h"
#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <atomic>
#include <cstdint>
#include <filesystem>
#include <json.hpp>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

struct OfflineRenderWidgetSpec {
    Package package;
    nlohmann::json settings = nlohmann::json::object();
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool mediaCapable = true;
    bool showLyrics = false;
};

struct OfflineRenderTrackSpec {
    bool present = false;
    std::string title;
    std::string artist;
    std::string album;
    std::string coverDataUrl;
    std::string lyrics;
    std::vector<std::string> warnings;
};

struct OfflineRenderJobSpec {
    std::filesystem::path audioPath;
    std::filesystem::path outputPath;
    bool overwrite = false;
    Package wallpaperPackage;
    nlohmann::json wallpaperSettings = nlohmann::json::object();
    std::string audioSource = "mix";
    int width = 1920;
    int height = 1080;
    double fps = 60.0;
    double startSeconds = 0.0;
    std::optional<double> endSeconds;
    bool lightTheme = false;
    std::vector<OfflineRenderWidgetSpec> widgets;
    OfflineRenderTrackSpec track;
};

struct OfflineRenderStartResult {
    bool started = false;
    bool busy = false;
    std::string error;
    nlohmann::json payload;
};

struct OfflineRenderSampleFrame {
    bool available = false;
    std::string error;
    std::string jobId;
    std::string stage;
    std::string kind;
    std::uint64_t frameIndex = 0;
    double timestampSeconds = 0.0;
    int width = 0;
    int height = 0;
    QByteArray pngBytes;
    std::string sha256;
};

class OfflineRenderManager final : public QObject {
public:
    OfflineRenderManager(std::filesystem::path appDirectory,
                         std::filesystem::path dataDirectory,
                         QObject* parent = nullptr);
    ~OfflineRenderManager() override;

    OfflineRenderManager(const OfflineRenderManager&) = delete;
    OfflineRenderManager& operator=(const OfflineRenderManager&) = delete;

    static OfflineRenderTrackSpec loadTrackMetadata(const nlohmann::json& trackJson);

    bool isBusy() const;
    OfflineRenderStartResult startJob(OfflineRenderJobSpec spec);
    nlohmann::json statusJson(const std::optional<std::string>& requestedJobId = std::nullopt) const;
    nlohmann::json cancelJob(const std::optional<std::string>& requestedJobId = std::nullopt);
    OfflineRenderSampleFrame sampleFrame(const std::optional<std::string>& requestedJobId = std::nullopt,
                                         const std::string& sampleKind = "auto") const;
    void shutdown();

private:
    enum class Stage {
        Decoding,
        Stems,
        Analyzing,
        Preparing,
        Rendering,
        Muxing,
        Completed,
        Failed,
        Cancelled,
    };

    struct SampleSnapshot {
        bool valid = false;
        std::uint64_t frameIndex = 0;
        double timestampSeconds = 0.0;
        double energy = -1.0;
        int width = 0;
        int height = 0;
        QByteArray pngBytes;
        std::string sha256;
    };

    struct JobState {
        std::string jobId;
        std::uint64_t generation = 0;
        OfflineRenderJobSpec spec;
        std::filesystem::path ffmpegPath;
        std::filesystem::path tempPath;
        std::filesystem::path workDir;
        std::filesystem::path analysisPath;
        std::filesystem::path manifestPath;
        std::filesystem::path stemsBundle;

        Stage stage = Stage::Decoding;
        double stageProgress = 0.0;
        std::uint64_t currentFrame = 0;
        std::uint64_t totalFrames = 0;
        bool cancelRequested = false;

        qint64 startedAtMs = 0;
        qint64 stageStartedAtMs = 0;
        qint64 finishedAtMs = 0;

        int sampleRate = 0;
        int channels = 0;
        double totalDurationSeconds = 0.0;
        double clipStartSeconds = 0.0;
        double clipEndSeconds = 0.0;
        double estimatedBpm = 0.0;
        double averageBeatConfidence = 0.0;
        double referenceRmsDb = -120.0;
        std::string stemProvider;
        std::string stemModel;

        std::uint64_t outputFileSize = 0;
        double outputDurationSeconds = 0.0;
        bool outputCommitted = false;
        std::string videoEncoder;
        std::string videoPreset;
        bool hardwareAccelerated = false;
        std::size_t framePoolSlots = 0;
        FfmpegMuxer::EncoderInfo selectedEncoder;

        std::uint64_t representativeTargetFrame = 0;
        bool hasExactRepresentative = false;
        double initialTimestampSeconds = 0.0;
        int maxEligibleWorkers = 1;
        int workerCount = 1;
        std::optional<bool> parallelSlice;
        std::vector<std::uint64_t> sliceBoundaries;
        bool multiWorkerActive = false;
        bool decisionMade = false;
        int completedWorkerCount = 0;

        std::vector<std::string> warnings;
        std::string error;
        std::string ffmpegStderr;
        nlohmann::json surfaceDiagnostics = nlohmann::json::object();
        nlohmann::json widgetSummary = nlohmann::json::array();

        SampleSnapshot latestSample;
        SampleSnapshot representativeSample;
    };

    struct AnalysisReadyPayload {
        double totalDurationSeconds = 0.0;
        double clipStartSeconds = 0.0;
        double clipEndSeconds = 0.0;
        double estimatedBpm = 0.0;
        double averageBeatConfidence = 0.0;
        double referenceRmsDb = -120.0;
        std::uint64_t totalFrames = 0;
        std::uint64_t representativeFrame = 0;
        double initialTimestampSeconds = 0.0;
        FfmpegMuxer::EncoderInfo selectedEncoder;
        std::string stemProvider;
        std::string stemModel;
    };

    struct SlicePlan {
        std::uint64_t warmupStartFrame = 0;
        std::uint64_t outputStartFrame = 0;
        std::uint64_t endFrame = 0;
    };

    struct WorkerLaunchParams {
        int workerIndex = 0;
        bool waitForStart = false;
        std::uint64_t warmupStartFrame = 0;
        std::uint64_t outputStartFrame = 0;
        std::uint64_t endFrame = 0;
        bool videoOnly = false;
        int videoThreads = 0;
        std::size_t framePoolSlots = FfmpegMuxer::defaultFramePoolSlots;
        std::filesystem::path outputPath;
        std::filesystem::path tempPath;
        bool overwrite = false;
        bool ownsRepresentative = true;
        double initialTimestampSeconds = 0.0;
    };

    struct WorkerProcess {
        int index = 0;
        std::uint64_t warmupStartFrame = 0;
        std::uint64_t outputStartFrame = 0;
        std::uint64_t endFrame = 0;
        std::filesystem::path manifestPath;
        std::filesystem::path segmentPath;
        std::filesystem::path segmentTempPath;

        std::atomic<std::uint64_t> completedFrames{0};
        std::atomic<bool> completed{false};

        void* processHandle = nullptr;
        void* stdinHandle = nullptr;
        void* stdoutHandle = nullptr;
        void* stderrHandle = nullptr;
        std::thread stdoutThread;
        std::thread stderrThread;
        std::mutex stderrMutex;
        std::string stderrBuffer;

        std::uint64_t outputFrameCount() const
        {
            return endFrame > outputStartFrame ? (endFrame - outputStartFrame) : 0;
        }
    };

    static const char* stageName(Stage stage);
    static bool isActiveStage(Stage stage);
    static double computeOverallProgress(Stage stage, double stageProgress, bool hasStems);
    static int computeMaxParallelWorkers(std::uint64_t totalFrames, double fps);
    static std::vector<SlicePlan> planParallelSlices(std::uint64_t totalFrames,
                                                     double fps,
                                                     double clipStartSeconds,
                                                     const std::string& lyrics,
                                                     double lyricsOffsetMs,
                                                     int workerCount);
    std::optional<std::filesystem::path> findStemsBundle(std::string* errorOut = nullptr) const;
    std::filesystem::path resolveWorkerExecutable() const;
    nlohmann::json buildJobJsonLocked(const JobState& state) const;
    void addWarningLocked(JobState& state, const std::string& warning);
    void setStageLocked(JobState& state, Stage nextStage);

    void runAnalysisWorker(std::uint64_t generation,
                           OfflineRenderJobSpec spec,
                           std::filesystem::path ffmpegPath,
                           std::filesystem::path tempPath,
                           std::filesystem::path workDir,
                           std::filesystem::path stemsBundle,
                           std::string jobId);
    void onAnalysisComplete(std::uint64_t generation,
                            std::optional<AnalysisReadyPayload> payload,
                            bool cancelled,
                            std::string errorMessage);

    bool ensureWorkerJobObject(std::string& error);
    bool writeWorkerManifest(const JobState& state,
                             const WorkerLaunchParams& params,
                             const std::filesystem::path& manifestPath,
                             std::string& error) const;
    bool spawnWorkerProcess(std::uint64_t generation,
                            const WorkerLaunchParams& params,
                            const std::filesystem::path& manifestPath,
                            std::string& error);
    bool sendCommandToWorker(int workerIndex, const nlohmann::json& command);
    void handleWorkerReady(std::uint64_t generation, int workerIndex, bool parallelSlice);
    void processWorkerEvent(std::uint64_t generation, int workerIndex, const nlohmann::json& event);
    void onWorkerCompleted(std::uint64_t generation,
                           int workerIndex,
                           std::uint64_t outSize,
                           double outDur,
                           std::string ffmpegStderr,
                           nlohmann::json diag);
    void startConcatMuxing(std::uint64_t generation);
    void onConcatComplete(std::uint64_t generation, FfmpegMuxer::ConcatResult result);
    void onWorkerExited(std::uint64_t generation,
                        int workerIndex,
                        bool hadTerminalEvent,
                        int exitCode,
                        std::string stderrText);
    void stopAllWorkers(bool allowGracefulExit);
    void joinConcatThread();
    void cleanupJobFiles(const std::filesystem::path& workDir,
                         const std::filesystem::path& tempPath,
                         bool removeTempOutput) const;

    void failJob(std::uint64_t generation, const std::string& message);
    void finishCancelled(std::uint64_t generation);

    std::filesystem::path appDirectory;
    std::filesystem::path dataDirectory;
    QElapsedTimer wallClock;
    mutable std::mutex stateMutex;
    std::unique_ptr<JobState> job;
    std::atomic<bool> cancelFlag{false};
    std::atomic<std::uint64_t> activeGeneration{0};
    std::uint64_t nextJobSequence = 0;
    std::uint64_t nextStreamId = 1;

    std::thread analysisThread;
    std::thread concatThread;

    std::mutex workerProcMutex;
    void* workerJobHandle = nullptr;
    std::vector<std::unique_ptr<WorkerProcess>> workerProcesses;
};
