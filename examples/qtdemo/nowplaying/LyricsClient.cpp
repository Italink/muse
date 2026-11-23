#include "LyricsClient.h"
#include "LyricsProviders.h"
#include <QCache>
#include <QDateTime>
#include <QElapsedTimer>
#include <QHash>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QTimer>
#include <QUrlQuery>
#include <algorithm>
#include <limits>

namespace nowplaying {
namespace {
constexpr qsizetype maxResponseBytes = 2 * 1024 * 1024;
constexpr int queryTimeout = 15000;
constexpr auto qqRequestKey = "music.search.SearchCgiService.DoSearchForQQMusicMobile";
enum class Stage { NeteaseSearch, NeteaseLyrics, QQSearch, QQLyrics, LrclibGet, LrclibSearch };
qint64 retryDelay(const QByteArray &value)
{
    bool ok = false;
    const qint64 seconds = value.trimmed().toLongLong(&ok);
    if (ok && seconds >= 0)
        return std::min(seconds, qint64(2147483)) * 1000;
    const auto date = QDateTime::fromString(QString::fromLatin1(value), Qt::RFC2822Date);
    return date.isValid() ? std::max<qint64>(0, QDateTime::currentDateTimeUtc().msecsTo(date))
                          : 2000;
}
bool usable(const LyricsResult &result)
{
    return result.status == LyricsStatus::Timed || result.status == LyricsStatus::Plain ||
           result.status == LyricsStatus::Instrumental;
}
QString origin(const QUrl &url)
{
    return url.scheme() + "://" + url.host() + ':' +
           QString::number(url.port(url.scheme() == "https" ? 443 : 80));
}
} // namespace

struct LyricsClient::Impl {
    LyricsClient *owner;
    LyricsEndpoints endpoints;
    QNetworkAccessManager network;
    QTimer pending;
    QElapsedTimer elapsed;
    QPointer<QNetworkReply> reply;
    QCache<QString, LyricsResult> cache{64};
    QHash<QString, qint64> notBefore, lastRequest;
    Track track;
    QString key;
    quint64 generation = 0, serial = 0;
    Callback callback;
    QVector<LyricsProvider> providers;
    qsizetype providerIndex = 0, candidateIndex = 0;
    QVector<LyricsCandidate> candidates;
    Stage stage = Stage::LrclibGet;
    LyricsResult best;
    bool hadFailure = false, qqTitleOnly = false;
    int attempt = 0;

