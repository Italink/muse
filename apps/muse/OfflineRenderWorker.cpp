#include "OfflineRenderWorker.h"
#include "FfmpegMuxer.h"
#include "OfflineRenderData.h"
#include "Paths.h"
#include "WebSurface.h"
#include "WidgetLayout.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QImage>
#include <QMetaObject>
#include <QPainter>
#include <QPointer>
#include <QTimer>
#include <QWebEnginePage>
#include <QWebEngineView>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <json.hpp>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <timeapi.h>
#endif

namespace {

using Json = nlohmann::json;

constexpr int prepareStartupTimeoutMs = 15000;
constexpr int prepareResourceTimeoutMs = 5000;
constexpr int prepareSettleMs = 200;
constexpr int firstFrameTimeoutMs = 15000;
constexpr int subsequentFrameTimeoutMs = 8000;
constexpr qint64 sampleIntervalMs = 1000;
constexpr qint64 progressEmitIntervalMs = 80;
constexpr int poolRetryDelayMs = 4;

bool isRgbaImageFormat(QImage::Format format)
{
    return format == QImage::Format_RGBA8888_Premultiplied
        || format == QImage::Format_RGBA8888
        || format == QImage::Format_RGBX8888;
}

bool isBgraImageFormat(QImage::Format format)
{
    return format == QImage::Format_ARGB32_Premultiplied
        || format == QImage::Format_RGB32;
}

struct WorkerWidgetConfig {
    std::string id;
    std::filesystem::path directory;
    std::string entry;
    Json settings = Json::object();
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    bool mediaCapable = true;
    bool showLyrics = false;
};

struct WorkerTrackConfig {
    bool present = false;
    std::string title;
    std::string artist;
    std::string album;
    std::string coverDataUrl;
    std::string lyrics;
};

struct WorkerManifest {
    std::string jobId;
    int workerIndex = 0;
    bool waitForStart = false;
    std::filesystem::path analysisPath;
    std::filesystem::path workDir;
    std::filesystem::path audioPath;
    std::string audioSource = "mix";
    std::filesystem::path ffmpegPath;
    std::filesystem::path outputPath;
    std::filesystem::path tempPath;
    bool overwrite = false;
    bool videoOnly = false;
    int videoThreads = 0;
    std::size_t framePoolSlots = FfmpegMuxer::defaultFramePoolSlots;
    int width = 1920;
    int height = 1080;
    double fps = 60.0;
    std::uint64_t warmupStartFrame = 0;
    std::uint64_t outputStartFrame = 0;
    std::uint64_t endFrame = 0;
    std::uint64_t representativeFrame = 0;
    bool ownsRepresentative = true;
    bool hasInitialPosition = false;
    double initialTimestampSeconds = 0.0;
    double totalDurationSeconds = 0.0;
    bool lightTheme = false;
    std::optional<FfmpegMuxer::EncoderInfo> preselectedEncoder;

    std::string wallpaperId;
    std::filesystem::path wallpaperDir;
    std::string wallpaperEntry;
    Json wallpaperSettings = Json::object();

    std::vector<WorkerWidgetConfig> widgets;
    WorkerTrackConfig track;
};

Json mediaDetailsMessage(const WorkerTrackConfig& track, bool includeLyrics)
{
    Json message{
        {"type", "media"},
        {"version", 1},
        {"title", track.title},
        {"artist", track.artist},
        {"album", track.album},
        {"cover", track.coverDataUrl},
    };
    if (includeLyrics) {
        message["lyrics"] = track.lyrics;
        message["lyricsResolved"] = true;
    }
    return message;
}

bool parseManifest(const QString& manifestPath, WorkerManifest& out, std::string& error)
{
    std::ifstream stream(nativePath(manifestPath), std::ios::binary);
    if (!stream) {
        error = "Failed to open worker manifest: " + manifestPath.toStdString();
        return false;
    }
    Json root;
    try {
        root = Json::parse(stream);
    } catch (const std::exception& ex) {
        error = std::string("Failed to parse worker manifest JSON: ") + ex.what();
        return false;
    }
    if (!root.is_object() || root.value("schemaVersion", 0) != 1) {
        error = "Unsupported worker manifest schemaVersion";
        return false;
    }

    try {
        out.jobId = root.at("jobId").get<std::string>();
        out.workerIndex = root.value("workerIndex", 0);
        out.waitForStart = root.value("waitForStart", false);
        out.analysisPath = nativePath(QString::fromStdString(root.at("analysisPath").get<std::string>()));
        out.workDir = nativePath(QString::fromStdString(root.at("workDir").get<std::string>()));
        out.audioPath = nativePath(QString::fromStdString(root.at("audioPath").get<std::string>()));
        out.audioSource = root.value("audioSource", std::string("mix"));
        out.ffmpegPath = nativePath(QString::fromStdString(root.at("ffmpegPath").get<std::string>()));
        out.outputPath = nativePath(QString::fromStdString(root.value("outputPath", std::string())));
        out.tempPath = nativePath(QString::fromStdString(root.value("tempPath", std::string())));
        out.overwrite = root.value("overwrite", false);
        out.videoOnly = root.value("videoOnly", false);
        out.videoThreads = root.value("videoThreads", 0);
        out.framePoolSlots = root.value("framePoolSlots", FfmpegMuxer::defaultFramePoolSlots);
        out.width = root.at("width").get<int>();
        out.height = root.at("height").get<int>();
        out.fps = root.at("fps").get<double>();
        const std::uint64_t legacyStart = root.value("startFrame", std::uint64_t{0});
        out.outputStartFrame = root.value("outputStartFrame", legacyStart);
        out.warmupStartFrame = root.value("warmupStartFrame", out.outputStartFrame);
        if (out.warmupStartFrame > out.outputStartFrame) out.warmupStartFrame = out.outputStartFrame;
        out.endFrame = root.value("endFrame", std::uint64_t{0});
        out.representativeFrame = root.value("representativeFrame", std::uint64_t{0});
        out.ownsRepresentative = root.value("ownsRepresentative", true);
        if (root.contains("initialTimestampSeconds") && root["initialTimestampSeconds"].is_number()) {
            out.hasInitialPosition = true;
            out.initialTimestampSeconds = root["initialTimestampSeconds"].get<double>();
        }
        out.totalDurationSeconds = root.value("totalDurationSeconds", 0.0);
        out.lightTheme = root.value("lightTheme", false);

        if (root.contains("encoder") && root["encoder"].is_object()) {
            const auto& enc = root["encoder"];
            const std::string name = enc.value("videoEncoder", std::string());
            if (!name.empty()) {
                FfmpegMuxer::EncoderInfo info;
                info.videoEncoder = name;
                info.videoPreset = enc.value("videoPreset", std::string());
                info.hardwareAccelerated = enc.value("hardwareAccelerated", false);
                out.preselectedEncoder = std::move(info);
            }
        }

        const auto& wp = root.at("wallpaper");
        out.wallpaperId = wp.at("id").get<std::string>();
        out.wallpaperDir = nativePath(QString::fromStdString(wp.at("directory").get<std::string>()));
        out.wallpaperEntry = wp.at("entry").get<std::string>();
        out.wallpaperSettings = wp.value("settings", Json::object());

        if (root.contains("widgets") && root["widgets"].is_array()) {
            for (const auto& item : root["widgets"]) {
                WorkerWidgetConfig w;
                w.id = item.at("id").get<std::string>();
                w.directory = nativePath(QString::fromStdString(item.at("directory").get<std::string>()));
                w.entry = item.at("entry").get<std::string>();
                w.settings = item.value("settings", Json::object());
                w.x = item.value("x", 0);
                w.y = item.value("y", 0);
                w.width = item.value("width", 0);
                w.height = item.value("height", 0);
                w.mediaCapable = item.value("mediaCapable", true);
                w.showLyrics = item.value("showLyrics", false);
                out.widgets.push_back(std::move(w));
            }
        }

        if (root.contains("track") && root["track"].is_object()) {
            const auto& tr = root["track"];
            out.track.present = tr.value("present", false);
            out.track.title = tr.value("title", std::string());
            out.track.artist = tr.value("artist", std::string());
            out.track.album = tr.value("album", std::string());
            out.track.coverDataUrl = tr.value("coverDataUrl", std::string());
            out.track.lyrics = tr.value("lyrics", std::string());
        }
    } catch (const std::exception& ex) {
        error = std::string("Invalid worker manifest fields: ") + ex.what();
        return false;
    }
    return true;
}

class ProtocolChannel final {
public:
    ProtocolChannel()
    {
#ifdef _WIN32
        HANDLE currentProcess = GetCurrentProcess();
        HANDLE rawOut = GetStdHandle(STD_OUTPUT_HANDLE);
        if (rawOut && rawOut != INVALID_HANDLE_VALUE) {
            HANDLE dupOut = nullptr;
            if (DuplicateHandle(currentProcess, rawOut, currentProcess, &dupOut,
                                0, FALSE, DUPLICATE_SAME_ACCESS)) {
                outHandle = dupOut;
                ownsOut = true;
            } else {
                outHandle = rawOut;
            }
        }
        HANDLE rawIn = GetStdHandle(STD_INPUT_HANDLE);
        if (rawIn && rawIn != INVALID_HANDLE_VALUE) {
            HANDLE dupIn = nullptr;
            if (DuplicateHandle(currentProcess, rawIn, currentProcess, &dupIn,
                                0, FALSE, DUPLICATE_SAME_ACCESS)) {
                inHandle = dupIn;
                ownsIn = true;
            } else {
                inHandle = rawIn;
            }
            inIsPipe = GetFileType(inHandle) == FILE_TYPE_PIPE;
        }
        HANDLE nulWrite = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                      nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (nulWrite != INVALID_HANDLE_VALUE) {
            SetStdHandle(STD_OUTPUT_HANDLE, nulWrite);
            if (ownsOut && rawOut && rawOut != INVALID_HANDLE_VALUE) CloseHandle(rawOut);
        }
        HANDLE nulRead = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                     nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (nulRead != INVALID_HANDLE_VALUE) {
            SetStdHandle(STD_INPUT_HANDLE, nulRead);
            if (ownsIn && rawIn && rawIn != INVALID_HANDLE_VALUE) CloseHandle(rawIn);
        }
#endif
    }

