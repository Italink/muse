#include "OfflineRenderer.h"
#include "AudioRuntime.h"
#include "OfflineRenderData.h"
#include "Paths.h"

#include <QBuffer>
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QMetaObject>
#include <QRandomGenerator>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cwchar>
#include <fstream>
#include <regex>
#include <stdexcept>

#ifdef MUSE_HAS_STEMS
#include <spectrum/OfflineStems.h>
#endif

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

using Json = nlohmann::json;

constexpr std::size_t maxWarnings = 32;
constexpr std::size_t maxArtworkFileBytes = 32 * 1024 * 1024;
constexpr std::size_t maxArtworkDataUrlChars = 1400000;
constexpr std::size_t maxLyricsFileBytes = 512 * 1024;
constexpr int maxArtworkDimension = 1024;
constexpr std::size_t maxWorkerStderrBytes = 16384;
#ifdef _WIN32
constexpr DWORD workerGracefulExitTimeoutMs = 2000;
#endif

std::string randomHex8()
{
    const quint32 value = QRandomGenerator::system()->generate();
    return QString("%1").arg(value, 8, 16, QChar('0')).toStdString();
}

bool containsNullByte(const std::string& text)
{
    return text.find('\0') != std::string::npos;
}

bool hasTimedLyricsText(const std::string& text)
{
    static const std::regex pattern(R"(\[\d+:\d{1,2}(?:[.:]\d{1,3})?\][ \t]*[^\[\]\s])");
    return std::regex_search(text, pattern);
}

std::string stripUtf8Bom(std::string text)
{
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF
        && static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    return text;
}

