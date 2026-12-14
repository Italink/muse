#include "NowPlayingPrivate.h"
#include <windows.h>
#include <wincrypt.h>
#include <json.hpp>
#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>
#include <regex>
#include <winhttp.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Media.Control.h>
#include <winrt/Windows.Storage.Streams.h>
#include <chrono>
#include <string_view>

namespace {
using Json = nlohmann::json;
using namespace std::chrono_literals;
using winrt::Windows::Foundation::AsyncStatus;
using namespace winrt::Windows::Media::Control;
using namespace winrt::Windows::Storage::Streams;
using Manager = GlobalSystemMediaTransportControlsSessionManager;
using Status = GlobalSystemMediaTransportControlsSessionPlaybackStatus;
using Session = GlobalSystemMediaTransportControlsSession;
using Properties = GlobalSystemMediaTransportControlsSessionMediaProperties;

template<class Operation> auto await(const Operation& operation, const std::atomic<bool>& stopping)
    -> decltype(operation.GetResults())
{
    const auto deadline = std::chrono::steady_clock::now() + 1500ms;
    while (operation.Status() == AsyncStatus::Started) {
        if (stopping || std::chrono::steady_clock::now() >= deadline) {
            operation.Cancel();
            throw winrt::hresult_error(HRESULT_FROM_WIN32(ERROR_TIMEOUT));
        }
        std::this_thread::sleep_for(5ms);
    }
    return operation.GetResults();
}

std::string friendlyAppLabel(const std::string& appId)
{
    if (appId.empty()) return {};
    std::string clean = appId;
    const auto bang = clean.rfind('!');
    if (bang != std::string::npos && bang + 1 < clean.size()) clean = clean.substr(bang + 1);
    const auto slash = clean.find_last_of("\\/");
    if (slash != std::string::npos && slash + 1 < clean.size()) clean = clean.substr(slash + 1);
    auto lower = clean;
    std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    if (lower.size() > 4 && lower.compare(lower.size() - 4, 4, ".exe") == 0) {
        clean.resize(clean.size() - 4);
        lower.resize(lower.size() - 4);
    }
    if (lower == "cloudmusic") return "网易云音乐";
    if (lower == "qqmusic") return "QQ 音乐";
    if (lower == "kugou") return "酷狗音乐";
    if (lower == "kuwo" || lower == "kwmusic") return "酷我音乐";
    if (lower == "spotify") return "Spotify";
    if (lower == "msedge" || lower == "microsoft.microsoftedge") return "Microsoft Edge";
    if (lower == "chrome") return "Google Chrome";
    if (lower == "firefox") return "Firefox";
    if (lower == "foobar2000") return "foobar2000";
    if (lower == "potplayermini64" || lower == "potplayermini") return "PotPlayer";
    if (lower == "vlc") return "VLC";
    if (lower == "applemusic" || lower == "applemusicwin") return "Apple Music";
    if (lower == "microsoft.zunemusic" || lower == "zunemusic") return "媒体播放器";
    const auto dot = clean.rfind('.');
    if (dot != std::string::npos && dot + 1 < clean.size() && clean.size() > 24) clean = clean.substr(dot + 1);
    return clean;
}

std::vector<MediaSessionChoice> enumerateSessions(const Manager& manager, const Session& current)
{
    std::vector<MediaSessionChoice> result;
    std::string currentId;
    if (current) {
        try { currentId = winrt::to_string(current.SourceAppUserModelId()); } catch (...) {}
    }
    try {
        for (const auto& session : manager.GetSessions()) {
            try {
                const auto id = winrt::to_string(session.SourceAppUserModelId());
                if (id.empty()) continue;
                const bool playing = session.GetPlaybackInfo().PlaybackStatus() == Status::Playing;
                const bool isCurrent = !currentId.empty() && id == currentId;
                const auto existing = std::find_if(result.begin(), result.end(),
                    [&](const MediaSessionChoice& item) { return item.id == id; });
                if (existing != result.end()) {
                    existing->playing = existing->playing || playing;
                    existing->current = existing->current || isCurrent;
                    continue;
                }
                result.push_back({id, friendlyAppLabel(id), playing, isCurrent});
            } catch (const winrt::hresult_error&) {
            }
        }
    } catch (const winrt::hresult_error&) {
    }
    return result;
}

std::pair<Session, Properties> selectMedia(const Manager& manager, const std::string& preferredId,
                                           const std::atomic<bool>& stopping,
                                           std::vector<MediaSessionChoice>& choices)
{
    Session current{nullptr};
    try { current = manager.GetCurrentSession(); } catch (const winrt::hresult_error&) {}
    choices = enumerateSessions(manager, current);
    const auto read = [&](const Session& session, bool requirePlaying) -> Properties {
        if (!session || stopping) return nullptr;
        try {
            if (requirePlaying && session.GetPlaybackInfo().PlaybackStatus() != Status::Playing)
                return nullptr;
            auto properties = await(session.TryGetMediaPropertiesAsync(), stopping);
            if (properties && !properties.Title().empty()) return properties;
        } catch (const winrt::hresult_error&) {
        }
        return nullptr;
    };
    if (!preferredId.empty()) {
        Session fallback{nullptr};
        Properties fallbackProps{nullptr};
        try {
            for (const auto& session : manager.GetSessions()) {
                try {
                    if (winrt::to_string(session.SourceAppUserModelId()) != preferredId) continue;
                    if (auto properties = read(session, true)) return {session, properties};
                    if (!fallback) {
                        if (auto properties = read(session, false)) {
                            fallback = session;
                            fallbackProps = properties;
                        }
                    }
                } catch (const winrt::hresult_error&) {
                }
            }
        } catch (const winrt::hresult_error&) {
        }
        if (fallback && fallbackProps) return {fallback, fallbackProps};
        return {nullptr, nullptr};
    }
    if (auto properties = read(current, true)) return {current, properties};
    for (const auto& session : manager.GetSessions()) {
        if (auto properties = read(session, true)) return {session, properties};
    }
    if (auto properties = read(current, false)) return {current, properties};
    return {nullptr, nullptr};
}

std::string coverData(IRandomAccessStreamReference reference, const std::atomic<bool>& stopping)
{
    if (!reference) return {};
    const auto stream = await(reference.OpenReadAsync(), stopping);
    constexpr auto limit = 1024 * 1024;
    const auto size = stream.Size();
    if (!size || size > limit) return {};
    DataReader reader(stream);
    if (await(reader.LoadAsync(static_cast<std::uint32_t>(size)), stopping) != size) return {};
    std::vector<BYTE> bytes(static_cast<size_t>(size));
    reader.ReadBytes(bytes);
    const char* mime = size >= 8 && bytes[0] == 0x89 && bytes[1] == 'P' && bytes[2] == 'N' ?
        "image/png" : size >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 ? "image/jpeg" : nullptr;
    if (!mime) return {};
    DWORD length = 0;
    constexpr DWORD flags = CRYPT_STRING_BASE64 | CRYPT_STRING_NOCRLF;
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(size), flags, nullptr, &length)) return {};
    std::string encoded(length, '\0');
    if (!CryptBinaryToStringA(bytes.data(), static_cast<DWORD>(size), flags, encoded.data(), &length)) return {};
    encoded.resize(length);
    return std::string("data:") + mime + ";base64," + encoded;
}

