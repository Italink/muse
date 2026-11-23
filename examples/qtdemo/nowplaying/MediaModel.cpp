#include "MediaModel.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace nowplaying {

qint64 monotonicMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

QString Track::contentKey() const
{
    return QString::fromUtf8(
        QJsonDocument(QJsonArray{sessionId, title, artist, album}).toJson(QJsonDocument::Compact));
}
QString Track::lyricsKey() const
{
    return QString::fromUtf8(
        QJsonDocument(QJsonArray{title.trimmed(),
                                 artist.trimmed(),
                                 album.trimmed(),
                                 duration >= 1 && duration <= 3600 ? qRound64(duration) : 0})
            .toJson(QJsonDocument::Compact));
}

QVector<LyricLine> parseLrc(const QString &text)
{
    static const QRegularExpression timestamp(R"(\[(\d{1,4}):([0-5]?\d)(?:[.:](\d{1,3}))?\])");
    static const QRegularExpression offsetTag(R"(\[offset:\s*([+-]?\d+)\s*\])",
                                              QRegularExpression::CaseInsensitiveOption);
    double offset = 0;
    const auto offsetMatch = offsetTag.match(text);
    if (offsetMatch.hasMatch())
        offset = offsetMatch.captured(1).toDouble() / 1000;
    QVector<LyricLine> result;
    for (const auto &rawLine : text.split('\n')) {
        auto matches = timestamp.globalMatch(rawLine);
        QVector<double> times;
        qsizetype contentStart = 0;
        while (matches.hasNext()) {
            const auto match = matches.next();
            const auto fraction = match.captured(3);
            const double seconds =
                match.captured(1).toDouble() * 60 + match.captured(2).toDouble() +
                (fraction.isEmpty() ? 0 : fraction.toDouble() / std::pow(10.0, fraction.size()));
            times.push_back(std::max(0.0, seconds - offset));
            contentStart = match.capturedEnd();
        }
        const auto content = rawLine.mid(contentStart).trimmed();
        for (double seconds : times)
            result.push_back({seconds, content});
    }
    std::stable_sort(result.begin(), result.end(), [](const auto &a, const auto &b) {
        return a.seconds < b.seconds;
    });
    QVector<LyricLine> grouped;
    for (const auto &line : result) {
        if (!grouped.isEmpty() && std::abs(grouped.back().seconds - line.seconds) < .0001) {
            if (!line.text.isEmpty() && grouped.back().text != line.text)
                grouped.back().text +=
                    (grouped.back().text.isEmpty() ? QString() : "\n") + line.text;
        } else
            grouped.push_back(line);
    }
    return grouped;
}

int lyricIndex(const QVector<LyricLine> &lines, double position)
{
    if (!std::isfinite(position))
        return -1;
    const auto after =
        std::upper_bound(lines.begin(), lines.end(), position, [](double value, const auto &line) {
            return value < line.seconds;
        });
    return int(after - lines.begin()) - 1;
}

std::optional<double> Timeline::positionAt(qint64 now) const
{
    if (!valid)
        return std::nullopt;
    double value =
        position + (playing ? std::max<qint64>(0, now - anchorMilliseconds) * .001 * rate : 0);
    value = std::max(0.0, value);
    return duration > 0 ? std::min(duration, value) : value;
}

Timeline TimelineTracker::update(const RawTimeline &raw, bool newTrack, qint64 now, qint64 utcNow)
{
    const bool changed = !previous || raw.updatedUtcTicks != previous->updatedUtcTicks ||
                         raw.position != previous->position || raw.start != previous->start ||
                         raw.end != previous->end;
    if (newTrack && previous && !changed)
        awaitingNewTimeline = true;
    if (changed)
        awaitingNewTimeline = false;
    const double duration = raw.end > raw.start ? raw.end - raw.start : 0;
    const double relative = raw.position - raw.start;
    const qint64 updatedMs = raw.updatedUtcTicks / 10000 - 11644473600000LL;
    const bool credible = raw.updatedUtcTicks > 0 && updatedMs > 0 && updatedMs <= utcNow + 2000 &&
                          std::isfinite(relative) && std::isfinite(duration) && relative >= 0 &&
                          raw.start >= 0 && (duration > 0 || relative > 0) &&
                          (duration <= 0 || relative <= duration + 2);
    if (!credible || awaitingNewTimeline)
        current = {};
    else if (changed || !current.valid || newTrack) {
        double value = relative;
        const double rate = raw.rate && std::isfinite(*raw.rate) && *raw.rate > 0 ? *raw.rate : 1;
        if (raw.playing) {
            const bool reusedTimestamp =
                previous && raw.updatedUtcTicks == previous->updatedUtcTicks;
            if (!reusedTimestamp)
                value += std::max<qint64>(0, utcNow - updatedMs) * .001 * rate;
        }
        if (duration > 0 && value > duration + 2)
            current = {};
        else
            current = {true, raw.playing, std::max(0.0, value), duration, rate, now};
    } else {
        const double value = current.positionAt(now).value_or(relative);
        current.position = value;
        current.anchorMilliseconds = now;
        current.playing = raw.playing;
        if (raw.rate && std::isfinite(*raw.rate) && *raw.rate > 0)
            current.rate = *raw.rate;
    }
    previous = raw;
    return current;
}

} // namespace nowplaying