std::string encodeNormalizedArtworkDataUrl(const QImage& input)
{
    if (input.isNull() || input.width() <= 0 || input.height() <= 0) {
        throw std::runtime_error("Explicit track artwork could not be decoded as an image");
    }
    QImage normalized = input;
    if (normalized.width() > maxArtworkDimension || normalized.height() > maxArtworkDimension) {
        normalized = normalized.scaled(maxArtworkDimension, maxArtworkDimension,
                                       Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    QByteArray pngBytes;
    QBuffer pngBuffer(&pngBytes);
    pngBuffer.open(QIODevice::WriteOnly);
    if (normalized.save(&pngBuffer, "PNG") && !pngBytes.isEmpty()) {
        std::string pngUrl = "data:image/png;base64," + pngBytes.toBase64().toStdString();
        if (pngUrl.size() <= maxArtworkDataUrlChars) return pngUrl;
    }

    QImage opaque = normalized.convertToFormat(QImage::Format_RGB32);
    for (int quality : {92, 82, 70}) {
        QByteArray jpgBytes;
        QBuffer jpgBuffer(&jpgBytes);
        jpgBuffer.open(QIODevice::WriteOnly);
        if (opaque.save(&jpgBuffer, "JPEG", quality) && !jpgBytes.isEmpty()) {
            std::string jpgUrl = "data:image/jpeg;base64," + jpgBytes.toBase64().toStdString();
            if (jpgUrl.size() <= maxArtworkDataUrlChars) return jpgUrl;
        }
    }
    throw std::runtime_error("Explicit track artwork exceeds maximum encoded data URL size");
}

std::string resolveArtworkDataUrl(const std::string& raw)
{
    if (raw.empty()) return {};
    if (containsNullByte(raw)) throw std::runtime_error("Invalid track artwork path");

    if (raw.rfind("data:", 0) == 0) {
        static const std::regex dataUrlPattern(R"(^data:image/([A-Za-z0-9.+-]+);base64,(.+)$)", std::regex::icase);
        std::smatch match;
        if (!std::regex_match(raw, match, dataUrlPattern)) {
            throw std::runtime_error("Track artwork data URL must be a base64-encoded data:image/... URL");
        }
        const QByteArray decoded = QByteArray::fromBase64(
            QByteArray(match[2].str().data(), static_cast<qsizetype>(match[2].str().size())));
        QImage image;
        if (decoded.isEmpty() || !image.loadFromData(decoded)) {
            throw std::runtime_error("Track artwork data URL does not contain a valid image");
        }
        std::string subtype = match[1].str();
        std::transform(subtype.begin(), subtype.end(), subtype.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if ((subtype == "png" || subtype == "jpeg") && raw.size() <= maxArtworkDataUrlChars) {
            return raw;
        }
        return encodeNormalizedArtworkDataUrl(image);
    }

    const std::filesystem::path filePath = nativePath(QString::fromStdString(raw));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(filePath, ec) || ec) {
        throw std::runtime_error("Track artwork file not found: " + raw);
    }
    const auto size = std::filesystem::file_size(filePath, ec);
    if (ec || size == 0 || size > maxArtworkFileBytes) {
        throw std::runtime_error("Track artwork file is empty or exceeds size limit: " + raw);
    }
    QImage image(qpath(filePath));
    if (image.isNull()) {
        throw std::runtime_error("Track artwork file could not be decoded as an image: " + raw);
    }
    return encodeNormalizedArtworkDataUrl(image);
}

std::string readLyricsFile(const std::string& pathText)
{
    if (containsNullByte(pathText)) throw std::runtime_error("Invalid track lyricsPath");
    const std::filesystem::path filePath = nativePath(QString::fromStdString(pathText));
    std::error_code ec;
    if (!std::filesystem::is_regular_file(filePath, ec) || ec) {
        throw std::runtime_error("Track lyrics file not found: " + pathText);
    }
    const auto size = std::filesystem::file_size(filePath, ec);
    if (ec || size > maxLyricsFileBytes) {
        throw std::runtime_error("Track lyrics file exceeds size limit: " + pathText);
    }
    std::ifstream stream(filePath, std::ios::binary);
    if (!stream) throw std::runtime_error("Cannot read track lyrics file: " + pathText);
    std::string content(static_cast<std::size_t>(size), '\0');
    if (size > 0 && !stream.read(content.data(), static_cast<std::streamsize>(size))) {
        throw std::runtime_error("Failed reading track lyrics file: " + pathText);
    }
    return stripUtf8Bom(std::move(content));
}

bool looksLikeLrcFilePath(const std::string& text)
{
    if (text.empty() || text.find('\n') != std::string::npos || text.find('\r') != std::string::npos) return false;
    if (hasTimedLyricsText(text)) return false;
    if (text.size() < 4) return false;
    std::string suffix = text.substr(text.size() - 4);
    std::transform(suffix.begin(), suffix.end(), suffix.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return suffix == ".lrc";
}

bool hasStemsBundleFiles(const std::filesystem::path& bundle)
{
    std::error_code ec;
    if (!std::filesystem::is_directory(bundle, ec) || ec) return false;
    if (!std::filesystem::is_regular_file(bundle / "runtime" / "onnxruntime.dll", ec) || ec) return false;
    for (const auto& entry : std::filesystem::directory_iterator(bundle, ec)) {
        if (ec) break;
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = entry.path().extension().string();
        std::transform(ext.begin(), ext.end(), ext.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (ext == ".onnx") return true;
    }
    return false;
}

#ifdef MUSE_HAS_STEMS
spectrum::Stem parseStemEnum(const std::string& source)
{
    if (source == "vocals") return spectrum::Stem::Vocals;
    if (source == "drums") return spectrum::Stem::Drums;
    if (source == "bass") return spectrum::Stem::Bass;
    if (source == "other") return spectrum::Stem::Other;
    if (source == "accompaniment") return spectrum::Stem::Accompaniment;
    return spectrum::Stem::Mixture;
}
#endif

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

bool isStrippedWorkerEnvKey(const std::wstring& key)
{
    static constexpr const wchar_t* kStripped[] = {
        L"QT_ENABLE_HIGHDPI_SCALING",
        L"QT_SCALE_FACTOR",
        L"QT_SCREEN_SCALE_FACTORS",
        L"QT_AUTO_SCREEN_SCALE_FACTOR",
        L"QT_SCALE_FACTOR_ROUNDING_POLICY",
    };
    for (const wchar_t* name : kStripped) {
        if (_wcsicmp(key.c_str(), name) == 0) return true;
    }
    return false;
}

std::vector<wchar_t> buildWorkerEnvironmentBlock()
{
    std::vector<wchar_t> block;
    LPWCH raw = GetEnvironmentStringsW();
    if (raw) {
        const wchar_t* p = raw;
        while (*p != L'\0') {
            const std::size_t len = std::wcslen(p);
            std::wstring entry(p, len);
            const std::size_t eqPos = entry.find(L'=', entry.empty() || entry[0] != L'=' ? 0 : 1);
            bool skip = false;
            if (eqPos != std::wstring::npos && eqPos > 0) {
                skip = isStrippedWorkerEnvKey(entry.substr(0, eqPos));
            }
            if (!skip) {
                block.insert(block.end(), entry.begin(), entry.end());
                block.push_back(L'\0');
            }
            p += len + 1;
        }
        FreeEnvironmentStringsW(raw);
    }
    const std::wstring disableHiDpi = L"QT_ENABLE_HIGHDPI_SCALING=0";
    block.insert(block.end(), disableHiDpi.begin(), disableHiDpi.end());
    block.push_back(L'\0');
    block.push_back(L'\0');
    return block;
}

int detectPhysicalCoreCount()
{
    DWORD requiredBytes = 0;
    GetLogicalProcessorInformationEx(RelationProcessorCore, nullptr, &requiredBytes);
    if (requiredBytes > 0) {
        std::vector<std::uint8_t> buffer(requiredBytes);
        auto* info = reinterpret_cast<PSYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX>(buffer.data());
        if (GetLogicalProcessorInformationEx(RelationProcessorCore, info, &requiredBytes)) {
            int cores = 0;
            std::size_t offset = 0;
            while (offset < requiredBytes) {
                const auto* entry = reinterpret_cast<const SYSTEM_LOGICAL_PROCESSOR_INFORMATION_EX*>(buffer.data() + offset);
                if (entry->Size == 0) break;
                if (entry->Relationship == RelationProcessorCore) ++cores;
                offset += entry->Size;
            }
            if (cores > 0) return cores;
        }
    }
    const unsigned logical = std::thread::hardware_concurrency();
    return std::max(1, static_cast<int>(logical / 2));
}
#else
int detectPhysicalCoreCount()
{
    const unsigned logical = std::thread::hardware_concurrency();
    return std::max(1, static_cast<int>(logical / 2));
}
#endif

int detectLogicalCoreCount()
{
    const unsigned logical = std::thread::hardware_concurrency();
    return std::max(1, static_cast<int>(logical));
}

std::vector<double> parseLrcTransitionTimes(const std::string& lyrics, double lyricsOffsetMs)
{
    std::vector<double> times;
    if (lyrics.empty()) return times;

    double tagOffsetSec = 0.0;
    {
        static const std::regex offsetPattern(R"(\[offset\s*:\s*([+-]?\d+)\])", std::regex::icase);
        std::smatch m;
        if (std::regex_search(lyrics, m, offsetPattern)) {
            try { tagOffsetSec = std::stod(m[1].str()) / 1000.0; }
            catch (const std::exception&) {}
        }
    }
    const double settingOffsetSec = std::isfinite(lyricsOffsetMs) ? (lyricsOffsetMs / 1000.0) : 0.0;
    static const std::regex stampPattern(R"(\[(\d{1,3}):([0-5]?\d)(?:[.:](\d{1,3}))?\])");

    std::size_t lineStart = 0;
    while (lineStart < lyrics.size()) {
        std::size_t lineEnd = lyrics.find('\n', lineStart);
        if (lineEnd == std::string::npos) lineEnd = lyrics.size();
        std::string line = lyrics.substr(lineStart, lineEnd - lineStart);
        lineStart = lineEnd + 1;
        if (!line.empty() && line.back() == '\r') line.pop_back();

        auto it = std::sregex_iterator(line.begin(), line.end(), stampPattern);
        auto end = std::sregex_iterator();
        for (; it != end; ++it) {
            try {
                const double minutes = std::stod((*it)[1].str());
                const double seconds = std::stod((*it)[2].str());
                double frac = 0.0;
                if ((*it)[3].matched && !(*it)[3].str().empty()) {
                    const std::string fracStr = (*it)[3].str();
                    frac = std::stod("0." + fracStr);
                }
                const double cueTime = minutes * 60.0 + seconds + frac + tagOffsetSec - settingOffsetSec;
                if (std::isfinite(cueTime)) times.push_back(cueTime);
            } catch (const std::exception&) {}
        }
    }

    std::sort(times.begin(), times.end());
    std::vector<double> dedup;
    dedup.reserve(times.size());
    for (double t : times) {
        if (dedup.empty() || std::abs(t - dedup.back()) >= 0.001) {
            dedup.push_back(t);
        }
    }
    return dedup;
}

double extractLyricsOffsetMs(const Json& settings)
{
    if (!settings.is_object()) return 0.0;
    const auto it = settings.find("lyricsOffsetMs");
    if (it != settings.end() && it->is_number()) {
        const double val = it->get<double>();
        if (std::isfinite(val)) return val;
    }
    return 0.0;
}

} // namespace

OfflineRenderManager::OfflineRenderManager(std::filesystem::path appDirectory,
                                           std::filesystem::path dataDirectory,
                                           QObject* parent)
    : QObject(parent), appDirectory(std::move(appDirectory)), dataDirectory(std::move(dataDirectory))
{
    wallClock.start();
    std::error_code ec;
    std::filesystem::remove_all(this->dataDirectory / "render-work", ec);
}

OfflineRenderManager::~OfflineRenderManager()
{
    shutdown();
}

OfflineRenderTrackSpec OfflineRenderManager::loadTrackMetadata(const Json& trackJson)
{
    OfflineRenderTrackSpec track;
    if (!trackJson.is_object() || trackJson.empty()) return track;

    track.present = true;
    if (trackJson.contains("title") && trackJson["title"].is_string()) {
        track.title = trackJson["title"].get<std::string>();
    }
    if (trackJson.contains("artist") && trackJson["artist"].is_string()) {
        track.artist = trackJson["artist"].get<std::string>();
    }
    if (trackJson.contains("album") && trackJson["album"].is_string()) {
        track.album = trackJson["album"].get<std::string>();
    }
    if (trackJson.contains("artwork") && trackJson["artwork"].is_string()) {
        track.coverDataUrl = resolveArtworkDataUrl(trackJson["artwork"].get<std::string>());
    }

    const std::string rawLyrics = trackJson.contains("lyrics") && trackJson["lyrics"].is_string()
        ? trackJson["lyrics"].get<std::string>() : std::string();
    const std::string rawLyricsPath = trackJson.contains("lyricsPath") && trackJson["lyricsPath"].is_string()
        ? trackJson["lyricsPath"].get<std::string>() : std::string();

    if (!rawLyrics.empty() && !rawLyricsPath.empty()) {
        throw std::runtime_error("Specify either track.lyrics or track.lyricsPath, not both");
    }
    if (!rawLyricsPath.empty()) {
        track.lyrics = readLyricsFile(rawLyricsPath);
    } else if (!rawLyrics.empty()) {
        if (looksLikeLrcFilePath(rawLyrics)) {
            track.lyrics = readLyricsFile(rawLyrics);
        } else {
            track.lyrics = stripUtf8Bom(rawLyrics);
        }
    }

    if (!track.lyrics.empty() && !hasTimedLyricsText(track.lyrics)) {
        track.warnings.push_back(
            "Explicit track lyrics do not contain timed LRC timestamps ([mm:ss]); synced lyrics may not display");
    }
    return track;
}

const char* OfflineRenderManager::stageName(Stage stage)
{
    switch (stage) {
    case Stage::Decoding: return "decoding";
    case Stage::Stems: return "stems";
    case Stage::Analyzing: return "analyzing";
    case Stage::Preparing: return "preparing";
    case Stage::Rendering: return "rendering";
    case Stage::Muxing: return "muxing";
    case Stage::Completed: return "completed";
    case Stage::Failed: return "failed";
    case Stage::Cancelled: return "cancelled";
    }
    return "failed";
}

bool OfflineRenderManager::isActiveStage(Stage stage)
{
    return stage == Stage::Decoding || stage == Stage::Stems || stage == Stage::Analyzing
        || stage == Stage::Preparing || stage == Stage::Rendering || stage == Stage::Muxing;
}

double OfflineRenderManager::computeOverallProgress(Stage stage, double stageProgress, bool hasStems)
{
    const double p = std::clamp(stageProgress, 0.0, 1.0);
    if (!hasStems) {
        switch (stage) {
        case Stage::Decoding: return 0.05 * p;
        case Stage::Stems: return 0.05;
        case Stage::Analyzing: return 0.05 + 0.15 * p;
        case Stage::Preparing: return 0.20 + 0.05 * p;
        case Stage::Rendering: return 0.25 + 0.70 * p;
        case Stage::Muxing: return 0.95 + 0.05 * p;
        case Stage::Completed: return 1.0;
        case Stage::Failed:
        case Stage::Cancelled: return p;
        }
    } else {
        switch (stage) {
        case Stage::Decoding: return 0.04 * p;
        case Stage::Stems: return 0.04 + 0.26 * p;
        case Stage::Analyzing: return 0.30 + 0.12 * p;
        case Stage::Preparing: return 0.42 + 0.05 * p;
        case Stage::Rendering: return 0.47 + 0.48 * p;
        case Stage::Muxing: return 0.95 + 0.05 * p;
        case Stage::Completed: return 1.0;
        case Stage::Failed:
        case Stage::Cancelled: return p;
        }
    }
    return 0.0;
}

int OfflineRenderManager::computeMaxParallelWorkers(std::uint64_t totalFrames, double fps)
{
    if (totalFrames < 2 || !std::isfinite(fps) || fps <= 0.0) return 1;

    const QString envVal = qEnvironmentVariable("MUSE_RENDER_WORKERS").trimmed();
    if (!envVal.isEmpty()) {
        bool ok = false;
        const int requested = envVal.toInt(&ok);
        if (ok) {
            if (requested <= 1) return 1;
            const int capped = std::min(requested, 4);
            return static_cast<int>(std::min<std::uint64_t>(static_cast<std::uint64_t>(capped), totalFrames));
        }
    }

    const double durationSeconds = static_cast<double>(totalFrames) / fps;
    if (durationSeconds < 20.0 || totalFrames < 600) return 1;

    const int physicalCores = detectPhysicalCoreCount();
    const int coreBudget = physicalCores / 4;
    if (coreBudget <= 1) return 1;

    const int durationCap = std::min(4, std::max(2, static_cast<int>(std::floor(durationSeconds / 20.0))));
    return std::clamp(coreBudget, 2, durationCap);
}

std::vector<OfflineRenderManager::SlicePlan> OfflineRenderManager::planParallelSlices(
    std::uint64_t totalFrames,
    double fps,
    double clipStartSeconds,
    const std::string& lyrics,
    double lyricsOffsetMs,
    int workerCount)
{
    const int k = std::clamp(workerCount, 1, 4);
    if (k <= 1 || totalFrames < static_cast<std::uint64_t>(k)) {
        return {{0, 0, totalFrames}};
    }

    struct ForbiddenWindow {
        std::uint64_t startFrame = 0;
        std::uint64_t endFrame = 0;
        double startSec = 0.0;
    };

    const double totalDurationSec = fps > 0.0 ? static_cast<double>(totalFrames) / fps : 0.0;
    std::vector<double> relTransitions;
    std::vector<ForbiddenWindow> forbidden;
    if (!lyrics.empty() && fps > 0.0) {
        const auto cues = parseLrcTransitionTimes(lyrics, lyricsOffsetMs);
        for (double cueTrackSec : cues) {
            const double relSec = cueTrackSec - clipStartSeconds;
            if (relSec + 2.0 < 0.0 || relSec - 0.05 > totalDurationSec) continue;
            relTransitions.push_back(relSec);
            const double winStartSec = std::max(0.0, relSec - 0.05);
            const double winEndSec = std::min(totalDurationSec, relSec + 2.0);
            const auto startF = static_cast<std::uint64_t>(std::floor(winStartSec * fps));
            const auto endF = std::min<std::uint64_t>(
                totalFrames, static_cast<std::uint64_t>(std::ceil(winEndSec * fps)));
            forbidden.push_back({startF, endF, relSec});
        }
    }

    auto isForbidden = [&](std::uint64_t frameIdx) {
        for (const auto& w : forbidden) {
            if (frameIdx >= w.startFrame && frameIdx <= w.endFrame) return true;
        }
        return false;
    };

    auto timeSinceLastCue = [&](std::uint64_t frameIdx) {
        const double t = static_cast<double>(frameIdx) / fps;
        double best = 1e9;
        for (double tr : relTransitions) {
            if (tr <= t + 0.05) {
                const double elapsed = t - tr;
                if (elapsed < best) best = elapsed;
            }
        }
        return best;
    };

    const std::uint64_t searchRadius = static_cast<std::uint64_t>(std::max<std::int64_t>(1, std::llround(3.0 * fps)));
    const std::uint64_t nominalSlice = totalFrames / static_cast<std::uint64_t>(k);
    const std::uint64_t minSlice = std::max<std::uint64_t>(
        1,
        std::min<std::uint64_t>(
            static_cast<std::uint64_t>(std::max<std::int64_t>(1, std::llround(5.0 * fps))),
            nominalSlice / 2));

    std::vector<std::uint64_t> cuts;
    cuts.reserve(static_cast<std::size_t>(k) + 1);
    cuts.push_back(0);

    for (int i = 1; i < k; ++i) {
        const std::uint64_t prevCut = cuts.back();
        const std::uint64_t nominal = (static_cast<std::uint64_t>(i) * totalFrames) / static_cast<std::uint64_t>(k);
        const std::uint64_t minAllowed = prevCut + minSlice;
        const std::uint64_t remainingMin = static_cast<std::uint64_t>(k - i) * minSlice;
        const std::uint64_t maxAllowed = totalFrames > remainingMin ? (totalFrames - remainingMin) : nominal;

        const std::uint64_t lo = std::max(minAllowed, nominal > searchRadius ? nominal - searchRadius : std::uint64_t{0});
        const std::uint64_t hi = std::min(maxAllowed, nominal + searchRadius);

        std::uint64_t chosen = nominal;
        if (lo <= hi && !forbidden.empty() && isForbidden(nominal)) {
            bool foundSafe = false;
            const std::uint64_t maxDelta = std::max(nominal > lo ? nominal - lo : 0, hi > nominal ? hi - nominal : 0);
            for (std::uint64_t d = 1; d <= maxDelta; ++d) {
                if (nominal >= d && (nominal - d) >= lo && !isForbidden(nominal - d)) {
                    chosen = nominal - d;
                    foundSafe = true;
                    break;
                }
                if (nominal + d <= hi && !isForbidden(nominal + d)) {
                    chosen = nominal + d;
                    foundSafe = true;
                    break;
                }
            }
            if (!foundSafe) {
                double bestScore = -1e9;
                for (std::uint64_t c = lo; c <= hi; ++c) {
                    const double score = timeSinceLastCue(c);
                    if (score > bestScore) {
                        bestScore = score;
                        chosen = c;
                    }
                }
            }
        }
        chosen = std::clamp(chosen, prevCut + 1, totalFrames - static_cast<std::uint64_t>(k - i));
        cuts.push_back(chosen);
    }
    cuts.push_back(totalFrames);

    const std::uint64_t warmupFrames = static_cast<std::uint64_t>(std::max<std::int64_t>(0, std::llround(2.0 * fps)));
    std::vector<SlicePlan> slices;
    slices.reserve(static_cast<std::size_t>(k));
    for (int i = 0; i < k; ++i) {
        SlicePlan plan;
        plan.outputStartFrame = cuts[static_cast<std::size_t>(i)];
        plan.endFrame = cuts[static_cast<std::size_t>(i + 1)];
        plan.warmupStartFrame = (i == 0)
            ? 0
            : (plan.outputStartFrame > warmupFrames ? (plan.outputStartFrame - warmupFrames) : 0);
        slices.push_back(plan);
    }
    return slices;
}

std::optional<std::filesystem::path> OfflineRenderManager::findStemsBundle(std::string* errorOut) const
{
    const QString envStems = qEnvironmentVariable("MUSE_STEMS_DIR").trimmed();
    if (!envStems.isEmpty()) {
        const auto candidate = nativePath(envStems);
        if (hasStemsBundleFiles(candidate)) return std::filesystem::absolute(candidate);
        if (errorOut) {
            *errorOut = "MUSE_STEMS_DIR does not contain a valid stem model bundle (expected .onnx model and runtime/onnxruntime.dll): "
                + envStems.toStdString();
        }
        return std::nullopt;
    }

    const std::filesystem::path appStems = appDirectory / "stems";
    if (hasStemsBundleFiles(appStems)) return std::filesystem::absolute(appStems);

    const std::filesystem::path dataStems = dataDirectory / "stems";
    if (hasStemsBundleFiles(dataStems)) return std::filesystem::absolute(dataStems);

    if (errorOut) {
        *errorOut = "Stem separation model bundle not found (checked MUSE_STEMS_DIR, <appDir>/stems, and <dataDir>/stems)";
    }
    return std::nullopt;
}

std::filesystem::path OfflineRenderManager::resolveWorkerExecutable() const
{
    const std::filesystem::path selfPath = nativePath(QCoreApplication::applicationFilePath());
#ifdef _WIN32
    constexpr auto exeName = "muse.exe";
#else
    constexpr auto exeName = "muse";
#endif
    std::string selfName = selfPath.filename().string();
    std::transform(selfName.begin(), selfName.end(), selfName.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (selfName == exeName) {
        return selfPath;
    }
    const std::filesystem::path sibling = appDirectory / exeName;
    std::error_code ec;
    if (std::filesystem::is_regular_file(sibling, ec) && !ec) {
        return std::filesystem::absolute(sibling, ec);
    }
    return selfPath;
}

bool OfflineRenderManager::isBusy() const
{
    std::lock_guard lock(stateMutex);
    return job && isActiveStage(job->stage);
}

void OfflineRenderManager::addWarningLocked(JobState& state, const std::string& warning)
{
    if (warning.empty() || state.warnings.size() >= maxWarnings) return;
    if (std::find(state.warnings.begin(), state.warnings.end(), warning) == state.warnings.end()) {
        state.warnings.push_back(warning);
    }
}

void OfflineRenderManager::setStageLocked(JobState& state, Stage nextStage)
{
    state.stage = nextStage;
    state.stageProgress = nextStage == Stage::Completed ? 1.0 : 0.0;
    const qint64 now = wallClock.elapsed();
    state.stageStartedAtMs = now;
    if (!isActiveStage(nextStage)) {
        state.finishedAtMs = now;
    }
}

Json OfflineRenderManager::buildJobJsonLocked(const JobState& state) const
{
    const bool active = isActiveStage(state.stage);
    const bool hasStems = state.spec.audioSource != "mix";
    const qint64 now = wallClock.elapsed();
    const qint64 endMs = active ? now : state.finishedAtMs;
    const double overall = state.stage == Stage::Completed
        ? 1.0
        : (active ? computeOverallProgress(state.stage, state.stageProgress, hasStems) : state.stageProgress);

    const bool hasSample = state.latestSample.valid || state.representativeSample.valid;
    const auto sampleIdx = state.latestSample.valid
        ? Json(state.latestSample.frameIndex)
        : (state.representativeSample.valid ? Json(state.representativeSample.frameIndex) : Json(nullptr));

    Json input{
        {"audioPath", qpath(state.spec.audioPath).toStdString()},
        {"audioSource", state.spec.audioSource},
        {"startSeconds", state.spec.startSeconds},
        {"endSeconds", state.spec.endSeconds ? Json(*state.spec.endSeconds) : Json(nullptr)},
        {"clipStartSeconds", state.clipStartSeconds},
        {"clipEndSeconds", state.clipEndSeconds},
        {"totalDurationSeconds", state.totalDurationSeconds},
        {"sampleRate", state.sampleRate},
        {"channels", state.channels},
        {"hasTrackMetadata", state.spec.track.present},
        {"hasLyrics", !state.spec.track.lyrics.empty()},
        {"hasArtwork", !state.spec.track.coverDataUrl.empty()},
    };

    Json composition{
        {"wallpaperId", state.spec.wallpaperPackage.card.at("id")},
        {"width", state.spec.width},
        {"height", state.spec.height},
        {"fps", state.spec.fps},
        {"theme", state.spec.lightTheme ? "light" : "dark"},
        {"widgets", state.widgetSummary},
    };

    Json analysis{
        {"estimatedBpm", state.estimatedBpm},
        {"averageBeatConfidence", state.averageBeatConfidence},
        {"referenceRmsDb", state.referenceRmsDb},
        {"stemProvider", state.stemProvider},
        {"stemModel", state.stemModel},
    };

    Json output{
        {"outputPath", qpath(state.spec.outputPath).toStdString()},
        {"overwrite", state.spec.overwrite},
        {"ffmpegPath", qpath(state.ffmpegPath).toStdString()},
        {"videoEncoder", state.videoEncoder},
        {"videoPreset", state.videoPreset},
        {"hardwareAccelerated", state.hardwareAccelerated},
        {"workerCount", state.workerCount},
        {"parallelSlice", state.parallelSlice ? Json(*state.parallelSlice) : Json(nullptr)},
        {"fileSizeBytes", state.outputFileSize},
        {"durationSeconds", state.outputDurationSeconds},
        {"committed", state.outputCommitted},
    };

    Json diagnostics = state.surfaceDiagnostics;
    diagnostics["workerCount"] = state.workerCount;
    diagnostics["parallelSlice"] = state.parallelSlice ? Json(*state.parallelSlice) : Json(nullptr);
    if (!state.sliceBoundaries.empty()) {
        diagnostics["sliceBoundaries"] = state.sliceBoundaries;
    }
    if (!state.videoEncoder.empty()) {
        diagnostics["encoder"] = {
            {"videoEncoder", state.videoEncoder},
            {"videoPreset", state.videoPreset},
            {"hardwareAccelerated", state.hardwareAccelerated},
            {"framePoolSlots", state.framePoolSlots},
        };
    }
    if (!state.ffmpegStderr.empty()) {
        diagnostics["ffmpegStderr"] = state.ffmpegStderr;
    }

    return {
        {"jobId", state.jobId},
        {"stage", stageName(state.stage)},
        {"active", active},
        {"cancelRequested", state.cancelRequested},
        {"progress", overall},
        {"stageProgress", state.stageProgress},
        {"currentFrame", state.currentFrame},
        {"totalFrames", state.totalFrames},
        {"sampleFrameAvailable", hasSample},
        {"sampleFrameIndex", sampleIdx},
        {"elapsedMs", std::max<qint64>(0, endMs - state.startedAtMs)},
        {"stageElapsedMs", std::max<qint64>(0, endMs - state.stageStartedAtMs)},
        {"warnings", state.warnings},
        {"error", state.error},
        {"input", std::move(input)},
        {"composition", std::move(composition)},
        {"analysis", std::move(analysis)},
        {"output", std::move(output)},
        {"diagnostics", std::move(diagnostics)},
    };
}

OfflineRenderStartResult OfflineRenderManager::startJob(OfflineRenderJobSpec spec)
{
    {
        std::lock_guard lock(stateMutex);
        if (job && isActiveStage(job->stage)) {
            return {false, true, "An offline render job is already running; wait for completion or cancel it first",
                    buildJobJsonLocked(*job)};
        }
    }

    if (analysisThread.joinable()) analysisThread.join();
    stopAllWorkers(false);
    joinConcatThread();

    std::string ffmpegError;
    const auto ffmpegPath = FfmpegMuxer::findFfmpeg(appDirectory, &ffmpegError);
    if (!ffmpegPath) {
        return {false, false, ffmpegError, nullptr};
    }

    if (spec.width < 256 || spec.width > 7680 || spec.height < 256 || spec.height > 4320
        || (spec.width % 2) != 0 || (spec.height % 2) != 0) {
        return {false, false, "Output width (256-7680) and height (256-4320) must be even integers for H.264 yuv420p", nullptr};
    }
    if (!std::isfinite(spec.fps) || spec.fps < 1.0 || spec.fps > 120.0) {
        return {false, false, "Output fps must be a finite number in [1, 120]", nullptr};
    }
    if (!std::isfinite(spec.startSeconds) || spec.startSeconds < 0.0) {
        return {false, false, "startSeconds must be a finite non-negative number", nullptr};
    }
    if (spec.endSeconds && (!std::isfinite(*spec.endSeconds) || *spec.endSeconds <= spec.startSeconds)) {
        return {false, false, "endSeconds must be a finite number strictly greater than startSeconds", nullptr};
    }
    if (spec.widgets.size() > 4) {
        return {false, false, "At most 4 widgets may be overlaid in an offline render job", nullptr};
    }

    std::error_code ec;
    if (spec.audioPath.empty() || !std::filesystem::is_regular_file(spec.audioPath, ec) || ec) {
        return {false, false, "Input audio file not found or unreadable: " + qpath(spec.audioPath).toStdString(), nullptr};
    }
    spec.audioPath = std::filesystem::absolute(spec.audioPath, ec);
    if (ec) {
        return {false, false, "Invalid input audio path", nullptr};
    }

    if (spec.outputPath.empty()) {
        return {false, false, "Output path is required", nullptr};
    }
    spec.outputPath = std::filesystem::absolute(spec.outputPath, ec);
    if (ec) {
        return {false, false, "Invalid output path", nullptr};
    }
    if (std::filesystem::is_directory(spec.outputPath, ec) && !ec) {
        return {false, false, "Output path points to a directory, expected a file path", nullptr};
    }
    const auto parentDir = spec.outputPath.parent_path();
    if (parentDir.empty() || !std::filesystem::is_directory(parentDir, ec) || ec) {
        return {false, false, "Output parent directory does not exist: " + qpath(parentDir).toStdString(), nullptr};
    }
    if (std::filesystem::equivalent(spec.audioPath, spec.outputPath, ec) && !ec) {
        return {false, false, "Output path must not be the same file as input audioPath", nullptr};
    }
    const bool outputExists = std::filesystem::exists(spec.outputPath, ec);
    if (!ec && outputExists && !spec.overwrite) {
        return {false, false, "Output file already exists; set overwrite=true to replace it: " + qpath(spec.outputPath).toStdString(), nullptr};
    }

    std::filesystem::path stemsBundle;
    if (spec.audioSource != "mix") {
#ifndef MUSE_HAS_STEMS
        return {false, false, "This build does not include offline stem separation support", nullptr};
#else
        std::string stemsError;
        const auto found = findStemsBundle(&stemsError);
        if (!found) {
            return {false, false, stemsError, nullptr};
        }
        stemsBundle = *found;
#endif
    }

    const std::uint64_t generation = activeGeneration.fetch_add(1, std::memory_order_acq_rel) + 1;
    const std::string jobId = "render-" + std::to_string(++nextJobSequence) + "-" + randomHex8();

    const QString tempName = QStringLiteral(".%1.muse-%2.tmp.mp4")
        .arg(qpath(spec.outputPath.filename()), QString::fromStdString(jobId));
    const std::filesystem::path tempPath = parentDir / nativePath(tempName);

    {
        QFile probe(qpath(tempPath));
        if (!probe.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            return {false, false, "Output directory is not writable: " + qpath(parentDir).toStdString(), nullptr};
        }
        probe.close();
        probe.remove();
    }

    const std::filesystem::path workDir = dataDirectory / "render-work" / jobId;
    std::filesystem::create_directories(workDir, ec);
    if (ec) {
        return {false, false, "Failed to create temporary render work directory: " + qpath(workDir).toStdString(), nullptr};
    }

    auto nextJob = std::make_unique<JobState>();
    nextJob->jobId = jobId;
    nextJob->generation = generation;
    nextJob->spec = spec;
    nextJob->ffmpegPath = *ffmpegPath;
    nextJob->tempPath = tempPath;
    nextJob->workDir = workDir;
    nextJob->analysisPath = workDir / "analysis.bin";
    nextJob->manifestPath = workDir / "manifest.json";
    nextJob->stemsBundle = stemsBundle;
    nextJob->stage = Stage::Decoding;
    nextJob->startedAtMs = wallClock.elapsed();
    nextJob->stageStartedAtMs = nextJob->startedAtMs;
    nextJob->warnings = spec.track.warnings;

    nextJob->widgetSummary = Json::array();
    for (const auto& widget : spec.widgets) {
        nextJob->widgetSummary.push_back({
            {"id", widget.package.card.at("id")},
            {"x", widget.x},
            {"y", widget.y},
            {"width", widget.width},
            {"height", widget.height},
            {"renderPadding", 0},
            {"frameClock", nullptr},
            {"parallelSlice", nullptr},
        });
    }

    Json initialPayload;
    {
        std::lock_guard lock(stateMutex);
        job = std::move(nextJob);
        initialPayload = buildJobJsonLocked(*job);
    }

    cancelFlag.store(false, std::memory_order_release);

    analysisThread = std::thread(&OfflineRenderManager::runAnalysisWorker, this, generation, std::move(spec),
                                 *ffmpegPath, tempPath, workDir, stemsBundle, jobId);
    return {true, false, {}, std::move(initialPayload)};
}

Json OfflineRenderManager::statusJson(const std::optional<std::string>& requestedJobId) const
{
    std::lock_guard lock(stateMutex);
    if (!job) {
        if (requestedJobId && !requestedJobId->empty()) {
            throw std::runtime_error("Unknown render job ID: " + *requestedJobId);
        }
        return {{"hasJob", false}, {"busy", false}, {"job", nullptr}};
    }
    if (requestedJobId && !requestedJobId->empty() && job->jobId != *requestedJobId) {
        throw std::runtime_error("Unknown render job ID: " + *requestedJobId);
    }
    return {
        {"hasJob", true},
        {"busy", isActiveStage(job->stage)},
        {"job", buildJobJsonLocked(*job)},
    };
}

Json OfflineRenderManager::cancelJob(const std::optional<std::string>& requestedJobId)
{
    std::uint64_t generation = 0;
    bool wasActive = false;
    {
        std::lock_guard lock(stateMutex);
        if (!job) {
            if (requestedJobId && !requestedJobId->empty()) {
                throw std::runtime_error("Unknown render job ID: " + *requestedJobId);
            }
            return {{"cancelled", false}, {"busy", false}, {"job", nullptr}};
        }
        if (requestedJobId && !requestedJobId->empty() && job->jobId != *requestedJobId) {
            throw std::runtime_error("Unknown render job ID: " + *requestedJobId);
        }
        wasActive = isActiveStage(job->stage);
        if (!wasActive) {
            return {{"cancelled", false}, {"busy", false}, {"job", buildJobJsonLocked(*job)}};
        }
        generation = job->generation;
        job->cancelRequested = true;
    }

    cancelFlag.store(true, std::memory_order_release);
    finishCancelled(generation);

    std::lock_guard lock(stateMutex);
    return {{"cancelled", true}, {"busy", false}, {"job", job ? buildJobJsonLocked(*job) : Json(nullptr)}};
}

OfflineRenderSampleFrame OfflineRenderManager::sampleFrame(const std::optional<std::string>& requestedJobId,
                                                           const std::string& sampleKind) const
{
    OfflineRenderSampleFrame out;
    std::lock_guard lock(stateMutex);
    if (!job) {
        out.error = "No offline render job exists";
        return out;
    }
    if (requestedJobId && !requestedJobId->empty() && job->jobId != *requestedJobId) {
        out.error = "Unknown render job ID: " + *requestedJobId;
        return out;
    }

    const SampleSnapshot* chosen = nullptr;
    std::string resolvedKind;
    if (sampleKind == "latest") {
        if (job->latestSample.valid) { chosen = &job->latestSample; resolvedKind = "latest"; }
        else if (job->representativeSample.valid) { chosen = &job->representativeSample; resolvedKind = "representative"; }
    } else if (sampleKind == "representative") {
        if (job->representativeSample.valid) { chosen = &job->representativeSample; resolvedKind = "representative"; }
        else if (job->latestSample.valid) { chosen = &job->latestSample; resolvedKind = "latest"; }
    } else {
        if (isActiveStage(job->stage)) {
            if (job->latestSample.valid) { chosen = &job->latestSample; resolvedKind = "latest"; }
            else if (job->representativeSample.valid) { chosen = &job->representativeSample; resolvedKind = "representative"; }
        } else {
            if (job->representativeSample.valid) { chosen = &job->representativeSample; resolvedKind = "representative"; }
            else if (job->latestSample.valid) { chosen = &job->latestSample; resolvedKind = "latest"; }
        }
    }

    if (!chosen || chosen->pngBytes.isEmpty()) {
        out.error = "No sample frame is available yet for job " + job->jobId + " (stage: " + stageName(job->stage) + ")";
        return out;
    }
    out.jobId = job->jobId;
    out.stage = stageName(job->stage);
    out.kind = resolvedKind;
    out.frameIndex = chosen->frameIndex;
    out.timestampSeconds = chosen->timestampSeconds;
    out.width = chosen->width;
    out.height = chosen->height;
    out.pngBytes = chosen->pngBytes;
    out.sha256 = chosen->sha256;
    out.available = true;
    return out;
}

void OfflineRenderManager::shutdown()
{
    cancelFlag.store(true, std::memory_order_release);
    activeGeneration.fetch_add(1, std::memory_order_acq_rel);

    stopAllWorkers(true);
    joinConcatThread();

    if (analysisThread.joinable()) {
        analysisThread.join();
    }

    std::filesystem::path workDir;
    std::filesystem::path tempPath;
    bool committed = false;
    {
        std::lock_guard lock(stateMutex);
        if (job) {
            workDir = job->workDir;
            tempPath = job->tempPath;
            committed = job->outputCommitted;
            if (isActiveStage(job->stage)) {
                job->cancelRequested = true;
                setStageLocked(*job, Stage::Cancelled);
            }
        }
    }
    cleanupJobFiles(workDir, tempPath, !committed);
    std::error_code ec;
    std::filesystem::remove_all(dataDirectory / "render-work", ec);
}

void OfflineRenderManager::runAnalysisWorker(std::uint64_t generation,
                                             OfflineRenderJobSpec spec,
                                             std::filesystem::path ffmpegPath,
                                             std::filesystem::path tempPath,
                                             std::filesystem::path workDir,
                                             std::filesystem::path stemsBundle,
                                             std::string jobId)
{
    const auto isCancelled = [this, generation]() -> bool {
        return cancelFlag.load(std::memory_order_acquire)
            || activeGeneration.load(std::memory_order_acquire) != generation;
    };

    const auto updateStageProgress = [this, generation](Stage stage, double progress) {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || job->stage != stage) return;
        job->stageProgress = std::clamp(progress, 0.0, 1.0);
    };

    auto finishWorker = [this, generation, workDir](std::optional<AnalysisReadyPayload> payload,
                                                    bool cancelled,
                                                    std::string errorMessage) {
        if (cancelled || !payload) {
            std::error_code ec;
            std::filesystem::remove_all(workDir, ec);
        }
        QMetaObject::invokeMethod(this, [this, generation, payload = std::move(payload), cancelled,
                                         errorMessage = std::move(errorMessage)]() mutable {
            onAnalysisComplete(generation, std::move(payload), cancelled, std::move(errorMessage));
        }, Qt::QueuedConnection);
    };

    spectrum::DecodeAudioOptions decodeOptions;
    auto decoded = spectrum::decodeAudioFile(
        spec.audioPath,
        decodeOptions,
        [&](double p) { updateStageProgress(Stage::Decoding, p); },
        isCancelled);

    if (isCancelled()) {
        finishWorker(std::nullopt, true, {});
        return;
    }
    if (!decoded) {
        const bool cancelled = decoded.error().code == spectrum::ErrorCode::Cancelled;
        finishWorker(std::nullopt, cancelled, "Audio decode failed: " + decoded.error().message);
        return;
    }

    const double totalDuration = decoded.value().durationSeconds();
    if (totalDuration <= 0.0) {
        finishWorker(std::nullopt, false, "Decoded audio has zero duration");
        return;
    }
    if (spec.startSeconds >= totalDuration) {
        finishWorker(std::nullopt, false, "Clip startSeconds exceeds audio duration");
        return;
    }

    {
        std::lock_guard lock(stateMutex);
        if (job && job->generation == generation) {
            job->sampleRate = decoded.value().sampleRate;
            job->channels = decoded.value().channels;
            job->totalDurationSeconds = totalDuration;
        }
    }

    spectrum::DecodedAudio analysisInput = std::move(decoded.value());
    std::string stemProvider;
    std::string stemModel;

    if (spec.audioSource != "mix") {
#ifdef MUSE_HAS_STEMS
        {
            std::lock_guard lock(stateMutex);
            if (job && job->generation == generation) setStageLocked(*job, Stage::Stems);
        }
        spectrum::OfflineStemOptions stemOptions;
        stemOptions.modelBundle = stemsBundle;
        stemOptions.runtimeDirectory = stemsBundle / "runtime";
        stemOptions.backend = spectrum::StemBackend::DirectML;
        const auto targetStem = parseStemEnum(spec.audioSource);
        stemOptions.stems = {targetStem};

        auto separated = spectrum::separateStemsOffline(
            analysisInput,
            stemOptions,
            [&](double p) { updateStageProgress(Stage::Stems, p); },
            isCancelled);

        if (!separated && !isCancelled() && separated.error().code == spectrum::ErrorCode::PreparationFailed) {
            const std::string dmlError = separated.error().message;
            {
                std::lock_guard lock(stateMutex);
                if (job && job->generation == generation) {
                    addWarningLocked(*job, "DirectML stem backend unavailable (" + dmlError + "); retrying on CPU backend");
                }
            }
            stemOptions.backend = spectrum::StemBackend::Cpu;
            separated = spectrum::separateStemsOffline(
                analysisInput,
                stemOptions,
                [&](double p) { updateStageProgress(Stage::Stems, p); },
                isCancelled);
        }

        if (isCancelled()) {
            finishWorker(std::nullopt, true, {});
            return;
        }
        if (!separated) {
            const bool cancelled = separated.error().code == spectrum::ErrorCode::Cancelled;
            finishWorker(std::nullopt, cancelled, "Offline stem separation failed: " + separated.error().message);
            return;
        }

        auto stemIt = separated.value().stems.find(targetStem);
        if (stemIt == separated.value().stems.end()) {
            finishWorker(std::nullopt, false, "Offline stem separation did not produce requested stem: " + spec.audioSource);
            return;
        }
        stemProvider = separated.value().provider;
        stemModel = qpath(separated.value().modelPath.filename()).toStdString();
        analysisInput = std::move(stemIt->second);
#else
        (void)stemsBundle;
        finishWorker(std::nullopt, false, "This build does not include offline stem separation support");
        return;
#endif
    }

    {
        std::lock_guard lock(stateMutex);
        if (job && job->generation == generation) setStageLocked(*job, Stage::Analyzing);
    }

    spectrum::OfflineAnalysisOptions analysisOptions;
    analysisOptions.analysis = AudioRuntime::analysisConfigFromSettings(spec.wallpaperSettings);
    analysisOptions.fps = spec.fps;
    analysisOptions.startSeconds = spec.startSeconds;
    analysisOptions.endSeconds = spec.endSeconds;
    analysisOptions.features = spectrum::Feature::All;
    analysisOptions.streamId = nextStreamId++;

    auto analyzed = spectrum::analyzeAudioOffline(
        analysisInput,
        analysisOptions,
        [&](double p) { updateStageProgress(Stage::Analyzing, p); },
        isCancelled);

    if (isCancelled()) {
        finishWorker(std::nullopt, true, {});
        return;
    }
    if (!analyzed) {
        const bool cancelled = analyzed.error().code == spectrum::ErrorCode::Cancelled;
        finishWorker(std::nullopt, cancelled, "Offline audio analysis failed: " + analyzed.error().message);
        return;
    }
    if (analyzed.value().frames.empty()) {
        finishWorker(std::nullopt, false, "Offline audio analysis produced zero frames for the requested clip range");
        return;
    }

    const auto probedEncoder = FfmpegMuxer::selectVideoEncoder(ffmpegPath, spec.width, spec.height);
    {
        std::lock_guard lock(stateMutex);
        if (job && job->generation == generation) {
            job->videoEncoder = probedEncoder.videoEncoder;
            job->videoPreset = probedEncoder.videoPreset;
            job->hardwareAccelerated = probedEncoder.hardwareAccelerated;
        }
    }

    if (isCancelled()) {
        finishWorker(std::nullopt, true, {});
        return;
    }

    std::error_code ec;
    std::filesystem::create_directories(workDir, ec);
    if (ec) {
        finishWorker(std::nullopt, false, "Failed to prepare temporary work directory for render worker");
        return;
    }

    const std::filesystem::path analysisPath = workDir / "analysis.bin";
    std::uint64_t representativeFrame = 0;
    std::string ioError;
    if (!muse::offline::writeAnalysisFile(analysisPath, analyzed.value(), &representativeFrame, ioError)) {
        finishWorker(std::nullopt, false, ioError);
        return;
    }

    if (isCancelled()) {
        finishWorker(std::nullopt, true, {});
        return;
    }

    (void)tempPath;
    (void)jobId;

    const std::uint64_t totalFrames = static_cast<std::uint64_t>(analyzed.value().frames.size());
    AnalysisReadyPayload ready;
    ready.totalDurationSeconds = analyzed.value().totalDurationSeconds;
    ready.clipStartSeconds = analyzed.value().clipStartSeconds;
    ready.clipEndSeconds = analyzed.value().clipEndSeconds;
    ready.estimatedBpm = analyzed.value().estimatedBpm;
    ready.averageBeatConfidence = analyzed.value().averageBeatConfidence;
    ready.referenceRmsDb = analyzed.value().referenceRmsDb;
    ready.totalFrames = totalFrames;
    ready.representativeFrame = representativeFrame;
    ready.initialTimestampSeconds = analyzed.value().frames.front().timestampSeconds;
    ready.selectedEncoder = probedEncoder;
    ready.stemProvider = std::move(stemProvider);
    ready.stemModel = std::move(stemModel);

    finishWorker(std::move(ready), false, {});
}

void OfflineRenderManager::onAnalysisComplete(std::uint64_t generation,
                                              std::optional<AnalysisReadyPayload> payload,
                                              bool cancelled,
                                              std::string errorMessage)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    if (cancelled || cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }
    if (!payload) {
        failJob(generation, errorMessage.empty() ? "Offline audio analysis failed" : errorMessage);
        return;
    }

    WorkerLaunchParams worker0Params;
    std::filesystem::path manifest0Path;
    std::string manifestError;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        job->totalDurationSeconds = payload->totalDurationSeconds;
        job->clipStartSeconds = payload->clipStartSeconds;
        job->clipEndSeconds = payload->clipEndSeconds;
        job->estimatedBpm = payload->estimatedBpm;
        job->averageBeatConfidence = payload->averageBeatConfidence;
        job->referenceRmsDb = payload->referenceRmsDb;
        job->stemProvider = std::move(payload->stemProvider);
        job->stemModel = std::move(payload->stemModel);
        job->totalFrames = payload->totalFrames;
        job->representativeTargetFrame = payload->representativeFrame;
        job->hasExactRepresentative = false;
        job->initialTimestampSeconds = payload->initialTimestampSeconds;
        job->selectedEncoder = payload->selectedEncoder;
        job->videoEncoder = payload->selectedEncoder.videoEncoder;
        job->videoPreset = payload->selectedEncoder.videoPreset;
        job->hardwareAccelerated = payload->selectedEncoder.hardwareAccelerated;
        job->outputDurationSeconds = job->spec.fps > 0.0
            ? static_cast<double>(payload->totalFrames) / job->spec.fps : 0.0;
        job->maxEligibleWorkers = computeMaxParallelWorkers(payload->totalFrames, job->spec.fps);
        job->workerCount = 1;
        job->parallelSlice = std::nullopt;
        job->sliceBoundaries.clear();
        job->multiWorkerActive = false;
        job->decisionMade = (job->maxEligibleWorkers <= 1);
        job->completedWorkerCount = 0;
        setStageLocked(*job, Stage::Preparing);

        manifest0Path = job->workDir / "manifest-0.json";
        job->manifestPath = manifest0Path;

        worker0Params.workerIndex = 0;
        worker0Params.waitForStart = (job->maxEligibleWorkers >= 2);
        worker0Params.warmupStartFrame = 0;
        worker0Params.outputStartFrame = 0;
        worker0Params.endFrame = payload->totalFrames;
        worker0Params.videoOnly = false;
        worker0Params.videoThreads = 0;
        worker0Params.framePoolSlots = FfmpegMuxer::defaultFramePoolSlots;
        worker0Params.outputPath = job->spec.outputPath;
        worker0Params.tempPath = job->tempPath;
        worker0Params.overwrite = job->spec.overwrite;
        worker0Params.ownsRepresentative = true;
        worker0Params.initialTimestampSeconds = payload->initialTimestampSeconds;
        if (job->decisionMade) {
            job->sliceBoundaries = {0, payload->totalFrames};
        }

        writeWorkerManifest(*job, worker0Params, manifest0Path, manifestError);
    }

    if (!manifestError.empty()) {
        failJob(generation, manifestError);
        return;
    }

    stopAllWorkers(false);
    joinConcatThread();

    std::string jobError;
    if (!ensureWorkerJobObject(jobError)) {
        failJob(generation, jobError);
        return;
    }

    std::string spawnError;
    if (!spawnWorkerProcess(generation, worker0Params, manifest0Path, spawnError)) {
        failJob(generation, spawnError);
        return;
    }
}

bool OfflineRenderManager::ensureWorkerJobObject(std::string& error)
{
#ifdef _WIN32
    std::lock_guard lock(workerProcMutex);
    if (workerJobHandle) return true;
    HANDLE jobObj = CreateJobObjectW(nullptr, nullptr);
    if (!jobObj) {
        error = "Failed to create Windows Job Object for render workers: " + win32ErrorString(GetLastError());
        return false;
    }
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION jobLimits{};
    jobLimits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    if (!SetInformationJobObject(jobObj, JobObjectExtendedLimitInformation, &jobLimits, sizeof(jobLimits))) {
        const DWORD err = GetLastError();
        CloseHandle(jobObj);
        error = "Failed to configure Windows Job Object limits: " + win32ErrorString(err);
        return false;
    }
    workerJobHandle = jobObj;
    return true;
#else
    error = "Headless render workers are only implemented for Windows in this build";
    return false;
#endif
}

bool OfflineRenderManager::writeWorkerManifest(const JobState& state,
                                               const WorkerLaunchParams& params,
                                               const std::filesystem::path& manifestPath,
                                               std::string& error) const
{
    Json widgetsJson = Json::array();
    for (const auto& w : state.spec.widgets) {
        widgetsJson.push_back({
            {"id", w.package.card.at("id")},
            {"directory", qpath(w.package.directory).toStdString()},
            {"entry", w.package.entry},
            {"settings", w.settings},
            {"x", w.x},
            {"y", w.y},
            {"width", w.width},
            {"height", w.height},
            {"mediaCapable", w.mediaCapable},
            {"showLyrics", w.showLyrics},
        });
    }

    Json manifestJson{
        {"schemaVersion", 1},
        {"jobId", state.jobId},
        {"workerIndex", params.workerIndex},
        {"waitForStart", params.waitForStart},
        {"analysisPath", qpath(state.analysisPath).toStdString()},
        {"workDir", qpath(state.workDir).toStdString()},
        {"audioPath", qpath(state.spec.audioPath).toStdString()},
        {"audioSource", state.spec.audioSource},
        {"ffmpegPath", qpath(state.ffmpegPath).toStdString()},
        {"outputPath", qpath(params.outputPath).toStdString()},
        {"tempPath", qpath(params.tempPath).toStdString()},
        {"overwrite", params.overwrite},
        {"videoOnly", params.videoOnly},
        {"videoThreads", params.videoThreads},
        {"framePoolSlots", params.framePoolSlots},
        {"width", state.spec.width},
        {"height", state.spec.height},
        {"fps", state.spec.fps},
        {"warmupStartFrame", params.warmupStartFrame},
        {"outputStartFrame", params.outputStartFrame},
        {"endFrame", params.endFrame},
        {"representativeFrame", state.representativeTargetFrame},
        {"ownsRepresentative", params.ownsRepresentative},
        {"initialTimestampSeconds", params.initialTimestampSeconds},
        {"totalDurationSeconds", state.totalDurationSeconds},
        {"lightTheme", state.spec.lightTheme},
        {"encoder", {
            {"videoEncoder", state.selectedEncoder.videoEncoder},
            {"videoPreset", state.selectedEncoder.videoPreset},
            {"hardwareAccelerated", state.selectedEncoder.hardwareAccelerated},
        }},
        {"wallpaper", {
            {"id", state.spec.wallpaperPackage.card.at("id")},
            {"directory", qpath(state.spec.wallpaperPackage.directory).toStdString()},
            {"entry", state.spec.wallpaperPackage.entry},
            {"settings", state.spec.wallpaperSettings},
        }},
        {"widgets", std::move(widgetsJson)},
        {"track", {
            {"present", state.spec.track.present},
            {"title", state.spec.track.title},
            {"artist", state.spec.track.artist},
            {"album", state.spec.track.album},
            {"coverDataUrl", state.spec.track.coverDataUrl},
            {"lyrics", state.spec.track.lyrics},
        }},
    };

    std::ofstream manifestStream(manifestPath, std::ios::binary | std::ios::trunc);
    if (!manifestStream) {
        error = "Failed to open temporary worker manifest for writing";
        return false;
    }
    const std::string dump = manifestJson.dump();
    manifestStream.write(dump.data(), static_cast<std::streamsize>(dump.size()));
    manifestStream.flush();
    if (!manifestStream) {
        error = "Failed writing temporary worker manifest";
        return false;
    }
    return true;
}

bool OfflineRenderManager::spawnWorkerProcess(std::uint64_t generation,
                                              const WorkerLaunchParams& params,
                                              const std::filesystem::path& manifestPath,
                                              std::string& error)
{
#ifdef _WIN32
    const std::filesystem::path workerExe = resolveWorkerExecutable();
    std::error_code ec;
    if (workerExe.empty() || !std::filesystem::is_regular_file(workerExe, ec) || ec) {
        error = "Offline render worker executable not found: " + qpath(workerExe).toStdString();
        return false;
    }

    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE stdinRead = nullptr, stdinWrite = nullptr;
    HANDLE stdoutRead = nullptr, stdoutWrite = nullptr;
    HANDLE stderrRead = nullptr, stderrWrite = nullptr;

    if (!CreatePipe(&stdinRead, &stdinWrite, &sa, 16 * 1024)) {
        error = "Failed to create render worker stdin pipe: " + win32ErrorString(GetLastError());
        return false;
    }
    SetHandleInformation(stdinWrite, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&stdoutRead, &stdoutWrite, &sa, 256 * 1024)) {
        const DWORD err = GetLastError();
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        error = "Failed to create render worker stdout pipe: " + win32ErrorString(err);
        return false;
    }
    SetHandleInformation(stdoutRead, HANDLE_FLAG_INHERIT, 0);

    if (!CreatePipe(&stderrRead, &stderrWrite, &sa, 64 * 1024)) {
        const DWORD err = GetLastError();
        CloseHandle(stdinRead);
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        CloseHandle(stdoutWrite);
        error = "Failed to create render worker stderr pipe: " + win32ErrorString(err);
        return false;
    }
    SetHandleInformation(stderrRead, HANDLE_FLAG_INHERIT, 0);

    std::wstring cmdLine = quoteWindowsArg(workerExe.wstring())
        + L" --render-worker " + quoteWindowsArg(manifestPath.wstring());
    std::vector<wchar_t> envBlock = buildWorkerEnvironmentBlock();

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = stdinRead;
    si.hStdOutput = stdoutWrite;
    si.hStdError = stderrWrite;

    PROCESS_INFORMATION pi{};
    const BOOL created = CreateProcessW(
        workerExe.wstring().c_str(),
        cmdLine.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW | CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT,
        envBlock.data(),
        nullptr,
        &si,
        &pi);

    CloseHandle(stdinRead);
    CloseHandle(stdoutWrite);
    CloseHandle(stderrWrite);

    if (!created) {
        const DWORD err = GetLastError();
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        CloseHandle(stderrRead);
        error = "Failed to spawn headless render worker process: " + win32ErrorString(err);
        return false;
    }

    {
        std::lock_guard lock(workerProcMutex);
        HANDLE jobObj = static_cast<HANDLE>(workerJobHandle);
        if (!jobObj || !AssignProcessToJobObject(jobObj, pi.hProcess)) {
            const DWORD err = jobObj ? GetLastError() : ERROR_CANCELLED;
            TerminateProcess(pi.hProcess, 1);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            CloseHandle(stdinWrite);
            CloseHandle(stdoutRead);
            CloseHandle(stderrRead);
            error = "Failed to assign render worker process to Windows Job Object: " + win32ErrorString(err);
            return false;
        }
    }

    if (ResumeThread(pi.hThread) == static_cast<DWORD>(-1)) {
        const DWORD err = GetLastError();
        TerminateProcess(pi.hProcess, 1);
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
        CloseHandle(stdinWrite);
        CloseHandle(stdoutRead);
        CloseHandle(stderrRead);
        error = "Failed to resume render worker process: " + win32ErrorString(err);
        return false;
    }
    CloseHandle(pi.hThread);

    auto worker = std::make_unique<WorkerProcess>();
    worker->index = params.workerIndex;
    worker->warmupStartFrame = params.warmupStartFrame;
    worker->outputStartFrame = params.outputStartFrame;
    worker->endFrame = params.endFrame;
    worker->manifestPath = manifestPath;
    if (params.videoOnly) {
        worker->segmentPath = params.outputPath;
        worker->segmentTempPath = params.tempPath;
    }
    worker->processHandle = pi.hProcess;
    worker->stdinHandle = stdinWrite;
    worker->stdoutHandle = stdoutRead;
    worker->stderrHandle = stderrRead;

    WorkerProcess* rawWorker = worker.get();
    const int workerIndex = params.workerIndex;

    rawWorker->stderrThread = std::thread([rawWorker, stderrRead] {
        char chunk[4096];
        DWORD readBytes = 0;
        while (ReadFile(stderrRead, chunk, sizeof(chunk), &readBytes, nullptr) && readBytes > 0) {
            std::lock_guard lock(rawWorker->stderrMutex);
            if (rawWorker->stderrBuffer.size() < maxWorkerStderrBytes) {
                const std::size_t take = std::min<std::size_t>(
                    readBytes, maxWorkerStderrBytes - rawWorker->stderrBuffer.size());
                rawWorker->stderrBuffer.append(chunk, take);
            }
        }
    });

    rawWorker->stdoutThread = std::thread([this, generation, workerIndex, rawWorker, stdoutRead, procHandle = pi.hProcess] {
        std::string pending;
        char chunk[8192];
        DWORD readBytes = 0;
        bool hadTerminalEvent = false;

        while (ReadFile(stdoutRead, chunk, sizeof(chunk), &readBytes, nullptr) && readBytes > 0) {
            pending.append(chunk, readBytes);
            std::size_t nl = 0;
            while ((nl = pending.find('\n')) != std::string::npos) {
                std::string line = pending.substr(0, nl);
                pending.erase(0, nl + 1);
                if (!line.empty() && line.back() == '\r') line.pop_back();
                if (line.empty()) continue;
                try {
                    const Json evt = Json::parse(line);
                    if (evt.is_object()) {
                        const auto type = evt.value("type", std::string());
                        if (type == "completed" || type == "failed" || type == "cancelled") {
                            hadTerminalEvent = true;
                        }
                        processWorkerEvent(generation, workerIndex, evt);
                    }
                } catch (const std::exception&) {
                }
            }
        }

        int exitCode = -1;
        if (WaitForSingleObject(procHandle, 1500) == WAIT_OBJECT_0) {
            DWORD code = 0;
            if (GetExitCodeProcess(procHandle, &code)) {
                exitCode = static_cast<int>(code);
            }
        }

        std::string stderrCopy;
        {
            std::lock_guard lock(rawWorker->stderrMutex);
            stderrCopy = rawWorker->stderrBuffer;
        }

        QMetaObject::invokeMethod(this, [this, generation, workerIndex, hadTerminalEvent, exitCode,
                                         stderrCopy = std::move(stderrCopy)]() mutable {
            onWorkerExited(generation, workerIndex, hadTerminalEvent, exitCode, std::move(stderrCopy));
        }, Qt::QueuedConnection);
    });

    {
        std::lock_guard lock(workerProcMutex);
        if (workerIndex >= 0 && static_cast<std::size_t>(workerIndex) >= workerProcesses.size()) {
            workerProcesses.resize(static_cast<std::size_t>(workerIndex) + 1);
        }
        workerProcesses[static_cast<std::size_t>(workerIndex)] = std::move(worker);
    }
    return true;
#else
    (void)generation;
    (void)params;
    (void)manifestPath;
    error = "Headless render workers are only implemented for Windows in this build";
    return false;
#endif
}