    ~ProtocolChannel()
    {
        stopCancelWatcher();
#ifdef _WIN32
        if (ownsOut && outHandle) {
            CloseHandle(outHandle);
            outHandle = nullptr;
        }
        if (ownsIn && inHandle) {
            CloseHandle(inHandle);
            inHandle = nullptr;
        }
#endif
    }

    void emitEvent(const Json& event)
    {
        const std::string line = event.dump() + "\n";
        std::lock_guard lock(writeMutex);
#ifdef _WIN32
        if (!outHandle || outHandle == INVALID_HANDLE_VALUE) return;
        const char* ptr = line.data();
        std::size_t remaining = line.size();
        while (remaining > 0) {
            DWORD written = 0;
            if (!WriteFile(outHandle, ptr, static_cast<DWORD>(remaining), &written, nullptr) || written == 0) {
                break;
            }
            ptr += written;
            remaining -= written;
        }
#else
        std::fwrite(line.data(), 1, line.size(), stdout);
        std::fflush(stdout);
#endif
    }

    void startCommandWatcher(std::function<void()> onCancel,
                             std::function<void(const Json&)> onStart)
    {
#ifdef _WIN32
        if (!inIsPipe || !inHandle || inHandle == INVALID_HANDLE_VALUE) return;
        stopWatcher.store(false, std::memory_order_release);
        watcherThread = std::thread([this, onCancel = std::move(onCancel), onStart = std::move(onStart)] {
            std::string pending;
            char chunk[1024];
            while (!stopWatcher.load(std::memory_order_acquire)) {
                DWORD available = 0;
                if (!PeekNamedPipe(inHandle, nullptr, 0, nullptr, &available, nullptr)) {
                    const DWORD err = GetLastError();
                    if (err == ERROR_BROKEN_PIPE || err == ERROR_PIPE_NOT_CONNECTED || err == ERROR_INVALID_HANDLE) {
                        if (!stopWatcher.load(std::memory_order_acquire) && onCancel) onCancel();
                        break;
                    }
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                    continue;
                }
                if (available == 0) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(15));
                    continue;
                }
                DWORD readBytes = 0;
                const DWORD toRead = std::min<DWORD>(available, static_cast<DWORD>(sizeof(chunk)));
                if (!ReadFile(inHandle, chunk, toRead, &readBytes, nullptr) || readBytes == 0) {
                    if (!stopWatcher.load(std::memory_order_acquire) && onCancel) onCancel();
                    break;
                }
                pending.append(chunk, readBytes);
                std::size_t pos = 0;
                while ((pos = pending.find('\n')) != std::string::npos) {
                    std::string line = pending.substr(0, pos);
                    pending.erase(0, pos + 1);
                    if (!line.empty() && line.back() == '\r') line.pop_back();
                    if (line.empty()) continue;
                    try {
                        const Json cmd = Json::parse(line);
                        if (cmd.is_object()) {
                            const std::string cmdType = cmd.value("type", std::string());
                            if (cmdType == "cancel") {
                                if (onCancel) onCancel();
                                return;
                            }
                            if (cmdType == "start") {
                                if (onStart) onStart(cmd);
                                continue;
                            }
                        }
                    } catch (const std::exception&) {
                        if (line.find("cancel") != std::string::npos) {
                            if (onCancel) onCancel();
                            return;
                        }
                    }
                }
            }
        });
#else
        (void)onCancel;
        (void)onStart;
#endif
    }

    void stopCancelWatcher()
    {
        stopWatcher.store(true, std::memory_order_release);
        if (watcherThread.joinable()) watcherThread.join();
    }

private:
    std::mutex writeMutex;
    std::atomic<bool> stopWatcher{false};
    std::thread watcherThread;
