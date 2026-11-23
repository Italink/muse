#include "nowplaying/MediaSessionSource.h"
#include "nowplaying/LyricsClient.h"
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <iostream>

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"player", "Select a session by its id prefix or display name", "name"});
    parser.addOption({"lyrics", "Query lyrics providers for the selected track"});
    parser.addOption(
        {"title", "Query a specific track instead of the active media session", "title"});
    parser.addOption({"artist", "Artist for a specific track query", "artist"});
    parser.addOption({"album", "Album for a specific track query", "album"});
    parser.addOption({"duration", "Duration in seconds for a specific track query", "seconds"});
    parser.addOption({"lyrics-source", "Use all, netease, qq or lrclib", "source", "all"});
    parser.addOption({"seconds", "Observe for a number of seconds", "seconds", "8"});
    parser.process(app);
    nowplaying::LyricsEndpoints endpoints;
    const auto provider = parser.value("lyrics-source");
    if (provider != "all" && provider != "netease" && provider != "qq" && provider != "lrclib")
        return 2;
    if (provider != "all" && provider != "netease") {
        endpoints.neteaseSearch = QUrl();
        endpoints.neteaseLyrics = QUrl();
    }
    if (provider != "all" && provider != "qq") {
        endpoints.qqSearch = QUrl();
        endpoints.qqLyrics = QUrl();
    }
    if (provider != "all" && provider != "lrclib") {
        endpoints.lrclibGet = QUrl();
        endpoints.lrclibSearch = QUrl();
    }
    const bool manual = parser.isSet("title");
    if (manual && parser.value("artist").isEmpty())
        return 2;
    nowplaying::MediaSessionSource source;
    nowplaying::LyricsClient client(nullptr, endpoints);
    quint64 command = source.configure(!manual, {});
    nowplaying::MediaSnapshot media;
    if (manual) {
        media.available = true;
        media.track = {"manual",
                       "track-query",
                       parser.value("title"),
                       parser.value("artist"),
                       parser.value("album"),
                       parser.value("duration").toDouble()};
    }
    nowplaying::LyricsResult lyrics;
    bool selected = false;
    QString queryKey;
    QTimer poll;
    QObject::connect(&poll, &QTimer::timeout, &app, [&] {
        if (!manual) {
            auto frame = source.snapshot();
            if (frame.command != command)
                return;
            media = frame;
        }
        if (!selected && parser.isSet("player")) {
            const auto name = parser.value("player");
            for (const auto &choice : media.sessions) {
                if (choice.id.startsWith(name, Qt::CaseInsensitive) || choice.name == name) {
                    command = source.configure(true, choice.id);
                    selected = true;
                    return;
                }
            }
        }
        if (media.available && parser.isSet("lyrics") && queryKey != media.track.lyricsKey()) {
            queryKey = media.track.lyricsKey();
            client.request(media.track, command, [&](quint64 ticket, const auto &result) {
                if (ticket != command)
                    return;
                lyrics = result;
                if (manual && (result.status == nowplaying::LyricsStatus::Timed ||
                               result.status == nowplaying::LyricsStatus::Failed ||
                               result.status == nowplaying::LyricsStatus::Missing ||
                               result.status == nowplaying::LyricsStatus::Instrumental))
                    QTimer::singleShot(0, &app, &QCoreApplication::quit);
            });
        }
    });
    poll.start(100);
    QTimer::singleShot(
        std::clamp(parser.value("seconds").toInt(), 1, 60) * 1000, &app, &QCoreApplication::quit);
    app.exec();
    const auto position = media.timeline.positionAt(nowplaying::monotonicMilliseconds());
    QJsonArray sessions;
    for (const auto &session : media.sessions)
        sessions.append(QJsonObject{{"id", session.id}, {"name", session.name}});
    const QJsonObject state{{"available", media.available},
                            {"currentAppId", media.currentAppId},
                            {"player", media.track.player},
                            {"title", media.track.title},
                            {"artist", media.track.artist},
                            {"album", media.track.album},
                            {"coverBytes", media.cover.size()},
                            {"timelineValid", media.timeline.valid},
                            {"position", position ? QJsonValue(*position) : QJsonValue()},
                            {"duration", media.track.duration},
                            {"playing", media.timeline.playing},
                            {"sessions", sessions},
                            {"error", media.error},
                            {"lyricsStatus", int(lyrics.status)},
                            {"timedLines", lyrics.lines.size()},
                            {"lyricsMessage", lyrics.message},
                            {"lyricsSource", lyrics.source}};
    std::cout << QJsonDocument(state).toJson().constData();
    if (!media.available)
        return 1;
    if (parser.isSet("lyrics") && lyrics.status != nowplaying::LyricsStatus::Timed &&
        lyrics.status != nowplaying::LyricsStatus::Plain &&
        lyrics.status != nowplaying::LyricsStatus::Instrumental)
        return 2;
    return 0;
}