bool OfflineRenderManager::sendCommandToWorker(int workerIndex, const Json& command)
{
#ifdef _WIN32
    const std::string line = command.dump() + "\n";
    std::lock_guard lock(workerProcMutex);
    if (workerIndex < 0 || static_cast<std::size_t>(workerIndex) >= workerProcesses.size()) return false;
    auto& proc = workerProcesses[static_cast<std::size_t>(workerIndex)];
    if (!proc || !proc->stdinHandle) return false;
    HANDLE pipe = static_cast<HANDLE>(proc->stdinHandle);
    const char* ptr = line.data();
    std::size_t remaining = line.size();
    while (remaining > 0) {
        DWORD written = 0;
        if (!WriteFile(pipe, ptr, static_cast<DWORD>(remaining), &written, nullptr) || written == 0) {
            return false;
        }
        ptr += written;
        remaining -= written;
    }
    return true;
#else
    (void)workerIndex;
    (void)command;
    return false;
#endif
}

void OfflineRenderManager::handleWorkerReady(std::uint64_t generation, int workerIndex, bool parallelSlice)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    if (cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }
    if (workerIndex != 0) return;

    bool shouldSendStart = false;
    Json startCommand0;
    std::vector<std::pair<WorkerLaunchParams, std::filesystem::path>> extraWorkers;
    std::filesystem::path seg0Path;
    std::filesystem::path seg0TempPath;
    std::uint64_t slice0End = 0;
    std::string manifestError;

    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || !isActiveStage(job->stage)) return;
        job->parallelSlice = parallelSlice;
        if (job->decisionMade) return;
        job->decisionMade = true;
        shouldSendStart = true;

        const int resolvedK = parallelSlice ? job->maxEligibleWorkers : 1;
        if (resolvedK <= 1) {
            job->workerCount = 1;
            job->multiWorkerActive = false;
            job->sliceBoundaries = {0, job->totalFrames};
            slice0End = job->totalFrames;
            startCommand0 = {
                {"type", "start"},
                {"warmupStartFrame", 0},
                {"outputStartFrame", 0},
                {"endFrame", job->totalFrames},
                {"videoOnly", false},
                {"outputPath", qpath(job->spec.outputPath).toStdString()},
                {"tempPath", qpath(job->tempPath).toStdString()},
                {"overwrite", job->spec.overwrite},
                {"videoThreads", 0},
                {"ownsRepresentative", true},
                {"framePoolSlots", FfmpegMuxer::defaultFramePoolSlots},
            };
        } else {
            const double lyricsOffsetMs = extractLyricsOffsetMs(job->spec.wallpaperSettings);
            const auto slices = planParallelSlices(
                job->totalFrames,
                job->spec.fps,
                job->clipStartSeconds,
                job->spec.track.lyrics,
                lyricsOffsetMs,
                resolvedK);

            const int actualK = static_cast<int>(slices.size());
            if (actualK <= 1) {
                job->workerCount = 1;
                job->multiWorkerActive = false;
                job->sliceBoundaries = {0, job->totalFrames};
                slice0End = job->totalFrames;
                startCommand0 = {
                    {"type", "start"},
                    {"warmupStartFrame", 0},
                    {"outputStartFrame", 0},
                    {"endFrame", job->totalFrames},
                    {"videoOnly", false},
                    {"outputPath", qpath(job->spec.outputPath).toStdString()},
                    {"tempPath", qpath(job->tempPath).toStdString()},
                    {"overwrite", job->spec.overwrite},
                    {"videoThreads", 0},
                    {"ownsRepresentative", true},
                    {"framePoolSlots", FfmpegMuxer::defaultFramePoolSlots},
                };
            } else {
                job->workerCount = actualK;
                job->multiWorkerActive = true;
                job->sliceBoundaries.clear();
                job->sliceBoundaries.reserve(static_cast<std::size_t>(actualK) + 1);
                for (const auto& s : slices) job->sliceBoundaries.push_back(s.outputStartFrame);
                job->sliceBoundaries.push_back(slices.back().endFrame);

                const int videoThreads = job->selectedEncoder.hardwareAccelerated
                    ? 0 : std::max(2, detectLogicalCoreCount() / actualK);
                const std::size_t poolSlots = actualK >= 3 ? 6 : FfmpegMuxer::defaultFramePoolSlots;

                seg0Path = job->workDir / "seg-0.mp4";
                seg0TempPath = job->workDir / "seg-0.tmp.mp4";
                slice0End = slices[0].endFrame;
                const bool repIn0 = job->representativeTargetFrame >= slices[0].outputStartFrame
                    && job->representativeTargetFrame < slices[0].endFrame;

                startCommand0 = {
                    {"type", "start"},
                    {"warmupStartFrame", slices[0].warmupStartFrame},
                    {"outputStartFrame", slices[0].outputStartFrame},
                    {"endFrame", slices[0].endFrame},
                    {"videoOnly", true},
                    {"outputPath", qpath(seg0Path).toStdString()},
                    {"tempPath", qpath(seg0TempPath).toStdString()},
                    {"overwrite", true},
                    {"videoThreads", videoThreads},
                    {"ownsRepresentative", repIn0},
                    {"framePoolSlots", poolSlots},
                };

                for (int i = 1; i < actualK; ++i) {
                    const auto& s = slices[static_cast<std::size_t>(i)];
                    WorkerLaunchParams p;
                    p.workerIndex = i;
                    p.waitForStart = false;
                    p.warmupStartFrame = s.warmupStartFrame;
                    p.outputStartFrame = s.outputStartFrame;
                    p.endFrame = s.endFrame;
                    p.videoOnly = true;
                    p.videoThreads = videoThreads;
                    p.framePoolSlots = poolSlots;
                    p.outputPath = job->workDir / ("seg-" + std::to_string(i) + ".mp4");
                    p.tempPath = job->workDir / ("seg-" + std::to_string(i) + ".tmp.mp4");
                    p.overwrite = true;
                    p.ownsRepresentative = job->representativeTargetFrame >= s.outputStartFrame
                        && job->representativeTargetFrame < s.endFrame;
                    p.initialTimestampSeconds = job->clipStartSeconds
                        + (job->spec.fps > 0.0 ? static_cast<double>(s.warmupStartFrame) / job->spec.fps : 0.0);

                    const std::filesystem::path manifestPath = job->workDir / ("manifest-" + std::to_string(i) + ".json");
                    if (!writeWorkerManifest(*job, p, manifestPath, manifestError)) {
                        break;
                    }
                    extraWorkers.emplace_back(std::move(p), manifestPath);
                }
            }
        }
    }

    if (!manifestError.empty()) {
        failJob(generation, manifestError);
        return;
    }

    if (!shouldSendStart) return;

    {
        std::lock_guard lock(workerProcMutex);
        if (!workerProcesses.empty() && workerProcesses[0]) {
            workerProcesses[0]->warmupStartFrame = 0;
            workerProcesses[0]->outputStartFrame = 0;
            workerProcesses[0]->endFrame = slice0End;
            if (!seg0Path.empty()) {
                workerProcesses[0]->segmentPath = seg0Path;
                workerProcesses[0]->segmentTempPath = seg0TempPath;
            }
        }
    }

    if (!sendCommandToWorker(0, startCommand0)) {
        failJob(generation, "Failed to dispatch start command to render worker 0");
        return;
    }

    for (const auto& [params, manifestPath] : extraWorkers) {
        std::string spawnError;
        if (!spawnWorkerProcess(generation, params, manifestPath, spawnError)) {
            failJob(generation, spawnError);
            return;
        }
    }
}