#ifdef _WIN32
    HANDLE outHandle = nullptr;
    HANDLE inHandle = nullptr;
    bool ownsOut = false;
    bool ownsIn = false;
    bool inIsPipe = false;
#endif
};

class SampleEncoder final {
public:
    struct Task {
        bool emitLatest = false;
        bool emitRepresentative = false;
        std::uint64_t frameIndex = 0;
        double timestampSeconds = 0.0;
        double energy = 0.0;
        QImage image;
    };

    SampleEncoder(std::filesystem::path workDir, int workerIndex, ProtocolChannel& channel)
        : workDir(std::move(workDir)), workerIndex(workerIndex), channel(channel)
    {
        worker = std::thread(&SampleEncoder::run, this);
    }

    ~SampleEncoder()
    {
        stopAndJoin(false);
    }

    void enqueue(Task task)
    {
        std::lock_guard lock(mutex);
        if (stopped) return;
        if (!task.emitRepresentative && queue.size() >= 2) {
            for (auto it = queue.begin(); it != queue.end(); ++it) {
                if (!it->emitRepresentative) {
                    queue.erase(it);
                    break;
                }
            }
        }
        queue.push_back(std::move(task));
        cv.notify_one();
    }

    void stopAndJoin(bool drain)
    {
        {
            std::lock_guard lock(mutex);
            if (!drain) queue.clear();
            stopped = true;
        }
        cv.notify_all();
        if (worker.joinable()) worker.join();
    }

private:
    void run()
    {
        while (true) {
            Task task;
            {
                std::unique_lock lock(mutex);
                cv.wait(lock, [this] { return stopped || !queue.empty(); });
                if (queue.empty()) {
                    if (stopped) break;
                    continue;
                }
                task = std::move(queue.front());
                queue.pop_front();
            }

            if (task.image.isNull()) continue;
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            if (!task.image.save(&buffer, "PNG") || png.isEmpty()) continue;

            const std::string sha256 = QCryptographicHash::hash(png, QCryptographicHash::Sha256).toHex().toStdString();
            const std::uint64_t seq = ++fileSequence;
            const std::filesystem::path samplePath = workDir
                / ("sample-w" + std::to_string(workerIndex) + "-" + std::to_string(seq) + ".png");

            std::ofstream out(samplePath, std::ios::binary | std::ios::trunc);
            if (!out) continue;
            out.write(png.constData(), static_cast<std::streamsize>(png.size()));
            out.flush();
            if (!out) continue;

            const std::string pathStr = qpath(samplePath).toStdString();
            channel.emitEvent({
                {"type", "sample"},
                {"latest", task.emitLatest},
                {"representative", task.emitRepresentative},
                {"frameIndex", task.frameIndex},
                {"timestampSeconds", task.timestampSeconds},
                {"energy", task.energy},
                {"width", task.image.width()},
                {"height", task.image.height()},
                {"path", pathStr},
                {"sha256", sha256},
            });
        }
    }

    std::filesystem::path workDir;
    int workerIndex = 0;
    ProtocolChannel& channel;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Task> queue;
    bool stopped = false;
    std::uint64_t fileSequence = 0;
    std::thread worker;
};

class RenderWorkerSession final : public QObject {
public:
    RenderWorkerSession(WorkerManifest manifest,
                        muse::offline::AnalysisSlice slice,
                        ProtocolChannel& channel,
                        QObject* parent = nullptr)
        : QObject(parent), manifest(std::move(manifest)), slice(std::move(slice)),
          channel(channel), sampleEncoder(this->manifest.workDir, this->manifest.workerIndex, this->channel)
    {
        wallClock.start();
        escapedSourceJson = Json(this->manifest.audioSource).dump();
        prepareStartupTimer.setSingleShot(true);
        prepareResourceTimer.setSingleShot(true);
        prepareSettleTimer.setSingleShot(true);
        frameWatchdogTimer.setSingleShot(true);
        muxPollTimer.setInterval(25);
    }

    ~RenderWorkerSession() override
    {
        teardownSurfaces();
        sampleEncoder.stopAndJoin(false);
        muxer.cancelAndCleanup();
    }

    void start()
    {
        channel.emitEvent({{"type", "stage"}, {"stage", "preparing"}, {"stageProgress", 0.0}});
        surfaces.reserve(1 + manifest.widgets.size());

        auto addSurface = [&](const std::filesystem::path& dir, const std::string& id, const std::string& entry,
                              bool isWallpaper, int x, int y, int width, int height,
                              bool mediaCapable, bool showLyrics) {
            SurfaceSlot slot;
            slot.isWallpaper = isWallpaper;
            slot.id = id;
            slot.x = x;
            slot.y = y;
            slot.width = width;
            slot.height = height;
            slot.mediaCapable = mediaCapable;
            slot.showLyrics = showLyrics;

            const std::size_t idx = surfaces.size();
            auto* surface = new WebSurface(
                qpath(dir),
                QString::fromStdString(id),
                QString::fromStdString(entry),
                isWallpaper ? WebSurface::Role::Wallpaper : WebSurface::Role::Widget,
                manifest.lightTheme,
                true);
            surface->setOffscreenSize(QSize(width, height));

            surface->receive = [this, idx](const Json& message) {
                if (terminated || idx >= surfaces.size()) return;
                const auto type = message.value("type", std::string());
                if (type == "ready" && message.value("version", 0) == 1) {
                    handleSurfaceReady(idx);
                } else if (!surfaces[idx].isWallpaper) {
                    if (const auto padding = widgetRenderPaddingRequest(message)) {
                        handleWidgetRenderPadding(idx, *padding);
                    }
                }
            };

            surface->frameDone = [this, idx](std::uint64_t frameIndex) {
                handleSurfaceFrameDone(idx, frameIndex);
            };

            surface->frameSwapped = [this, idx](std::uint64_t swapSeq) {
                handleSurfaceFrameSwapped(idx, swapSeq);
            };

            surface->loadCompleted = [this, idx](bool ok) {
                if (terminated || idx >= surfaces.size()) return;
                surfaces[idx].loaded = surfaces[idx].loaded || ok;
                if (prepareAllReady) checkPrepareCompletion();
            };

            surface->resourceBlocked = [this, surfaceId = id](const QString& blockedUrl) {
                if (terminated) return;
                channel.emitEvent({
                    {"type", "warning"},
                    {"message", "Non-fatal resource warning in '" + surfaceId + "': " + blockedUrl.toStdString()},
                });
            };

            surface->failed = [this, idx] {
                if (terminated) return;
                std::string reason = "Page failed to load or renderer crashed";
                if (idx < surfaces.size() && surfaces[idx].surface) {
                    const auto detail = surfaces[idx].surface->failureReason();
                    reason = std::string(surfaces[idx].isWallpaper ? "Wallpaper '" : "Widget '")
                        + surfaces[idx].id + "' failed: " + (detail.empty() ? "page load error" : detail);
                }
                fail(reason);
            };

            slot.surface = surface;
            surfaces.push_back(std::move(slot));
        };

        addSurface(manifest.wallpaperDir, manifest.wallpaperId, manifest.wallpaperEntry,
                   true, 0, 0, manifest.width, manifest.height, true, true);
        for (const auto& w : manifest.widgets) {
            addSurface(w.directory, w.id, w.entry,
                       false, w.x, w.y, w.width, w.height, w.mediaCapable, w.showLyrics);
        }

        for (auto& slot : surfaces) {
            if (slot.surface) {
                slot.surface->show();
                slot.surface->ensureFrameSwapAttached();
                if (slot.surface->browser() && slot.surface->browser()->page()) {
                    slot.surface->browser()->page()->setLifecycleState(QWebEnginePage::LifecycleState::Active);
                    slot.surface->browser()->page()->setVisible(true);
                }
            }
        }

        prepareStartupTimer.disconnect();
        connect(&prepareStartupTimer, &QTimer::timeout, this, [this] {
            if (terminated) return;
            std::string missing;
            for (const auto& slot : surfaces) {
                if (!slot.ready) {
                    if (!missing.empty()) missing += ", ";
                    missing += slot.id;
                }
            }
            fail("Timed out waiting for page ready handshake: " + missing);
        });
        prepareStartupTimer.start(prepareStartupTimeoutMs);
    }