    Impl(LyricsClient *parent, LyricsEndpoints urls)
        : owner(parent),
          endpoints(std::move(urls))
    {
        pending.setSingleShot(true);
        QObject::connect(&pending, &QTimer::timeout, owner, [this] { send(); });
    }
    ~Impl()
    {
        clear();
    }
    void clear()
    {
        ++serial;
        pending.stop();
        callback = {};
        if (reply) {
            auto *old = reply.data();
            reply.clear();
            QObject::disconnect(old, nullptr, owner, nullptr);
            old->abort();
            old->deleteLater();
        }
    }
    void deliver(LyricsResult result, bool save = false)
    {
        if (save)
            cache.insert(key, new LyricsResult(result));
        const auto notify = callback;
        if (notify)
            notify(generation, result);
    }
    void finish()
    {
        pending.stop();
        if (usable(best))
            deliver(best, true);
        else if (hadFailure)
            deliver({LyricsStatus::Failed, {}, {}, "未取得匹配歌词，部分来源暂不可用，可重试"});
        else
            deliver({LyricsStatus::Missing, {}, {}, "未找到匹配歌词"}, true);
    }
    QUrl endpoint() const
    {
        switch (stage) {
        case Stage::NeteaseSearch:
            return endpoints.neteaseSearch;
        case Stage::NeteaseLyrics:
            return endpoints.neteaseLyrics;
        case Stage::QQSearch:
            return endpoints.qqSearch;
        case Stage::QQLyrics:
            return endpoints.qqLyrics;
        case Stage::LrclibGet:
            return endpoints.lrclibGet;
        case Stage::LrclibSearch:
            return endpoints.lrclibSearch;
        }
        return {};
    }
    void schedule(qint64 delay = 0)
    {
        if (elapsed.elapsed() >= queryTimeout) {
            hadFailure = true;
            finish();
            return;
        }
        const auto host = origin(endpoint());
        const qint64 now = monotonicMilliseconds();
        const qint64 blocked = notBefore.value(host) - now;
        if (blocked > 2000 || elapsed.elapsed() + blocked >= queryTimeout) {
            nextProvider(true);
            return;
        }
        delay = std::max({delay, blocked, lastRequest.value(host) + 250 - now, qint64(0)});
        pending.start(int(std::min(delay, qint64(std::numeric_limits<int>::max()))));
    }
    void beginStage(Stage value)
    {
        stage = value;
        attempt = 0;
        schedule();
    }
    void startProvider()
    {
        if (providerIndex >= providers.size()) {
            finish();
            return;
        }
        candidates.clear();
        candidateIndex = 0;
        qqTitleOnly = false;
        if (!usable(best))
            deliver({LyricsStatus::Loading,
                     {},
                     {},
                     "正在查询歌词 · " + providerName(providers[providerIndex])});
        switch (providers[providerIndex]) {
        case LyricsProvider::Netease:
            beginStage(Stage::NeteaseSearch);
            break;
        case LyricsProvider::QQMusic:
            beginStage(Stage::QQSearch);
            break;
        case LyricsProvider::Lrclib:
            beginStage(Stage::LrclibGet);
            break;
        }
    }
    void nextProvider(bool failed = false)
    {
        hadFailure = hadFailure || failed;
        ++providerIndex;
        startProvider();
    }
    void nextCandidate()
    {
        if (++candidateIndex < candidates.size())
            beginStage(providers[providerIndex] == LyricsProvider::Netease ? Stage::NeteaseLyrics
                                                                           : Stage::QQLyrics);
        else
            nextProvider();
    }
    void accept(LyricsResult result)
    {
        if (result.status == LyricsStatus::Timed) {
            deliver(std::move(result), true);
            return;
        }
        if (usable(result) && (!usable(best) || (best.status == LyricsStatus::Instrumental &&
                                                 result.status == LyricsStatus::Plain))) {
            best = result;
            deliver(best);
        }
        if (stage == Stage::NeteaseLyrics || stage == Stage::QQLyrics)
            nextCandidate();
        else if (stage == Stage::LrclibGet && !endpoints.lrclibSearch.isEmpty())
            beginStage(Stage::LrclibSearch);
        else
            nextProvider();
    }
    void consume(const QJsonDocument &document)
    {
        const auto json = document.object();
        if (stage == Stage::NeteaseSearch || stage == Stage::QQSearch) {
            const bool success = stage == Stage::NeteaseSearch
                                     ? json["code"].toInt(-1) == 200
                                     : json["code"].toInt(-1) == 0 &&
                                           json[qqRequestKey].toObject()["code"].toInt(-1) == 0;
            if (!success) {
                if (stage == Stage::QQSearch && !qqTitleOnly) {
                    qqTitleOnly = true;
                    beginStage(Stage::QQSearch);
                    return;
                }
                nextProvider(true);
                return;
            }
            candidates = matchingCandidates(track,
                                            stage == Stage::NeteaseSearch ? neteaseCandidates(json)
                                                                          : qqCandidates(json));
            if (candidates.isEmpty()) {
                if (stage == Stage::QQSearch && !qqTitleOnly) {
                    qqTitleOnly = true;
                    beginStage(Stage::QQSearch);
                    return;
                }
                nextProvider();
                return;
            }
            candidateIndex = 0;
            beginStage(stage == Stage::NeteaseSearch ? Stage::NeteaseLyrics : Stage::QQLyrics);
        } else if (stage == Stage::NeteaseLyrics) {
            if (json["code"].toInt(-1) != 200) {
                nextProvider(true);
                return;
            }
            const auto body = json["data"].isObject() ? json["data"].toObject() : json;
            accept(makeLyricsResult(body["lrc"].toObject()["lyric"].toString(),
                                    {},
                                    "网易云音乐",
                                    body["nolyric"].toBool()));
        } else if (stage == Stage::QQLyrics) {
            if (json["code"].toInt(-1) != 0 || json["retcode"].toInt(0) != 0) {
                nextProvider(true);
                return;
            }
            accept(makeLyricsResult(decodeQqLyrics(json["lyric"].toString()), {}, "QQ音乐"));
        } else if (stage == Stage::LrclibGet) {
            if (!document.isObject()) {
                nextProvider(true);
                return;
            }
            if (!json["trackName"].toString().isEmpty() &&
                !json["artistName"].toString().isEmpty() &&
                matchingCandidates(track, lrclibCandidates(QJsonArray{json})).isEmpty()) {
                if (!endpoints.lrclibSearch.isEmpty())
                    beginStage(Stage::LrclibSearch);
                else
                    nextProvider();
            } else
                accept(lrclibResult(json));
        } else {
            if (!document.isArray()) {
                nextProvider(true);
                return;
            }
            const auto matches = matchingCandidates(track, lrclibCandidates(document.array()));
            LyricsResult chosen;
            for (const auto &candidate : matches) {
                auto result = lrclibResult(candidate.record);
                if (result.status == LyricsStatus::Timed) {
                    chosen = std::move(result);
                    break;
                }
                if (!usable(chosen) && usable(result))
                    chosen = std::move(result);
            }
            accept(std::move(chosen));
        }
    }
    void send()
    {
        if (!callback)
            return;
        const int remaining = queryTimeout - int(elapsed.elapsed());
        if (remaining <= 0) {
            hadFailure = true;
            finish();
            return;
        }
        QUrl url = endpoint();
        QUrlQuery query;
        QByteArray body;
        const bool qq = stage == Stage::QQSearch || stage == Stage::QQLyrics;
        const bool netease = stage == Stage::NeteaseSearch || stage == Stage::NeteaseLyrics;
        if (stage == Stage::NeteaseSearch) {
            query.addQueryItem("s", track.title.trimmed() + " " + track.artist.trimmed());
            query.addQueryItem("type", "1");
            query.addQueryItem("limit", "10");
            query.addQueryItem("offset", "0");
        } else if (stage == Stage::NeteaseLyrics) {
            query.addQueryItem("id", candidates[candidateIndex].id);
            query.addQueryItem("lv", "-1");
            query.addQueryItem("kv", "-1");
            query.addQueryItem("tv", "-1");
        } else if (stage == Stage::QQSearch) {
            const QJsonObject parameters{
                {"query",
                 qqTitleOnly ? track.title.trimmed()
                             : track.title.trimmed() + " " + track.artist.trimmed()},
                {"highlight", 1},
                {"searchid", ""},
                {"sub_searchid", 0},
                {"search_type", 0},
                {"nqc_flag", 0},
                {"sin", 0},
                {"ein", 30},
                {"page_num", 1},
                {"num_per_page", 10},
                {"cat", 2},
                {"grp", 1},
                {"remoteplace", ""},
                {"from", ""},
                {"multi_zhida", 1},
                {"sem", 0},
                {"related_data", ""},
                {"ambi_data", ""}};
            body =
                QJsonDocument(QJsonObject{{"comm",
                                           QJsonObject{{"ct", "11"},
                                                       {"v", "20080508"},
                                                       {"tmeLoginType", "0"},
                                                       {"tmeLoginMethod", "0"}}},
                                          {qqRequestKey,
                                           QJsonObject{{"module", "music.search.SearchCgiService"},
                                                       {"method", "DoSearchForQQMusicMobile"},
                                                       {"param", parameters}}}})
                    .toJson(QJsonDocument::Compact);
        } else if (stage == Stage::QQLyrics) {
            query.addQueryItem("songmid", candidates[candidateIndex].id);
            query.addQueryItem("format", "json");
            query.addQueryItem("nobase64", "1");
            query.addQueryItem("g_tk", "5381");
        } else {
            query.addQueryItem("track_name", track.title.trimmed());
            query.addQueryItem("artist_name", track.artist.trimmed());
            if (stage == Stage::LrclibGet) {
                if (!track.album.trimmed().isEmpty())
                    query.addQueryItem("album_name", track.album.trimmed());
                if (track.duration >= 1 && track.duration <= 3600)
                    query.addQueryItem("duration", QString::number(qRound64(track.duration)));
            }
        }
        if (!query.isEmpty())
            url.setQuery(query);
        QNetworkRequest request(url);
        request.setRawHeader("User-Agent",
                             stage == Stage::QQSearch
                                 ? "QQMusic 20080508(android)"
                                 : "muse/0.3.1 (https://github.com/Italink/muse)");
        request.setRawHeader("Accept", "application/json");
        if (netease)
            request.setRawHeader("Referer", "https://music.163.com/");
        if (qq)
            request.setRawHeader("Referer", "https://y.qq.com/");
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::NoLessSafeRedirectPolicy);
        request.setTransferTimeout(std::min(5000, remaining));
        if (!body.isEmpty())
            request.setHeader(QNetworkRequest::ContentTypeHeader,
                              "application/x-www-form-urlencoded");
        lastRequest[origin(url)] = monotonicMilliseconds();
        ++attempt;
        auto *response = body.isEmpty() ? network.get(request) : network.post(request, body);
        reply = response;
        const auto ticket = serial;
        auto content = std::make_shared<QByteArray>();
        auto oversized = std::make_shared<bool>(false);
        const auto read = [response, content, oversized] {
            if (*oversized)
                return;
            if (content->size() + response->bytesAvailable() > maxResponseBytes) {
                *oversized = true;
                response->abort();
                return;
            }
            content->append(response->readAll());
        };
        QObject::connect(response, &QIODevice::readyRead, owner, read);
        QObject::connect(
            response,
            &QNetworkReply::finished,
            owner,
            [this, response, ticket, content, oversized, read] {
                read();
                response->deleteLater();
                if (ticket != serial)
                    return;
                reply.clear();
                const int status =
                    response->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                if (*oversized) {
                    nextProvider(true);
                    return;
                }
                if (status == 429 || status == 503) {
                    const qint64 delay = retryDelay(response->rawHeader("Retry-After"));
                    notBefore[origin(response->url())] = monotonicMilliseconds() + delay;
                    if (attempt < 2 && delay <= 2000 &&
                        elapsed.elapsed() + delay + 1000 < queryTimeout) {
                        schedule(delay);
                        return;
                    }
                    nextProvider(true);
                    return;
                }
                if (status == 404) {
                    if (stage == Stage::LrclibGet && !endpoints.lrclibSearch.isEmpty())
                        beginStage(Stage::LrclibSearch);
                    else if (stage == Stage::NeteaseLyrics || stage == Stage::QQLyrics)
                        nextCandidate();
                    else
                        nextProvider(stage != Stage::LrclibGet);
                    return;
                }
                if (response->error() != QNetworkReply::NoError || status != 200) {
                    nextProvider(true);
                    return;
                }
                QJsonParseError error;
                const auto document = QJsonDocument::fromJson(*content, &error);
                if (error.error != QJsonParseError::NoError || document.isNull()) {
                    nextProvider(true);
                    return;
                }
                consume(document);
            });
    }
};