void OfflineRenderManager::processWorkerEvent(std::uint64_t generation, int workerIndex, const Json& event)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    const std::string type = event.value("type", std::string());

    if (type == "ready") {
        const bool parallelCap = event.value("parallelSlice", false);
        QMetaObject::invokeMethod(this, [this, generation, workerIndex, parallelCap] {
            handleWorkerReady(generation, workerIndex, parallelCap);
        }, Qt::QueuedConnection);
        return;
    }

    if (type == "stage") {
        const std::string stageStr = event.value("stage", std::string());
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || !isActiveStage(job->stage)) return;

        if (!job->multiWorkerActive) {
            Stage next = job->stage;
            if (stageStr == "preparing") next = Stage::Preparing;
            else if (stageStr == "rendering") next = Stage::Rendering;
            else if (stageStr == "muxing") next = Stage::Muxing;
            if (next != job->stage) {
                setStageLocked(*job, next);
            }
            if (event.contains("stageProgress") && event["stageProgress"].is_number()) {
                job->stageProgress = std::clamp(event["stageProgress"].get<double>(), 0.0, 1.0);
            }
            if (event.contains("currentFrame") && event["currentFrame"].is_number_unsigned()) {
                job->currentFrame = event["currentFrame"].get<std::uint64_t>();
            }
            if (event.contains("totalFrames") && event["totalFrames"].is_number_unsigned()) {
                job->totalFrames = event["totalFrames"].get<std::uint64_t>();
            }
        } else {
            if (stageStr == "rendering" && job->stage == Stage::Preparing) {
                setStageLocked(*job, Stage::Rendering);
            }
        }
        if (event.contains("diagnostics") && event["diagnostics"].is_object()) {
            if (workerIndex == 0 || job->surfaceDiagnostics.empty()) {
                job->surfaceDiagnostics = event["diagnostics"];
            }
        }
        return;
    }

    if (type == "progress") {
        std::uint64_t workerCompleted = 0;
        if (event.contains("currentFrame") && event["currentFrame"].is_number_unsigned()) {
            workerCompleted = event["currentFrame"].get<std::uint64_t>();
        }
        std::uint64_t aggregateFrames = workerCompleted;
        {
            std::lock_guard lock(workerProcMutex);
            if (workerIndex >= 0 && static_cast<std::size_t>(workerIndex) < workerProcesses.size()
                && workerProcesses[static_cast<std::size_t>(workerIndex)]) {
                auto& wp = workerProcesses[static_cast<std::size_t>(workerIndex)];
                const std::uint64_t limit = wp->outputFrameCount();
                wp->completedFrames.store(limit > 0 ? std::min(workerCompleted, limit) : workerCompleted,
                                          std::memory_order_release);
            }
            aggregateFrames = 0;
            for (const auto& wp : workerProcesses) {
                if (wp) aggregateFrames += wp->completedFrames.load(std::memory_order_acquire);
            }
        }

        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || !isActiveStage(job->stage)) return;
        if (job->stage == Stage::Preparing) setStageLocked(*job, Stage::Rendering);
        if (job->stage == Stage::Rendering) {
            if (!job->multiWorkerActive && event.contains("totalFrames") && event["totalFrames"].is_number_unsigned()) {
                job->totalFrames = event["totalFrames"].get<std::uint64_t>();
            }
            job->currentFrame = job->totalFrames > 0 ? std::min(aggregateFrames, job->totalFrames) : aggregateFrames;
            job->stageProgress = job->totalFrames > 0
                ? std::clamp(static_cast<double>(job->currentFrame) / static_cast<double>(job->totalFrames), 0.0, 1.0)
                : 0.0;
        }
        return;
    }

    if (type == "encoder") {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        job->videoEncoder = event.value("videoEncoder", job->videoEncoder);
        job->videoPreset = event.value("videoPreset", job->videoPreset);
        job->hardwareAccelerated = event.value("hardwareAccelerated", job->hardwareAccelerated);
        job->framePoolSlots = event.value("framePoolSlots", job->framePoolSlots);
        return;
    }

    if (type == "widgetReady") {
        const std::size_t idx = event.value("index", std::size_t{0});
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || idx >= job->widgetSummary.size()) return;
        job->widgetSummary[idx]["frameClock"] = event.value("frameClock", true);
        if (event.contains("parallelSlice") && event["parallelSlice"].is_boolean()) {
            job->widgetSummary[idx]["parallelSlice"] = event["parallelSlice"].get<bool>();
        }
        return;
    }

    if (type == "widgetPadding") {
        const std::size_t idx = event.value("index", std::size_t{0});
        const int padding = event.value("renderPadding", 0);
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || idx >= job->widgetSummary.size()) return;
        job->widgetSummary[idx]["renderPadding"] = padding;
        return;
    }

    if (type == "warning") {
        const std::string message = event.value("message", std::string());
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        addWarningLocked(*job, message);
        return;
    }

    if (type == "sample") {
        const std::string pathStr = event.value("path", std::string());
        if (pathStr.empty()) return;
        const std::filesystem::path samplePath = nativePath(QString::fromStdString(pathStr));
        QFile file(qpath(samplePath));
        QByteArray bytes;
        if (file.open(QIODevice::ReadOnly)) {
            bytes = file.readAll();
            file.close();
        }
        std::error_code ec;
        std::filesystem::remove(samplePath, ec);
        if (bytes.isEmpty()) return;

        SampleSnapshot snap;
        snap.valid = true;
        snap.frameIndex = event.value("frameIndex", std::uint64_t{0});
        snap.timestampSeconds = event.value("timestampSeconds", 0.0);
        snap.energy = event.value("energy", 0.0);
        snap.width = event.value("width", 0);
        snap.height = event.value("height", 0);
        snap.sha256 = event.value("sha256", std::string());
        if (snap.sha256.empty()) {
            snap.sha256 = QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().toStdString();
        }
        snap.pngBytes = std::move(bytes);

        const bool isLatest = event.value("latest", true);
        const bool isRepresentative = event.value("representative", false);

        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        if (isLatest) {
            job->latestSample = snap;
        }
        if (isRepresentative && snap.frameIndex == job->representativeTargetFrame) {
            job->representativeSample = std::move(snap);
            job->hasExactRepresentative = true;
        } else if (!job->hasExactRepresentative && (isRepresentative || !job->representativeSample.valid)) {
            job->representativeSample = std::move(snap);
        }
        return;
    }

    if (type == "completed") {
        const std::uint64_t outSize = event.value("outputFileSize", std::uint64_t{0});
        const double outDur = event.value("outputDurationSeconds", 0.0);
        const std::string ffmpegStderr = event.value("ffmpegStderr", std::string());
        const Json diag = event.contains("diagnostics") && event["diagnostics"].is_object()
            ? event["diagnostics"] : Json::object();

        QMetaObject::invokeMethod(this, [this, generation, workerIndex, outSize, outDur, ffmpegStderr, diag] {
            onWorkerCompleted(generation, workerIndex, outSize, outDur, ffmpegStderr, diag);
        }, Qt::QueuedConnection);
        return;
    }

    if (type == "failed") {
        const std::string errorMsg = event.value("error", std::string("Render worker failed"));
        const std::string ffmpegStderr = event.value("ffmpegStderr", std::string());
        const Json diag = event.contains("diagnostics") && event["diagnostics"].is_object()
            ? event["diagnostics"] : Json::object();

        QMetaObject::invokeMethod(this, [this, generation, errorMsg, ffmpegStderr, diag] {
            if (activeGeneration.load(std::memory_order_acquire) != generation) return;
            {
                std::lock_guard lock(stateMutex);
                if (job && job->generation == generation) {
                    if (!ffmpegStderr.empty()) job->ffmpegStderr = ffmpegStderr;
                    if (!diag.empty()) job->surfaceDiagnostics = diag;
                }
            }
            failJob(generation, errorMsg);
        }, Qt::QueuedConnection);
        return;
    }

    if (type == "cancelled") {
        const Json diag = event.contains("diagnostics") && event["diagnostics"].is_object()
            ? event["diagnostics"] : Json::object();
        QMetaObject::invokeMethod(this, [this, generation, diag] {
            if (activeGeneration.load(std::memory_order_acquire) != generation) return;
            {
                std::lock_guard lock(stateMutex);
                if (job && job->generation == generation && !diag.empty()) {
                    job->surfaceDiagnostics = diag;
                }
            }
            finishCancelled(generation);
        }, Qt::QueuedConnection);
    }
}