    void applyStartCommand(const Json& cmd)
    {
        if (terminated || renderingActive || startCommandReceived) return;
        if (cancelRequested.load(std::memory_order_acquire)) {
            requestCancel();
            return;
        }
        try {
            const std::uint64_t outStart = cmd.at("outputStartFrame").get<std::uint64_t>();
            const std::uint64_t warmStart = cmd.value("warmupStartFrame", outStart);
            const std::uint64_t endFrame = cmd.at("endFrame").get<std::uint64_t>();
            if (warmStart > outStart || outStart >= endFrame) {
                fail("Invalid slice frame range in worker start command");
                return;
            }
            manifest.warmupStartFrame = warmStart;
            manifest.outputStartFrame = outStart;
            manifest.endFrame = endFrame;
            manifest.videoOnly = cmd.value("videoOnly", false);
            manifest.outputPath = nativePath(QString::fromStdString(cmd.at("outputPath").get<std::string>()));
            manifest.tempPath = nativePath(QString::fromStdString(cmd.at("tempPath").get<std::string>()));
            manifest.overwrite = cmd.value("overwrite", false);
            manifest.videoThreads = cmd.value("videoThreads", 0);
            manifest.ownsRepresentative = cmd.value("ownsRepresentative", true);
            if (cmd.contains("framePoolSlots") && cmd["framePoolSlots"].is_number_unsigned()) {
                manifest.framePoolSlots = cmd["framePoolSlots"].get<std::size_t>();
            }
        } catch (const std::exception& ex) {
            fail(std::string("Invalid worker start command: ") + ex.what());
            return;
        }

        std::string sliceError;
        muse::offline::AnalysisSlice loadedSlice;
        if (!muse::offline::readAnalysisSlice(manifest.analysisPath, manifest.warmupStartFrame,
                                              manifest.endFrame, loadedSlice, sliceError)) {
            fail(sliceError);
            return;
        }
        if (loadedSlice.frames.empty() || loadedSlice.startFrame != manifest.warmupStartFrame
            || loadedSlice.endFrame != manifest.endFrame) {
            fail("Loaded offline analysis slice does not match assigned worker frame range");
            return;
        }
        slice = std::move(loadedSlice);
        startCommandReceived = true;
        maybeStartRendering();
    }

    void requestCancel()
    {
        cancelRequested.store(true, std::memory_order_release);
        if (terminated) return;
        terminated = true;
        renderingActive = false;

        muxPollTimer.stop();
        const Json diag = collectSurfaceDiagnostics();
        teardownSurfaces();
        sampleEncoder.stopAndJoin(false);
        muxer.cancelAndCleanup();

        channel.emitEvent({{"type", "cancelled"}, {"diagnostics", diag}});
        QCoreApplication::exit(0);
    }

private:
    struct SurfaceSlot {
        bool isWallpaper = false;
        std::string id;
        int x = 0;
        int y = 0;
        int width = 0;
        int height = 0;
        int renderPadding = 0;
        bool mediaCapable = true;
        bool showLyrics = true;
        bool ready = false;
        bool loaded = false;
        bool fontsSettled = false;
        bool frameAcked = false;
        bool swapObserved = false;
        std::uint64_t swapSeqAtDispatch = 0;
        std::uint64_t swapSeqAtFrameDone = 0;
        QPointer<WebSurface> surface;
        Json lastDiagnostics = nullptr;
    };

