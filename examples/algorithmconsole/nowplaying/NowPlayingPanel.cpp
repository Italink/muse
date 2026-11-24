#include "NowPlayingPanel.h"
#include "LyricsClient.h"
#include "MediaSessionSource.h"
#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace nowplaying {
namespace {
QString timeText(double seconds)
{
    const auto whole = qint64(std::max(0.0, seconds));
    return QString("%1:%2").arg(whole / 60).arg(whole % 60, 2, 10, QChar('0'));
}
QString lyricsStatusName(LyricsStatus status)
{
    switch (status) {
    case LyricsStatus::Loading:
        return "loading";
    case LyricsStatus::Timed:
        return "timed";
    case LyricsStatus::Plain:
        return "plain";
    case LyricsStatus::Missing:
        return "missing";
    case LyricsStatus::Instrumental:
        return "instrumental";
    case LyricsStatus::Failed:
        return "failed";
    }
    return "missing";
}
QLabel *textLabel(const QString &name, QWidget *parent)
{
    auto *label = new QLabel(parent);
    label->setObjectName(name);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}
} // namespace

struct NowPlayingPanel::Impl {
    NowPlayingPanel *owner;
    MediaSessionSource source;
    LyricsClient client;
    QTimer timer;
    QComboBox *selector;
    QLabel *cover, *title, *artist, *position, *state;
    QLabel *previousLine, *currentLine, *nextLine, *emptyLyrics;
    QProgressBar *progress;
    QStackedWidget *lyricsStack;
    QPlainTextEdit *staticLyrics;
    QPushButton *retry;
    MediaSnapshot media;
    LyricsResult lyrics;
    QString selected, contentKey, queryKey;
    QVector<SessionChoice> choices;
    QByteArray displayedCover;
    bool active = false, hasCover = false;
    quint64 command = 0, generation = 0;
    int activeLine = -1;

    explicit Impl(NowPlayingPanel *panel)
        : owner(panel),
          client(panel)
    {
        owner->setObjectName("nowPlayingPanel");
        owner->setMinimumWidth(310);
        owner->setMaximumWidth(360);
        owner->setStyleSheet(
            "#nowPlayingPanel{background:#14212b;border:1px solid #263b47;border-radius:8px;}"
            "QPlainTextEdit{background:transparent;border:0;color:#becfda;} "
            "QProgressBar{background:#263b47;border:0;border-radius:2px;}"
            "QProgressBar::chunk{background:#70dcc4;border-radius:2px;}");
        auto *layout = new QVBoxLayout(owner);
        layout->setContentsMargins(14, 12, 14, 12);
        layout->setSpacing(10);
        auto *heading = new QLabel("正在播放", owner);
        heading->setStyleSheet("font-size:16px;font-weight:600;");
        layout->addWidget(heading);
        selector = new QComboBox(owner);
        selector->setObjectName("mediaSession");
        selector->addItem("自动 · 跟随系统媒体会话", QString());
        selector->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        selector->setMinimumContentsLength(12);
        layout->addWidget(selector);
        auto *details = new QHBoxLayout;
        details->setSpacing(12);
        cover = textLabel("mediaCover", owner);
        cover->setFixedSize(80, 80);
        cover->setAlignment(Qt::AlignCenter);
        cover->setStyleSheet("background:#1c2c39;color:#8ea7b8;border-radius:6px;font-size:32px;");
        details->addWidget(cover);
        auto *names = new QVBoxLayout;
        names->setSpacing(4);
        title = textLabel("mediaTitle", owner);
        title->setStyleSheet("font-size:17px;font-weight:600;");
        title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        artist = textLabel("mediaArtist", owner);
        artist->setStyleSheet("color:#8ea7b8;");
        artist->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        names->addWidget(title);
        names->addWidget(artist);
        details->addLayout(names, 1);
        layout->addLayout(details);
        progress = new QProgressBar(owner);
        progress->setObjectName("mediaProgress");
        progress->setRange(0, 1000);
        progress->setTextVisible(false);
        progress->setFixedHeight(4);
        layout->addWidget(progress);
        position = textLabel("mediaPosition", owner);
        position->setStyleSheet("color:#8ea7b8;");
        layout->addWidget(position);
        lyricsStack = new QStackedWidget(owner);
        lyricsStack->setMinimumHeight(120);
        auto *timed = new QWidget(lyricsStack);
        auto *lines = new QVBoxLayout(timed);
        lines->setContentsMargins(0, 2, 0, 2);
        lines->setSpacing(6);
        lines->addStretch();
        previousLine = textLabel("previousLyric", timed);
        currentLine = textLabel("currentLyric", timed);
        nextLine = textLabel("nextLyric", timed);
        for (auto *line : {previousLine, currentLine, nextLine}) {
            line->setAlignment(Qt::AlignCenter);
            line->setMinimumHeight(24);
            lines->addWidget(line);
        }
        previousLine->setStyleSheet("color:#8ea7b8;");
        nextLine->setStyleSheet("color:#8ea7b8;");
        currentLine->setStyleSheet("color:#70dcc4;font-size:17px;font-weight:600;");
        currentLine->setMinimumHeight(36);
        lines->addStretch();
        lyricsStack->addWidget(timed);
        staticLyrics = new QPlainTextEdit(lyricsStack);
        staticLyrics->setObjectName("staticLyrics");
        staticLyrics->setReadOnly(true);
        staticLyrics->setFrameShape(QFrame::NoFrame);
        lyricsStack->addWidget(staticLyrics);
        emptyLyrics = textLabel("lyricsPlaceholder", lyricsStack);
        emptyLyrics->setAlignment(Qt::AlignCenter);
        emptyLyrics->setStyleSheet("color:#8ea7b8;");
        lyricsStack->addWidget(emptyLyrics);
        layout->addWidget(lyricsStack, 1);
        state = textLabel("mediaState", owner);
        state->setStyleSheet("color:#8ea7b8;font-size:11px;");
        layout->addWidget(state);
        retry = new QPushButton("重试歌词", owner);
        retry->setObjectName("retryLyrics");
        layout->addWidget(retry);
        auto *hint = new QLabel("曲目信息来自 Windows 媒体会话", owner);
        hint->setStyleSheet("color:#8ea7b8;font-size:11px;");
        layout->addWidget(hint);
        QObject::connect(selector, &QComboBox::currentIndexChanged, owner, [this] {
            selected = selector->currentData().toString();
            reset();
            command = source.configure(active, selected);
        });
        QObject::connect(retry, &QPushButton::clicked, owner, [this] { requestLyrics(true); });
        QObject::connect(&timer, &QTimer::timeout, owner, [this] { update(); });
        reset();
        owner->setVisible(false);
    }