void OfflineRenderManager::onWorkerCompleted(std::uint64_t generation,
                                             int workerIndex,
                                             std::uint64_t outSize,
                                             double outDur,
                                             std::string ffmpegStderr,
                                             Json diag)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    if (cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }

    std::uint64_t aggregateFrames = 0;
    {
        std::lock_guard lock(workerProcMutex);
        if (workerIndex >= 0 && static_cast<std::size_t>(workerIndex) < workerProcesses.size()
            && workerProcesses[static_cast<std::size_t>(workerIndex)]) {
            auto& wp = workerProcesses[static_cast<std::size_t>(workerIndex)];
            if (wp->completed.exchange(true, std::memory_order_acq_rel)) {
                return;
            }
            wp->completedFrames.store(wp->outputFrameCount(), std::memory_order_release);
        }
        for (const auto& wp : workerProcesses) {
            if (wp) aggregateFrames += wp->completedFrames.load(std::memory_order_acquire);
        }
    }

    bool singleWorkerDone = false;
    bool readyToConcat = false;
    std::filesystem::path workDir;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || !isActiveStage(job->stage)) return;
        if (!ffmpegStderr.empty()) {
            if (!job->ffmpegStderr.empty()) job->ffmpegStderr += "\n";
            job->ffmpegStderr += ffmpegStderr;
        }
        if (!diag.empty() && (workerIndex == 0 || job->surfaceDiagnostics.empty())) {
            job->surfaceDiagnostics = std::move(diag);
        }

        if (!job->multiWorkerActive) {
            job->outputFileSize = outSize;
            if (outDur > 0.0) job->outputDurationSeconds = outDur;
            job->outputCommitted = true;
            job->currentFrame = job->totalFrames;
            setStageLocked(*job, Stage::Completed);
            workDir = job->workDir;
            singleWorkerDone = true;
        } else {
            job->completedWorkerCount += 1;
            job->currentFrame = job->totalFrames > 0 ? std::min(aggregateFrames, job->totalFrames) : aggregateFrames;
            if (job->stage == Stage::Rendering && job->totalFrames > 0) {
                job->stageProgress = std::clamp(
                    static_cast<double>(job->currentFrame) / static_cast<double>(job->totalFrames), 0.0, 1.0);
            }
            if (job->completedWorkerCount >= job->workerCount) {
                readyToConcat = true;
            }
        }
    }

    if (singleWorkerDone) {
        stopAllWorkers(true);
        cleanupJobFiles(workDir, {}, false);
        return;
    }

    if (readyToConcat) {
        startConcatMuxing(generation);
    }
}