    void handleSurfaceReady(std::size_t index)
    {
        if (terminated || index >= surfaces.size()) return;
        auto& slot = surfaces[index];
        if (slot.ready || !slot.surface) return;

        if (!slot.surface->supportsFrameClock()) {
            const std::string kind = slot.isWallpaper ? "Wallpaper" : "Widget";
            fail(kind + " '" + slot.id + "' does not support host Frame Clock (ready.capabilities.frameClock must be true)");
            return;
        }

        slot.ready = true;
        slot.surface->ensureFrameSwapAttached();

        if (!slot.isWallpaper && index > 0) {
            channel.emitEvent({
                {"type", "widgetReady"},
                {"index", index - 1},
                {"frameClock", true},
                {"parallelSlice", slot.surface->supportsParallelSlice()},
            });
        }

        const bool haveInitialPos = !slice.frames.empty() || manifest.hasInitialPosition;
        const double initPosSec = !slice.frames.empty()
            ? slice.frames.front().timestampSeconds
            : manifest.initialTimestampSeconds;
        const double totalDurSec = !slice.frames.empty()
            ? slice.header.totalDurationSeconds
            : manifest.totalDurationSeconds;

        if (slot.isWallpaper) {
            slot.surface->post({{"type", "settings"}, {"version", 1}, {"values", manifest.wallpaperSettings}});
            if (manifest.track.present) {
                slot.surface->post(mediaDetailsMessage(manifest.track, true));
                if (haveInitialPos) {
                    muse::offline::formatMediaPositionJson(initPosSec, totalDurSec, positionPayload);
                    slot.surface->postJson(positionPayload);
                }
            }
        } else {
            const auto& widgetCfg = manifest.widgets[index - 1];
            slot.surface->post({{"type", "viewport"}, {"version", 1}, {"renderPadding", slot.renderPadding}});
            slot.surface->post({{"type", "theme"}, {"light", manifest.lightTheme}});
            slot.surface->post({{"type", "settings"}, {"version", 1}, {"values", widgetCfg.settings}});
            if (manifest.track.present && slot.mediaCapable) {
                slot.surface->post(mediaDetailsMessage(manifest.track, slot.showLyrics));
                if (haveInitialPos) {
                    muse::offline::formatMediaPositionJson(initPosSec, totalDurSec, positionPayload);
                    slot.surface->postJson(positionPayload);
                }
            }
        }

        std::size_t readyCount = 0;
        for (const auto& s : surfaces) if (s.ready) ++readyCount;
        channel.emitEvent({
            {"type", "stage"},
            {"stage", "preparing"},
            {"stageProgress", 0.5 * static_cast<double>(readyCount) / static_cast<double>(surfaces.size())},
        });

        if (readyCount == surfaces.size() && !prepareAllReady) {
            prepareAllReady = true;
            prepareStartupTimer.stop();

            bool wallpaperParallel = surfaces.front().surface && surfaces.front().surface->supportsParallelSlice();
            bool allParallel = wallpaperParallel;
            Json widgetCaps = Json::array();
            for (std::size_t i = 1; i < surfaces.size(); ++i) {
                const bool wp = surfaces[i].surface && surfaces[i].surface->supportsParallelSlice();
                allParallel = allParallel && wp;
                widgetCaps.push_back({
                    {"index", i - 1},
                    {"frameClock", true},
                    {"parallelSlice", wp},
                });
            }
            channel.emitEvent({
                {"type", "ready"},
                {"workerIndex", manifest.workerIndex},
                {"parallelSlice", allParallel},
                {"wallpaper", {{"frameClock", true}, {"parallelSlice", wallpaperParallel}}},
                {"widgets", std::move(widgetCaps)},
            });

            prepareResourceTimer.disconnect();
            connect(&prepareResourceTimer, &QTimer::timeout, this, [this] { onPrepareResourceTimeout(); });
            prepareResourceTimer.start(prepareResourceTimeoutMs);

            prepareSettleTimer.disconnect();
            connect(&prepareSettleTimer, &QTimer::timeout, this, [this] {
                if (terminated) return;
                prepareSettleDone = true;
                checkPrepareCompletion();
            });
            prepareSettleTimer.start(prepareSettleMs);

            if (!prepareFontsProbed) {
                prepareFontsProbed = true;
                for (std::size_t i = 0; i < surfaces.size(); ++i) {
                    auto probeFonts = std::make_shared<std::function<void()>>();
                    *probeFonts = [this, i, probeFonts] {
                        if (terminated || i >= surfaces.size()) return;
                        if (surfaces[i].fontsSettled || !surfaces[i].surface) return;
                        surfaces[i].surface->evaluate(
                            QStringLiteral("(() => { if (!document.fonts || !document.fonts.ready) return true; "
                                           "return document.fonts.status === 'loaded'; })()"),
                            [this, i, probeFonts](const QVariant& value) {
                                if (terminated || i >= surfaces.size()) return;
                                if (value.toBool()) {
                                    surfaces[i].fontsSettled = true;
                                    checkPrepareCompletion();
                                } else {
                                    QTimer::singleShot(150, this, [probeFonts] { (*probeFonts)(); });
                                }
                            });
                    };
                    (*probeFonts)();
                }
            }
        }
    }

    void handleWidgetRenderPadding(std::size_t index, int padding)
    {
        if (terminated || index >= surfaces.size()) return;
        auto& slot = surfaces[index];
        if (slot.isWallpaper || !slot.surface) return;

        const int clamped = std::clamp(padding, 0, 256);
        if (slot.renderPadding != clamped) {
            slot.renderPadding = clamped;
            slot.surface->setOffscreenSize(QSize(slot.width + 2 * clamped, slot.height + 2 * clamped));
            if (index > 0) {
                channel.emitEvent({
                    {"type", "widgetPadding"},
                    {"index", index - 1},
                    {"renderPadding", clamped},
                });
            }
        }
        slot.surface->post({{"type", "viewport"}, {"version", 1}, {"renderPadding", slot.renderPadding}});

        if (prepareAllReady && !prepareSettleDone) {
            prepareSettleTimer.start(prepareSettleMs);
        }
    }

    void checkPrepareCompletion()
    {
        if (terminated || renderingActive || !prepareAllReady || !prepareSettleDone) return;
        const bool allLoaded = std::all_of(surfaces.begin(), surfaces.end(), [](const SurfaceSlot& s) {
            return s.ready && (s.loaded || (s.surface && s.surface->isLoaded())) && s.fontsSettled;
        });
        if (!allLoaded) return;

        prepareResourceTimer.stop();
        prepareSettleTimer.stop();
        prepareCompleted = true;
        maybeStartRendering();
    }

    void onPrepareResourceTimeout()
    {
        if (terminated || renderingActive) return;
        for (auto& slot : surfaces) {
            if (!slot.loaded || !slot.fontsSettled) {
                channel.emitEvent({
                    {"type", "warning"},
                    {"message", "Non-fatal page resource load timed out for '" + slot.id
                                + "'; skipping remaining subresources and continuing render"},
                });
                if (slot.surface) slot.surface->stopLoading();
                slot.loaded = true;
                slot.fontsSettled = true;
            }
        }
        prepareSettleTimer.stop();
        prepareSettleDone = true;
        prepareCompleted = true;
        maybeStartRendering();
    }

    void maybeStartRendering()
    {
        if (terminated || renderingActive || !prepareCompleted) return;
        if (manifest.waitForStart && !startCommandReceived) return;
        startRendering();
    }

    void startRendering()
    {
        if (terminated) return;
        if (cancelRequested.load(std::memory_order_acquire)) {
            requestCancel();
            return;
        }
        if (slice.frames.empty()) {
            fail("Missing offline analysis frames");
            return;
        }
        if (manifest.outputStartFrame < slice.startFrame || manifest.endFrame > slice.endFrame
            || manifest.outputStartFrame >= manifest.endFrame) {
            fail("Invalid worker output slice boundaries");
            return;
        }
        if (surfaces.empty() || !surfaces.front().surface) {
            fail("Wallpaper offscreen surface is unavailable");
            return;
        }

        const std::uint64_t totalOutputFrames = manifest.endFrame - manifest.outputStartFrame;
        const QImage probeImage = surfaces.front().surface->captureImage(QSize(manifest.width, manifest.height));
        useRgbaPixels = !probeImage.isNull() && isRgbaImageFormat(probeImage.format());
        targetImageFormat = useRgbaPixels ? QImage::Format_RGBA8888_Premultiplied : QImage::Format_ARGB32_Premultiplied;

        FfmpegMuxer::Config muxConfig;
        muxConfig.ffmpegPath = manifest.ffmpegPath;
        muxConfig.audioPath = manifest.audioPath;
        muxConfig.outputPath = manifest.outputPath;
        muxConfig.tempPath = manifest.tempPath;
        muxConfig.overwrite = manifest.overwrite;
        muxConfig.width = manifest.width;
        muxConfig.height = manifest.height;
        muxConfig.fps = manifest.fps;
        muxConfig.clipStartSeconds = slice.header.clipStartSeconds;
        muxConfig.clipDurationSeconds = static_cast<double>(totalOutputFrames) / manifest.fps;
        muxConfig.pixelFormat = useRgbaPixels ? "rgba" : "bgra";
        muxConfig.framePoolSlots = manifest.framePoolSlots;
        muxConfig.videoOnly = manifest.videoOnly;
        muxConfig.videoThreads = manifest.videoThreads;
        muxConfig.preselectedEncoder = manifest.preselectedEncoder;

        outputDurationSeconds = muxConfig.clipDurationSeconds;

        std::string muxError;
        if (!muxer.start(muxConfig, muxError)) {
            fail(muxError);
            return;
        }

        const auto activeEncoder = muxer.encoderInfo();
        channel.emitEvent({
            {"type", "encoder"},
            {"videoEncoder", activeEncoder.videoEncoder},
            {"videoPreset", activeEncoder.videoPreset},
            {"hardwareAccelerated", activeEncoder.hardwareAccelerated},
            {"framePoolSlots", muxer.poolSlotCount()},
            {"pixelFormat", muxConfig.pixelFormat},
        });
        channel.emitEvent({
            {"type", "stage"},
            {"stage", "rendering"},
            {"stageProgress", 0.0},
            {"currentFrame", 0},
            {"totalFrames", totalOutputFrames},
        });

        renderingActive = true;
        inflightLocalIdx = 0;
        frameReadyForCapture = false;
        currentFrameIsWarmup = false;
        prevFrameTimestamp = slice.startFrame > 0
            ? static_cast<double>(slice.startFrame - 1) / manifest.fps
            : 0.0;
        lastSampleCapturedMs = -10000;
        lastProgressEmitMs = -10000;
        emittedRepresentativeSample = false;

        dispatchFrame(0);
    }