std::wstring urlValue(std::string_view value)
{
    const wchar_t hex[] = L"0123456789ABCDEF";
    std::wstring result;
    for (const unsigned char character : value) {
        if ((character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9') || character == '-' || character == '_' ||
            character == '.' || character == '~') result += static_cast<wchar_t>(character);
        else {
            result += L'%';
            result += hex[character >> 4];
            result += hex[character & 15];
        }
    }
    return result;
}

std::string urlValueAscii(std::string_view value)
{
    const char hex[] = "0123456789ABCDEF";
    std::string result;
    result.reserve(value.size());
    for (const unsigned char character : value) {
        if ((character >= 'A' && character <= 'Z') || (character >= 'a' && character <= 'z') ||
            (character >= '0' && character <= '9') || character == '-' || character == '_' ||
            character == '.' || character == '~') result += static_cast<char>(character);
        else {
            result += '%';
            result += hex[character >> 4];
            result += hex[character & 15];
        }
    }
    return result;
}

void replaceAll(std::string& text, std::string_view from, std::string_view to)
{
    size_t pos = 0;
    while ((pos = text.find(from, pos)) != std::string::npos) {
        text.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string decodeHtmlEntities(std::string text)
{
    replaceAll(text, "&#10;", "\n");
    replaceAll(text, "&#13;", "\r");
    replaceAll(text, "&apos;", "'");
    replaceAll(text, "&quot;", "\"");
    replaceAll(text, "&lt;", "<");
    replaceAll(text, "&gt;", ">");
    replaceAll(text, "&amp;", "&");
    return text;
}

struct HttpHandle {
    HINTERNET value = nullptr;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
    explicit operator bool() const { return value != nullptr; }
};

Json requestLyrics(HINTERNET server, const std::wstring& query, const std::atomic<bool>& stopping,
                   bool& transientFailure, bool secure = true,
                   const wchar_t* referer = WINHTTP_NO_REFERER,
                   const std::string& payload = {})
{
    const HttpHandle request{WinHttpOpenRequest(server, payload.empty() ? L"GET" : L"POST", query.c_str(),
        nullptr, referer, WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0)};
    if (!request) return {};
    DWORD redirects = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(request.value, WINHTTP_OPTION_REDIRECT_POLICY, &redirects, sizeof(redirects));
    const auto lengthBytes = static_cast<DWORD>(payload.size());
    const auto headers = payload.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS :
        L"Content-Type: application/x-www-form-urlencoded";
    if (stopping) return {};
    if (!WinHttpSendRequest(request.value, headers, headers ? DWORD(-1) : 0,
        payload.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(payload.data()),
        lengthBytes, lengthBytes, 0) || !WinHttpReceiveResponse(request.value, nullptr)) {
        transientFailure = true;
        return {};
    }
    DWORD status = 0, length = sizeof(status);
    if (!WinHttpQueryHeaders(request.value, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
        WINHTTP_HEADER_NAME_BY_INDEX, &status, &length, WINHTTP_NO_HEADER_INDEX)) {
        transientFailure = true;
        return {};
    }
    if (status != 200) {
        if (status == 408 || status == 429 || (status >= 500 && status < 600)) transientFailure = true;
        return {};
    }
    std::string body;
    const auto deadline = std::chrono::steady_clock::now() + 5s;
    constexpr size_t maxResponseBytes = 2 * 1024 * 1024;
    char block[4096];
    while (!stopping && std::chrono::steady_clock::now() < deadline) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, block, sizeof(block), &read)) {
            transientFailure = true;
            return {};
        }
        if (!read) {
            auto parsed = Json::parse(body, nullptr, false);
            if (parsed.is_discarded()) {
                transientFailure = true;
                return {};
            }
            return parsed;
        }
        body.append(block, read);
        if (body.size() > maxResponseBytes) return {};
    }
    if (!stopping) transientFailure = true;
    return {};
}

