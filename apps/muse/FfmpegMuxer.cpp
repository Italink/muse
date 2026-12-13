#include "FfmpegMuxer.h"
#include "Paths.h"

#include <QFileInfo>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <locale>
#include <sstream>
#include <unordered_map>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace {

constexpr std::size_t maxStderrBytes = 16384;
constexpr std::size_t pipeWriteChunkBytes = 4 * 1024 * 1024;
constexpr std::size_t maxPoolTotalBytes = 512 * 1024 * 1024;
constexpr int nvencMinDimension = 256;
constexpr int nvencMaxDimension = 4096;
constexpr int nvencProbeWidth = 256;
constexpr int nvencProbeHeight = 144;
#ifdef _WIN32
constexpr DWORD stdinPipeBufferBytes = 16 * 1024 * 1024;
constexpr DWORD nvencProbeTimeoutMs = 3000;
#endif

FfmpegMuxer::EncoderInfo softwareEncoderInfo()
{
    return {"libx264", "fast", false};
}

FfmpegMuxer::EncoderInfo nvencEncoderInfo()
{
    return {"h264_nvenc", "p4", true};
}

bool isHwEncoderDisabledByEnv()
{
    const QString value = qEnvironmentVariable("MUSE_FFMPEG_DISABLE_HWENC").trimmed().toLower();
    return value == QStringLiteral("1")
        || value == QStringLiteral("true")
        || value == QStringLiteral("yes")
        || value == QStringLiteral("on");
}

std::wstring buildProbeCacheKey(const std::filesystem::path& ffmpegPath)
{
    std::error_code ec;
    const auto canonical = std::filesystem::weakly_canonical(ffmpegPath, ec);
    const std::wstring pathKey = (ec ? ffmpegPath : canonical).wstring();
    const auto fileSize = std::filesystem::file_size(ffmpegPath, ec);
    const std::uint64_t sizeVal = ec ? 0 : static_cast<std::uint64_t>(fileSize);
    ec.clear();
    const auto mtime = std::filesystem::last_write_time(ffmpegPath, ec);
    const auto mtimeTicks = ec ? 0LL : static_cast<long long>(mtime.time_since_epoch().count());
    return pathKey + L"|" + std::to_wstring(sizeVal) + L"|" + std::to_wstring(mtimeTicks);
}

#ifdef _WIN32
void appendVideoEncoderArgs(std::vector<std::wstring>& args,
                            const FfmpegMuxer::EncoderInfo& encoder,
                            int videoThreads = 0)
{
    if (encoder.videoEncoder == "h264_nvenc") {
        args.push_back(L"-c:v");
        args.push_back(L"h264_nvenc");
        args.push_back(L"-preset");
        args.push_back(L"p4");
        args.push_back(L"-rc");
        args.push_back(L"vbr");
        args.push_back(L"-cq");
        args.push_back(L"24");
        args.push_back(L"-b:v");
        args.push_back(L"0");
        args.push_back(L"-pix_fmt");
        args.push_back(L"yuv420p");
        return;
    }

    args.push_back(L"-c:v");
    args.push_back(L"libx264");
    args.push_back(L"-preset");
    args.push_back(L"fast");
    args.push_back(L"-crf");
    args.push_back(L"18");
    if (videoThreads > 0) {
        args.push_back(L"-threads");
        args.push_back(std::to_wstring(videoThreads));
    }
    args.push_back(L"-pix_fmt");
    args.push_back(L"yuv420p");
}

std::string escapeConcatPath(const std::string& raw)
{
    std::string escaped;
    escaped.reserve(raw.size() + 8);
    for (char ch : raw) {
        if (ch == '\\') {
            escaped.push_back('/');
        } else if (ch == '\'') {
            escaped.append("'\\''");
        } else {
            escaped.push_back(ch);
        }
    }
    return escaped;
}
#endif

std::string formatDecimal(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    const double rounded = std::round(value);
    if (std::abs(value - rounded) < 1e-6) {
        stream << static_cast<std::int64_t>(rounded);
    } else {
        stream << std::fixed << std::setprecision(6) << value;
        auto text = stream.str();
        while (!text.empty() && text.back() == '0') text.pop_back();
        if (!text.empty() && text.back() == '.') text.pop_back();
        return text;
    }
    return stream.str();
}

std::string formatFixed6(double value)
{
    std::ostringstream stream;
    stream.imbue(std::locale::classic());
    stream << std::fixed << std::setprecision(6) << std::max(0.0, value);
    return stream.str();
}

bool isRegularExecutable(const std::filesystem::path& path)
{
    std::error_code ec;
    return !path.empty() && std::filesystem::is_regular_file(path, ec) && !ec;
}