    void dispatchFrame(std::uint64_t localIdx)
    {
        if (terminated || !renderingActive) return;
        if (cancelRequested.load(std::memory_order_acquire)) {
            requestCancel();
            return;
        }
        if (muxer.hasFailed()) {
            fail(muxer.error());
            return;
        }
        if (localIdx >= slice.frames.size()) {
            enterMuxing();
            return;
        }

        const std::uint64_t globalFrameIdx = slice.startFrame + localIdx;
        const bool isWarmup = globalFrameIdx < manifest.outputStartFrame;
        currentFrameIsWarmup = isWarmup;

        for (auto& slot : surfaces) {
            slot.frameAcked = false;
            slot.swapObserved = isWarmup;
            if (!slot.surface || slot.surface->hasFailed()) {
                fail("Offscreen surface '" + slot.id + "' became unavailable during rendering");
                return;
            }
            if (!isWarmup) {
                slot.surface->ensureFrameSwapAttached();
                slot.surface->beginOfflineFrame();
                slot.swapSeqAtDispatch = slot.surface->frameSwapCount();
                slot.swapSeqAtFrameDone = 0;
            }
        }

        const double frameTimestamp = static_cast<double>(globalFrameIdx) / manifest.fps;
        const double frameDelta = globalFrameIdx == 0 ? 0.0 : std::max(0.0, frameTimestamp - prevFrameTimestamp);
        prevFrameTimestamp = frameTimestamp;

        const auto& rec = slice.frames[static_cast<std::size_t>(localIdx)];
        const float* bands = slice.bandsFor(static_cast<std::size_t>(localIdx));
        muse::offline::formatAudioFrameJson(rec, bands, escapedSourceJson, manifest.audioSource, audioPayload);
        if (manifest.track.present) {
            muse::offline::formatMediaPositionJson(rec.timestampSeconds, slice.header.totalDurationSeconds, positionPayload);
        }

        for (auto& slot : surfaces) {
            slot.surface->postJson(audioPayload);
            if (manifest.track.present && slot.mediaCapable) {
                slot.surface->postJson(positionPayload);
            }
            slot.surface->sendOfflineFrame(globalFrameIdx, frameTimestamp, frameDelta, isWarmup);
        }

        frameWatchdogTimer.disconnect();
        connect(&frameWatchdogTimer, &QTimer::timeout, this, [this, globalFrameIdx, isWarmup] {
            if (terminated || !renderingActive) return;
            std::string stalled;
            for (const auto& slot : surfaces) {
                if (!slot.frameAcked || (!isWarmup && !slot.swapObserved)) {
                    if (!stalled.empty()) stalled += ", ";
                    stalled += slot.id + (slot.frameAcked ? " (swap)" : " (frameDone)");
                }
            }
            fail(std::string("Timed out waiting for offline ")
                 + (isWarmup ? "warmup " : "")
                 + "frame " + std::to_string(globalFrameIdx) + " from: " + stalled);
        });
        const bool isFirstOutput = !isWarmup && (globalFrameIdx == manifest.outputStartFrame);
        frameWatchdogTimer.start((localIdx == 0 || isFirstOutput) ? firstFrameTimeoutMs : subsequentFrameTimeoutMs);
    }

    void handleSurfaceFrameDone(std::size_t index, std::uint64_t frameIndex)
    {
        if (terminated || !renderingActive || frameReadyForCapture || index >= surfaces.size()) return;
        const std::uint64_t expectedGlobal = slice.startFrame + inflightLocalIdx;
        if (frameIndex != expectedGlobal) return;

        auto& slot = surfaces[index];
        if (slot.frameAcked || !slot.surface) return;
        slot.frameAcked = true;
        if (currentFrameIsWarmup) {
            const bool allAcked = std::all_of(surfaces.begin(), surfaces.end(), [](const SurfaceSlot& s) {
                return s.frameAcked;
            });
            if (allAcked) {
                frameWatchdogTimer.stop();
                ++inflightLocalIdx;
                dispatchFrame(inflightLocalIdx);
            }
            return;
        }
        slot.swapSeqAtFrameDone = slot.surface->frameSwapCount();
        slot.surface->armFrameCapture();
        tryStartCapture();
    }

    void handleSurfaceFrameSwapped(std::size_t index, std::uint64_t swapSeq)
    {
        if (terminated || !renderingActive || currentFrameIsWarmup || frameReadyForCapture || index >= surfaces.size()) return;
        auto& slot = surfaces[index];
        if (slot.frameAcked && swapSeq > slot.swapSeqAtFrameDone) {
            slot.swapObserved = true;
        }
        tryStartCapture();
    }

    void tryStartCapture()
    {
        if (terminated || !renderingActive || currentFrameIsWarmup || frameReadyForCapture) return;
        const bool allReady = std::all_of(surfaces.begin(), surfaces.end(), [](const SurfaceSlot& s) {
            return s.frameAcked && s.swapObserved;
        });
        if (!allReady) return;

        frameWatchdogTimer.stop();
        frameReadyForCapture = true;
        captureAndPipelineFrame();
    }