void OfflineRenderManager::startConcatMuxing(std::uint64_t generation)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    if (cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }

    FfmpegMuxer::ConcatConfig concatConfig;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation || !isActiveStage(job->stage)) return;
        setStageLocked(*job, Stage::Muxing);
        job->currentFrame = job->totalFrames;

        concatConfig.ffmpegPath = job->ffmpegPath;
        concatConfig.concatListPath = job->workDir / "concat.txt";
        concatConfig.audioPath = job->spec.audioPath;
        concatConfig.outputPath = job->spec.outputPath;
        concatConfig.tempPath = job->tempPath;
        concatConfig.overwrite = job->spec.overwrite;
        concatConfig.clipStartSeconds = job->clipStartSeconds;
        concatConfig.clipDurationSeconds = job->outputDurationSeconds;
        for (int i = 0; i < job->workerCount; ++i) {
            concatConfig.segmentPaths.push_back(job->workDir / ("seg-" + std::to_string(i) + ".mp4"));
        }
    }

    concatConfig.assignToJob = [this](void* procHandle) -> bool {
#ifdef _WIN32
        if (cancelFlag.load(std::memory_order_acquire)) return false;
        std::lock_guard lock(workerProcMutex);
        HANDLE jobObj = static_cast<HANDLE>(workerJobHandle);
        if (!jobObj || cancelFlag.load(std::memory_order_acquire)) return false;
        return AssignProcessToJobObject(jobObj, static_cast<HANDLE>(procHandle)) != FALSE;
#else
        (void)procHandle;
        return false;
#endif
    };

    joinConcatThread();
    concatThread = std::thread([this, generation, config = std::move(concatConfig)]() mutable {
        auto result = FfmpegMuxer::concatSegmentsWithAudio(config, cancelFlag);
        QMetaObject::invokeMethod(this, [this, generation, result = std::move(result)]() mutable {
            onConcatComplete(generation, std::move(result));
        }, Qt::QueuedConnection);
    });
}

