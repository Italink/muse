#include "NowPlaying.h"
#include <windows.h>
#include <wincrypt.h>
#include <json.hpp>
#include <algorithm>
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
        std::this_thread::sleep_for(20ms);
    }
    return operation.GetResults();
}

std::pair<Session, Properties> selectMedia(const Manager& manager, const std::atomic<bool>& stopping)
{
    Session current{nullptr};
    try { current = manager.GetCurrentSession(); } catch (const winrt::hresult_error&) {}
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

struct HttpHandle {
    HINTERNET value = nullptr;
    ~HttpHandle() { if (value) WinHttpCloseHandle(value); }
    explicit operator bool() const { return value != nullptr; }
};

Json requestLyrics(HINTERNET server, const std::wstring& query, const std::atomic<bool>& stopping,
                   bool& transientFailure, const wchar_t* referer = WINHTTP_NO_REFERER,
                   const std::string& payload = {})
{
    const HttpHandle request{WinHttpOpenRequest(server, payload.empty() ? L"GET" : L"POST", query.c_str(),
        nullptr, referer, WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE)};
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
        if (status == 408 || (status >= 500 && status < 600)) transientFailure = true;
        return {};
    }
    std::string body;
    const auto deadline = std::chrono::steady_clock::now() + 3s;
    char block[4096];
    while (!stopping && std::chrono::steady_clock::now() < deadline) {
        DWORD read = 0;
        if (!WinHttpReadData(request.value, block, sizeof(block), &read)) {
            transientFailure = true;
            return {};
        }
        if (!read) return Json::parse(body, nullptr, false);
        body.append(block, read);
        if (body.size() > 256 * 1024) return {};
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
    if (text.find('[') != std::string::npos) return hasTimedLyrics(text) ? text : std::string{};
    DWORD length = 0;
    if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64, nullptr, &length, nullptr, nullptr)) return {};
    std::string decoded(length, '\0');
    if (!CryptStringToBinaryA(text.c_str(), 0, CRYPT_STRING_BASE64,
        reinterpret_cast<BYTE*>(decoded.data()), &length, nullptr, nullptr)) return {};
    decoded.resize(length);
    return hasTimedLyrics(decoded) ? decoded : std::string{};
}

std::string qqLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                     bool& transientFailure)
{
    constexpr auto referer = L"https://y.qq.com/";
    constexpr auto key = "music.search.SearchCgiService.DoSearchForQQMusicMobile";
    const HttpHandle search{WinHttpConnect(session, L"u6.y.qq.com", 443, 0)};
    if (!search) return {};
    const Json payload{
        {"comm", {{"ct", "11"}, {"v", "20080508"}, {"tmeLoginType", "0"}, {"tmeLoginMethod", "0"}}},
        {key, {{"module", "music.search.SearchCgiService"}, {"method", "DoSearchForQQMusicMobile"},
            {"param", {{"query", query.keywords}, {"search_type", 0},
                       {"page_num", 1}, {"num_per_page", 10}, {"grp", 1}}}}}
    };
    const auto result = requestLyrics(search.value, L"/cgi-bin/musicu.fcg", stopping,
        transientFailure, referer, payload.dump());
    try {
        const auto& response = result.at(key);
        if (response.value("code", 0) == 2001) {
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
        const HttpHandle server{WinHttpConnect(session, L"c.y.qq.com", 443, 0)};
        if (!server) return {};
        return selectLyrics(candidates, 3, stopping, [&](const Json& song) {
            const auto& id = song.at("mid").get_ref<const std::string&>();
            const auto lyric = requestLyrics(server.value,
                L"/lyric/fcgi-bin/fcg_query_lyric_new.fcg?songmid=" + urlValue(id) +
                L"&format=json&nobase64=1&g_tk=5381", stopping, transientFailure, referer);
            return qqTimedLyrics(lyric);
        });
    } catch (const Json::exception&) {
        return {};
    }
}

std::string neteaseLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                          bool& transientFailure)
{
    constexpr auto referer = L"https://music.163.com/";
    const HttpHandle server{WinHttpConnect(session, L"music.163.com", 443, 0)};
    if (!server) return {};
    const auto result = requestLyrics(server.value,
        L"/api/search/get/web?type=1&limit=10&offset=0&s=" + urlValue(query.keywords),
        stopping, transientFailure, referer);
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
                stopping, transientFailure, referer);
            const auto lrc = lyric.find("lrc");
            return lrc == lyric.end() ? std::string{} : timedLyrics(*lrc, "lyric");
        });
    } catch (const Json::exception&) {
        return {};
    }
}

std::string lrclibLyrics(HINTERNET session, const LyricsQuery& query, const std::atomic<bool>& stopping,
                        bool& transientFailure)
{
    const HttpHandle server{WinHttpConnect(session, L"lrclib.net", 443, 0)};
    if (!server) return {};
    const auto result = requestLyrics(server.value, L"/api/search?q=" + urlValue(query.keywords),
        stopping, transientFailure);
    if (!result.is_array()) return {};
    std::vector<LyricsCandidate> candidates;
    for (const auto& song : result) addLyricsCandidate(candidates, song, query, "trackName", "duration");
    return selectLyrics(candidates, candidates.size(), stopping, [](const Json& song) {
        return timedLyrics(song, "syncedLyrics");
    });
}