bool hasTimedLyrics(const std::string& text)
{
    static const std::regex line(R"(\[\d+:\d{1,2}(?:[.:]\d{1,3})?\][ \t]*[^\[\]\s])");
    return std::regex_search(text, line);
}

std::string timedLyrics(const Json& record, const char* field)
{
    const auto value = record.find(field);
    if (value == record.end() || !value->is_string()) return {};
    auto text = value->get<std::string>();
    return hasTimedLyrics(text) ? text : std::string{};
}

std::vector<std::wstring> titleKeywords(const std::string& title)
{
    const auto wide = winrt::to_hstring(title);
    const std::wstring_view text = wide;
    std::vector<WORD> types(text.size());
    std::vector<std::wstring> keywords;
    if (GetStringTypeW(CT_CTYPE1, text.data(), static_cast<int>(text.size()), types.data())) {
        size_t start = 0;
        for (size_t i = 0; i < types.size(); ++i) {
            if (!(types[i] & (C1_SPACE | C1_PUNCT | C1_CNTRL))) continue;
            if (start < i) keywords.emplace_back(text.substr(start, i - start));
            start = i + 1;
        }
        if (start < text.size()) keywords.emplace_back(text.substr(start));
    }
    if (keywords.empty()) keywords.emplace_back(text);
    return keywords;
}

struct LyricsQuery {
    std::string title;
    std::string artist;
    std::string album;
    std::string keywords;
    std::vector<std::wstring> titleWords;
    double duration;
};

struct LyricsCandidate {
    const Json* song;
    double durationDifference;
};

void addLyricsCandidate(std::vector<LyricsCandidate>& candidates, const Json& song, const LyricsQuery& query,
                        const char* titleField, const char* durationField, double durationScale = 1)
{
    constexpr double durationTolerance = 4;
    const auto title = song.find(titleField);
    if (title == song.end() || !title->is_string()) return;

    double difference = 0;
    if (query.duration > 0) {
        const auto length = song.find(durationField);
        if (length == song.end() || !length->is_number()) return;
        const double duration = length->get<double>() * durationScale;
        if (duration <= 0) return;
        difference = std::abs(duration - query.duration);
        if (difference > durationTolerance) return;
    }

    const auto name = winrt::to_hstring(title->get_ref<const std::string&>());
    if (std::any_of(query.titleWords.begin(), query.titleWords.end(), [&](const std::wstring& word) {
        return FindStringOrdinal(FIND_FROMSTART, name.c_str(), static_cast<int>(name.size()),
            word.c_str(), static_cast<int>(word.size()), TRUE) >= 0;
    })) candidates.push_back({&song, difference});
}

template<class Read>
std::string selectLyrics(std::vector<LyricsCandidate>& candidates, size_t limit,
                         const std::atomic<bool>& stopping, Read read)
{
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& first, const auto& second) {
        return first.durationDifference < second.durationDifference;
    });
    const size_t count = std::min(limit, candidates.size());
    for (size_t i = 0; i < count && !stopping; ++i) {
        auto lyrics = read(*candidates[i].song);
        if (!lyrics.empty()) return lyrics;
    }
    return {};
}

std::string qqTimedLyrics(const Json& record)
{
    const auto lyric = record.find("lyric");
    if (lyric == record.end() || !lyric->is_string()) return {};
    auto text = lyric->get<std::string>();
    if (text.find('[') == std::string::npos) {
        DWORD length = 0;
        if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &length, nullptr, nullptr)) return {};
        std::string decoded(length, '\0');
        if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64,
            reinterpret_cast<BYTE*>(decoded.data()), &length, nullptr, nullptr)) return {};
        decoded.resize(length);
        text = std::move(decoded);
    }
    text = decodeHtmlEntities(std::move(text));
    return hasTimedLyrics(text) ? text : std::string{};
}

