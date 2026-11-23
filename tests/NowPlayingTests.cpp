#include "nowplaying/LyricsClient.h"
#include "nowplaying/MediaModel.h"
#include "nowplaying/LyricsProviders.h"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrlQuery>
#include <cmath>
#include <functional>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool valid, const char *message)
{
    if (!valid)
        throw std::runtime_error(message);
}
void near(double actual, double expected, const char *message)
{
    require(std::abs(actual - expected) < .001, message);
}
void waitFor(const std::function<bool()> &accept, int timeout = 6000)
{
    QElapsedTimer elapsed;
    elapsed.start();
    while (!accept()) {
        if (elapsed.elapsed() > timeout)
            throw std::runtime_error("Asynchronous operation timed out");
        QEventLoop loop;
        QTimer::singleShot(5, &loop, &QEventLoop::quit);
        loop.exec();
    }
}
void processFor(int milliseconds)
{
    QEventLoop loop;
    QTimer::singleShot(milliseconds, &loop, &QEventLoop::quit);
    loop.exec();
}

void modelTests()
{
    using namespace nowplaying;
    const auto lines =
        parseLrc("[ar:Example]\n[offset:500]\n[00:01.000][00:03.0]first\n"
                 "[00:01.0]translation\n[00:02.00]\n[00:04:250]last\n[00:99]invalid");
    require(lines.size() == 4, "LRC grouping or malformed timestamp handling failed");
    near(lines[0].seconds, .5, "LRC offset was not applied");
    require(lines[0].text == "first\ntranslation", "Parallel translations were lost");
    require(lines[1].text.isEmpty(), "Empty timed lines must clear the current lyric");
    near(lines[3].seconds, 3.75, "LRC fractional timestamp parsing failed");
    require(lyricIndex(lines, .49) == -1 && lyricIndex(lines, .5) == 0 &&
                lyricIndex(lines, 2.7) == 2 && lyricIndex(lines, .6) == 0,
            "Lyric lookup failed before the first line, at a boundary or after seeking backwards");
    require(parseLrc("[ti:Metadata only]\nstatic text").isEmpty(),
            "Untimed text was treated as timed lyrics");
    const Track desired{"session", "QQ音乐", "凉夜如水", "一只白羊", "凉夜如水", 211.344};
    const QVector<LyricsCandidate> options{
        {"cover", "凉夜如水", "凉夜如水", {"另一位歌手"}, 211},
        {"instrumental", "凉夜如水 (伴奏)", "凉夜如水", {"一只白羊"}, 211.344},
        {"live", "凉夜如水", "现场", {"一只白羊"}, 240},
        {"correct", "凉夜如水", "凉夜如水", {"一只白羊"}, 211.344}};
    const auto matching = matchingCandidates(desired, options);
    require(matching.size() == 1 && matching[0].id == "correct",
            "Matching accepted a cover, accompaniment or wrong duration");
    Track duet{"", "", "Duet", "A / B", "", 200};
    require(matchingCandidates(duet, {{"duet", "Duet", "", {"B", "A"}, 200}}).size() == 1,
            "Matching failed to handle artist ordering");

    constexpr qint64 utc = 1700000000000LL;
    const auto ticks = [](qint64 ms) { return (ms + 11644473600000LL) * 10000; };
    TimelineTracker tracker;
    RawTimeline raw{10, 0, 120, ticks(utc - 2000), true, 1};
    auto clock = tracker.update(raw, true, 0, utc);
    near(*clock.positionAt(1000), 13, "Timeline did not account for LastUpdatedTime");
    raw.playing = false;
    clock = tracker.update(raw, false, 2000, utc + 2000);
    near(*clock.positionAt(3000), 14, "Pausing lost the interpolated playback position");
    clock = tracker.update(raw, false, 3500, utc + 3500);
    near(*clock.positionAt(4000), 14, "A stale paused timeline advanced");
    raw.playing = true;
    clock = tracker.update(raw, false, 4000, utc + 4000);
    near(*clock.positionAt(5000), 15, "Resuming counted time spent paused");
    raw.position = 40;
    raw.updatedUtcTicks = ticks(utc + 5000);
    clock = tracker.update(raw, false, 5000, utc + 5000);
    near(*clock.positionAt(5500), 40.5, "Seek did not replace the previous clock anchor");
    clock = tracker.update(raw, true, 6000, utc + 6000);
    require(!clock.valid, "A new track reused the previous track's timeline");
    raw.position = 0;
    raw.updatedUtcTicks = ticks(utc + 6100);
    clock = tracker.update(raw, false, 6100, utc + 6100);
    require(clock.valid, "A valid zero position was treated as missing");
    near(*clock.positionAt(7100), 1, "New track position failed");
    near(*clock.positionAt(200000), 120, "Playback position exceeded duration");
    TimelineTracker missing;
    require(!missing.update({}, true, 0, utc).valid, "Missing timeline produced invented sync");
    RawTimeline empty{0, 0, 0, ticks(utc), true, {}};
    require(!missing.update(empty, false, 0, utc).valid, "An empty timeline was accepted");
    empty.end = 60;
    require(missing.update(empty, false, 0, utc).valid,
            "A normal-rate timeline required an optional PlaybackRate");
}