    void reset()
    {
        ++generation;
        client.clear();
        media = {};
        contentKey.clear();
        queryKey.clear();
        displayedCover.clear();
        hasCover = false;
        lyrics = {};
        activeLine = -1;
        cover->setPixmap({});
        cover->setText("♪");
        title->setText("等待播放器");
        artist->clear();
        position->setText("--:-- / --:--");
        progress->setValue(0);
        previousLine->clear();
        currentLine->clear();
        nextLine->clear();
        staticLyrics->clear();
        emptyLyrics->setText("在 QQ音乐或网易云音乐中开始播放");
        lyricsStack->setCurrentIndex(2);
        state->setText("正在读取系统媒体信息…");
        retry->hide();
    }
    void requestLyrics(bool force = false)
    {
        const auto expected = generation;
        client.request(
            media.track,
            expected,
            [this](quint64 ticket, const LyricsResult &result) {
                if (!active || ticket != generation)
                    return;
                lyrics = result;
                render();
            },
            force);
    }
    void refreshChoices()
    {
        if (choices == media.sessions)
            return;
        choices = media.sessions;
        const QSignalBlocker blocker(selector);
        selector->clear();
        selector->addItem("自动 · 跟随系统媒体会话", QString());
        for (const auto &entry : choices)
            selector->addItem(entry.name, entry.id);
        int index = selector->findData(selected);
        if (index < 0) {
            selector->addItem("所选播放器（当前不可用）", selected);
            index = selector->count() - 1;
        }
        selector->setCurrentIndex(index);
    }
    void update()
    {
        if (!active)
            return;
        auto latest = source.snapshot();
        if (latest.command == command && latest.revision != media.revision) {
            const bool changedTrack =
                contentKey != latest.track.contentKey() || media.available != latest.available;
            media = std::move(latest);
            refreshChoices();
            if (changedTrack) {
                ++generation;
                client.clear();
                lyrics = {};
                activeLine = -1;
                contentKey = media.track.contentKey();
                queryKey.clear();
                previousLine->clear();
                currentLine->clear();
                nextLine->clear();
                staticLyrics->clear();
            }
            if (media.cover != displayedCover) {
                displayedCover = media.cover;
                hasCover = false;
                QBuffer buffer(&displayedCover);
                buffer.open(QIODevice::ReadOnly);
                QImageReader reader(&buffer);
                auto size = reader.size();
                if (size.isValid() && size.width() <= 4096 && size.height() <= 4096) {
                    const double ratio = owner->devicePixelRatioF();
                    size.scale(QSize(qRound(80 * ratio), qRound(80 * ratio)), Qt::KeepAspectRatio);
                    reader.setScaledSize(size);
                    const auto image = reader.read();
                    if (!image.isNull()) {
                        auto pixmap = QPixmap::fromImage(image);
                        pixmap.setDevicePixelRatio(ratio);
                        cover->setPixmap(pixmap);
                        hasCover = true;
                    }
                }
                if (!hasCover) {
                    cover->setPixmap({});
                    cover->setText("♪");
                }
            }
            if (media.available && queryKey != media.track.lyricsKey()) {
                queryKey = media.track.lyricsKey();
                ++generation;
                requestLyrics();
            }
        }
        render();
    }
    void render()
    {
        const auto at = media.timeline.positionAt(monotonicMilliseconds());
        title->setText(media.available ? (media.track.title.isEmpty() ? QString("等待曲目信息")
                                                                      : media.track.title)
                                       : QString("等待播放器"));
        title->setToolTip(media.track.title);
        const auto details = media.track.artist +
                             (media.track.album.isEmpty() ? QString() : "\n" + media.track.album);
        const int textWidth = std::max(80, artist->width());
        artist->setText(
            artist->fontMetrics().elidedText(media.track.artist, Qt::ElideRight, textWidth) +
            (media.track.album.isEmpty()
                 ? QString()
                 : "\n" + artist->fontMetrics().elidedText(
                              media.track.album, Qt::ElideRight, textWidth)));
        artist->setToolTip(details);
        position->setText((at ? timeText(*at) : "--:--") + " / " +
                          (media.track.duration > 0 ? timeText(media.track.duration) : "--:--"));
        progress->setValue(at && media.track.duration > 0
                               ? int(std::clamp(*at / media.track.duration, 0.0, 1.0) * 1000)
                               : 0);
        activeLine = -1;
        if (media.available && lyrics.status == LyricsStatus::Timed && at) {
            activeLine = lyricIndex(lyrics.lines, *at);
            const auto lineText = [&](int index) {
                return index >= 0 && index < lyrics.lines.size() ? lyrics.lines[index].text
                                                                 : QString();
            };
            previousLine->setText(lineText(activeLine - 1));
            currentLine->setText(lineText(activeLine));
            nextLine->setText(lineText(activeLine + 1));
            lyricsStack->setCurrentIndex(0);
        } else if (media.available && !lyrics.plain.isEmpty()) {
            if (staticLyrics->toPlainText() != lyrics.plain)
                staticLyrics->setPlainText(lyrics.plain);
            lyricsStack->setCurrentIndex(1);
        } else {
            emptyLyrics->setText(!media.available
                                     ? (media.error.isEmpty() ? "等待播放器信息…" : media.error)
                                     : (lyrics.message.isEmpty() ? "等待歌词…" : lyrics.message));
            lyricsStack->setCurrentIndex(2);
        }
        QString message = media.error;
        if (media.available) {
            message = media.track.player +
                      (media.timeline.playing ? " · 正在播放" : " · 已暂停 / 等待播放");
            message += "\n" + lyrics.message;
            if (!at &&
                (lyrics.status == LyricsStatus::Timed || lyrics.status == LyricsStatus::Plain))
                message += " · 无法同步，静态展示";
        }
        state->setText(message);
        state->setToolTip(message);
        retry->setVisible(
            media.available &&
            (lyrics.status == LyricsStatus::Failed || lyrics.status == LyricsStatus::Missing) &&
            !media.track.title.isEmpty() && !media.track.artist.isEmpty());
    }
};

