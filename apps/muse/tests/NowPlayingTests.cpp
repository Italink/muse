#include "platform/windows/NowPlayingPrivate.h"
#include <QCoreApplication>
#include <QEventLoop>
#include <QHostAddress>
#include <QRegularExpression>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <json.hpp>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using Json = nlohmann::json;
using namespace std::chrono_literals;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

struct RecordedRequest {
    std::string method;
    std::string target;
    std::string body;
};

struct HttpReply {
    int status = 200;
    std::string body = "{}";
    std::string contentType = "application/json";
};

class LocalHttpServer : public QObject {
public:
    using Handler = std::function<HttpReply(const RecordedRequest&)>;

    explicit LocalHttpServer(Handler handlerFn) : handler(std::move(handlerFn))
    {
        require(server.listen(QHostAddress::LocalHost, 0), "Cannot listen on localhost");
        QObject::connect(&server, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = server.nextPendingConnection()) {
                socket->setParent(this);
                auto buffer = std::make_shared<QByteArray>();
                auto handled = std::make_shared<bool>(false);
                QObject::connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer, handled] {
                    buffer->append(socket->readAll());
                    if (*handled) return;
                    const int headerEnd = buffer->indexOf("\r\n\r\n");
                    if (headerEnd < 0) return;
                    const QByteArray head = buffer->left(headerEnd);
                    static const QRegularExpression contentLengthRe(
                        "Content-Length:\\s*(\\d+)", QRegularExpression::CaseInsensitiveOption);
                    const auto match = contentLengthRe.match(QString::fromLatin1(head));
                    const int expectedBody = match.hasMatch() ? match.captured(1).toInt() : 0;
                    if (buffer->size() < headerEnd + 4 + expectedBody) return;
                    *handled = true;

                    const int firstLineEnd = head.indexOf("\r\n");
                    const QByteArray requestLine = firstLineEnd >= 0 ? head.left(firstLineEnd) : head;
                    const auto parts = requestLine.split(' ');
                    RecordedRequest req;
                    if (parts.size() >= 2) {
                        req.method = parts[0].toStdString();
                        req.target = parts[1].toStdString();
                    }
                    req.body = buffer->mid(headerEnd + 4, expectedBody).toStdString();
                    requests.push_back(req);

                    const HttpReply reply = handler(req);
                    QByteArray raw = "HTTP/1.1 " + QByteArray::number(reply.status) + " OK\r\n"
                                     "Content-Type: " + QByteArray::fromStdString(reply.contentType) + "\r\n"
                                     "Content-Length: " + QByteArray::number(static_cast<qsizetype>(reply.body.size())) + "\r\n"
                                     "Connection: close\r\n\r\n" +
                                     QByteArray(reply.body.data(), static_cast<qsizetype>(reply.body.size()));
                    socket->write(raw);
                    socket->disconnectFromHost();
                });
            }
        });
    }

    nowplaying_win::LyricsEndpoint endpoint() const
    {
        return {L"127.0.0.1", server.serverPort(), false};
    }

    std::vector<RecordedRequest> requests;

private:
    QTcpServer server;
    Handler handler;
};

struct LookupOutcome {
    std::string lyrics;
    bool transientFailure = false;
};

LookupOutcome runLookup(const MediaFrame& frame, const nowplaying_win::LyricsEndpoints& endpoints)
{
    std::atomic<bool> stopping{false};
    auto future = std::async(std::launch::async, [&] {
        LookupOutcome out;
        out.lyrics = nowplaying_win::lookupLyrics(frame, stopping, out.transientFailure, endpoints);
        return out;
    });
    while (future.wait_for(std::chrono::milliseconds(5)) != std::future_status::ready) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return future.get();
}

void neteaseFallbackRecoversFromQQ2001()
{
    LocalHttpServer lrclib([](const RecordedRequest& req) -> HttpReply {
        if (req.target.rfind("/api/get", 0) == 0) return {404, "{}"};
        return {200, "[]"};
    });
    LocalHttpServer qq([](const RecordedRequest&) -> HttpReply {
        return {200, R"({"code":0,"music.search.SearchCgiService.DoSearchForQQMusicMobile":{"code":2001}})"};
    });
    LocalHttpServer netease([](const RecordedRequest& req) -> HttpReply {
        if (req.target.rfind("/api/search/get/web", 0) == 0) {
            return {200, R"({"code":405,"msg":"rate limited"})"};
        }
        if (req.target.rfind("/api/search/get?", 0) == 0) {
            return {200, R"({"code":200,"result":{"songs":[{"id":3453903596,"name":"Moonlight Road","duration":172826}]}})"};
        }
        if (req.target.rfind("/api/song/lyric?", 0) == 0) {
            return {200, R"({"code":200,"lrc":{"lyric":"[00:01.00]First line\n[00:05.00]Second line"}})"};
        }
        return {404, "{}"};
    });

    nowplaying_win::LyricsEndpoints endpoints{
        lrclib.endpoint(), qq.endpoint(), qq.endpoint(), netease.endpoint()};
    MediaFrame frame;
    frame.title = "Moonlight Road";
    frame.artist = "Singer";
    frame.duration = 172.826;

    const auto outcome = runLookup(frame, endpoints);
    require(outcome.lyrics.find("[00:01.00]First line") != std::string::npos,
            "NetEase fallback failed when QQ returned code 2001 and /api/search/get/web returned 405");
    for (const auto& req : netease.requests) {
        require(req.target.rfind("/api/search/get/web", 0) != 0,
                "NetEase must not call deprecated /api/search/get/web endpoint");
    }
}

