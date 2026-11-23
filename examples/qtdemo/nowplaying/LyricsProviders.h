#pragma once

#include "MediaModel.h"
#include <QJsonArray>
#include <QJsonObject>
#include <QStringList>

namespace nowplaying {

enum class LyricsProvider { Netease, QQMusic, Lrclib };
QString providerName(LyricsProvider provider);

struct LyricsCandidate {
    QString id, title, album;
    QStringList artists;
    double duration = 0;
    QJsonObject record;
};

QVector<LyricsCandidate> neteaseCandidates(const QJsonObject &response);
QVector<LyricsCandidate> qqCandidates(const QJsonObject &response);
QVector<LyricsCandidate> lrclibCandidates(const QJsonArray &response);
QVector<LyricsCandidate> matchingCandidates(const Track &track,
                                            QVector<LyricsCandidate> candidates);
LyricsResult makeLyricsResult(const QString &timed,
                              const QString &plain,
                              const QString &source,
                              bool instrumental = false);
LyricsResult lrclibResult(const QJsonObject &record);
QString decodeQqLyrics(const QString &text);

} // namespace nowplaying