std::string qqLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                     bool& transientFailure, const nowplaying_win::LyricsEndpoint& searchEndpoint,
                     const nowplaying_win::LyricsEndpoint& lyricsEndpoint)
{
    if (searchEndpoint.host.empty() || lyricsEndpoint.host.empty()) return {};
    constexpr auto referer = L"https://y.qq.com/";
    constexpr auto key = "music.search.SearchCgiService.DoSearchForQQMusicMobile";
    const HttpHandle search{WinHttpConnect(session, searchEndpoint.host.c_str(), searchEndpoint.port, 0)};
    if (!search) return {};
    const Json payload{
        {"comm", {{"ct", "11"}, {"v", "20080508"}, {"tmeLoginType", "0"}, {"tmeLoginMethod", "0"}}},
        {key, {{"module", "music.search.SearchCgiService"}, {"method", "DoSearchForQQMusicMobile"},
            {"param", {{"query", query.keywords}, {"search_type", 0},
                       {"page_num", 1}, {"num_per_page", 10}, {"grp", 1}}}}}
    };
    const auto result = requestLyrics(search.value, L"/cgi-bin/musicu.fcg", stopping,
        transientFailure, searchEndpoint.secure, referer, payload.dump());
    if (!result.is_object()) return {};
    if (result.value("code", -1) != 0) {
        transientFailure = true;
        return {};
    }
    try {
        const auto& response = result.at(key);
        if (!response.is_object() || response.value("code", -1) != 0) {
            transientFailure = true;
            return {};
        }
        const auto& body = response.at("data").at("body");
        const auto direct = body.find("item_song");
        const auto& songs = direct != body.end() && direct->is_array() && !direct->empty()
            ? *direct : body.at("song").at("list");
        if (!songs.is_array()) return {};
        std::vector<LyricsCandidate> candidates;
        const auto consider = [&](const Json& song) {
            const auto id = song.find("mid");
            if (id == song.end() || !id->is_string() || id->get_ref<const std::string&>().empty()) return;
            addLyricsCandidate(candidates, song, query, "title", "interval");
        };
        for (const auto& song : songs) {
            consider(song);
            if (song.is_object() && song.contains("grp") && song["grp"].is_array())
                for (const auto& variant : song["grp"]) consider(variant);
        }
        if (candidates.empty()) return {};
        const HttpHandle server{WinHttpConnect(session, lyricsEndpoint.host.c_str(), lyricsEndpoint.port, 0)};
        if (!server) return {};
        return selectLyrics(candidates, 3, stopping, [&](const Json& song) -> std::string {
            const auto& id = song.at("mid").get_ref<const std::string&>();
            const auto lyric = requestLyrics(server.value,
                L"/lyric/fcgi-bin/fcg_query_lyric_new.fcg?songmid=" + urlValue(id) +
                L"&format=json&nobase64=1&g_tk=5381", stopping, transientFailure, lyricsEndpoint.secure, referer);
            if (!lyric.is_object()) return {};
            if (lyric.value("code", 0) != 0 || lyric.value("retcode", 0) != 0) {
                transientFailure = true;
                return {};
            }
            return qqTimedLyrics(lyric);
        });
    } catch (const Json::exception&) {
        return {};
    }
}

std::string neteaseLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                          bool& transientFailure, const nowplaying_win::LyricsEndpoint& endpoint)
{
    if (endpoint.host.empty()) return {};
    constexpr auto referer = L"https://music.163.com/";
    const HttpHandle server{WinHttpConnect(session, endpoint.host.c_str(), endpoint.port, 0)};
    if (!server) return {};
    auto result = requestLyrics(server.value,
        L"/api/search/get?type=1&limit=10&offset=0&s=" + urlValue(query.keywords),
        stopping, transientFailure, endpoint.secure, referer);
    if (result.is_object() && result.value("code", -1) != 200 && !stopping) {
        result = requestLyrics(server.value, L"/api/cloudsearch/pc", stopping, transientFailure,
            endpoint.secure, referer, "type=1&limit=10&offset=0&s=" + urlValueAscii(query.keywords));
    }
    if (!result.is_object()) return {};
    if (result.value("code", -1) != 200) {
        transientFailure = true;
        return {};
    }
    try {
        const auto& songs = result.at("result").at("songs");
        if (!songs.is_array()) return {};
        std::vector<LyricsCandidate> candidates;
        for (const auto& song : songs) {
            const auto id = song.find("id");
            if (id == song.end() || !id->is_number_integer() || id->get<std::int64_t>() <= 0) continue;
            const auto duration = song.contains("duration") ? "duration" : "dt";
            addLyricsCandidate(candidates, song, query, "name", duration, 0.001);
        }
        return selectLyrics(candidates, 3, stopping, [&](const Json& song) -> std::string {
            const auto lyric = requestLyrics(server.value,
                L"/api/song/lyric?lv=-1&kv=-1&tv=-1&id=" + std::to_wstring(song.at("id").get<std::int64_t>()),
                stopping, transientFailure, endpoint.secure, referer);
            if (!lyric.is_object()) return {};
            if (lyric.value("code", -1) != 200) {
                transientFailure = true;
                return {};
            }
            const auto lrc = lyric.find("lrc");
            return lrc == lyric.end() ? std::string{} : timedLyrics(*lrc, "lyric");
        });
    } catch (const Json::exception&) {
        return {};
    }
}