NowPlayingPanel::NowPlayingPanel(QWidget *parent)
    : QWidget(parent),
      impl(std::make_unique<Impl>(this))
{
}
NowPlayingPanel::~NowPlayingPanel() = default;
void NowPlayingPanel::setCaptureActive(bool active)
{
    if (impl->active == active)
        return;
    impl->active = active;
    impl->reset();
    impl->command = impl->source.configure(active, impl->selected);
    setVisible(active);
    if (active)
        impl->timer.start(100);
    else
        impl->timer.stop();
}
QJsonObject NowPlayingPanel::snapshot() const
{
    const auto at = impl->media.timeline.positionAt(monotonicMilliseconds());
    QJsonArray sessions;
    for (const auto &entry : impl->media.sessions)
        sessions.append(QJsonObject{{"id", entry.id}, {"name", entry.name}});
    return {{"active", impl->active},
            {"available", impl->media.available},
            {"selection", impl->selected},
            {"sessionId", impl->media.track.sessionId},
            {"currentAppId", impl->media.currentAppId},
            {"player", impl->media.track.player},
            {"title", impl->media.track.title},
            {"artist", impl->media.track.artist},
            {"album", impl->media.track.album},
            {"hasCover", impl->hasCover},
            {"position", at ? QJsonValue(*at) : QJsonValue()},
            {"duration", impl->media.track.duration},
            {"playing", impl->media.timeline.playing},
            {"timelineValid", impl->media.timeline.valid},
            {"lyricsStatus", lyricsStatusName(impl->lyrics.status)},
            {"lyricIndex", impl->activeLine},
            {"lyricsSource", impl->lyrics.source},
            {"synced",
             impl->active && impl->media.available && at.has_value() &&
                 impl->lyrics.status == LyricsStatus::Timed},
            {"error", impl->media.error},
            {"sessions", sessions}};
}

} // namespace nowplaying