    void captureAndPipelineFrame()
    {
        if (terminated || !renderingActive || !frameReadyForCapture) return;
        if (cancelRequested.load(std::memory_order_acquire)) {
            requestCancel();
            return;
        }
        if (surfaces.empty() || !surfaces.front().surface) {
            fail("Wallpaper offscreen surface is unavailable");
            return;
        }

        FfmpegMuxer::FrameBuffer frameSlot;
        std::string acquireError;
        const auto acquireStatus = muxer.tryAcquireFrameBuffer(frameSlot, acquireError);
        if (acquireStatus == FfmpegMuxer::AcquireStatus::Failed) {
            fail(acquireError);
            return;
        }
        if (acquireStatus == FfmpegMuxer::AcquireStatus::PoolExhausted) {
            QTimer::singleShot(poolRetryDelayMs, this, [this] { captureAndPipelineFrame(); });
            return;
        }

        const std::uint64_t capturedLocalIdx = inflightLocalIdx;
        const std::uint64_t capturedGlobalIdx = slice.startFrame + capturedLocalIdx;
        const int targetW = manifest.width;
        const int targetH = manifest.height;

        QImage wallpaperImage = surfaces.front().surface->captureImage(QSize(targetW, targetH));
        if (wallpaperImage.isNull() || wallpaperImage.width() != targetW || wallpaperImage.height() != targetH) {
            muxer.releaseFrameBuffer(std::move(frameSlot));
            fail("Failed to capture offscreen wallpaper frame " + std::to_string(capturedGlobalIdx));
            return;
        }

        std::vector<QImage> widgetImages;
        if (surfaces.size() > 1) {
            widgetImages.reserve(surfaces.size() - 1);
            for (std::size_t i = 1; i < surfaces.size(); ++i) {
                const auto& slot = surfaces[i];
                if (!slot.surface) {
                    widgetImages.emplace_back();
                    continue;
                }
                const QSize widgetSurfaceSize(slot.width + 2 * slot.renderPadding, slot.height + 2 * slot.renderPadding);
                QImage widgetImage = slot.surface->captureImage(widgetSurfaceSize);
                if (widgetImage.isNull()) {
                    muxer.releaseFrameBuffer(std::move(frameSlot));
                    fail("Failed to capture offscreen widget '" + slot.id + "' at frame " + std::to_string(capturedGlobalIdx));
                    return;
                }
                widgetImages.push_back(std::move(widgetImage));
            }
        }

        const bool hasNextFrame = capturedLocalIdx + 1 < slice.frames.size();
        if (hasNextFrame) {
            inflightLocalIdx = capturedLocalIdx + 1;
            frameReadyForCapture = false;
            dispatchFrame(inflightLocalIdx);
            if (terminated) {
                muxer.releaseFrameBuffer(std::move(frameSlot));
                return;
            }
        }

        const bool formatMatches = useRgbaPixels
            ? isRgbaImageFormat(wallpaperImage.format())
            : isBgraImageFormat(wallpaperImage.format());
        if (!formatMatches) {
            wallpaperImage = wallpaperImage.convertToFormat(targetImageFormat);
        }

        const std::size_t rowBytes = static_cast<std::size_t>(targetW) * 4u;
        const std::size_t totalBytes = rowBytes * static_cast<std::size_t>(targetH);
        if (frameSlot.size() != totalBytes) {
            muxer.releaseFrameBuffer(std::move(frameSlot));
            fail("Allocated frame buffer size does not match target frame dimensions");
            return;
        }

        if (static_cast<std::size_t>(wallpaperImage.bytesPerLine()) == rowBytes) {
            std::memcpy(frameSlot.data(), wallpaperImage.constBits(), totalBytes);
        } else {
            for (int row = 0; row < targetH; ++row) {
                std::memcpy(frameSlot.data() + static_cast<std::size_t>(row) * rowBytes,
                            wallpaperImage.constScanLine(row), rowBytes);
            }
        }

        if (surfaces.size() > 1) {
            QImage compositeView(frameSlot.data(), targetW, targetH,
                                 static_cast<qsizetype>(rowBytes), targetImageFormat);
            compositeView.setDevicePixelRatio(1.0);
            QPainter painter(&compositeView);
            painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
            for (std::size_t i = 1; i < surfaces.size(); ++i) {
                const auto& slot = surfaces[i];
                const auto& widgetImage = widgetImages[i - 1];
                if (widgetImage.isNull()) continue;
                const QSize widgetSurfaceSize(slot.width + 2 * slot.renderPadding, slot.height + 2 * slot.renderPadding);
                const QRect destRect(slot.x - slot.renderPadding, slot.y - slot.renderPadding,
                                     widgetSurfaceSize.width(), widgetSurfaceSize.height());
                painter.drawImage(destRect, widgetImage);
            }
            painter.end();
        }

        const qint64 nowMs = wallClock.elapsed();
        const std::uint64_t outputIdx = capturedGlobalIdx >= manifest.outputStartFrame
            ? (capturedGlobalIdx - manifest.outputStartFrame) : 0;
        const std::uint64_t totalOutputFrames = manifest.endFrame > manifest.outputStartFrame
            ? (manifest.endFrame - manifest.outputStartFrame) : 1;
        const bool isFirstFrame = outputIdx == 0;
        const bool isLastFrame = !hasNextFrame;
        const bool isRepresentativeTarget = manifest.ownsRepresentative
            && capturedGlobalIdx == manifest.representativeFrame;
        const bool shouldSample = isFirstFrame || isLastFrame || isRepresentativeTarget
            || (nowMs - lastSampleCapturedMs >= sampleIntervalMs);
        if (shouldSample && capturedLocalIdx < slice.frames.size()) {
            lastSampleCapturedMs = nowMs;
            const auto& rec = slice.frames[static_cast<std::size_t>(capturedLocalIdx)];
            QImage sampleView(frameSlot.data(), targetW, targetH,
                              static_cast<qsizetype>(rowBytes), targetImageFormat);
            sampleView.setDevicePixelRatio(1.0);
            SampleEncoder::Task sampleTask;
            sampleTask.emitLatest = true;
            sampleTask.emitRepresentative = isRepresentativeTarget
                || (manifest.ownsRepresentative && !emittedRepresentativeSample);
            if (isRepresentativeTarget) emittedRepresentativeSample = true;
            else if (sampleTask.emitRepresentative) emittedRepresentativeSample = true;
            sampleTask.frameIndex = capturedGlobalIdx;
            sampleTask.timestampSeconds = rec.timestampSeconds;
            sampleTask.energy = rec.meanEnergy;
            sampleTask.image = sampleView.copy();
            sampleEncoder.enqueue(std::move(sampleTask));
        }

        std::string pushError;
        const auto pushStatus = muxer.submitFrameBuffer(std::move(frameSlot), pushError);
        if (pushStatus != FfmpegMuxer::PushStatus::Enqueued) {
            fail(pushError.empty() ? "Failed to enqueue video frame for ffmpeg" : pushError);
            return;
        }

        const std::uint64_t completedFrames = outputIdx + 1;
        if (isLastFrame || isFirstFrame || (nowMs - lastProgressEmitMs >= progressEmitIntervalMs)) {
            lastProgressEmitMs = nowMs;
            channel.emitEvent({
                {"type", "progress"},
                {"stage", "rendering"},
                {"currentFrame", completedFrames},
                {"totalFrames", totalOutputFrames},
                {"stageProgress", static_cast<double>(completedFrames) / static_cast<double>(totalOutputFrames)},
            });
        }

        if (!hasNextFrame) {
            enterMuxing();
        }
    }