std::string lrclibLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                        bool& transientFailure, const nowplaying_win::LyricsEndpoint& endpoint)
{
    if (endpoint.host.empty()) return {};
    const HttpHandle server{WinHttpConnect(session, endpoint.host.c_str(), endpoint.port, 0)};
    if (!server) return {};
    if (!query.artist.empty() && !stopping) {
        std::wstring path = L"/api/get?track_name=" + urlValue(query.title) +
            L"&artist_name=" + urlValue(query.artist);
        if (!query.album.empty()) path += L"&album_name=" + urlValue(query.album);
        if (query.duration >= 1 && query.duration <= 3600)
            path += L"&duration=" + std::to_wstring(std::llround(query.duration));
        const auto exact = requestLyrics(server.value, path, stopping, transientFailure, endpoint.secure);
        if (exact.is_object()) {
            auto lyrics = timedLyrics(exact, "syncedLyrics");
            if (!lyrics.empty()) {
                if (!exact.contains("trackName")) return lyrics;
                std::vector<LyricsCandidate> exactCandidates;
                addLyricsCandidate(exactCandidates, exact, query, "trackName", "duration");
                if (!exactCandidates.empty()) return lyrics;
            }
        }
    }
    if (stopping) return {};
    const auto result = requestLyrics(server.value, L"/api/search?q=" + urlValue(query.keywords),
        stopping, transientFailure, endpoint.secure);
    if (!result.is_array()) return {};
    std::vector<LyricsCandidate> candidates;
    for (const auto& song : result) addLyricsCandidate(candidates, song, query, "trackName", "duration");
    return selectLyrics(candidates, candidates.size(), stopping, [](const Json& song) {
        return timedLyrics(song, "syncedLyrics");
    });
}
}

namespace nowplaying_win {

std::string lookupLyrics(const MediaFrame& frame, const std::atomic<bool>& stopping,
                         bool& transientFailure, const LyricsEndpoints& endpoints)
{
    if (frame.title.empty() || frame.title.size() + frame.artist.size() > 1500 || stopping) return {};
    LyricsQuery query{frame.title, frame.artist, frame.album, frame.title, titleKeywords(frame.title), frame.duration};
    if (!frame.artist.empty()) query.keywords += " " + frame.artist;
    const HttpHandle session{WinHttpOpen(L"muse/0.3.1 (https://github.com/Italink/muse)",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session) return {};
    WinHttpSetTimeouts(session.value, 2000, 3000, 3000, 4000);
    auto lyrics = lrclibLyrics(session.value, query, stopping, transientFailure, endpoints.lrclib);
    if (lyrics.empty() && !stopping)
        lyrics = qqLyrics(session.value, query, stopping, transientFailure, endpoints.qqSearch, endpoints.qqLyrics);
    if (lyrics.empty() && !stopping)
        lyrics = neteaseLyrics(session.value, query, stopping, transientFailure, endpoints.netease);
    return lyrics;
}

void LyricsSchedule::refreshForDuration(MediaFrame& frame)
{
    const auto duration = frame.duration;
    if (!attempts || refreshedDuration || duration <= 0 ||
        (!frame.lyrics.empty() && requestedDuration > 0) ||
        (requestedDuration > 0 && std::abs(duration - requestedDuration) < 1)) return;
    nextAttempt = {};
    attempts = 0;
    refreshedDuration = true;
    if (frame.lyricsResolved) {
        frame.lyrics.clear();
        frame.lyricsResolved = false;
        ++frame.detailsRevision;
    }
}

void LyricsSchedule::complete(MediaFrame& frame, bool transientFailure, std::chrono::steady_clock::time_point now)
{
    requestedDuration = frame.duration;
    ++attempts;
    const unsigned attemptLimit = transientFailure ? 5 : 2;
    if (!frame.lyrics.empty() || attempts >= attemptLimit) {
        frame.lyricsResolved = true;
        ++frame.detailsRevision;
        return;
    }
    auto delay = 10s;
    if (transientFailure) {
        if (attempts == 1) delay = 4s;
        else if (attempts == 2) delay = 10s;
        else if (attempts == 3) delay = 20s;
        else delay = 35s;
    }
    nextAttempt = now + delay;
}

ResolvedTimeline TimelineTracker::update(const RawTimeline& raw, bool newTrack,
                                         std::chrono::steady_clock::time_point steadyNow,
                                         std::int64_t utcNowTicks)
{
    const double safeRate = std::isfinite(raw.rate) && raw.rate > 0.0 ? raw.rate : 1.0;
    const double nextDuration = raw.end > raw.start ? raw.end - raw.start : 0.0;
    const double relative = std::max(0.0, raw.position - raw.start);
    const bool changed = !hasPrevious || raw.updatedTicks != previous.updatedTicks ||
                         raw.position != previous.position || raw.start != previous.start ||
                         raw.end != previous.end;

    if (newTrack) {
        if (hasPrevious && !changed) {
            awaitingNewTimeline = true;
            hasAnchor = false;
        } else {
            awaitingNewTimeline = false;
        }
    }
    if (changed) awaitingNewTimeline = false;

    if (awaitingNewTimeline) {
        previous = raw;
        hasPrevious = true;
        return {0.0, nextDuration, safeRate, raw.playing};
    }

    if (changed || !hasAnchor || newTrack) {
        double value = relative;
        const bool reusedTimestamp = hasPrevious && raw.updatedTicks != 0 &&
                                     raw.updatedTicks == previous.updatedTicks;
        if (raw.playing && raw.updatedTicks > 0 && !reusedTimestamp) {
            const double age = static_cast<double>(utcNowTicks - raw.updatedTicks) / 10000000.0;
            if (age >= 0.0 && age < 86400.0) value += age * safeRate;
        }
        if (nextDuration > 0.0) value = std::min(value, nextDuration);
        anchorPosition = std::max(0.0, value);
        anchorTime = steadyNow;
        duration = nextDuration;
        rate = safeRate;
        playing = raw.playing;
        hasAnchor = true;
    } else {
        if (playing) {
            const double elapsed = std::chrono::duration<double>(steadyNow - anchorTime).count();
            if (elapsed > 0.0) anchorPosition += elapsed * rate;
        }
        if (nextDuration > 0.0) anchorPosition = std::min(anchorPosition, nextDuration);
        anchorPosition = std::max(0.0, anchorPosition);
        anchorTime = steadyNow;
        duration = nextDuration;
        rate = safeRate;
        playing = raw.playing;
    }

    previous = raw;
    hasPrevious = true;
    return {anchorPosition, duration, rate, playing};
}

} // namespace nowplaying_win

namespace {
struct SessionWake {
    std::mutex gate;
    bool alive = true;
    std::mutex* mutex = nullptr;
    std::condition_variable* changed = nullptr;
    std::atomic<std::uint64_t> serial{0};
    std::atomic<bool> sessionsDirty{true};
    std::atomic<bool> metadataDirty{true};

