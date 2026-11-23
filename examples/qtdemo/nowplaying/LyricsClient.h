#pragma once

#include "MediaModel.h"
#include <QObject>
#include <QUrl>
#include <functional>
#include <memory>

namespace nowplaying {

struct LyricsEndpoints {
    QUrl neteaseSearch{"https://music.163.com/api/search/get/web"};
    QUrl neteaseLyrics{"https://music.163.com/api/song/lyric"};
    QUrl qqSearch{"https://u6.y.qq.com/cgi-bin/musicu.fcg"};
    QUrl qqLyrics{"https://c.y.qq.com/lyric/fcgi-bin/fcg_query_lyric_new.fcg"};
    QUrl lrclibGet{"https://lrclib.net/api/get"};
    QUrl lrclibSearch{"https://lrclib.net/api/search"};
    static LyricsEndpoints lrclibOnly(const QUrl &endpoint);
};

class LyricsClient : public QObject {
public:
    using Callback = std::function<void(quint64, const LyricsResult &)>;
    explicit LyricsClient(QObject *parent = nullptr, LyricsEndpoints endpoints = {});
    ~LyricsClient() override;
    void request(const Track &track, quint64 generation, Callback callback, bool force = false);
    void clear();

private:
    struct Impl;
    std::unique_ptr<Impl> impl;
};

} // namespace nowplaying