#ifdef _WIN32
std::wstring quoteWindowsArg(const std::wstring& arg)
{
    if (arg.empty()) return L"\"\"";
    const bool needsQuotes = arg.find_first_of(L" \t\n\v\"") != std::wstring::npos;
    if (!needsQuotes) return arg;
    std::wstring quoted;
    quoted.push_back(L'"');
    for (std::size_t i = 0; i < arg.size();) {
        std::size_t backslashes = 0;
        while (i < arg.size() && arg[i] == L'\\') {
            ++backslashes;
            ++i;
        }
        if (i == arg.size()) {
            quoted.append(backslashes * 2, L'\\');
            break;
        }
        if (arg[i] == L'"') {
            quoted.append(backslashes * 2 + 1, L'\\');
            quoted.push_back(L'"');
        } else {
            quoted.append(backslashes, L'\\');
            quoted.push_back(arg[i]);
        }
        ++i;
    }
    quoted.push_back(L'"');
    return quoted;
}

std::wstring buildCommandLine(const std::vector<std::wstring>& args)
{
    std::wstring line;
    for (std::size_t i = 0; i < args.size(); ++i) {
        if (i > 0) line.push_back(L' ');
        line += quoteWindowsArg(args[i]);
    }
    return line;
}

std::string win32ErrorString(DWORD code)
{
    LPWSTR buffer = nullptr;
    const DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS;
    const DWORD length = FormatMessageW(flags, nullptr, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                                        reinterpret_cast<LPWSTR>(&buffer), 0, nullptr);
    std::string message;
    if (length > 0 && buffer) {
        message = QString::fromWCharArray(buffer, static_cast<int>(length)).trimmed().toStdString();
        LocalFree(buffer);
    }
    if (message.empty()) message = "Win32 error " + std::to_string(code);
    return message;
}

bool probeH264Nvenc(const std::filesystem::path& ffmpegPath)
{
    if (!isRegularExecutable(ffmpegPath)) return false;

    const std::size_t probeFrameBytes = static_cast<std::size_t>(nvencProbeWidth)
        * static_cast<std::size_t>(nvencProbeHeight) * 4u;

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdinRead = nullptr;
    HANDLE stdinWrite = nullptr;
    if (!CreatePipe(&stdinRead, &stdinWrite, &sa, static_cast<DWORD>(probeFrameBytes + 64 * 1024))) {
        return false;
    }
    SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulOut = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nulOut == INVALID_HANDLE_VALUE) {
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        return false;
    }

    std::vector<std::wstring> args = {
        ffmpegPath.wstring(),
        L"-hide_banner",
        L"-loglevel", L"error",
        L"-f", L"rawvideo",
        L"-pixel_format", L"bgra",
        L"-video_size", std::to_wstring(nvencProbeWidth) + L"x" + std::to_wstring(nvencProbeHeight),
        L"-framerate", L"60",
        L"-i", L"pipe:0",
        L"-frames:v", L"1",
    };
    appendVideoEncoderArgs(args, nvencEncoderInfo());
    args.push_back(L"-f");
    args.push_back(L"null");
    args.push_back(L"-");

    std::wstring cmdLine = buildCommandLine(args);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = stdinRead;
    si.hStdOutput = nulOut;
    si.hStdError = nulOut;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        ffmpegPath.wstring().c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(stdinRead);
    CloseHandle(nulOut);

    if (!created) {
        CloseHandle(stdinWrite);
        return false;
    }

    CloseHandle(pi.hThread);

    std::vector<std::uint8_t> blankFrame(probeFrameBytes, 0);
    const std::uint8_t* ptr = blankFrame.data();
    std::size_t remaining = blankFrame.size();
    while (remaining > 0) {
        DWORD written = 0;
        if (!WriteFile(stdinWrite, ptr, static_cast<DWORD>(remaining), &written, nullptr) || written == 0) {
            break;
        }
        ptr += written;
        remaining -= written;
    }
    CloseHandle(stdinWrite);

    bool supported = false;
    const DWORD waitResult = WaitForSingleObject(pi.hProcess, nvencProbeTimeoutMs);
    if (waitResult == WAIT_OBJECT_0) {
        DWORD exitCode = 1;
        if (GetExitCodeProcess(pi.hProcess, &exitCode) && exitCode == 0) {
            supported = true;
        }
    } else {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 500);
    }

    CloseHandle(pi.hProcess);
    return supported;
}
#endif

} // namespace

FfmpegMuxer::~FfmpegMuxer()
{
    cancelAndCleanup();
}