std::string lookupLyrics(const MediaFrame& frame, const std::atomic<bool>& stopping, bool& transientFailure)
{
    if (frame.title.empty() || frame.title.size() + frame.artist.size() > 1500 || stopping) return {};
    LyricsQuery query{frame.title, titleKeywords(frame.title), frame.duration};
    if (!frame.artist.empty()) query.keywords += " " + frame.artist;
    const HttpHandle session{WinHttpOpen(L"muse/0.3 LRCLIB client",
        WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, nullptr, nullptr, 0)};
    if (!session) return {};
    WinHttpSetTimeouts(session.value, 1000, 1500, 1500, 2000);
    auto lyrics = lrclibLyrics(session.value, query, stopping, transientFailure);
    if (lyrics.empty() && !stopping) lyrics = qqLyrics(session.value, query, stopping, transientFailure);
    if (lyrics.empty() && !stopping) lyrics = neteaseLyrics(session.value, query, stopping, transientFailure);
    return lyrics;
}

struct LyricsSchedule {
    std::chrono::steady_clock::time_point nextAttempt{};
    double requestedDuration = 0;
    unsigned attempts = 0;
    bool refreshedDuration = false;

    void refreshForDuration(MediaFrame& frame)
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

    void complete(MediaFrame& frame, bool transientFailure)
    {
        requestedDuration = frame.duration;
        ++attempts;
        const unsigned attemptLimit = transientFailure ? 3 : 2;
        if (!frame.lyrics.empty() || attempts >= attemptLimit) {
            frame.lyricsResolved = true;
            ++frame.detailsRevision;
            return;
        }
        auto delay = 20s;
        if (attempts == 1) delay = transientFailure ? 5s : 10s;
        nextAttempt = std::chrono::steady_clock::now() + delay;
    }
};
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
    const bool changedState = enabled != active || lyricsEnabled != lyrics;
    enabled = active;
    lyricsEnabled = lyrics;
    if (active && !worker.joinable()) worker = std::thread(&NowPlaying::run, this);
    if (changedState) changed.notify_all();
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
    {
        Manager manager{nullptr};
        MediaFrame frame;
        std::string track;
        std::chrono::steady_clock::time_point nextCoverAttempt{};
        LyricsSchedule lyricsSchedule;
        while (!stopping) {
            if (enabled) {
                try {
                    if (!manager) manager = await(Manager::RequestAsync(), stopping);
                    const auto [session, props] = selectMedia(manager, stopping);
                    if (session) {
                        const auto title = winrt::to_string(props.Title()), artist = winrt::to_string(props.Artist());
                        const auto album = winrt::to_string(props.AlbumTitle());
                        const auto identity = winrt::to_string(session.SourceAppUserModelId()) +
                            '\n' + title + '\n' + artist + '\n' + album;
                        const auto timeline = session.GetTimelineProperties();
                        const auto playback = session.GetPlaybackInfo();
                        frame.duration = std::max(0.0, std::chrono::duration<double>(timeline.EndTime() - timeline.StartTime()).count());
                        frame.position = std::max(0.0, std::chrono::duration<double>(timeline.Position() - timeline.StartTime()).count());
                        frame.playing = playback.PlaybackStatus() == Status::Playing;
                        frame.rate = playback.PlaybackRate() ? playback.PlaybackRate().Value() : 1.0;
                        if (frame.playing) {
                            const auto age = std::chrono::duration<double>(winrt::clock::now() - timeline.LastUpdatedTime()).count();
                            if (age >= 0 && age < 86400) frame.position += age * frame.rate;
                        }
                        if (frame.duration > 0) frame.position = std::min(frame.position, frame.duration);
                        if (track != identity) {
                            track = identity;
                            frame.title = title;
                            frame.artist = artist;
                            frame.album = album;
                            frame.cover.clear();
                            frame.lyrics.clear();
                            frame.lyricsResolved = false;
                            nextCoverAttempt = {};
                            lyricsSchedule = {};
                            ++frame.detailsRevision;
                        }
                        if (lyricsEnabled) lyricsSchedule.refreshForDuration(frame);
                        const auto now = std::chrono::steady_clock::now();
                        if (frame.cover.empty() && now >= nextCoverAttempt) {
                            nextCoverAttempt = now + 3s;
                            try { frame.cover = coverData(props.Thumbnail(), stopping); } catch (...) {}
                            if (!frame.cover.empty()) ++frame.detailsRevision;
                        }
                        publish(frame);
                        if (lyricsEnabled && !frame.lyricsResolved && now >= lyricsSchedule.nextAttempt) {
                            bool transientFailure = false;
                            frame.lyrics = lookupLyrics(frame, stopping, transientFailure);
                            lyricsSchedule.complete(frame, transientFailure);
                            continue;
                        }
                    } else if (!track.empty()) {
                        track.clear();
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
                    manager = nullptr;
                }
            }
            std::unique_lock lock(mutex);
            if (enabled) changed.wait_for(lock, 650ms);
            else changed.wait(lock, [&] { return enabled || stopping; });
        }
    }
    winrt::uninit_apartment();
}