    SessionWake(std::mutex* lockMutex, std::condition_variable* cv) : mutex(lockMutex), changed(cv) {}

    void notify(bool sessions, bool metadata)
    {
        if (sessions) sessionsDirty.store(true, std::memory_order_relaxed);
        if (metadata) metadataDirty.store(true, std::memory_order_relaxed);
        serial.fetch_add(1, std::memory_order_release);
        std::lock_guard guard(gate);
        if (!alive) return;
        std::lock_guard lock(*mutex);
        changed->notify_all();
    }

    void detach()
    {
        std::lock_guard guard(gate);
        alive = false;
    }
};

void signalWake(const std::weak_ptr<SessionWake>& weak, bool sessions, bool metadata)
{
    if (auto signal = weak.lock()) signal->notify(sessions, metadata);
}
}

NowPlaying::NowPlaying() = default;

NowPlaying::~NowPlaying()
{
    stopping = true;
    changed.notify_all();
    if (worker.joinable()) worker.join();
}

void NowPlaying::enable(bool active, bool lyrics)
{
    std::lock_guard lock(mutex);
    const bool changedState = enabled != active || lyricsEnabled != lyrics;
    enabled = active;
    lyricsEnabled = lyrics;
    if (active && !worker.joinable()) worker = std::thread(&NowPlaying::run, this);
    if (changedState) changed.notify_all();
}

void NowPlaying::setPreferredSession(std::string appId)
{
    std::lock_guard lock(mutex);
    if (preferredSessionId == appId) return;
    preferredSessionId = std::move(appId);
    ++preferenceSerial;
    changed.notify_all();
}

void NowPlaying::retryLyrics()
{
    std::lock_guard lock(mutex);
    ++retrySerial;
    changed.notify_all();
}

std::shared_ptr<const MediaFrame> NowPlaying::snapshot()
{
    std::lock_guard lock(mutex);
    return latest;
}

void NowPlaying::publish(MediaFrame& frame)
{
    ++frame.revision;
    std::lock_guard lock(mutex);
    latest = std::make_shared<MediaFrame>(frame);
}

void NowPlaying::run()
{
    try {
        winrt::init_apartment(winrt::apartment_type::multi_threaded);
    } catch (...) {
        return;
    }
    auto signal = std::make_shared<SessionWake>(&mutex, &changed);
    const std::weak_ptr<SessionWake> weakSignal = signal;
    {
        Manager manager{nullptr};
        Manager::SessionsChanged_revoker sessionsEvent;
        Manager::CurrentSessionChanged_revoker currentEvent;
        Session activeSession{nullptr};
        Session::MediaPropertiesChanged_revoker mediaEvent;
        Session::TimelinePropertiesChanged_revoker timelineEvent;
        Session::PlaybackInfoChanged_revoker playbackEvent;
        IRandomAccessStreamReference cachedThumbnail{nullptr};
        std::string cachedTitle, cachedArtist, cachedAlbum, cachedAppId;
        MediaFrame frame;
        std::string track;
        std::chrono::steady_clock::time_point nextCoverAttempt{};
        std::chrono::steady_clock::time_point nextMetadataRefresh{};
        std::chrono::steady_clock::time_point nextSessionScan{};
        nowplaying_win::LyricsSchedule lyricsSchedule;
        nowplaying_win::TimelineTracker timelineTracker;
        bool wasPlaying = false;
        std::uint64_t observedPrefSerial = 0, observedRetrySerial = 0;
        std::string currentPreferredId;

        const auto clearActiveSession = [&] {
            mediaEvent.revoke();
            timelineEvent.revoke();
            playbackEvent.revoke();
            activeSession = nullptr;
            cachedThumbnail = nullptr;
            cachedTitle.clear();
            cachedArtist.clear();
            cachedAlbum.clear();
            cachedAppId.clear();
            wasPlaying = false;
            timelineTracker = {};
        };

        while (!stopping) {
            const auto observedSerial = signal->serial.load(std::memory_order_acquire);
            bool prefChanged = false;
            bool retryRequested = false;
            {
                std::lock_guard lock(mutex);
                if (preferenceSerial != observedPrefSerial) {
                    observedPrefSerial = preferenceSerial;
                    currentPreferredId = preferredSessionId;
                    prefChanged = true;
                }
                if (retrySerial != observedRetrySerial) {
                    observedRetrySerial = retrySerial;
                    retryRequested = true;
                }
            }
            if (enabled) {
                try {
                    const auto now = std::chrono::steady_clock::now();
                    if (!manager) {
                        manager = await(Manager::RequestAsync(), stopping);
                        if (manager) {
                            sessionsEvent = manager.SessionsChanged(winrt::auto_revoke,
                                [weakSignal](auto&&, auto&&) { signalWake(weakSignal, true, true); });
                            currentEvent = manager.CurrentSessionChanged(winrt::auto_revoke,
                                [weakSignal](auto&&, auto&&) { signalWake(weakSignal, true, true); });
                            signal->sessionsDirty.store(true, std::memory_order_relaxed);
                            signal->metadataDirty.store(true, std::memory_order_relaxed);
                        }
                    }

                    bool needSelect = !activeSession || prefChanged ||
                        signal->sessionsDirty.load(std::memory_order_relaxed) ||
                        signal->metadataDirty.load(std::memory_order_relaxed) ||
                        now >= nextMetadataRefresh;

                    if (!needSelect && activeSession) {
                        const bool nowPlaying = activeSession.GetPlaybackInfo().PlaybackStatus() == Status::Playing;
                        if ((wasPlaying && !nowPlaying) || (!nowPlaying && now >= nextSessionScan))
                            needSelect = true;
                    }

                    bool sessionsChanged = false;
                    if (needSelect && manager) {
                        signal->sessionsDirty.store(false, std::memory_order_relaxed);
                        signal->metadataDirty.store(false, std::memory_order_relaxed);
                        std::vector<MediaSessionChoice> choices;
                        const auto [selected, props] = selectMedia(manager, currentPreferredId, stopping, choices);
                        if (frame.sessions != choices) {
                            frame.sessions = std::move(choices);
                            sessionsChanged = true;
                        }
                        nextMetadataRefresh = now + 5s;
                        nextSessionScan = now + 1500ms;
                        if (selected && props) {
                            if (!(selected == activeSession)) {
                                clearActiveSession();
                                activeSession = selected;
                                mediaEvent = activeSession.MediaPropertiesChanged(winrt::auto_revoke,
                                    [weakSignal](auto&&, auto&&) { signalWake(weakSignal, false, true); });
                                timelineEvent = activeSession.TimelinePropertiesChanged(winrt::auto_revoke,
                                    [weakSignal](auto&&, auto&&) { signalWake(weakSignal, false, false); });
                                playbackEvent = activeSession.PlaybackInfoChanged(winrt::auto_revoke,
                                    [weakSignal](auto&&, auto&&) { signalWake(weakSignal, false, false); });
                            }
                            cachedAppId = winrt::to_string(activeSession.SourceAppUserModelId());
                            cachedTitle = winrt::to_string(props.Title());
                            cachedArtist = winrt::to_string(props.Artist());
                            cachedAlbum = winrt::to_string(props.AlbumTitle());
                            cachedThumbnail = props.Thumbnail();
                        } else {
                            clearActiveSession();
                        }
                    }

                    if (activeSession) {
                        const auto identity = cachedAppId + '\n' + cachedTitle + '\n' + cachedArtist + '\n' + cachedAlbum;
                        const bool newTrack = (track != identity);
                        if (newTrack) {
                            track = identity;
                            frame.appId = cachedAppId;
                            frame.appLabel = friendlyAppLabel(cachedAppId);
                            frame.title = cachedTitle;
                            frame.artist = cachedArtist;
                            frame.album = cachedAlbum;
                            frame.cover.clear();
                            frame.lyrics.clear();
                            frame.lyricsResolved = false;
                            nextCoverAttempt = {};
                            lyricsSchedule = {};
                            ++frame.detailsRevision;
                        } else if (sessionsChanged) {
                            ++frame.detailsRevision;
                        }
                        if (retryRequested && !frame.title.empty()) {
                            frame.lyrics.clear();
                            frame.lyricsResolved = false;
                            lyricsSchedule = {};
                            ++frame.detailsRevision;
                        }
                        const auto timeline = activeSession.GetTimelineProperties();
                        const auto playback = activeSession.GetPlaybackInfo();
                        const nowplaying_win::RawTimeline raw{
                            std::chrono::duration<double>(timeline.StartTime()).count(),
                            std::chrono::duration<double>(timeline.EndTime()).count(),
                            std::chrono::duration<double>(timeline.Position()).count(),
                            timeline.LastUpdatedTime().time_since_epoch().count(),
                            playback.PlaybackStatus() == Status::Playing,
                            playback.PlaybackRate() ? playback.PlaybackRate().Value() : 1.0
                        };
                        const auto resolved = timelineTracker.update(raw, newTrack,
                            std::chrono::steady_clock::now(),
                            winrt::clock::now().time_since_epoch().count());
                        frame.duration = resolved.duration;
                        frame.position = resolved.position;
                        frame.playing = resolved.playing;
                        frame.rate = resolved.rate;
                        wasPlaying = frame.playing;

                        if (lyricsEnabled) lyricsSchedule.refreshForDuration(frame);
                        const auto stepNow = std::chrono::steady_clock::now();
                        if (frame.cover.empty() && stepNow >= nextCoverAttempt) {
                            nextCoverAttempt = stepNow + 3s;
                            try { frame.cover = coverData(cachedThumbnail, stopping); } catch (...) {}
                            if (!frame.cover.empty()) ++frame.detailsRevision;
                        }
                        publish(frame);
                        if (lyricsEnabled && !frame.lyricsResolved && stepNow >= lyricsSchedule.nextAttempt) {
                            bool transientFailure = false;
                            frame.lyrics = nowplaying_win::lookupLyrics(frame, stopping, transientFailure);
                            lyricsSchedule.complete(frame, transientFailure);
                            if (frame.lyricsResolved) publish(frame);
                            continue;
                        }
                    } else if (!track.empty() || sessionsChanged) {
                        track.clear();
                        frame.appId.clear();
                        frame.appLabel.clear();
                        frame.title.clear();
                        frame.artist.clear();
                        frame.album.clear();
                        frame.cover.clear();
                        frame.lyrics.clear();
                        frame.lyricsResolved = false;
                        frame.position = frame.duration = 0;
                        frame.playing = false;
                        ++frame.detailsRevision;
                        publish(frame);
                    }
                } catch (...) {
                    clearActiveSession();
                    sessionsEvent.revoke();
                    currentEvent.revoke();
                    manager = nullptr;
                    signal->sessionsDirty.store(true, std::memory_order_relaxed);
                    signal->metadataDirty.store(true, std::memory_order_relaxed);
                }
            } else {
                if (activeSession || manager || !track.empty() || !frame.cover.empty() || !frame.lyrics.empty()) {
                    clearActiveSession();
                    sessionsEvent.revoke();
                    currentEvent.revoke();
                    manager = nullptr;
                    track.clear();
                    frame.appId.clear();
                    frame.appLabel.clear();
                    frame.title.clear();
                    frame.artist.clear();
                    frame.album.clear();
                    frame.cover.clear();
                    frame.lyrics.clear();
                    frame.sessions.clear();
                    frame.lyricsResolved = false;
                    frame.position = frame.duration = 0;
                    frame.playing = false;
                    lyricsSchedule = {};
                    nextCoverAttempt = {};
                    nextMetadataRefresh = {};
                    nextSessionScan = {};
                    signal->sessionsDirty.store(true, std::memory_order_relaxed);
                    signal->metadataDirty.store(true, std::memory_order_relaxed);
                    ++frame.detailsRevision;
                    publish(frame);
                }
            }
            std::unique_lock lock(mutex);
            if (enabled) {
                changed.wait_for(lock, 650ms, [&] {
                    return stopping.load() || !enabled.load() ||
                           preferenceSerial != observedPrefSerial ||
                           retrySerial != observedRetrySerial ||
                           signal->serial.load(std::memory_order_acquire) != observedSerial;
                });
            } else {
                changed.wait(lock, [&] { return enabled.load() || stopping.load(); });
            }
        }
        clearActiveSession();
        sessionsEvent.revoke();
        currentEvent.revoke();
    }
    signal->detach();
    winrt::uninit_apartment();
}