std::optional<std::filesystem::path> FfmpegMuxer::findFfmpeg(const std::filesystem::path& appDirectory,
                                                             std::string* errorOut)
{
#ifdef _WIN32
    constexpr auto exeName = "ffmpeg.exe";
#else
    constexpr auto exeName = "ffmpeg";
#endif
    const std::filesystem::path bundledDirect = appDirectory / exeName;
    if (isRegularExecutable(bundledDirect)) return std::filesystem::absolute(bundledDirect);

    const std::filesystem::path bundledTools = appDirectory / "tools" / exeName;
    if (isRegularExecutable(bundledTools)) return std::filesystem::absolute(bundledTools);

    const QString envValue = qEnvironmentVariable("MUSE_FFMPEG_PATH").trimmed();
    if (!envValue.isEmpty()) {
        std::filesystem::path candidate = nativePath(envValue);
        std::error_code ec;
        if (std::filesystem::is_directory(candidate, ec) && !ec) {
            candidate /= exeName;
        }
        if (isRegularExecutable(candidate)) return std::filesystem::absolute(candidate);
        if (errorOut) {
            *errorOut = "MUSE_FFMPEG_PATH does not point to a valid ffmpeg executable: " + envValue.toStdString();
        }
        return std::nullopt;
    }

    const QString fromPath = QStandardPaths::findExecutable(QStringLiteral("ffmpeg"));
    if (!fromPath.isEmpty()) {
        const auto candidate = nativePath(fromPath);
        if (isRegularExecutable(candidate)) return std::filesystem::absolute(candidate);
    }

    if (errorOut) {
        *errorOut = "Local ffmpeg executable not found (checked <appDir>/ffmpeg.exe, <appDir>/tools/ffmpeg.exe, "
                    "MUSE_FFMPEG_PATH, and system PATH). Offline rendering requires local ffmpeg with no fallback encoder.";
    }
    return std::nullopt;
}

FfmpegMuxer::EncoderInfo FfmpegMuxer::selectVideoEncoder(const std::filesystem::path& ffmpegPath,
                                                         int width,
                                                         int height)
{
    if (isHwEncoderDisabledByEnv()) {
        return softwareEncoderInfo();
    }
    if (width < nvencMinDimension || height < nvencMinDimension
        || width > nvencMaxDimension || height > nvencMaxDimension) {
        return softwareEncoderInfo();
    }
#ifdef _WIN32
    static std::mutex cacheMutex;
    static std::unordered_map<std::wstring, bool> nvencSupportCache;

    const std::wstring cacheKey = buildProbeCacheKey(ffmpegPath);
    {
        std::lock_guard lock(cacheMutex);
        const auto it = nvencSupportCache.find(cacheKey);
        if (it != nvencSupportCache.end()) {
            return it->second ? nvencEncoderInfo() : softwareEncoderInfo();
        }
    }

    const bool nvencSupported = probeH264Nvenc(ffmpegPath);
    {
        std::lock_guard lock(cacheMutex);
        nvencSupportCache[cacheKey] = nvencSupported;
    }
    return nvencSupported ? nvencEncoderInfo() : softwareEncoderInfo();
#else
    (void)ffmpegPath;
    return softwareEncoderInfo();
#endif
}

