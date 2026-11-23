#include "LyricsProviders.h"
#include <QRegularExpression>
#include <QSet>
#include <algorithm>
#include <cmath>

namespace nowplaying {
namespace {
QString cleanText(QString text)
{
    text.replace("<em>", "", Qt::CaseInsensitive).replace("</em>", "", Qt::CaseInsensitive);
    text.replace("&amp;", "&").replace("&quot;", "\"").replace("&#39;", "'");
    return text.trimmed();
}
QString normalized(const QString &text)
{
    QString result;
    for (const auto c : cleanText(text).normalized(QString::NormalizationForm_KC).toCaseFolded())
        if (c.isLetterOrNumber())
            result += c;
    return result;
}
QSet<QString> artistNames(const QStringList &artists)
{
    static const QRegularExpression separators(
        R"(\s*(?:/|、|&|,|;|，|；|\bfeat\.?\s|\bft\.?\s)\s*)",
        QRegularExpression::CaseInsensitiveOption);
    QSet<QString> result;
    for (const auto &artist : artists)
        for (const auto &part : artist.split(separators, Qt::SkipEmptyParts)) {
            const auto name = normalized(part);
            if (!name.isEmpty())
                result.insert(name);
        }
    return result;
}
QStringList artistsIn(const QJsonArray &artists)
{
    QStringList result;
    for (const auto &artist : artists) {
        const auto name = cleanText(artist.toObject()["name"].toString());
        if (!name.isEmpty())
            result.push_back(name);
    }
    return result;
}
} // namespace

QString providerName(LyricsProvider provider)
{
    switch (provider) {
    case LyricsProvider::Netease:
        return "网易云音乐";
    case LyricsProvider::QQMusic:
        return "QQ音乐";
    case LyricsProvider::Lrclib:
        return "LRCLIB";
    }
    return {};
}

QVector<LyricsCandidate> neteaseCandidates(const QJsonObject &response)
{
    QVector<LyricsCandidate> result;
    for (const auto &value : response["result"].toObject()["songs"].toArray()) {
        const auto song = value.toObject();
        const auto artists =
            song.contains("artists") ? song["artists"].toArray() : song["ar"].toArray();
        const auto album =
            song.contains("album") ? song["album"].toObject() : song["al"].toObject();
        result.push_back(
            {QString::number(song["id"].toInteger()),
             cleanText(song["name"].toString()),
             cleanText(album["name"].toString()),
             artistsIn(artists),
             (song.contains("duration") ? song["duration"].toDouble() : song["dt"].toDouble()) /
                 1000,
             song});
    }
    return result;
}
QVector<LyricsCandidate> qqCandidates(const QJsonObject &response)
{
    const auto request =
        response["music.search.SearchCgiService.DoSearchForQQMusicMobile"].toObject();
    const auto body = request["data"].toObject()["body"].toObject();
    auto songs = body["item_song"].toArray();
    if (songs.isEmpty())
        songs = body["song"].toObject()["list"].toArray();
    QVector<LyricsCandidate> result;
    const auto add = [&](const QJsonObject &song) {
        if (song["mid"].toString().isEmpty())
            return;
        result.push_back({song["mid"].toString(),
                          cleanText(song["title"].toString()),
                          cleanText(song["album"].toObject()["name"].toString()),
                          artistsIn(song["singer"].toArray()),
                          song["interval"].toDouble(),
                          song});
    };
    for (const auto &value : songs) {
        const auto song = value.toObject();
        add(song);
        for (const auto &group : song["grp"].toArray())
            add(group.toObject());
    }
    return result;
}
QVector<LyricsCandidate> lrclibCandidates(const QJsonArray &response)
{
    QVector<LyricsCandidate> result;
    for (const auto &value : response) {
        const auto song = value.toObject();
        result.push_back({QString::number(song["id"].toInteger()),
                          song["trackName"].toString(),
                          song["albumName"].toString(),
                          {song["artistName"].toString()},
                          song["duration"].toDouble(),
                          song});
    }
    return result;
}

QVector<LyricsCandidate> matchingCandidates(const Track &track, QVector<LyricsCandidate> candidates)
{
    const auto title = normalized(track.title);
    const auto wantedArtists = artistNames({track.artist});
    candidates.erase(std::remove_if(candidates.begin(),
                                    candidates.end(),
                                    [&](const auto &candidate) {
                                        if (candidate.id.isEmpty() || title.isEmpty() ||
                                            normalized(candidate.title) != title ||
                                            wantedArtists.isEmpty())
                                            return true;
                                        const auto artists = artistNames(candidate.artists);
                                        for (const auto &wanted : wantedArtists)
                                            if (!artists.contains(wanted))
                                                return true;
                                        return track.duration > 0 && candidate.duration > 0 &&
                                               std::abs(track.duration - candidate.duration) > 4;
                                    }),
                     candidates.end());
    const auto score = [&](const auto &candidate) {
        double value =
            normalized(candidate.album) == normalized(track.album) && !track.album.isEmpty() ? 10
                                                                                             : 0;
        if (track.duration > 0 && candidate.duration > 0)
            value += 8 - std::abs(track.duration - candidate.duration);
        if (artistNames(candidate.artists) == wantedArtists)
            value += 2;
        return value;
    };
    std::stable_sort(candidates.begin(), candidates.end(), [&](const auto &a, const auto &b) {
        return score(a) > score(b);
    });
    if (candidates.size() > 3)
        candidates.resize(3);
    return candidates;
}

LyricsResult makeLyricsResult(const QString &timed,
                              const QString &plain,
                              const QString &source,
                              bool instrumental)
{
    LyricsResult result;
    result.source = source;
    result.plain = plain;
    result.lines = parseLrc(timed);
    const bool hasText = std::any_of(result.lines.begin(),
                                     result.lines.end(),
                                     [](const auto &line) { return !line.text.isEmpty(); });
    if (instrumental) {
        result.status = LyricsStatus::Instrumental;
        result.message = "纯音乐 · " + source;
    } else if (hasText) {
        result.status = LyricsStatus::Timed;
        result.message = "逐行歌词 · " + source;
        if (result.plain.isEmpty()) {
            QStringList lines;
            for (const auto &line : result.lines)
                lines.push_back(line.text);
            result.plain = lines.join('\n');
        }
    } else {
        result.lines.clear();
        if (result.plain.trimmed().isEmpty() && !timed.trimmed().isEmpty() &&
            !timed.trimmed().startsWith('['))
            result.plain = timed;
        if (!result.plain.trimmed().isEmpty()) {
            result.status = LyricsStatus::Plain;
            result.message = "静态歌词 · " + source;
        } else {
            result.status = LyricsStatus::Missing;
            result.message = "未找到歌词";
        }
    }
    return result;
}
LyricsResult lrclibResult(const QJsonObject &record)
{
    return makeLyricsResult(record["syncedLyrics"].toString(),
                            record["plainLyrics"].toString(),
                            "LRCLIB",
                            record["instrumental"].toBool());
}
QString decodeQqLyrics(const QString &text)
{
    QString value = text;
    if (!value.trimmed().startsWith('[')) {
        const auto decoded = QByteArray::fromBase64Encoding(
            value.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
        if (decoded)
            value = QString::fromUtf8(decoded.decoded);
    }
    value.replace("&#10;", "\n")
        .replace("&#13;", "\r")
        .replace("&apos;", "'")
        .replace("&quot;", "\"")
        .replace("&lt;", "<")
        .replace("&gt;", ">")
        .replace("&amp;", "&");
    return value;
}

} // namespace nowplaying