void neteaseCloudsearchFallbackAndErrorMarksTransient()
{
    LocalHttpServer lrclib([](const RecordedRequest& req) -> HttpReply {
        if (req.target.rfind("/api/get", 0) == 0) return {404, "{}"};
        return {200, "[]"};
    });
    LocalHttpServer qqEmpty([](const RecordedRequest&) -> HttpReply {
        return {200, R"({"code":0,"music.search.SearchCgiService.DoSearchForQQMusicMobile":{"code":0,"data":{"body":{"item_song":[]}}}})"};
    });

    {
        LocalHttpServer netease([](const RecordedRequest& req) -> HttpReply {
            if (req.target.rfind("/api/search/get?", 0) == 0) {
                return {200, R"({"code":405,"msg":"busy"})"};
            }
            if (req.method == "POST" && req.target == "/api/cloudsearch/pc") {
                return {200, R"({"code":200,"result":{"songs":[{"id":777,"name":"Cloud Track","dt":200000}]}})"};
            }
            if (req.target.rfind("/api/song/lyric?", 0) == 0) {
                return {200, R"({"code":200,"lrc":{"lyric":"[00:02.00]Cloud lyric"}})"};
            }
            return {404, "{}"};
        });
        nowplaying_win::LyricsEndpoints endpoints{
            lrclib.endpoint(), qqEmpty.endpoint(), qqEmpty.endpoint(), netease.endpoint()};
        MediaFrame frame;
        frame.title = "Cloud Track";
        frame.artist = "Artist";
        frame.duration = 200.0;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.find("[00:02.00]Cloud lyric") != std::string::npos,
                "NetEase did not fall back to POST /api/cloudsearch/pc when /api/search/get returned 405");
    }

    {
        LocalHttpServer neteaseBusy([](const RecordedRequest&) -> HttpReply {
            return {200, R"({"code":405,"msg":"busy"})"};
        });
        nowplaying_win::LyricsEndpoints endpoints{
            lrclib.endpoint(), qqEmpty.endpoint(), qqEmpty.endpoint(), neteaseBusy.endpoint()};
        MediaFrame frame;
        frame.title = "Busy Track";
        frame.artist = "Artist";
        frame.duration = 200.0;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.empty(), "Expected empty lyrics when all providers fail");
        require(outcome.transientFailure,
                "NetEase non-200 business code (405) must mark transientFailure=true");
    }
}

void lrclibExactGetAndLargeSearchOver256KB()
{
    {
        bool calledSearch = false;
        LocalHttpServer lrclib([&](const RecordedRequest& req) -> HttpReply {
            if (req.target.rfind("/api/get?", 0) == 0) {
                return {200, R"({"trackName":"Shape of You","artistName":"Ed Sheeran","duration":234.0,"syncedLyrics":"[00:10.00]Exact match"})"};
            }
            calledSearch = true;
            return {200, "[]"};
        });
        LocalHttpServer unused([](const RecordedRequest&) -> HttpReply {
            throw std::runtime_error("Downstream provider should not be called after LRCLIB /api/get hit");
        });
        nowplaying_win::LyricsEndpoints endpoints{
            lrclib.endpoint(), unused.endpoint(), unused.endpoint(), unused.endpoint()};
        MediaFrame frame;
        frame.title = "Shape of You";
        frame.artist = "Ed Sheeran";
        frame.duration = 233.7;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.find("[00:10.00]Exact match") != std::string::npos,
                "LRCLIB /api/get exact lookup did not succeed");
        require(!calledSearch, "LRCLIB called /api/search even when /api/get returned timed lyrics");
    }

    {
        Json largeArray = Json::array();
        const std::string filler(18000, 'a');
        for (int i = 0; i < 18; ++i) {
            largeArray.push_back({
                {"trackName", "Other Cover"},
                {"artistName", "Other"},
                {"duration", 300.0},
                {"plainLyrics", filler},
                {"syncedLyrics", nullptr}
            });
        }
        largeArray.push_back({
            {"trackName", "Shape of You"},
            {"artistName", "Ed Sheeran"},
            {"duration", 234.0},
            {"syncedLyrics", "[00:12.00]Large search match"}
        });
        const std::string payload = largeArray.dump();
        require(payload.size() > 300 * 1024, "Test fixture must exceed the old 256 KB limit");

        LocalHttpServer lrclib([&](const RecordedRequest& req) -> HttpReply {
            if (req.target.rfind("/api/get?", 0) == 0) return {404, "{}"};
            return {200, payload};
        });
        nowplaying_win::LyricsEndpoints endpoints{lrclib.endpoint(), {}, {}, {}};
        MediaFrame frame;
        frame.title = "Shape of You";
        frame.artist = "Ed Sheeran";
        frame.duration = 233.7;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.find("[00:12.00]Large search match") != std::string::npos,
                "LRCLIB /api/search silently dropped a valid >256 KB response");
    }
}