struct Response {
    int status = 200;
    QByteArray body = R"({"plainLyrics":"static","syncedLyrics":null})";
    int delay = 0;
    QByteArray retryAfter, type = "application/json";
};
class Api : public QObject {
public:
    QTcpServer server;
    QVector<Response> script;
    QVector<QByteArray> requests;
    QVector<qint64> times;
    Api()
    {
        require(server.listen(QHostAddress::LocalHost), "Cannot start local lyrics fixture");
        QObject::connect(&server, &QTcpServer::newConnection, this, [this] {
            while (auto *socket = server.nextPendingConnection()) {
                socket->setParent(this);
                auto buffer = std::make_shared<QByteArray>();
                auto handled = std::make_shared<bool>(false);
                QObject::connect(
                    socket, &QTcpSocket::readyRead, this, [this, socket, buffer, handled] {
                        buffer->append(socket->readAll());
                        if (*handled || !buffer->contains("\r\n\r\n"))
                            return;
                        const auto headersEnd = buffer->indexOf("\r\n\r\n") + 4;
                        static const QRegularExpression contentLength(
                            "Content-Length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
                        const auto length =
                            contentLength.match(QString::fromLatin1(buffer->left(headersEnd)));
                        if (length.hasMatch() &&
                            buffer->size() < headersEnd + length.captured(1).toInt())
                            return;
                        *handled = true;
                        requests.push_back(*buffer);
                        times.push_back(nowplaying::monotonicMilliseconds());
                        require(!script.isEmpty(), "Unexpected API request");
                        const auto response = script.takeFirst();
                        QTimer::singleShot(response.delay, socket, [socket, response] {
                            if (socket->state() != QAbstractSocket::ConnectedState)
                                return;
                            QByteArray header =
                                "HTTP/1.1 " + QByteArray::number(response.status) +
                                " Test\r\nContent-Type: " + response.type +
                                "\r\nContent-Length: " + QByteArray::number(response.body.size()) +
                                "\r\nConnection: close\r\n";
                            if (!response.retryAfter.isEmpty())
                                header += "Retry-After: " + response.retryAfter + "\r\n";
                            socket->write(header + "\r\n" + response.body);
                            socket->disconnectFromHost();
                        });
                    });
            }
        });
    }
    QUrl endpoint(const QString &path = "/api/get") const
    {
        return QUrl(QString("http://127.0.0.1:%1%2").arg(server.serverPort()).arg(path));
    }
};

void clientTests()
{
    using namespace nowplaying;
    Api api;
    LyricsClient client(nullptr, LyricsEndpoints::lrclibOnly(api.endpoint()));
    Track track{"session-a", "Fixture", "Song A", "Artist", "Album", 123};
    quint64 delivered = 0;
    LyricsResult result;
    const auto callback = [&](quint64 generation, const LyricsResult &value) {
        if (value.status != LyricsStatus::Loading) {
            delivered = generation;
            result = value;
        }
    };
    api.script.push_back({200, R"({"syncedLyrics":"[00:01]old track"})", 1000});
    client.request(track, 1, callback);
    waitFor([&] { return api.requests.size() == 1; });
    track.title = "Song B";
    api.script.push_back(
        {200,
         R"({"plainLyrics":"new track","syncedLyrics":"[00:00]new track\n[00:02]next line"})"});
    client.request(track, 2, callback);
    waitFor([&] { return delivered == 2; });
    require(result.status == LyricsStatus::Timed && result.lines.front().text == "new track",
            "Track switch accepted old lyrics");
    processFor(1100);
    require(delivered == 2, "A late response overwrote the current track");
    const auto count = api.requests.size();
    client.request(track, 3, callback);
    require(delivered == 3 && api.requests.size() == count, "Successful lyrics were not cached");
    require(api.requests.front().contains("User-Agent: muse/"),
            "API client identification is missing");
    require(api.requests.front().contains("duration=123") &&
                api.requests.front().contains("artist_name=Artist"),
            "Track signature was not sent");

    track.title = "Missing";
    api.script.push_back({404, "{}"});
    client.request(track, 4, callback);
    waitFor([&] { return delivered == 4; });
    require(result.status == LyricsStatus::Missing, "404 did not degrade to missing lyrics");
    const auto missingCount = api.requests.size();
    client.request(track, 5, callback);
    require(delivered == 5 && api.requests.size() == missingCount,
            "A missing result was requested on every refresh");

    track.title = "Plain";
    api.script.push_back({});
    client.request(track, 6, callback);
    waitFor([&] { return delivered == 6; });
    require(result.status == LyricsStatus::Plain && result.plain == "static",
            "Plain lyrics fallback failed");
    track.title = "Instrumental";
    api.script.push_back({200, R"({"instrumental":true})"});
    client.request(track, 7, callback);
    waitFor([&] { return delivered == 7; });
    require(result.status == LyricsStatus::Instrumental, "Instrumental response was not handled");
    track.title = "Invalid";
    api.script.push_back({200, "<html>error</html>", 0, {}, "text/html"});
    client.request(track, 8, callback);
    waitFor([&] { return delivered == 8; });
    require(result.status == LyricsStatus::Failed, "Non-JSON response was accepted as lyrics");

    track.title = "Limited";
    api.script.push_back({429, "{}", 0, "1"});
    api.script.push_back({});
    const auto limited = api.requests.size();
    client.request(track, 9, callback);
    waitFor([&] { return delivered == 9; });
    require(result.status == LyricsStatus::Plain && api.requests.size() == limited + 2 &&
                api.times[limited + 1] - api.times[limited] >= 990,
            "Retry-After was ignored");

    track.title = "Cancelled";
    api.script.push_back({200, R"({"plainLyrics":"cancelled"})", 500});
    client.request(track, 10, callback);
    waitFor([&] { return api.requests.size() == limited + 3; });
    client.clear();
    processFor(600);
    require(delivered == 9, "Disabled UI received a late lyrics callback");
}

void providerTests()
{
    using namespace nowplaying;
    Api netease, qq, lrclib;
    LyricsEndpoints endpoints;
    endpoints.neteaseSearch = netease.endpoint("/search");
    endpoints.neteaseLyrics = netease.endpoint("/lyrics");
    endpoints.qqSearch = qq.endpoint("/search");
    endpoints.qqLyrics = qq.endpoint("/lyrics");
    endpoints.lrclibGet = lrclib.endpoint("/get");
    endpoints.lrclibSearch = lrclib.endpoint("/search");
    LyricsClient client(nullptr, endpoints);
    Track track{"fixture", "网易云音乐", "凉夜如水", "一只白羊", "凉夜如水", 211.344};
    LyricsResult result;
    quint64 delivered = 0;
    const auto callback = [&](quint64 ticket, const LyricsResult &value) {
        delivered = ticket;
        result = value;
    };
    const auto netSong =
        [](qint64 id, const QString &title, const QString &artist, double duration) {
            return QJsonObject{{"id", id},
                               {"name", title},
                               {"duration", duration},
                               {"artists", QJsonArray{QJsonObject{{"name", artist}}}},
                               {"album", QJsonObject{{"name", "凉夜如水"}}}};
        };
    const auto netSearch = [&](const QJsonArray &songs) {
        return QJsonDocument(QJsonObject{{"code", 200}, {"result", QJsonObject{{"songs", songs}}}})
            .toJson();
    };
    const auto qqSearch = [&](const QString &title) {
        return QJsonDocument(
                   QJsonObject{
                       {"code", 0},
                       {"music.search.SearchCgiService.DoSearchForQQMusicMobile",
                        QJsonObject{
                            {"code", 0},
                            {"data",
                             QJsonObject{
                                 {"body",
                                  QJsonObject{
                                      {"item_song",
                                       QJsonArray{QJsonObject{
                                           {"mid", "correct-mid"},
                                           {"title", title},
                                           {"interval", 211},
                                           {"singer",
                                            QJsonArray{QJsonObject{{"name", "一只白羊"}}}},
                                           {"album", QJsonObject{{"name", "凉夜如水"}}}}}}}}}}}}})
            .toJson();
    };
    netease.script.push_back(
        {200,
         netSearch({netSong(1, track.title, "wrong artist", 211344),
                    netSong(2, track.title + " (伴奏)", track.artist, 211344),
                    netSong(3, track.title, track.artist, 240000),
                    netSong(2623225791LL, track.title, track.artist, 211344)})});
    netease.script.push_back(
        {200,
         QJsonDocument(
             QJsonObject{{"code", 200},
                         {"lrc", QJsonObject{{"lyric", "[00:01]测试第一行\n[00:03]测试第二行"}}}})
             .toJson()});
    client.request(track, 20, callback);
    waitFor([&] { return delivered == 20 && result.status == LyricsStatus::Timed; });
    require(result.source == "网易云音乐" && result.lines.size() == 2 && qq.requests.isEmpty() &&
                lrclib.requests.isEmpty(),
            "NetEase matching did not terminate on timed lyrics");
    require(netease.requests.back().contains("id=2623225791"),
            "NetEase fetched the wrong candidate");

    track.player = "QQ音乐";
    qq.script.push_back({200, qqSearch(track.title)});
    qq.script.push_back(
        {200,
         QJsonDocument(
             QJsonObject{
                 {"code", 0},
                 {"retcode", 0},
                 {"lyric",
                  QString::fromLatin1(
                      QString("[00:01]中文 &amp; English\n[00:02]下一行").toUtf8().toBase64())}})
             .toJson()});
    client.request(track, 21, callback, true);
    waitFor([&] { return delivered == 21 && result.status == LyricsStatus::Timed; });
    require(result.source == "QQ音乐" && result.lines.front().text == "中文 & English",
            "QQ base64 or entity decoding failed");
    require(qq.requests.front().startsWith("POST /search") &&
                qq.requests.front().contains("User-Agent: QQMusic 20080508(android)"),
            "QQ mobile protocol request was not used");
    const auto qqBody = QJsonDocument::fromJson(
                            qq.requests.front().mid(qq.requests.front().indexOf("\r\n\r\n") + 4))
                            .object();
    require(qqBody["music.search.SearchCgiService.DoSearchForQQMusicMobile"]
                    .toObject()["param"]
                    .toObject()["query"]
                    .toString() == track.title + " " + track.artist,
            "Chinese metadata was not encoded correctly in QQ search");

    track.player = "网易云音乐";
    track.title = "回退歌曲";
    netease.script.push_back({200, netSearch({})});
    qq.script.push_back({500, "{}"});
    lrclib.script.push_back({200, R"({"syncedLyrics":"[00:00]fallback"})"});
    client.request(track, 22, callback);
    waitFor([&] { return delivered == 22 && result.status == LyricsStatus::Timed; });
    require(result.source == "LRCLIB", "A failed domestic source prevented LRCLIB fallback");

    track.title = "放宽专辑匹配";
    netease.script.push_back({200, netSearch({})});
    qq.script.push_back({200, qqSearch("another song")});
    qq.script.push_back({200, qqSearch("another song")});
    lrclib.script.push_back({404, "{}"});
    lrclib.script.push_back(
        {200,
         QJsonDocument(QJsonArray{QJsonObject{{"id", 100},
                                              {"trackName", track.title},
                                              {"artistName", track.artist},
                                              {"albumName", "different album"},
                                              {"duration", 211.5},
                                              {"syncedLyrics", "[00:00]search fallback"}}})
             .toJson()});
    client.request(track, 23, callback);
    waitFor([&] { return delivered == 23 && result.status == LyricsStatus::Timed; });
    require(result.source == "LRCLIB" && result.lines.front().text == "search fallback",
            "LRCLIB search fallback failed");
    require(lrclib.requests.back().startsWith("GET /search?") &&
                !lrclib.requests.back().contains("album_name="),
            "Search fallback retained strict album filtering");

    track.title = "限流切换";
    const auto netCount = netease.requests.size();
    netease.script.push_back({429, "{}", 0, "30"});
    qq.script.push_back({200, qqSearch(track.title)});
    qq.script.push_back({200, R"({"code":0,"lyric":"[00:00]after rate limit"})"});
    client.request(track, 24, callback);
    waitFor([&] { return delivered == 24 && result.status == LyricsStatus::Timed; });
    require(result.source == "QQ音乐" && netease.requests.size() == netCount + 1,
            "Rate limit delayed all other providers");
    track.title = "限流期间切歌";
    qq.script.push_back({200, qqSearch(track.title)});
    qq.script.push_back({200, R"({"code":0,"lyric":"[00:00]cooldown fallback"})"});
    client.request(track, 25, callback);
    waitFor([&] { return delivered == 25 && result.status == LyricsStatus::Timed; });
    require(netease.requests.size() == netCount + 1 && result.source == "QQ音乐",
            "A track change ignored provider cooldown");

    track.player = "QQ音乐";
    track.title = "备用关键词";
    const auto qqCount = qq.requests.size();
    qq.script.push_back(
        {200,
         R"({"code":0,"music.search.SearchCgiService.DoSearchForQQMusicMobile":{"code":2001}})"});
    qq.script.push_back({200, qqSearch(track.title)});
    qq.script.push_back({200, R"({"code":0,"lyric":"[00:00]alternative query"})"});
    lrclib.script.push_back({404, "{}"});
    lrclib.script.push_back({200, "[]"});
    client.request(track, 26, callback);
    waitFor([&] { return delivered == 26 && result.status != LyricsStatus::Loading; });
    require(result.status == LyricsStatus::Timed && result.source == "QQ音乐",
            "QQ search did not recover from a business error using title-only search");
    const auto alternative =
        QJsonDocument::fromJson(
            qq.requests[qqCount + 1].mid(qq.requests[qqCount + 1].indexOf("\r\n\r\n") + 4))
            .object();
    require(alternative["music.search.SearchCgiService.DoSearchForQQMusicMobile"]
                    .toObject()["param"]
                    .toObject()["query"]
                    .toString() == track.title,
            "QQ alternative search did not relax the query while retaining candidate validation");
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        modelTests();
        clientTests();
        providerTests();
        std::cout << "LRC, timeline, domestic providers, candidate validation, caching and "
                     "fallback: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