bool FfmpegMuxer::start(const Config& nextConfig, std::string& error)
{
    cancelAndCleanup();

    config = nextConfig;
    {
        std::lock_guard lock(mutex);
        freeSlots.clear();
        readySlots.clear();
        frameBytesPerSlot = 0;
        allocatedSlotCount = 0;
        activeEncoder = {};
        started = false;
        inputFinished = false;
        muxing = false;
        finished = false;
        ok = false;
        failed = false;
        errorText.clear();
        stderrBuffer.clear();
        committedSize = 0;
    }
    cancelled.store(false, std::memory_order_release);

    if (config.width <= 0 || config.height <= 0 || (config.width % 2) != 0 || (config.height % 2) != 0) {
        error = "Output width and height must be positive even integers";
        return false;
    }
    if (!std::isfinite(config.fps) || config.fps <= 0.0) {
        error = "Output FPS must be a positive finite number";
        return false;
    }
    if (!isRegularExecutable(config.ffmpegPath)) {
        error = "Configured ffmpeg executable is missing or unreadable";
        return false;
    }
    if (config.pixelFormat.empty()) {
        config.pixelFormat = "bgra";
    }
    if (config.pixelFormat != "bgra" && config.pixelFormat != "rgba") {
        error = "Unsupported raw video pixel format for ffmpeg muxer: " + config.pixelFormat;
        return false;
    }

    const std::size_t frameBytes = static_cast<std::size_t>(config.width)
        * static_cast<std::size_t>(config.height) * 4u;
    const std::size_t requestedSlots = std::clamp<std::size_t>(
        config.framePoolSlots == 0 ? defaultFramePoolSlots : config.framePoolSlots,
        2,
        maxFramePoolSlots);
    const std::size_t memoryCapSlots = std::max<std::size_t>(2, maxPoolTotalBytes / std::max<std::size_t>(1, frameBytes));
    const std::size_t slotCount = std::min(requestedSlots, memoryCapSlots);

    const EncoderInfo selectedEncoder =
        (config.preselectedEncoder && !config.preselectedEncoder->videoEncoder.empty())
        ? *config.preselectedEncoder
        : selectVideoEncoder(config.ffmpegPath, config.width, config.height);

    std::deque<FrameBuffer> initialPool;
    try {
        for (std::size_t i = 0; i < slotCount; ++i) {
            FrameBuffer slot;
            slot.bytes.resize(frameBytes);
            slot.sizeBytes = frameBytes;
            initialPool.push_back(std::move(slot));
        }
    } catch (const std::bad_alloc&) {
        error = "Failed to preallocate frame buffer pool for ffmpeg muxer";
        return false;
    }

    cleanupTempFile();

#ifdef _WIN32
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdinRead = nullptr, stdinWrite = nullptr;
    HANDLE stderrRead = nullptr, stderrWrite = nullptr;
    if (!CreatePipe(&stdinRead, &stdinWrite, &sa, stdinPipeBufferBytes)) {
        error = "Failed to create ffmpeg stdin pipe: " + win32ErrorString(GetLastError());
        return false;
    }
    SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&stderrRead, &stderrWrite, &sa, 64 * 1024)) {
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        error = "Failed to create ffmpeg stderr pipe: " + win32ErrorString(GetLastError());
        return false;
    }
    SetHandleInformation(stderrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulOut = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nulOut == INVALID_HANDLE_VALUE) {
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        CloseHandle(stderrRead);
        CloseHandle(stderrWrite);
        error = "Failed to open NUL device for ffmpeg stdout: " + win32ErrorString(GetLastError());
        return false;
    }

    const std::wstring videoSize = std::to_wstring(config.width) + L"x" + std::to_wstring(config.height);
    const std::string fpsStr = formatDecimal(config.fps);

    std::vector<std::wstring> args = {
        config.ffmpegPath.wstring(),
        L"-y",
        L"-hide_banner",
        L"-loglevel", L"error",
        L"-f", L"rawvideo",
        L"-pixel_format", QString::fromStdString(config.pixelFormat).toStdWString(),
        L"-video_size", videoSize,
        L"-framerate", QString::fromStdString(fpsStr).toStdWString(),
        L"-i", L"pipe:0",
    };
    if (config.videoOnly) {
        args.push_back(L"-map");
        args.push_back(L"0:v:0");
        args.push_back(L"-an");
        appendVideoEncoderArgs(args, selectedEncoder, config.videoThreads);
        args.push_back(L"-f");
        args.push_back(L"mp4");
        args.push_back(config.tempPath.wstring());
    } else {
        const std::string audioFilter = "atrim=start=" + formatFixed6(config.clipStartSeconds)
            + ":duration=" + formatFixed6(config.clipDurationSeconds) + ",asetpts=PTS-STARTPTS";
        args.push_back(L"-i");
        args.push_back(config.audioPath.wstring());
        args.push_back(L"-map");
        args.push_back(L"0:v:0");
        args.push_back(L"-map");
        args.push_back(L"1:a:0");
        args.push_back(L"-af");
        args.push_back(QString::fromStdString(audioFilter).toStdWString());
        appendVideoEncoderArgs(args, selectedEncoder, config.videoThreads);
        args.push_back(L"-c:a");
        args.push_back(L"aac");
        args.push_back(L"-b:a");
        args.push_back(L"192k");
        args.push_back(L"-movflags");
        args.push_back(L"+faststart");
        args.push_back(L"-f");
        args.push_back(L"mp4");
        args.push_back(config.tempPath.wstring());
    }

    std::wstring cmdLine = buildCommandLine(args);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = stdinRead;
    si.hStdOutput = nulOut;
    si.hStdError = stderrWrite;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        config.ffmpegPath.wstring().c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(stdinRead);
    CloseHandle(stderrWrite);
    CloseHandle(nulOut);

    if (!created) {
        const DWORD errCode = GetLastError();
        CloseHandle(stdinWrite);
        CloseHandle(stderrRead);
        error = "Failed to start local ffmpeg process: " + win32ErrorString(errCode);
        return false;
    }

    CloseHandle(pi.hThread);
    {
        std::lock_guard lock(processMutex);
        processHandle = pi.hProcess;
        stdinHandle = stdinWrite;
        stderrHandle = stderrRead;
    }
    {
        std::lock_guard lock(mutex);
        freeSlots = std::move(initialPool);
        readySlots.clear();
        frameBytesPerSlot = frameBytes;
        allocatedSlotCount = slotCount;
        activeEncoder = selectedEncoder;
        started = true;
    }
    writerThread = std::thread(&FfmpegMuxer::workerMain, this);
    return true;
