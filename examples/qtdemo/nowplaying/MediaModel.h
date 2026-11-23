#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>
#include <optional>

namespace nowplaying {

qint64 monotonicMilliseconds();

struct Track {
    QString sessionId, player, title, artist, album;
    double duration = 0;
    QString contentKey() const;
    QString lyricsKey() const;
};

struct LyricLine {
    double seconds = 0;
    QString text;
};
QVector<LyricLine> parseLrc(const QString &text);
int lyricIndex(const QVector<LyricLine> &lines, double position);

struct Timeline {
    bool valid = false, playing = false;
    double position = 0, duration = 0, rate = 1;
    qint64 anchorMilliseconds = 0;
    std::optional<double> positionAt(qint64 now) const;
};

struct RawTimeline {
    double position = 0, start = 0, end = 0;
    qint64 updatedUtcTicks = 0;
    bool playing = false;
    std::optional<double> rate;
};

class TimelineTracker {
public:
    Timeline update(const RawTimeline &raw, bool newTrack, qint64 now, qint64 utcNow);

private:
    Timeline current;
    std::optional<RawTimeline> previous;
    bool awaitingNewTimeline = false;
};

struct SessionChoice {
    QString id, name;
    bool operator==(const SessionChoice &other) const
    {
        return id == other.id && name == other.name;
    }
};

struct MediaSnapshot {
    quint64 revision = 0, command = 0;
    QVector<SessionChoice> sessions;
    bool available = false;
    QString currentAppId;
    Track track;
    QByteArray cover;
    Timeline timeline;
    QString error;
};

enum class LyricsStatus { Loading, Timed, Plain, Missing, Instrumental, Failed };
struct LyricsResult {
    LyricsStatus status = LyricsStatus::Missing;
    QVector<LyricLine> lines;
    QString plain, message, source;
};

} // namespace nowplaying