    void enterMuxing()
    {
        if (terminated) return;
        renderingActive = false;
        frameReadyForCapture = false;
        cachedDiagnostics = collectSurfaceDiagnostics();
        teardownSurfaces();

        channel.emitEvent({
            {"type", "stage"},
            {"stage", "muxing"},
            {"stageProgress", 0.0},
            {"diagnostics", cachedDiagnostics},
        });

        muxer.finishInput();
        muxPollTimer.disconnect();
        connect(&muxPollTimer, &QTimer::timeout, this, [this] { pollMuxer(); });
        muxPollTimer.start();
    }

    void pollMuxer()
    {
        if (terminated) {
            muxPollTimer.stop();
            return;
        }
        if (cancelRequested.load(std::memory_order_acquire)) {
            muxPollTimer.stop();
            requestCancel();
            return;
        }
        if (!muxer.isFinished()) {
            muxProgress = std::min(0.95, muxProgress + 0.05);
            channel.emitEvent({
                {"type", "stage"},
                {"stage", "muxing"},
                {"stageProgress", muxProgress},
            });
            return;
        }

        muxPollTimer.stop();
        sampleEncoder.stopAndJoin(true);

        if (muxer.succeeded()) {
            terminated = true;
            channel.emitEvent({
                {"type", "completed"},
                {"outputFileSize", muxer.outputFileSize()},
                {"outputDurationSeconds", outputDurationSeconds},
                {"ffmpegStderr", muxer.stderrText()},
                {"diagnostics", cachedDiagnostics},
            });
            QCoreApplication::exit(0);
            return;
        }

        fail(muxer.error().empty() ? "FFmpeg muxing failed" : muxer.error());
    }

    Json collectSurfaceDiagnostics()
    {
        Json diag = Json::object();
        Json widgetsDiag = Json::array();
        for (auto& slot : surfaces) {
            if (slot.surface) {
                slot.lastDiagnostics = slot.surface->diagnostics();
            }
            if (slot.isWallpaper) {
                diag["wallpaper"] = slot.lastDiagnostics;
            } else {
                widgetsDiag.push_back({{"id", slot.id}, {"page", slot.lastDiagnostics}});
            }
        }
        if (!widgetsDiag.empty()) diag["widgets"] = std::move(widgetsDiag);
        return diag;
    }

    void teardownSurfaces()
    {
        prepareStartupTimer.stop();
        prepareResourceTimer.stop();
        prepareSettleTimer.stop();
        frameWatchdogTimer.stop();
        for (auto& slot : surfaces) {
            if (slot.surface) {
                slot.surface->retire();
                slot.surface->hide();
                slot.surface->deleteLater();
                slot.surface = nullptr;
            }
        }
        surfaces.clear();
    }

    void fail(const std::string& message)
    {
        if (terminated) return;
        terminated = true;
        renderingActive = false;

        muxPollTimer.stop();
        const Json diag = cachedDiagnostics.is_object() && !cachedDiagnostics.empty()
            ? cachedDiagnostics : collectSurfaceDiagnostics();
        teardownSurfaces();
        sampleEncoder.stopAndJoin(false);
        const std::string stderrText = muxer.stderrText();
        muxer.cancelAndCleanup();

        channel.emitEvent({
            {"type", "failed"},
            {"error", message},
            {"ffmpegStderr", stderrText},
            {"diagnostics", diag},
        });
        QCoreApplication::exit(1);
    }

    WorkerManifest manifest;
    muse::offline::AnalysisSlice slice;
    ProtocolChannel& channel;
    SampleEncoder sampleEncoder;
    QElapsedTimer wallClock;

    std::vector<SurfaceSlot> surfaces;
    FfmpegMuxer muxer;

    std::atomic<bool> cancelRequested{false};
    bool terminated = false;
    bool prepareAllReady = false;
    bool prepareFontsProbed = false;
    bool prepareSettleDone = false;
    bool prepareCompleted = false;
    bool startCommandReceived = false;
    bool renderingActive = false;
    bool currentFrameIsWarmup = false;
    bool frameReadyForCapture = false;
    bool useRgbaPixels = false;
    bool emittedRepresentativeSample = false;
    QImage::Format targetImageFormat = QImage::Format_ARGB32_Premultiplied;

    std::uint64_t inflightLocalIdx = 0;
    double prevFrameTimestamp = 0.0;
    double outputDurationSeconds = 0.0;
    double muxProgress = 0.0;
    qint64 lastSampleCapturedMs = -10000;
    qint64 lastProgressEmitMs = -10000;

    std::string escapedSourceJson;
    std::string audioPayload;
    std::string positionPayload;
    Json cachedDiagnostics = Json::object();

    QTimer prepareStartupTimer;
    QTimer prepareResourceTimer;
    QTimer prepareSettleTimer;
    QTimer frameWatchdogTimer;
    QTimer muxPollTimer;
};

} // namespace

int runOfflineRenderWorker(const QString& manifestPath)
{
#ifdef _WIN32
    struct ScopedHighResTimer {
        bool active = false;
        ScopedHighResTimer() : active(timeBeginPeriod(1) == TIMERR_NOERROR) {}
        ~ScopedHighResTimer() { if (active) timeEndPeriod(1); }
    } highResTimer;
#endif
    ProtocolChannel channel;

    WorkerManifest manifest;
    std::string error;
    if (!parseManifest(manifestPath, manifest, error)) {
        channel.emitEvent({{"type", "failed"}, {"error", error}});
        return 1;
    }

    muse::offline::AnalysisSlice slice;
    if (!manifest.waitForStart) {
        if (!muse::offline::readAnalysisSlice(manifest.analysisPath, manifest.warmupStartFrame,
                                              manifest.endFrame, slice, error)) {
            channel.emitEvent({{"type", "failed"}, {"error", error}});
            return 1;
        }
        if (slice.frames.empty()) {
            channel.emitEvent({{"type", "failed"}, {"error", "Offline analysis slice contains zero frames"}});
            return 1;
        }
    }

    RenderWorkerSession session(std::move(manifest), std::move(slice), channel);
    channel.startCommandWatcher(
        [sessionPtr = QPointer<RenderWorkerSession>(&session)] {
            if (sessionPtr) {
                QMetaObject::invokeMethod(sessionPtr, [sessionPtr] {
                    if (sessionPtr) sessionPtr->requestCancel();
                }, Qt::QueuedConnection);
            }
        },
        [sessionPtr = QPointer<RenderWorkerSession>(&session)](const Json& cmd) {
            if (sessionPtr) {
                QMetaObject::invokeMethod(sessionPtr, [sessionPtr, cmd] {
                    if (sessionPtr) sessionPtr->applyStartCommand(cmd);
                }, Qt::QueuedConnection);
            }
        });

    QTimer::singleShot(0, &session, [&session] { session.start(); });
    const int exitCode = QCoreApplication::exec();
    channel.stopCancelWatcher();
    return exitCode;
}