#else
    error = "FfmpegMuxer is only implemented for Windows in this build";
    return false;
#endif
}

FfmpegMuxer::AcquireStatus FfmpegMuxer::tryAcquireFrameBuffer(FrameBuffer& outBuffer, std::string& error)
{
    std::lock_guard lock(mutex);
    if (!started || cancelled.load(std::memory_order_acquire)) {
        error = "FFmpeg muxer is not running";
        return AcquireStatus::Failed;
    }
    if (failed) {
        error = errorText.empty() ? "FFmpeg encoding failed" : errorText;
        return AcquireStatus::Failed;
    }
    if (inputFinished || finished) {
        error = "FFmpeg muxer input is already closed";
        return AcquireStatus::Failed;
    }
    if (freeSlots.empty()) {
        return AcquireStatus::PoolExhausted;
    }
    outBuffer = std::move(freeSlots.front());
    freeSlots.pop_front();
    outBuffer.sizeBytes = frameBytesPerSlot;
    return AcquireStatus::Acquired;
}

FfmpegMuxer::PushStatus FfmpegMuxer::submitFrameBuffer(FrameBuffer&& buffer, std::string& error)
{
    std::lock_guard lock(mutex);
    if (!started || cancelled.load(std::memory_order_acquire)) {
        error = "FFmpeg muxer is not running";
        return PushStatus::Failed;
    }
    if (failed) {
        error = errorText.empty() ? "FFmpeg encoding failed" : errorText;
        return PushStatus::Failed;
    }
    if (inputFinished || finished) {
        error = "FFmpeg muxer input is already closed";
        return PushStatus::Failed;
    }
    if (buffer.sizeBytes != frameBytesPerSlot || buffer.bytes.size() < frameBytesPerSlot) {
        error = "Submitted frame buffer does not match allocated frame size";
        return PushStatus::Failed;
    }
    readySlots.push_back(std::move(buffer));
    queueCv.notify_one();
    return PushStatus::Enqueued;
}

void FfmpegMuxer::releaseFrameBuffer(FrameBuffer&& buffer)
{
    std::lock_guard lock(mutex);
    if (!started || finished || cancelled.load(std::memory_order_acquire)) return;
    if (buffer.bytes.size() != frameBytesPerSlot) return;
    if (freeSlots.size() + readySlots.size() >= allocatedSlotCount) return;
    buffer.sizeBytes = frameBytesPerSlot;
    freeSlots.push_back(std::move(buffer));
}

void FfmpegMuxer::finishInput()
{
    {
        std::lock_guard lock(mutex);
        inputFinished = true;
    }
    queueCv.notify_all();
}

void FfmpegMuxer::terminateProcessLocked()
{
#ifdef _WIN32
    if (processHandle) {
        TerminateProcess(static_cast<HANDLE>(processHandle), 1);
    }
#endif
}

void FfmpegMuxer::cleanupTempFile() const
{
    if (config.tempPath.empty()) return;
    std::error_code ec;
    std::filesystem::remove(config.tempPath, ec);
}

void FfmpegMuxer::cancelAndCleanup()
{
    cancelled.store(true, std::memory_order_release);
    {
        std::lock_guard lock(mutex);
        readySlots.clear();
        inputFinished = true;
    }
    queueCv.notify_all();
    {
        std::lock_guard lock(processMutex);
        terminateProcessLocked();
    }
    if (writerThread.joinable()) {
        writerThread.join();
    }
    cleanupTempFile();
    std::lock_guard lock(mutex);
    readySlots.clear();
    freeSlots.clear();
    started = false;
    muxing = false;
    finished = true;
}

bool FfmpegMuxer::isRunning() const
{
    std::lock_guard lock(mutex);
    return started && !finished;
}

bool FfmpegMuxer::isMuxing() const
{
    std::lock_guard lock(mutex);
    return muxing && !finished;
}

bool FfmpegMuxer::isFinished() const
{
    std::lock_guard lock(mutex);
    return finished;
}

bool FfmpegMuxer::succeeded() const
{
    std::lock_guard lock(mutex);
    return finished && ok;
}

bool FfmpegMuxer::hasFailed() const
{
    std::lock_guard lock(mutex);
    return failed;
}

std::string FfmpegMuxer::error() const
{
    std::lock_guard lock(mutex);
    return errorText;
}

std::string FfmpegMuxer::stderrText() const
{
    std::lock_guard lock(mutex);
    return stderrBuffer;
}

std::uint64_t FfmpegMuxer::outputFileSize() const
{
    std::lock_guard lock(mutex);
    return committedSize;
}

FfmpegMuxer::EncoderInfo FfmpegMuxer::encoderInfo() const
{
    std::lock_guard lock(mutex);
    return activeEncoder;
}

std::size_t FfmpegMuxer::frameByteSize() const
{
    std::lock_guard lock(mutex);
    return frameBytesPerSlot;
}