void OfflineRenderManager::onConcatComplete(std::uint64_t generation, FfmpegMuxer::ConcatResult result)
{
    joinConcatThread();
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    if (result.cancelled || cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }
    if (!result.ok) {
        {
            std::lock_guard lock(stateMutex);
            if (job && job->generation == generation && !result.stderrText.empty()) {
                if (!job->ffmpegStderr.empty()) job->ffmpegStderr += "\n";
                job->ffmpegStderr += result.stderrText;
            }
        }
        failJob(generation, result.error.empty() ? "FFmpeg concat muxing failed" : result.error);
        return;
    }

    std::filesystem::path workDir;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        job->outputFileSize = result.outputFileSize;
        job->outputCommitted = true;
        if (!result.stderrText.empty()) {
            if (!job->ffmpegStderr.empty()) job->ffmpegStderr += "\n";
            job->ffmpegStderr += result.stderrText;
        }
        job->currentFrame = job->totalFrames;
        setStageLocked(*job, Stage::Completed);
        workDir = job->workDir;
    }
    stopAllWorkers(true);
    cleanupJobFiles(workDir, {}, false);
}

void OfflineRenderManager::onWorkerExited(std::uint64_t generation,
                                          int workerIndex,
                                          bool hadTerminalEvent,
                                          int exitCode,
                                          std::string stderrText)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    bool stillActive = false;
    {
        std::lock_guard lock(stateMutex);
        stillActive = job && job->generation == generation && isActiveStage(job->stage);
    }
    if (!stillActive) {
        return;
    }
    if (cancelFlag.load(std::memory_order_acquire)) {
        finishCancelled(generation);
        return;
    }
    if (!hadTerminalEvent) {
        std::string message = "Headless render worker " + std::to_string(workerIndex)
            + " exited unexpectedly (exitCode=" + std::to_string(exitCode) + ")";
        if (!stderrText.empty()) {
            const std::string trimmed = stderrText.size() > 512 ? stderrText.substr(0, 512) : stderrText;
            message += ": " + trimmed;
        }
        failJob(generation, message);
    }
}