void http429AndInvalidJsonMarkTransient()
{
    {
        LocalHttpServer limited([](const RecordedRequest&) -> HttpReply {
            return {429, "{}"};
        });
        nowplaying_win::LyricsEndpoints endpoints{limited.endpoint(), {}, {}, {}};
        MediaFrame frame;
        frame.title = "Rate Limited";
        frame.artist = "Artist";
        frame.duration = 180.0;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.empty() && outcome.transientFailure,
                "HTTP 429 must set transientFailure=true");
    }

    {
        LocalHttpServer htmlError([](const RecordedRequest&) -> HttpReply {
            return {200, "<html>gateway error</html>", "text/html"};
        });
        nowplaying_win::LyricsEndpoints endpoints{htmlError.endpoint(), {}, {}, {}};
        MediaFrame frame;
        frame.title = "Html Error";
        frame.artist = "Artist";
        frame.duration = 180.0;
        const auto outcome = runLookup(frame, endpoints);
        require(outcome.lyrics.empty() && outcome.transientFailure,
                "Non-JSON HTTP 200 payload must set transientFailure=true");
    }
}

void qqHtmlEntitiesDecoded()
{
    LocalHttpServer qqSearch([](const RecordedRequest&) -> HttpReply {
        return {200, R"({"code":0,"music.search.SearchCgiService.DoSearchForQQMusicMobile":{"code":0,"data":{"body":{"item_song":[{"mid":"abc123","title":"Entity Song","interval":200}]}}}})"};
    });
    LocalHttpServer qqLyrics([](const RecordedRequest&) -> HttpReply {
        return {200, R"({"code":0,"retcode":0,"lyric":"[00:01.00]I&apos;m &amp; you&#10;[00:03.00]&quot;Quoted&quot;"})"};
    });
    nowplaying_win::LyricsEndpoints endpoints{{}, qqSearch.endpoint(), qqLyrics.endpoint(), {}};
    MediaFrame frame;
    frame.title = "Entity Song";
    frame.artist = "Artist";
    frame.duration = 200.0;
    const auto outcome = runLookup(frame, endpoints);
    require(outcome.lyrics == "[00:01.00]I'm & you\n[00:03.00]\"Quoted\"",
            "QQ lyrics HTML entities were not decoded: got [" + outcome.lyrics + "]");
}

void near(double actual, double expected, const std::string& message)
{
    if (std::abs(actual - expected) > 0.01) {
        throw std::runtime_error(message + " (expected " + std::to_string(expected) +
                                 ", got " + std::to_string(actual) + ")");
    }
}

void timelineSeekAndStaleTimestampHandling()
{
    constexpr std::int64_t ticksPerSecond = 10000000LL;
    constexpr std::int64_t utcBase = 134414900000000000LL;
    const auto steadyBase = std::chrono::steady_clock::now();

    nowplaying_win::TimelineTracker tracker;

    // 1. Initial playing anchor with 0.25s age
    nowplaying_win::RawTimeline raw{0.0, 240.0, 40.0, utcBase, true, 1.0};
    auto res = tracker.update(raw, true, steadyBase, utcBase + ticksPerSecond / 4);
    near(res.position, 40.25, "Initial extrapolated position mismatch");

    // 2. Forward seek with fresh LastUpdatedTime
    raw.position = 131.5;
    raw.updatedTicks = utcBase + 2 * ticksPerSecond;
    res = tracker.update(raw, false, steadyBase + 2s, utcBase + 2 * ticksPerSecond + ticksPerSecond / 10);
    near(res.position, 131.6, "Forward seek did not snap immediately");

    // 3. Backward seek where player reuses stale LastUpdatedTime (30s old)
    raw.position = 15.0;
    res = tracker.update(raw, false, steadyBase + 32s, utcBase + 32 * ticksPerSecond);
    near(res.position, 15.0, "Backward seek with reused LastUpdatedTime overshot by stale age");

    // 4. Pause for 20s and resume without updating LastUpdatedTime
    res = tracker.update(raw, false, steadyBase + 34s, utcBase + 34 * ticksPerSecond);
    near(res.position, 17.0, "Monotonic advance after reused-timestamp seek failed");
    raw.playing = false;
    res = tracker.update(raw, false, steadyBase + 35s, utcBase + 35 * ticksPerSecond);
    near(res.position, 18.0, "Position before pause mismatch");
    res = tracker.update(raw, false, steadyBase + 55s, utcBase + 55 * ticksPerSecond);
    near(res.position, 18.0, "Paused position drifted");
    raw.playing = true;
    res = tracker.update(raw, false, steadyBase + 55s, utcBase + 55 * ticksPerSecond);
    near(res.position, 18.0, "Resuming after pause jumped by pause duration");
    res = tracker.update(raw, false, steadyBase + 57s, utcBase + 57 * ticksPerSecond);
    near(res.position, 20.0, "Resumed playback did not advance normally");

    // 5. New track arrives before SMTC updates old track timeline
    res = tracker.update(raw, true, steadyBase + 58s, utcBase + 58 * ticksPerSecond);
    near(res.position, 0.0, "Track change leaked previous track position before timeline update");
    raw.position = 0.8;
    raw.updatedTicks = utcBase + 59 * ticksPerSecond;
    res = tracker.update(raw, false, steadyBase + 59s, utcBase + 59 * ticksPerSecond);
    near(res.position, 0.8, "New track did not recover once fresh timeline arrived");

    // 6. Player that omits LastUpdatedTime (updatedTicks == 0)
    nowplaying_win::TimelineTracker noTicks;
    nowplaying_win::RawTimeline rawNoTicks{0.0, 200.0, 10.0, 0, true, 1.0};
    res = noTicks.update(rawNoTicks, true, steadyBase, utcBase);
    near(res.position, 10.0, "Zero LastUpdatedTime initial position mismatch");
    res = noTicks.update(rawNoTicks, false, steadyBase + 3s, utcBase + 3 * ticksPerSecond);
    near(res.position, 13.0, "Zero LastUpdatedTime monotonic advance failed");
    rawNoTicks.position = 90.0;
    res = noTicks.update(rawNoTicks, false, steadyBase + 4s, utcBase + 4 * ticksPerSecond);
    near(res.position, 90.0, "Zero LastUpdatedTime seek failed");
}

void scheduleRetriesThroughRateLimitWindow()
{
    const auto base = std::chrono::steady_clock::now();
    {
        nowplaying_win::LyricsSchedule schedule;
        MediaFrame frame;
        frame.duration = 180.0;
        std::chrono::seconds totalDelay{0};
        for (int attempt = 1; attempt <= 4; ++attempt) {
            schedule.complete(frame, true, base);
            require(!frame.lyricsResolved,
                    "Transient failure gave up too early at attempt " + std::to_string(attempt));
            const auto delay = std::chrono::duration_cast<std::chrono::seconds>(schedule.nextAttempt - base);
            require(delay.count() > 0, "Expected positive retry backoff delay");
            totalDelay += delay;
        }
        require(totalDelay >= 45s,
                "Transient retry window is too short to outlast QQ 2001 waves");
        schedule.complete(frame, true, base);
        require(frame.lyricsResolved, "Expected schedule to resolve after attempt limit");
    }

    {
        nowplaying_win::LyricsSchedule schedule;
        MediaFrame frame;
        frame.duration = 180.0;
        schedule.complete(frame, false, base);
        require(!frame.lyricsResolved, "First genuine miss should schedule one confirmation retry");
        schedule.complete(frame, false, base);
        require(frame.lyricsResolved, "Second genuine miss should resolve");
    }
}
} // namespace

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    try {
        neteaseFallbackRecoversFromQQ2001();
        neteaseCloudsearchFallbackAndErrorMarksTransient();
        lrclibExactGetAndLargeSearchOver256KB();
        http429AndInvalidJsonMarkTransient();
        qqHtmlEntitiesDecoded();
        timelineSeekAndStaleTimestampHandling();
        scheduleRetriesThroughRateLimitWindow();
        std::cout << "muse NowPlaying lyrics providers, large LRCLIB responses, and retry schedule: OK\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