LyricsEndpoints LyricsEndpoints::lrclibOnly(const QUrl &endpoint)
{
    LyricsEndpoints result;
    result.neteaseSearch = QUrl();
    result.neteaseLyrics = QUrl();
    result.qqSearch = QUrl();
    result.qqLyrics = QUrl();
    result.lrclibGet = endpoint;
    result.lrclibSearch = QUrl();
    return result;
}
LyricsClient::LyricsClient(QObject *parent, LyricsEndpoints endpoints)
    : QObject(parent),
      impl(std::make_unique<Impl>(this, std::move(endpoints)))
{
}
LyricsClient::~LyricsClient() = default;
void LyricsClient::clear()
{
    impl->clear();
}
void LyricsClient::request(const Track &track, quint64 generation, Callback callback, bool force)
{
    impl->clear();
    impl->track = track;
    impl->key = track.lyricsKey();
    impl->generation = generation;
    impl->callback = std::move(callback);
    impl->best = {};
    impl->hadFailure = false;
    impl->elapsed.start();
    impl->providerIndex = 0;
    impl->providers.clear();
    if (track.title.trimmed().isEmpty() || track.artist.trimmed().isEmpty()) {
        impl->deliver({LyricsStatus::Missing, {}, {}, "等待完整的曲名和歌手信息"});
        return;
    }
    if (!force) {
        if (const auto *cached = impl->cache.object(impl->key)) {
            impl->deliver(*cached);
            return;
        }
    }
    const auto add = [&](LyricsProvider provider, const QUrl &search, const QUrl &lyrics) {
        if (!search.isEmpty() && !lyrics.isEmpty())
            impl->providers.push_back(provider);
    };
    if (track.player.contains("QQ", Qt::CaseInsensitive)) {
        add(LyricsProvider::QQMusic, impl->endpoints.qqSearch, impl->endpoints.qqLyrics);
        add(LyricsProvider::Netease, impl->endpoints.neteaseSearch, impl->endpoints.neteaseLyrics);
    } else {
        add(LyricsProvider::Netease, impl->endpoints.neteaseSearch, impl->endpoints.neteaseLyrics);
        add(LyricsProvider::QQMusic, impl->endpoints.qqSearch, impl->endpoints.qqLyrics);
    }
    if (!impl->endpoints.lrclibGet.isEmpty())
        impl->providers.push_back(LyricsProvider::Lrclib);
    impl->startProvider();
    if (impl->pending.isActive())
        impl->pending.start(std::max(350, impl->pending.remainingTime()));
}

} // namespace nowplaying