void OfflineRenderManager::stopAllWorkers(bool allowGracefulExit)
{
#ifdef _WIN32
    HANDLE localJob = nullptr;
    std::vector<std::unique_ptr<WorkerProcess>> localWorkers;
    {
        std::lock_guard lock(workerProcMutex);
        localJob = static_cast<HANDLE>(workerJobHandle);
        workerJobHandle = nullptr;
        localWorkers = std::move(workerProcesses);
        workerProcesses.clear();
    }

    const char cancelMsg[] = "{\"type\":\"cancel\"}\n";
    for (auto& w : localWorkers) {
        if (!w) continue;
        if (w->stdinHandle) {
            HANDLE pipe = static_cast<HANDLE>(w->stdinHandle);
            DWORD written = 0;
            WriteFile(pipe, cancelMsg, static_cast<DWORD>(sizeof(cancelMsg) - 1), &written, nullptr);
            CloseHandle(pipe);
            w->stdinHandle = nullptr;
        }
    }

    bool allExitedCleanly = true;
    if (allowGracefulExit) {
        std::vector<HANDLE> procs;
        procs.reserve(localWorkers.size());
        for (const auto& w : localWorkers) {
            if (w && w->processHandle) procs.push_back(static_cast<HANDLE>(w->processHandle));
        }
        if (!procs.empty()) {
            const DWORD waitRes = WaitForMultipleObjects(
                static_cast<DWORD>(procs.size()),
                procs.data(),
                TRUE,
                workerGracefulExitTimeoutMs);
            allExitedCleanly = (waitRes == WAIT_OBJECT_0);
        }
    } else {
        allExitedCleanly = false;
    }

    if (localJob) {
        if (!allExitedCleanly) {
            TerminateJobObject(localJob, 1);
        }
        CloseHandle(localJob);
        localJob = nullptr;
    } else if (!allExitedCleanly) {
        for (const auto& w : localWorkers) {
            if (w && w->processHandle) {
                TerminateProcess(static_cast<HANDLE>(w->processHandle), 1);
            }
        }
    }

    if (!allExitedCleanly) {
        for (const auto& w : localWorkers) {
            if (w && w->processHandle) {
                WaitForSingleObject(static_cast<HANDLE>(w->processHandle), 2000);
            }
        }
    }

    for (auto& w : localWorkers) {
        if (!w) continue;
        if (w->stdoutThread.joinable()) w->stdoutThread.join();
        if (w->stderrThread.joinable()) w->stderrThread.join();
        if (w->stdoutHandle) {
            CloseHandle(static_cast<HANDLE>(w->stdoutHandle));
            w->stdoutHandle = nullptr;
        }
        if (w->stderrHandle) {
            CloseHandle(static_cast<HANDLE>(w->stderrHandle));
            w->stderrHandle = nullptr;
        }
        if (w->processHandle) {
            CloseHandle(static_cast<HANDLE>(w->processHandle));
            w->processHandle = nullptr;
        }
    }
#else
    (void)allowGracefulExit;
    std::vector<std::unique_ptr<WorkerProcess>> localWorkers;
    {
        std::lock_guard lock(workerProcMutex);
        localWorkers = std::move(workerProcesses);
        workerProcesses.clear();
    }
    for (auto& w : localWorkers) {
        if (!w) continue;
        if (w->stdoutThread.joinable()) w->stdoutThread.join();
        if (w->stderrThread.joinable()) w->stderrThread.join();
    }
#endif
}

void OfflineRenderManager::joinConcatThread()
{
    if (concatThread.joinable()) {
        concatThread.join();
    }
}

void OfflineRenderManager::cleanupJobFiles(const std::filesystem::path& workDir,
                                           const std::filesystem::path& tempPath,
                                           bool removeTempOutput) const
{
    std::error_code ec;
    if (!workDir.empty()) {
        std::filesystem::remove_all(workDir, ec);
    }
    if (removeTempOutput && !tempPath.empty()) {
        std::filesystem::remove(tempPath, ec);
    }
}

void OfflineRenderManager::failJob(std::uint64_t generation, const std::string& message)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    activeGeneration.fetch_add(1, std::memory_order_acq_rel);
    cancelFlag.store(true, std::memory_order_release);

    stopAllWorkers(false);
    joinConcatThread();

    std::filesystem::path workDir;
    std::filesystem::path tempPath;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        const double lastProgress = computeOverallProgress(job->stage, job->stageProgress, job->spec.audioSource != "mix");
        job->error = message;
        setStageLocked(*job, Stage::Failed);
        job->stageProgress = lastProgress;
        workDir = job->workDir;
        tempPath = job->tempPath;
    }
    cleanupJobFiles(workDir, tempPath, true);
}

void OfflineRenderManager::finishCancelled(std::uint64_t generation)
{
    if (activeGeneration.load(std::memory_order_acquire) != generation) return;
    activeGeneration.fetch_add(1, std::memory_order_acq_rel);
    cancelFlag.store(true, std::memory_order_release);

    stopAllWorkers(true);
    joinConcatThread();

    std::filesystem::path workDir;
    std::filesystem::path tempPath;
    bool committed = false;
    {
        std::lock_guard lock(stateMutex);
        if (!job || job->generation != generation) return;
        const double lastProgress = computeOverallProgress(job->stage, job->stageProgress, job->spec.audioSource != "mix");
        job->cancelRequested = true;
        setStageLocked(*job, Stage::Cancelled);
        job->stageProgress = lastProgress;
        workDir = job->workDir;
        tempPath = job->tempPath;
        committed = job->outputCommitted;
    }
    cleanupJobFiles(workDir, tempPath, !committed);
}
