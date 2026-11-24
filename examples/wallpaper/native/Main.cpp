#include <spectrum/Session.h>
#include <spectrum/Stems.h>
#include "MediaSessionSource.h"
#include "LyricsClient.h"
#include <QCoreApplication>
#include <QBuffer>
#include <QImageReader>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTimer>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <tuple>
#include <stdexcept>
#include <type_traits>

namespace {
void send(const QJsonObject &value)
{
    const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n';
    if (std::fwrite(bytes.constData(), 1, std::size_t(bytes.size()), stdout) !=
            std::size_t(bytes.size()) ||
        std::fflush(stdout))
        QCoreApplication::quit();
}
QJsonArray values(const std::vector<double> &data, int bandCount)
{
    QJsonArray result;
    for (int i = 0; i < bandCount; ++i)
        result.append(std::size_t(i) < data.size() && std::isfinite(data[i]) ? data[i] : 0);
    return result;
}
constexpr int backgroundBandCount = 64;

QJsonObject frameJson(const spectrum::AnalysisFrame &frame, int bandCount = backgroundBandCount)
{
    const auto &rhythm = frame.rhythm;
    QJsonArray events;
    for (const auto &event : frame.events)
        std::visit(
            [&](const auto &value) {
                if (value.clock.streamId != frame.clock.streamId)
                    return;
                using T = std::decay_t<decltype(value)>;
                QJsonObject item{{"audioTime", value.clock.timeSeconds}};
                if constexpr (std::is_same_v<T, spectrum::BeatEvent>) {
                    item["kind"] = "beat";
                    item["bpm"] = value.bpm;
                    item["confidence"] = value.confidence;
                } else {
                    item["kind"] = std::is_same_v<T, spectrum::OnsetEvent> ? "onset" : "accent";
                    item["strength"] = value.strength;
                }
                events.append(item);
            },
            event);
    return {{"streamId", double(frame.clock.streamId)},
            {"epoch", double(frame.processingEpoch)},
            {"discontinuity", frame.discontinuity},
            {"approximate", frame.approximate},
            {"features",
             QJsonObject{{"requested", int(frame.features.requested)},
                         {"ready", int(frame.features.ready)}}},
            {"ready", frame.spectrum.ready},
            {"audioTime", frame.clock.timeSeconds},
            {"sampleRate", frame.input.format.sampleRate},
            {"heights", values(frame.spectrum.heights, bandCount)},
            {"frequenciesHz", values(frame.spectrum.frequenciesHz, bandCount)},
            {"rmsDbfs", frame.level.rmsDbfs},
            {"onset", rhythm.onset.strength},
            {"accent", rhythm.accent.strength},
            {"counts",
             QJsonObject{{"onset", double(rhythm.onset.count)},
                         {"accent", double(rhythm.accent.count)},
                         {"beat", double(rhythm.beat.count)}}},
            {"beat",
             QJsonObject{{"valid", rhythm.beat.estimate.has_value()},
                         {"bpm", rhythm.beat.estimate ? rhythm.beat.estimate->bpm : 0},
                         {"phase", rhythm.beat.estimate ? rhythm.beat.estimate->phase : 0},
                         {"confidence", rhythm.beat.confidence}}},
            {"name", QString::fromStdString(frame.input.name)},
            {"deviceId", QString::fromStdWString(frame.input.outputDeviceId)},
            {"error",
             frame.input.error ? QString::fromStdString(frame.input.error->message) : QString()},
            {"events", events},
            {"eventsDropped", double(frame.eventsDropped)}};
}
QString stemState(spectrum::StemState state)
{
    using spectrum::StemState;
    switch (state) {
    case StemState::Loading:
        return "loading";
    case StemState::Warming:
        return "warming";
    case StemState::Running:
        return "running";
    case StemState::Silent:
        return "silent";
    case StemState::Failed:
        return "failed";
    case StemState::WaitingForInput:
        return "waiting";
    default:
        return "stopped";
    }
}
QString coverUrl(const QByteArray &bytes)
{
    QBuffer input;
    input.setData(bytes);
    input.open(QIODevice::ReadOnly);
    QImageReader reader(&input);
    auto size = reader.size();
    if (!size.isValid() || size.width() > 4096 || size.height() > 4096)
        return {};
    size.scale(320, 320, Qt::KeepAspectRatio);
    reader.setScaledSize(size);
    const auto image = reader.read();
    if (image.isNull())
        return {};
    QByteArray png;
    QBuffer output(&png);
    output.open(QIODevice::WriteOnly);
    if (!image.save(&output, "PNG"))
        return {};
    return "data:image/png;base64," + QString::fromLatin1(png.toBase64());
}
QString lyricsStatus(nowplaying::LyricsStatus status)
{
    switch (status) {
    case nowplaying::LyricsStatus::Loading:
        return "loading";
    case nowplaying::LyricsStatus::Timed:
        return "timed";
    case nowplaying::LyricsStatus::Plain:
        return "plain";
    case nowplaying::LyricsStatus::Instrumental:
        return "instrumental";
    case nowplaying::LyricsStatus::Failed:
        return "failed";
    default:
        return "missing";
    }
}
QJsonObject lyricsJson(const nowplaying::LyricsResult &lyrics)
{
    QJsonArray lines;
    for (const auto &line : lyrics.lines)
        lines.append(QJsonObject{{"seconds", line.seconds}, {"text", line.text}});
    return {{"status", lyricsStatus(lyrics.status)},
            {"lines", lines},
            {"plain", lyrics.plain},
            {"source", lyrics.source},
            {"message", lyrics.message}};
}
QString readControl()
{
    static QByteArray pending;
    DWORD available = 0;
    const auto input = GetStdHandle(STD_INPUT_HANDLE);
    if (!PeekNamedPipe(input, nullptr, 0, nullptr, &available, nullptr))
        return GetLastError() == ERROR_BROKEN_PIPE ? "stop" : QString();
    if (available) {
        char buffer[256];
        DWORD read = 0;
        if (!ReadFile(input, buffer, std::min<DWORD>(available, sizeof(buffer)), &read, nullptr))
            return "stop";
        pending.append(buffer, int(read));
    }
    const auto newline = pending.indexOf('\n');
    if (newline < 0)
        return {};
    const auto command = QString::fromUtf8(pending.first(newline)).trimmed();
    pending.remove(0, newline + 1);
    return command;
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    try {
        const auto args = app.arguments();
        if (args.size() == 2 && args[1] == "--devices") {
            QJsonArray devices;
            for (const auto &device : spectrum::audioOutputDevices())
                devices.append(QJsonObject{{"id", QString::fromStdWString(device.id)},
                                           {"name", QString::fromStdString(device.name)},
                                           {"isDefault", device.isDefault}});
            send({{"devices", devices}});
            return 0;
        }
        if (args.size() != 3 || args[1] != "--capture")
            throw std::runtime_error("Use --devices or --capture device-id");
        spectrum::AudioSession session;
        spectrum::StemAnalyzer stems;
        const auto backgroundFeatures = spectrum::Feature::Spectrum | spectrum::Feature::Level |
                                        spectrum::Feature::Onset | spectrum::Feature::Accent;
        auto drums =
            stems.reader(spectrum::Stem::Drums, backgroundFeatures | spectrum::Feature::Beat);
        auto bass = stems.reader(spectrum::Stem::Bass, backgroundFeatures);
        auto other = stems.reader(spectrum::Stem::Other, backgroundFeatures);
        auto vocals = stems.reader(spectrum::Stem::Vocals,
                                   spectrum::Feature::Spectrum | spectrum::Feature::Level);
        spectrum::ConfigPatch backgroundConfig;
        backgroundConfig.spectrum.bandCount = backgroundBandCount;
        for (const auto stem : {spectrum::Stem::Drums, spectrum::Stem::Bass, spectrum::Stem::Other}) {
            const auto configured = stems.configureAnalysis(backgroundConfig, stem);
            if (!configured)
                throw std::runtime_error(configured.error().message);
        }
        spectrum::ConfigPatch vocalConfig;
        vocalConfig.spectrum.bandCount = 256;
        const auto configured = stems.configureAnalysis(vocalConfig, spectrum::Stem::Vocals);
        if (!configured)
            throw std::runtime_error(configured.error().message);
        spectrum::StemOptions options;
        options.modelBundle = (app.applicationDirPath() + "/stems").toStdWString();
        options.runtimeDirectory = (app.applicationDirPath() + "/stems/runtime").toStdWString();
        options.performance = spectrum::StemPerformance::LowLatency;
        const auto separated = stems.start(session.pcmReader(), options);
        if (!separated)
            throw std::runtime_error(separated.error().message);
        const auto started = session.start(spectrum::Source::output(args[2].toStdWString()));
        if (!started)
            throw std::runtime_error(started.error().message);
        nowplaying::MediaSessionSource mediaSource;
        nowplaying::LyricsClient lyricsClient;
        mediaSource.configure(true, {});
        nowplaying::MediaSnapshot media;
        nowplaying::LyricsResult lyrics;
        QString trackKey, queryKey;
        QByteArray previousCover;
        quint64 generation = 0;
        bool lyricsDirty = true, coverDirty = true;
        QTimer mediaTimer;
        QObject::connect(&mediaTimer, &QTimer::timeout, &app, [&] {
            auto latest = mediaSource.snapshot();
            if (latest.revision != media.revision) {
                const bool changed =
                    latest.track.contentKey() != trackKey || latest.available != media.available;
                media = std::move(latest);
                if (changed) {
                    trackKey = media.track.contentKey();
                    queryKey.clear();
                    ++generation;
                    lyricsClient.clear();
                    lyrics = {};
                    lyricsDirty = coverDirty = true;
                }
                if (media.available && queryKey != media.track.lyricsKey()) {
                    queryKey = media.track.lyricsKey();
                    ++generation;
                    lyrics = {nowplaying::LyricsStatus::Loading};
                    lyricsDirty = true;
                    lyricsClient.request(
                        media.track, generation, [&](quint64 ticket, const auto &result) {
                            if (ticket == generation) {
                                lyrics = result;
                                lyricsDirty = true;
                            }
                        });
                }
            }
            const auto position = media.timeline.positionAt(nowplaying::monotonicMilliseconds());
            QJsonObject state{{"available", media.available},
                              {"trackKey", trackKey},
                              {"sessionId", media.track.sessionId},
                              {"player", media.track.player},
                              {"title", media.track.title},
                              {"artist", media.track.artist},
                              {"album", media.track.album},
                              {"position", position ? QJsonValue(*position) : QJsonValue()},
                              {"duration", media.track.duration},
                              {"playing", media.timeline.playing},
                              {"rate", media.timeline.rate},
                              {"timelineValid", media.timeline.valid},
                              {"error", media.error}};
            if (coverDirty || previousCover != media.cover) {
                previousCover = media.cover;
                state["cover"] = coverUrl(media.cover);
                coverDirty = false;
            }
            if (lyricsDirty) {
                state["lyrics"] = lyricsJson(lyrics);
                lyricsDirty = false;
            }
            send({{"type", "media"}, {"media", state}});
        });
        mediaTimer.start(100);
        QTimer analysisTimer;
        QObject::connect(&analysisTimer, &QTimer::timeout, &app, [&] {
            const auto command = readControl();
            if (command == "stop") {
                app.quit();
                return;
            }
            if (command == "lyrics-retry" && media.available) {
                ++generation;
                lyrics = {nowplaying::LyricsStatus::Loading};
                lyricsDirty = true;
                lyricsClient.request(
                    media.track,
                    generation,
                    [&](quint64 ticket, const auto &result) {
                        if (ticket == generation) {
                            lyrics = result;
                            lyricsDirty = true;
                        }
                    },
                    true);
            }
            const auto status = stems.status();
            const auto input = session.snapshot();
            const auto tracks = QJsonObject{{"drums", frameJson(drums.read())},
                                            {"bass", frameJson(bass.read())},
                                            {"other", frameJson(other.read())},
                                            {"vocals", frameJson(vocals.read(), 256)}};
            send({{"type", "frame"},
                  {"frame",
                   QJsonObject{{"schemaVersion", 2},
                               {"streamId", double(status.streamId)},
                               {"ready", status.ready},
                               {"name", QString::fromStdString(input.name)},
                               {"deviceId", QString::fromStdWString(input.outputDeviceId)},
                               {"error", QString::fromStdString(input.error)},
                               {"stems", tracks},
                               {"separation",
                                QJsonObject{{"state", stemState(status.state)},
                                            {"ready", status.ready},
                                            {"generation", double(status.generation)},
                                            {"error", QString::fromStdString(status.error)},
                                            {"provider", QString::fromStdString(status.provider)},
                                            {"model", QString::fromStdString(status.modelFamily)},
                                            {"performance", "low-latency"},
                                            {"inferenceMs", status.inferenceMs},
                                            {"queueMs", status.queueMs}}}}}});
        });
        analysisTimer.setTimerType(Qt::PreciseTimer);
        analysisTimer.start(16);
        const int result = app.exec();
        lyricsClient.clear();
        mediaSource.configure(false, {});
        stems.stop();
        session.stop();
        return result;
    } catch (const std::exception &error) {
        send({{"type", "error"}, {"message", QString::fromUtf8(error.what())}});
        return 1;
    }
}