std::size_t FfmpegMuxer::poolSlotCount() const
{
    std::lock_guard lock(mutex);
    return allocatedSlotCount;
}

void FfmpegMuxer::workerMain()
{
#ifdef _WIN32
    HANDLE localProcess = nullptr;
    HANDLE localStdin = nullptr;
    HANDLE localStderr = nullptr;
    {
        std::lock_guard lock(processMutex);
        localProcess = static_cast<HANDLE>(processHandle);
        localStdin = static_cast<HANDLE>(stdinHandle);
        localStderr = static_cast<HANDLE>(stderrHandle);
    }

    std::string capturedStderr;
    std::thread stderrThread([&] {
        char chunk[4096];
        DWORD readBytes = 0;
        while (localStderr && ReadFile(localStderr, chunk, sizeof(chunk), &readBytes, nullptr) && readBytes > 0) {
            if (capturedStderr.size() < maxStderrBytes) {
                const std::size_t take = std::min<std::size_t>(readBytes, maxStderrBytes - capturedStderr.size());
                capturedStderr.append(chunk, take);
            }
        }
    });

    bool writeError = false;
    std::string writeErrorMessage;

    while (!cancelled.load(std::memory_order_acquire)) {
        FrameBuffer frame;
        {
            std::unique_lock lock(mutex);
            queueCv.wait(lock, [&] {
                return cancelled.load(std::memory_order_acquire) || !readySlots.empty() || inputFinished;
            });
            if (cancelled.load(std::memory_order_acquire)) break;
            if (readySlots.empty()) {
                if (inputFinished) break;
                continue;
            }
            frame = std::move(readySlots.front());
            readySlots.pop_front();
        }

        const std::uint8_t* data = frame.data();
        std::size_t remaining = frame.size();
        while (remaining > 0 && !cancelled.load(std::memory_order_acquire)) {
            const DWORD chunk = static_cast<DWORD>(std::min<std::size_t>(remaining, pipeWriteChunkBytes));
            DWORD written = 0;
            if (!WriteFile(localStdin, data, chunk, &written, nullptr) || written == 0) {
                if (!cancelled.load(std::memory_order_acquire)) {
                    writeError = true;
                    writeErrorMessage = "Failed writing raw video frame to ffmpeg stdin: "
                        + win32ErrorString(GetLastError());
                }
                break;
            }
            data += written;
            remaining -= written;
        }
        if (writeError) break;

        {
            std::lock_guard lock(mutex);
            if (!cancelled.load(std::memory_order_acquire) && frame.bytes.size() == frameBytesPerSlot) {
                freeSlots.push_back(std::move(frame));
            }
        }
    }

    {
        std::lock_guard lock(mutex);
        if (!cancelled.load(std::memory_order_acquire) && !writeError) {
            muxing = true;
        }
    }

    {
        std::lock_guard lock(processMutex);
        if (stdinHandle) {
            CloseHandle(static_cast<HANDLE>(stdinHandle));
            stdinHandle = nullptr;
            localStdin = nullptr;
        }
    }

    if (writeError) {
        std::lock_guard lock(processMutex);
        terminateProcessLocked();
    }

    while (localProcess && WaitForSingleObject(localProcess, 50) == WAIT_TIMEOUT) {
        if (cancelled.load(std::memory_order_acquire)) {
            std::lock_guard lock(processMutex);
            terminateProcessLocked();
        }
    }

    DWORD exitCode = 1;
    if (localProcess) {
        GetExitCodeProcess(localProcess, &exitCode);
    }

    if (stderrThread.joinable()) stderrThread.join();

    {
        std::lock_guard lock(processMutex);
        if (stderrHandle) {
            CloseHandle(static_cast<HANDLE>(stderrHandle));
            stderrHandle = nullptr;
        }
        if (processHandle) {
            CloseHandle(static_cast<HANDLE>(processHandle));
            processHandle = nullptr;
        }
    }

    auto releasePoolLocked = [this] {
        freeSlots.clear();
        readySlots.clear();
    };

    if (cancelled.load(std::memory_order_acquire)) {
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = std::move(capturedStderr);
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    if (writeError) {
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = capturedStderr;
        errorText = writeErrorMessage;
        if (!capturedStderr.empty()) errorText += " (" + capturedStderr + ")";
        failed = true;
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    if (exitCode != 0) {
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = capturedStderr;
        errorText = "ffmpeg exited with status " + std::to_string(exitCode);
        if (!capturedStderr.empty()) errorText += ": " + capturedStderr;
        failed = true;
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    std::error_code ec;
    const auto tempSize = std::filesystem::file_size(config.tempPath, ec);
    if (ec || tempSize == 0) {
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = std::move(capturedStderr);
        errorText = "ffmpeg completed without producing a valid output file";
        failed = true;
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    if (!config.overwrite && std::filesystem::exists(config.outputPath, ec)) {
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = std::move(capturedStderr);
        errorText = "Output file already exists; set overwrite=true to replace it";
        failed = true;
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    const DWORD moveFlags = MOVEFILE_WRITE_THROUGH | (config.overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(config.tempPath.wstring().c_str(), config.outputPath.wstring().c_str(), moveFlags)) {
        const DWORD errCode = GetLastError();
        cleanupTempFile();
        std::lock_guard lock(mutex);
        releasePoolLocked();
        stderrBuffer = std::move(capturedStderr);
        errorText = "Failed to commit output MP4 atomically: " + win32ErrorString(errCode);
        failed = true;
        muxing = false;
        finished = true;
        ok = false;
        return;
    }

    const auto finalSize = std::filesystem::file_size(config.outputPath, ec);
    std::lock_guard lock(mutex);
    releasePoolLocked();
    stderrBuffer = std::move(capturedStderr);
    committedSize = ec ? tempSize : finalSize;
    ok = true;
    failed = false;
    muxing = false;
    finished = true;
#endif
}

FfmpegMuxer::ConcatResult FfmpegMuxer::concatSegmentsWithAudio(const ConcatConfig& config,
                                                               const std::atomic<bool>& cancelFlag)
{
    ConcatResult result;
#ifdef _WIN32
    auto cleanupFiles = [&] {
        std::error_code ec;
        if (!config.tempPath.empty()) std::filesystem::remove(config.tempPath, ec);
        if (!config.concatListPath.empty()) std::filesystem::remove(config.concatListPath, ec);
    };

    if (cancelFlag.load(std::memory_order_acquire)) {
        result.cancelled = true;
        cleanupFiles();
        return result;
    }
    if (!isRegularExecutable(config.ffmpegPath)) {
        result.error = "Configured ffmpeg executable is missing or unreadable";
        return result;
    }
    if (config.segmentPaths.empty()) {
        result.error = "No rendered video segments provided for concatenation";
        return result;
    }
    if (config.concatListPath.empty() || config.tempPath.empty() || config.outputPath.empty()) {
        result.error = "Concatenation output paths are incomplete";
        return result;
    }

    std::error_code ec;
    if (!std::filesystem::is_regular_file(config.audioPath, ec) || ec) {
        result.error = "Input audio file is missing or unreadable during muxing";
        return result;
    }
    for (const auto& seg : config.segmentPaths) {
        ec.clear();
        const auto sz = std::filesystem::file_size(seg, ec);
        if (ec || sz == 0) {
            result.error = "Rendered video segment is missing or empty: " + qpath(seg).toStdString();
            return result;
        }
    }
    if (!config.overwrite && std::filesystem::exists(config.outputPath, ec)) {
        result.error = "Output file already exists; set overwrite=true to replace it";
        return result;
    }

    {
        std::ofstream listStream(config.concatListPath, std::ios::binary | std::ios::trunc);
        if (!listStream) {
            result.error = "Failed to open temporary ffmpeg concat list for writing";
            return result;
        }
        const auto listDir = config.concatListPath.parent_path();
        for (const auto& seg : config.segmentPaths) {
            const std::string entryPath = (seg.parent_path() == listDir)
                ? qpath(seg.filename()).toStdString()
                : qpath(seg).toStdString();
            listStream << "file '" << escapeConcatPath(entryPath) << "'\n";
        }
        listStream.flush();
        if (!listStream) {
            cleanupFiles();
            result.error = "Failed writing temporary ffmpeg concat list";
            return result;
        }
    }

    std::filesystem::remove(config.tempPath, ec);

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stderrRead = nullptr, stderrWrite = nullptr;
    if (!CreatePipe(&stderrRead, &stderrWrite, &sa, 64 * 1024)) {
        const DWORD err = GetLastError();
        cleanupFiles();
        result.error = "Failed to create ffmpeg concat stderr pipe: " + win32ErrorString(err);
        return result;
    }
    SetHandleInformation(stderrRead, HANDLE_FLAG_INHERIT, 0);

    HANDLE nulIn = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                               &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    HANDLE nulOut = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                &sa, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (nulIn == INVALID_HANDLE_VALUE || nulOut == INVALID_HANDLE_VALUE) {
        const DWORD err = GetLastError();
        if (nulIn != INVALID_HANDLE_VALUE) CloseHandle(nulIn);
        if (nulOut != INVALID_HANDLE_VALUE) CloseHandle(nulOut);
        CloseHandle(stderrRead);
        CloseHandle(stderrWrite);
        cleanupFiles();
        result.error = "Failed to open NUL handles for ffmpeg concat: " + win32ErrorString(err);
        return result;
    }

    const std::string audioFilter = "atrim=start=" + formatFixed6(config.clipStartSeconds)
        + ":duration=" + formatFixed6(config.clipDurationSeconds) + ",asetpts=PTS-STARTPTS";

    std::vector<std::wstring> args = {
        config.ffmpegPath.wstring(),
        L"-y",
        L"-hide_banner",
        L"-loglevel", L"error",
        L"-f", L"concat",
        L"-safe", L"0",
        L"-i", config.concatListPath.wstring(),
        L"-i", config.audioPath.wstring(),
        L"-map", L"0:v:0",
        L"-map", L"1:a:0",
        L"-c:v", L"copy",
        L"-af", QString::fromStdString(audioFilter).toStdWString(),
        L"-c:a", L"aac",
        L"-b:a", L"192k",
        L"-movflags", L"+faststart",
        L"-f", L"mp4",
        config.tempPath.wstring(),
    };

    std::wstring cmdLine = buildCommandLine(args);
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nulIn;
    si.hStdOutput = nulOut;
    si.hStdError = stderrWrite;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        config.ffmpegPath.wstring().c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED,
        nullptr,
        nullptr,
        &si,
        &pi);

    CloseHandle(nulIn);
    CloseHandle(nulOut);
    CloseHandle(stderrWrite);

    if (!created) {
        const DWORD err = GetLastError();
        CloseHandle(stderrRead);
        cleanupFiles();
        result.error = "Failed to start local ffmpeg concat process: " + win32ErrorString(err);
        return result;
    }

    if (config.assignToJob && !config.assignToJob(pi.hProcess)) {
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(stderrRead);
        cleanupFiles();
        result.cancelled = true;
        return result;
    }

    if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1)) {
        const DWORD err = GetLastError();
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(stderrRead);
        cleanupFiles();
        result.error = "Failed to resume ffmpeg concat process: " + win32ErrorString(err);
        return result;
    }
    CloseHandle(pi.hThread);

    std::string capturedStderr;
    std::thread stderrThread([&] {
        char chunk[4096];
        DWORD readBytes = 0;
        while (ReadFile(stderrRead, chunk, sizeof(chunk), &readBytes, nullptr) && readBytes > 0) {
            if (capturedStderr.size() < maxStderrBytes) {
                const std::size_t take = std::min<std::size_t>(readBytes, maxStderrBytes - capturedStderr.size());
                capturedStderr.append(chunk, take);
            }
        }
    });

    while (WaitForSingleObject(pi.hProcess, 50) == WAIT_TIMEOUT) {
        if (cancelFlag.load(std::memory_order_acquire)) {
            TerminateProcess(pi.hProcess, 1);
            WaitForSingleObject(pi.hProcess, 1500);
            break;
        }
    }

    DWORD exitCode = 1;
    GetExitCodeProcess(pi.hProcess, &exitCode);
    if (stderrThread.joinable()) stderrThread.join();
    CloseHandle(stderrRead);
    CloseHandle(pi.hProcess);

    std::filesystem::remove(config.concatListPath, ec);
    result.stderrText = capturedStderr;

    if (cancelFlag.load(std::memory_order_acquire)) {
        cleanupFiles();
        result.cancelled = true;
        return result;
    }
    if (exitCode != 0) {
        cleanupFiles();
        result.error = "ffmpeg concat muxing exited with status " + std::to_string(exitCode);
        if (!capturedStderr.empty()) result.error += ": " + capturedStderr;
        return result;
    }

    ec.clear();
    const auto tempSize = std::filesystem::file_size(config.tempPath, ec);
    if (ec || tempSize == 0) {
        cleanupFiles();
        result.error = "ffmpeg concat completed without producing a valid output file";
        return result;
    }
    if (!config.overwrite && std::filesystem::exists(config.outputPath, ec)) {
        cleanupFiles();
        result.error = "Output file already exists; set overwrite=true to replace it";
        return result;
    }

    const DWORD moveFlags = MOVEFILE_WRITE_THROUGH | (config.overwrite ? MOVEFILE_REPLACE_EXISTING : 0);
    if (!MoveFileExW(config.tempPath.wstring().c_str(), config.outputPath.wstring().c_str(), moveFlags)) {
        const DWORD errCode = GetLastError();
        cleanupFiles();
        result.error = "Failed to commit concatenated output MP4 atomically: " + win32ErrorString(errCode);
        return result;
    }

    ec.clear();
    const auto finalSize = std::filesystem::file_size(config.outputPath, ec);
    result.outputFileSize = ec ? tempSize : finalSize;
    result.ok = true;
    return result;
#else
    (void)config;
    (void)cancelFlag;
    result.error = "FfmpegMuxer::concatSegmentsWithAudio is only implemented for Windows in this build";
    return result;
#endif
}
