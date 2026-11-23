#include "StemPanel.h"
#include "StemLoadMonitor.h"
#include "QueuedUpdate.h"
#include <QtWidgets>
#include <spectrum/Stems.h>
#include <windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <deque>
#include <optional>
#include <atomic>
#include <thread>

namespace {
constexpr int Frames = 1024, Rate = 44100, Channels = 2,
              TrackBytes = Frames * Channels * int(sizeof(float));
const char *TrackNames[] = {"drums", "bass", "other", "vocals", "mixture"};
const char *DisplayNames[] = {"鼓", "贝斯", "其他伴奏", "人声"};
const char *performanceName(spectrum::StemPerformance value)
{
    switch (value) {
    case spectrum::StemPerformance::LowLatency:
        return "latency";
    case spectrum::StemPerformance::Balanced:
        return "balanced";
    case spectrum::StemPerformance::Quality:
        return "quality";
    }
    return "balanced";
}

class Monitor {
    struct Buffer {
        WAVEHDR header{};
        std::array<short, Frames * Channels> samples{};
    };
    HWAVEOUT output = nullptr;
    std::array<Buffer, 24> buffers;
    quint64 version = 0;

public:
    ~Monitor()
    {
        stop();
    }
    void stop()
    {
        ++version;
        if (!output)
            return;
        waveOutReset(output);
        for (auto &buffer : buffers)
            waveOutUnprepareHeader(output, &buffer.header, sizeof(WAVEHDR));
        waveOutClose(output);
        output = nullptr;
    }
    bool push(const char *bytes, int initialDelayMs, QObject *context)
    {
        if (!output) {
            WAVEFORMATEX format{};
            format.wFormatTag = WAVE_FORMAT_PCM;
            format.nChannels = Channels;
            format.nSamplesPerSec = Rate;
            format.wBitsPerSample = 16;
            format.nBlockAlign = 4;
            format.nAvgBytesPerSec = Rate * 4;
            if (waveOutOpen(&output, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) !=
                MMSYSERR_NOERROR) {
                output = nullptr;
                return false;
            }
            for (auto &buffer : buffers) {
                buffer.header = {};
                buffer.header.lpData = reinterpret_cast<char *>(buffer.samples.data());
                buffer.header.dwBufferLength = sizeof(buffer.samples);
                if (waveOutPrepareHeader(output, &buffer.header, sizeof(WAVEHDR)) !=
                    MMSYSERR_NOERROR) {
                    stop();
                    return false;
                }
            }
            if (initialDelayMs > 0) {
                if (waveOutPause(output) != MMSYSERR_NOERROR) {
                    stop();
                    return false;
                }
                const auto token = version;
                QTimer::singleShot(initialDelayMs, context, [this, token] {
                    if (output && token == version)
                        waveOutRestart(output);
                });
            }
        }
        for (auto &buffer : buffers)
            if (!(buffer.header.dwFlags & WHDR_INQUEUE)) {
                for (int i = 0; i < Frames * Channels; ++i) {
                    float value;
                    std::memcpy(&value, bytes + i * sizeof(float), sizeof(float));
                    buffer.samples[i] = short(std::clamp(double(value), -1.0, 1.0) * 32767);
                }
                return waveOutWrite(output, &buffer.header, sizeof(WAVEHDR)) == MMSYSERR_NOERROR;
            }
        stop();
        return false;
    }
};

class Recording {
    std::array<std::unique_ptr<QFile>, 5> files;
    QFile log;
    quint64 epoch = 0, segmentBytes = 0, part = 0;
    QString stream;
    void closeSegment()
    {
        for (auto &file : files)
            if (file) {
                QDataStream out(file.get());
                out.setByteOrder(QDataStream::LittleEndian);
                file->seek(4);
                out << quint32(36 + segmentBytes);
                file->seek(40);
                out << quint32(segmentBytes);
                file->close();
                file.reset();
            }
        segmentBytes = 0;
    }

public:
    QString directory, error;
    quint64 totalFrames = 0;
    ~Recording()
    {
        stop();
    }
    bool active() const
    {
        return log.isOpen();
    }
    void stop()
    {
        closeSegment();
        log.close();
        epoch = 0;
        stream.clear();
    }
    bool start(const QString &base)
    {
        stop();
        error.clear();
        totalFrames = 0;
        part = 0;
        directory = QDir(base).filePath(
            "stems-" + QDateTime::currentDateTime().toString("yyyyMMdd-hhmmss-zzz") + "-" +
            QUuid::createUuid().toString(QUuid::Id128).left(8));
        if (!QDir().mkpath(directory)) {
            error = "无法创建录音目录";
            return false;
        }
        log.setFileName(QDir(directory).filePath("events.jsonl"));
        if (!log.open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
            error = log.errorString();
            return false;
        }
        return true;
    }
    void discontinuity()
    {
        closeSegment();
        epoch = 0;
        stream.clear();
    }
    void push(const QJsonObject &metadata, const QByteArray &audio)
    {
        if (!active())
            return;
        if (epoch != quint64(metadata["epoch"].toDouble()) ||
            stream != metadata["streamId"].toString()) {
            closeSegment();
            epoch = quint64(metadata["epoch"].toDouble());
            stream = metadata["streamId"].toString();
            const auto prefix =
                stream + "-" + QString::number(epoch) + "-" + QString::number(++part) + "-";
            for (int i = 0; i < 5; ++i) {
                auto file = std::make_unique<QFile>(
                    QDir(directory).filePath(prefix + TrackNames[i] + ".wav"));
                if (!file->open(QIODevice::WriteOnly | QIODevice::NewOnly)) {
                    error = file->errorString();
                    stop();
                    return;
                }
                QDataStream out(file.get());
                out.setByteOrder(QDataStream::LittleEndian);
                out.writeRawData("RIFF", 4);
                out << quint32(36);
                out.writeRawData("WAVEfmt ", 8);
                out << quint32(16) << quint16(3) << quint16(2) << quint32(Rate) << quint32(Rate * 8)
                    << quint16(8) << quint16(32);
                out.writeRawData("data", 4);
                out << quint32(0);
                files[i] = std::move(file);
            }
        }
        if (segmentBytes + TrackBytes > 0xffffffffULL - 36) {
            error = "单段录音达到 WAV 大小上限";
            stop();
            return;
        }
        for (int i = 0; i < 5; ++i)
            if (files[i]->write(audio.constData() + i * TrackBytes, TrackBytes) != TrackBytes) {
                error = files[i]->errorString();
                stop();
                return;
            }
        segmentBytes += TrackBytes;
        totalFrames += Frames;
        auto row = metadata;
        row["recordedFrames"] = double(totalFrames);
        row["part"] = double(part);
        const auto data = QJsonDocument(row).toJson(QJsonDocument::Compact) + '\n';
        if (log.write(data) != data.size()) {
            error = log.errorString();
            stop();
        }
    }
};

class StemView : public QWidget {
public:
    std::chrono::steady_clock::time_point nativeReadyAt{}, analysisPublishedAt{};
    quint64 outputCount = 0, paintOutputCount = 0;
    double outputWaitMs = 0, sdkToGuiMs = 0, nativeToGuiMs = 0, sdkToPaintMs = 0,
           nativeToPaintMs = 0;
    double timedSourceEnd = -1;
    std::array<spectrum::Feature, 4> requested{};
    std::array<spectrum::Feature, 4> available{};
    std::array<spectrum::SpectrumFrame, 4> spectrum;
    std::array<spectrum::RhythmFrame, 4> rhythm;
    bool ready = false;
    explicit StemView(QWidget *parent)
        : QWidget(parent)
    {
        setMinimumHeight(360);
        setObjectName("stemView");
        setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    }
    void paintEvent(QPaintEvent *) override
    {
        if (ready && outputCount != paintOutputCount &&
            nativeReadyAt != std::chrono::steady_clock::time_point{} &&
            analysisPublishedAt != std::chrono::steady_clock::time_point{}) {
            const auto now = std::chrono::steady_clock::now();
            sdkToPaintMs =
                std::chrono::duration<double, std::milli>(now - analysisPublishedAt).count();
            nativeToPaintMs =
                std::chrono::duration<double, std::milli>(now - nativeReadyAt).count();
            paintOutputCount = outputCount;
            setProperty("paintOutputCount", qulonglong(paintOutputCount));
        }
        QPainter p(this);
        p.fillRect(rect(), QColor("#14212b"));
        p.setRenderHint(QPainter::Antialiasing);
        const int order[] = {3, 0, 1, 2};
        const QColor colors[] = {
            QColor("#dba3e7"), QColor("#70dcc4"), QColor("#e8bd7a"), QColor("#8cb8f0")};
        for (int row = 0; row < 4; ++row) {
            const auto index = order[row];
            const auto &values = spectrum[index];
            const auto &r = rhythm[index];
            const double top = row * height() / 4., bottom = top + height() / 4. - 8;
            p.setPen(colors[row]);
            p.drawText(QRectF(12, top + 5, 90, 22), QString::fromUtf8(DisplayNames[index]));
            p.setPen(QColor("#8ea7b8"));
            p.drawText(QRectF(12, top + 28, 90, 20),
                       !spectrum::hasFeature(requested[index], spectrum::Feature::Level)
                           ? "未订阅电平"
                       : ready && spectrum::hasFeature(available[index], spectrum::Feature::Level)
                           ? QString::number(r.rmsDb, 'f', 1) + " dBFS"
                           : "正在积累");
            const auto level = ready ? std::clamp((r.rmsDb + 72) / 72, 0., 1.) : 0.;
            const double left = 108, space = std::max(1., width() - 264.);
            p.fillRect(QRectF(left, bottom - 4, space, 3), QColor("#263b47"));
            p.fillRect(QRectF(left, bottom - 4, space * level, 3), colors[row]);
            if (ready && spectrum::hasFeature(available[index], spectrum::Feature::Spectrum) &&
                !values.heights.empty()) {
                const auto step = space / values.heights.size();
                p.setPen(Qt::NoPen);
                p.setBrush(colors[row]);
                for (std::size_t i = 0; i < values.heights.size(); ++i) {
                    const auto h = std::clamp(values.heights[i], 0., 1.) * (height() / 4. - 19);
                    p.drawRect(QRectF(left + i * step, bottom - 9 - h, step * .7, h));
                }
            }
            const bool beat = !spectrum::hasFeature(requested[index], spectrum::Feature::Onset) &&
                              spectrum::hasFeature(requested[index], spectrum::Feature::Beat);
            const double eventTime = beat ? r.lastBeatTime : r.lastOnsetTime;
            const double age = eventTime < 0 ? 100 : r.audioTime - eventTime;
            const auto flash = ready ? std::exp(-std::max(0., age) / .12) : 0.;
            p.setPen(Qt::NoPen);
            p.setBrush(QColor::fromRgbF(.25 + flash * .35, .3 + flash * .5, .35 + flash * .4));
            p.drawEllipse(QPointF(width() - 123, top + 20), 5, 5);
            p.setPen(QColor("#becfda"));
            p.drawText(QRectF(width() - 108, top + 8, 104, 22),
                       !spectrum::any(requested[index] &
                                      (spectrum::Feature::Onset | spectrum::Feature::Beat))
                           ? "未订阅节奏"
                           : (beat ? "节拍 " : "音头 ") +
                                 QString::number(qulonglong(beat ? r.beatCount : r.onsetCount)));
        }
    }
};
} // namespace

struct StemPanel::Impl {
    StemPanel *owner;
    spectrum::AudioSession &session;
    std::function<void(bool)> monitorChanged;
    std::function<void()> updateRequested;
    spectrum::demo::QueuedUpdate bridge;
    std::thread updateWatcher;
    std::uint64_t consumedUpdateSequence = 0;
    QCheckBox *enabled;
    QComboBox *performance, *provider, *listen, *trackFilter, *featurePreset;
    QPushButton *record, *runtime;
    QLabel *status, *metrics;
    StemView *view;
    spectrum::StemAnalyzer worker;
    spectrum::demo::StemLoadMonitor loadMonitor;
    std::array<std::optional<spectrum::AnalysisReader>, 4> analysisReaders;
    std::array<std::optional<spectrum::StemAudioReader>, 5> recordReaders;
    std::array<std::optional<spectrum::StemAudioBlock>, 5> pendingRecord;
    std::optional<spectrum::StemAudioReader> monitorReader;
    int monitoredTrack = -1;
    double monitorOriginSource = -1, monitorOriginWall = 0;
    spectrum::AnalysisConfig analysisConfig;
    QString modelBundle, runtimeDirectory, state = "disabled", message;
    bool ready = false, inputRunning = false;
    int gpuDevice = 0;
    spectrum::InputKind kind = spectrum::InputKind::None;
    spectrum::AudioClock inputClock;
    double acceptAfter = 0, lastEnd = -1, inference = 0, lag = 0, queue = 0;
    quint64 epoch = 0, outputCount = 0, workerDropped = 0, staleCount = 0, outputDropped = 0,
            inferenceCount = 0, workerGeneration = 0;
    QElapsedTimer lastResult, lifetime;
    struct VisualFrame {
        std::chrono::steady_clock::time_point nativeReadyAt{}, analysisPublishedAt{};
        quint64 outputCount = 0;
        double outputWaitMs = 0;
        std::array<spectrum::Feature, 4> requested{}, available{};
        std::array<spectrum::SpectrumFrame, 4> spectrum;
        std::array<spectrum::RhythmFrame, 4> rhythm;
        double sourceTime = 0, sourceEndTime = 0, dueMilliseconds = 0;
    };
    std::deque<VisualFrame> visualQueue;
    double visualOriginSource = -1, visualOriginWall = 0, visualEnd = -1, visualLag = 0;
    qint64 previousPollMs = -1;
    double maxPollGapMs = 0, maxAnalyzerInitMs = 0;
    Monitor monitor;
    Recording recording;

    Impl(StemPanel *panel,
         spectrum::AudioSession &value,
         std::function<void(bool)> changed,
         std::function<void()> refresh)
        : owner(panel),
          session(value),
          monitorChanged(std::move(changed)),
          updateRequested(std::move(refresh)),
          bridge(panel, [this](std::uint64_t sequence) {
              if (sequence > consumedUpdateSequence && updateRequested)
                  updateRequested();
          })
    {
        lifetime.start();
        auto *layout = new QVBoxLayout(owner);
        layout->setContentsMargins(12, 8, 12, 8);
        layout->setSpacing(5);
        auto *controls = new QHBoxLayout;
        enabled = new QCheckBox("实时四轨");
        enabled->setObjectName("enableStems");
        controls->addWidget(enabled);
        performance = new QComboBox;
        performance->setObjectName("stemPerformance");
        performance->addItem("低延迟 · 0.5 s", int(spectrum::StemPerformance::LowLatency));
        performance->addItem("平衡 · 1 s", int(spectrum::StemPerformance::Balanced));
        performance->addItem("质量 · 2 s", int(spectrum::StemPerformance::Quality));
        performance->setToolTip("统一设置模型历史、处理周期和排队上限。历史是已收到的音频，不是固定"
                                "等待时间；短历史优先响应，长历史优先分离效果。");
        controls->addWidget(new QLabel("性能挡位"));
        controls->addWidget(performance);
        provider = new QComboBox;
        provider->setObjectName("stemProvider");
        provider->addItem("GPU · DirectML", "directml");
        provider->addItem("GPU · CUDA", "cuda");
        provider->addItem("CPU", "cpu");
        controls->addWidget(provider);
        controls->addStretch();
        layout->addLayout(controls);
        auto *secondary = new QHBoxLayout;
        listen = new QComboBox;
        listen->setObjectName("stemMonitor");
        listen->addItem("关闭试听", -1);
        listen->addItem("人声", 3);
        listen->addItem("鼓", 0);
        listen->addItem("贝斯", 1);
        listen->addItem("其他伴奏", 2);
        listen->addItem("原始混音", 4);
        listen->setToolTip("音乐文件可独听实时分轨，并关闭原声。系统输出与麦克风请使用录制，避免试"
                           "听声重新进入采集。");
        secondary->addWidget(listen);
        record = new QPushButton("录制四轨…");
        record->setObjectName("recordStems");
        secondary->addWidget(record);
        runtime = new QPushButton("模型目录…");
        runtime->setObjectName("stemModel");
        secondary->addWidget(runtime);
        secondary->addStretch();
        layout->addLayout(secondary);
        auto *subscriptions = new QHBoxLayout;
        trackFilter = new QComboBox;
        trackFilter->setObjectName("stemTrackFilter");
        trackFilter->addItem("全部声部", -1);
        trackFilter->addItem("仅人声", 3);
        trackFilter->addItem("仅鼓", 0);
        trackFilter->addItem("仅贝斯", 1);
        trackFilter->addItem("仅其他伴奏", 2);
        featurePreset = new QComboBox;
        featurePreset->setObjectName("stemFeatures");
        using spectrum::Feature;
        featurePreset->addItem(
            "频谱 + 电平 + 音头",
            int(Feature::Spectrum | Feature::Level | Feature::Onset | Feature::Accent));
        featurePreset->addItem("仅频谱", int(Feature::Spectrum));
        featurePreset->addItem("仅电平", int(Feature::Level));
        featurePreset->addItem("电平 + 节拍", int(Feature::Level | Feature::Beat));
        subscriptions->addWidget(new QLabel("订阅声部"));
        subscriptions->addWidget(trackFilter);
        subscriptions->addWidget(new QLabel("分析内容"));
        subscriptions->addWidget(featurePreset);
        auto *demandHint = new QLabel("按需分析 · 完整四轨分离");
        demandHint->setStyleSheet("color:#8ea7b8;");
        subscriptions->addWidget(demandHint);
        subscriptions->addStretch();
        layout->addLayout(subscriptions);
        status = new QLabel("未启用分轨");
        status->setObjectName("stemStatus");
        status->setWordWrap(true);
        status->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        layout->addWidget(status);
        metrics = new QLabel;
        metrics->setObjectName("stemMetrics");
        metrics->setStyleSheet("color:#8ea7b8;");
        metrics->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
        layout->addWidget(metrics);
        view = new StemView(owner);
        layout->addWidget(view, 1);
        view->hide();
        QSettings settings("SpectrumEngine", "QtDemo");
        const auto assets = QCoreApplication::applicationDirPath() + "/stems/";
        modelBundle = settings.value("stems/modelBundle", assets).toString();
        if (!QDir(modelBundle).exists())
            modelBundle = assets;
        int selected = int(spectrum::StemPerformance::Balanced);
        if (settings.contains("stems/performance"))
            selected = settings.value("stems/performance").toInt();
        else {
            const auto legacy = settings.value("stems/nativeModel").toString();
            if (legacy.contains("0.4875"))
                selected = int(spectrum::StemPerformance::LowLatency);
            else if (legacy.contains("1.95") || legacy.contains("3.9"))
                selected = int(spectrum::StemPerformance::Quality);
        }
        const auto selectedIndex = performance->findData(selected);
        performance->setCurrentIndex(selectedIndex >= 0 ? selectedIndex : 1);
        settings.setValue("stems/performance", performance->currentData());
        settings.remove("stems/nativeModel");
        runtimeDirectory = assets + "runtime";
        refreshProviders();
        QObject::connect(enabled, &QCheckBox::toggled, owner, [this](bool on) {
            if (on)
                start();
            else
                stop();
        });
        QObject::connect(performance, &QComboBox::currentIndexChanged, owner, [this] {
            QSettings("SpectrumEngine", "QtDemo")
                .setValue("stems/performance", performance->currentData());
            if (!enabled->isChecked())
                return;
            if (state == "error") {
                start();
                return;
            }
            loadMonitor.reset();
            acceptAfter = inputClock.timeSeconds;
            resetVisual();
            monitor.stop();
            configureWorker();
        });
        QObject::connect(provider, &QComboBox::currentIndexChanged, owner, [this] {
            if (enabled->isChecked()) {
                stop();
                start();
            }
        });
        QObject::connect(listen, &QComboBox::currentIndexChanged, owner, [this] {
            visualQueue.clear();
            visualOriginSource = -1;
            monitor.stop();
            monitorChanged(listen->currentData().toInt() >= 0 && kind == spectrum::InputKind::File);
            monitorOriginSource = -1;
            refreshAudioReaders();
        });
        QObject::connect(trackFilter, &QComboBox::currentIndexChanged, owner, [this] {
            refreshAnalysisReaders();
        });
        QObject::connect(featurePreset, &QComboBox::currentIndexChanged, owner, [this] {
            refreshAnalysisReaders();
        });
        QObject::connect(runtime, &QPushButton::clicked, owner, [this] {
            const auto path =
                QFileDialog::getExistingDirectory(owner, "选择四轨模型目录", modelBundle);
            if (path.isEmpty())
                return;
            setModelBundle(path);
            QSettings("SpectrumEngine", "QtDemo").setValue("stems/modelBundle", modelBundle);
        });
        QObject::connect(record, &QPushButton::clicked, owner, [this] {
            if (recording.active()) {
                recording.stop();
                refreshAudioReaders();
                record->setText("录制四轨…");
                return;
            }
            const auto path = QFileDialog::getExistingDirectory(
                owner,
                "选择分轨录制目录",
                QStandardPaths::writableLocation(QStandardPaths::MusicLocation));
            if (!path.isEmpty())
                startRecording(path);
        });
    }
    ~Impl()
    {
        bridge.close();
        worker.interruptUpdateWait();
        if (updateWatcher.joinable())
            updateWatcher.join();
        stop();
    }
    void startUpdateWatcher()
    {
        updateWatcher = std::thread([this] {
            auto sequence = worker.status().updateSequence;
            while (bridge.active()) {
                if (!worker.waitForUpdate(sequence, std::chrono::milliseconds(1000)))
                    continue;
                bridge.post(sequence);
            }
        });
    }
    void refreshProviders()
    {
        auto *items = qobject_cast<QStandardItemModel *>(provider->model());
        if (!items)
            return;
        items->item(provider->findData("cuda"))
            ->setEnabled(QFileInfo::exists(
                QDir(runtimeDirectory).filePath("onnxruntime_providers_cuda.dll")));
        items->item(provider->findData("directml"))
            ->setEnabled(QFileInfo::exists(QDir(runtimeDirectory).filePath("DirectML.dll")));
        provider->setToolTip("选择计算后端；CPU 线程按可用硬件自动配置。");
    }
    void setProvider(const QString &name)
    {
        const auto index = provider->findData(name);
        if (index >= 0)
            provider->setCurrentIndex(index);
    }
    void setModelBundle(const QString &path)
    {
        const bool wasEnabled = enabled->isChecked();
        if (wasEnabled)
            enabled->setChecked(false);
        modelBundle = QDir(path).absolutePath();
        if (wasEnabled)
            enabled->setChecked(true);
    }
    void resetVisual()
    {
        view->nativeReadyAt = view->analysisPublishedAt = {};
        view->outputCount = view->paintOutputCount = 0;
        view->timedSourceEnd = -1;
        view->ready = false;
        view->available.fill(spectrum::Feature::None);
        view->update();
        epoch = 0;
        lastEnd = -1;
        visualQueue.clear();
        visualOriginSource = -1;
        visualEnd = -1;
        monitorOriginSource = -1;
        for (auto &pending : pendingRecord)
            pending.reset();
        recording.discontinuity();
    }
    void refreshAnalysisReaders()
    {
        for (auto &reader : analysisReaders)
            reader.reset();
        view->requested.fill(spectrum::Feature::None);
        if (enabled->isChecked())
            for (int track = 0; track < 4; ++track) {
                if (trackFilter->currentData().toInt() >= 0 &&
                    trackFilter->currentData().toInt() != track)
                    continue;
                const auto features = spectrum::Feature(featurePreset->currentData().toUInt());
                view->requested[track] = features;
                analysisReaders[track].emplace(worker.reader(spectrum::Stem(track), features));
            }
        resetVisual();
    }
    void refreshAudioReaders()
    {
        const auto wanted = enabled->isChecked() && kind == spectrum::InputKind::File
                                ? listen->currentData().toInt()
                                : -1;
        if (wanted != monitoredTrack || (wanted >= 0 && !monitorReader)) {
            monitorReader.reset();
            monitoredTrack = wanted;
            monitor.stop();
            monitorOriginSource = -1;
            if (wanted >= 0)
                monitorReader.emplace(worker.audioReader(spectrum::Stem(wanted)));
        }
        for (int track = 0; track < 5; ++track) {
            if (recording.active() && enabled->isChecked()) {
                if (!recordReaders[track])
                    recordReaders[track].emplace(worker.audioReader(spectrum::Stem(track)));
            } else {
                recordReaders[track].reset();
                pendingRecord[track].reset();
            }
        }
    }
    void setAnalysisConfig(const spectrum::AnalysisConfig &config)
    {
        spectrum::validateAnalysisConfig(config);
        analysisConfig = config;
        spectrum::ConfigPatch patch;
        auto &value = patch.spectrum;
        value.bandCount = config.bandCount;
        value.lowFrequency = config.lowFrequency;
        value.highFrequency = config.highFrequency;
        value.gainDb = config.gainDb;
        value.adapt = config.adapt;
        value.bandwidthOffset = config.bandwidthOffset;
        value.peakWidth = config.peakWidth;
        value.contrast = config.contrast;
        value.valleyFloor = config.valleyFloor;
        value.toneWeight = config.toneWeight;
        const auto accepted = worker.configureAnalysis(patch);
        if (!accepted) {
            message = QString::fromStdString(accepted.error().message);
            return;
        }
        visualQueue.clear();
        visualOriginSource = -1;
    }
    void fail(const QString &error)
    {
        loadMonitor.reset();
        worker.stop();
        state = "error";
        message = error;
        ready = false;
        resetVisual();
        monitor.stop();
        status->setText("分轨不可用 · " + error);
    }
    void start()
    {
        loadMonitor.reset();
        state = "loading";
        message.clear();
        ready = false;
        outputCount = workerDropped = staleCount = outputDropped = inferenceCount = 0;
        previousPollMs = -1;
        maxPollGapMs = maxAnalyzerInitMs = 0;
        resetVisual();
        view->show();
        status->setText("正在加载原生四轨模型…");
        spectrum::StemOptions options;
        options.modelBundle = modelBundle.toStdWString();
        options.runtimeDirectory = runtimeDirectory.toStdWString();
        const auto name = provider->currentData().toString();
        options.backend = name == "cuda"       ? spectrum::StemBackend::Cuda
                          : name == "directml" ? spectrum::StemBackend::DirectML
                                               : spectrum::StemBackend::Cpu;
        options.gpuDevice = gpuDevice;
        options.performance = spectrum::StemPerformance(performance->currentData().toInt());
        refreshAnalysisReaders();
        refreshAudioReaders();
        const auto accepted = worker.start(session.pcmReader(), options);
        if (!accepted)
            fail(QString::fromStdString(accepted.error().message));
    }
    void stop()
    {
        loadMonitor.reset();
        ready = false;
        state = "disabled";
        listen->setCurrentIndex(0);
        monitor.stop();
        recording.stop();
        record->setText("录制四轨…");
        for (auto &reader : analysisReaders)
            reader.reset();
        for (auto &reader : recordReaders)
            reader.reset();
        monitorReader.reset();
        monitoredTrack = -1;
        worker.stop();
        resetVisual();
        view->hide();
        status->setText("未启用分轨");
        metrics->clear();
    }
    void configureWorker()
    {
        spectrum::StemPatch patch;
        patch.performance = spectrum::StemPerformance(performance->currentData().toInt());
        const auto accepted = worker.configureSeparation(patch);
        if (!accepted)
            fail(QString::fromStdString(accepted.error().message));
    }
    void startRecording(const QString &path)
    {
        if (!recording.start(path)) {
            status->setText("录制失败 · " + recording.error);
            return;
        }
        refreshAudioReaders();
        record->setText("停止录制");
    }
    bool immediateVisual() const
    {
        return listen->currentData().toInt() < 0;
    }
    void publishVisual(VisualFrame value)
    {
        view->nativeReadyAt = value.nativeReadyAt;
        view->analysisPublishedAt = value.analysisPublishedAt;
        view->outputCount = value.outputCount;
        view->outputWaitMs = value.outputWaitMs;
        view->timedSourceEnd = value.sourceEndTime;
        if (value.nativeReadyAt != std::chrono::steady_clock::time_point{} &&
            value.analysisPublishedAt != std::chrono::steady_clock::time_point{}) {
            const auto now = std::chrono::steady_clock::now();
            view->sdkToGuiMs =
                std::chrono::duration<double, std::milli>(now - value.analysisPublishedAt).count();
            view->nativeToGuiMs =
                std::chrono::duration<double, std::milli>(now - value.nativeReadyAt).count();
        }
        view->spectrum = std::move(value.spectrum);
        view->rhythm = std::move(value.rhythm);
        view->requested = value.requested;
        view->available = value.available;
        visualEnd = value.sourceEndTime;
        view->ready = true;
        view->update();
    }
    QJsonObject audioMetadata(const spectrum::StemAudioBlock &block) const
    {
        return {
            {"kind", "audio"},
            {"streamId", QString::number(block.clock.streamId)},
            {"epoch", double(block.epoch)},
            {"sourceTime", block.clock.timeSeconds},
            {"frames", Frames},
            {"sampleRate", Rate},
            {"inputSampleRate", block.inputSampleRate},
            {"inferenceMs", block.inferenceMs},
            {"queueMs", block.queueMs},
            {"droppedFrames", double(block.droppedFrames)},
            {"stftMs", block.stftMs},
            {"coreMs", block.coreMs},
            {"istftMs", block.istftMs},
            {"silent", block.silent},
            {"batchOffsetFrames", block.batchOffsetFrames},
            {"latencyMs", block.latencyMs},
            {"resamplerDelayMs", block.resamplerDelayMs},
            {"hops", worker.status().hops},
            {"gpuDevice", gpuDevice},
            {"publishMilliseconds", double(lifetime.elapsed())},
            {"inputTime", inputClock.timeSeconds},
            {"lagMs",
             std::max(0.,
                      (inputClock.timeSeconds - block.clock.timeSeconds - Frames / double(Rate)) *
                          1000)}};
    }
    bool acceptAudio(const spectrum::StemAudioBlock &block) const
    {
        return inputRunning && block.clock.streamId == inputClock.streamId &&
               block.clock.timeSeconds + Frames / double(Rate) > acceptAfter;
    }
    void pumpAudio()
    {
        if (monitorReader) {
            spectrum::StemAudioBlock block;
            while (monitorReader->read(block))
                if (acceptAudio(block)) {
                    if (block.droppedFrames) {
                        monitor.stop();
                        monitorOriginSource = -1;
                    }
                    if (monitorOriginSource < 0) {
                        monitorOriginSource = block.clock.timeSeconds;
                        monitorOriginWall =
                            double(lifetime.elapsed()) + block.batchOffsetFrames * 1000. / Rate;
                    }
                    if (!monitor.push(reinterpret_cast<const char *>(block.samples.data()),
                                      int(std::lround(block.batchOffsetFrames * 1000. / Rate)),
                                      owner))
                        status->setText("分轨正常，试听设备暂不可用或缓冲已满");
                }
        }
        if (!recording.active())
            return;
        while (true) {
            bool complete = true;
            for (int i = 0; i < 5; ++i)
                if (!pendingRecord[i]) {
                    spectrum::StemAudioBlock block;
                    while (recordReaders[i] && recordReaders[i]->read(block))
                        if (acceptAudio(block)) {
                            pendingRecord[i] = std::move(block);
                            break;
                        }
                    if (!pendingRecord[i])
                        complete = false;
                }
            if (!complete)
                break;
            std::uint64_t generation = 0;
            for (const auto &block : pendingRecord)
                generation = std::max(generation, block->generation);
            bool aligned = true;
            for (auto &block : pendingRecord)
                if (block->generation != generation) {
                    block.reset();
                    aligned = false;
                }
            if (!aligned) {
                recording.discontinuity();
                continue;
            }
            double newest = -1;
            for (const auto &block : pendingRecord)
                newest = std::max(newest, block->clock.timeSeconds);
            for (auto &block : pendingRecord)
                if (newest - block->clock.timeSeconds > 1. / Rate) {
                    block.reset();
                    aligned = false;
                }
            if (!aligned) {
                recording.discontinuity();
                continue;
            }
            QByteArray audio(5 * TrackBytes, Qt::Uninitialized);
            for (int i = 0; i < 5; ++i) {
                if (pendingRecord[i]->droppedFrames)
                    recording.discontinuity();
                std::memcpy(
                    audio.data() + i * TrackBytes, pendingRecord[i]->samples.data(), TrackBytes);
            }
            recording.push(audioMetadata(*pendingRecord[0]), audio);
            for (auto &block : pendingRecord)
                block.reset();
        }
    }
    void poll(const spectrum::AnalysisFrame &frame)
    {
        const auto now = lifetime.elapsed();
        if (enabled->isChecked() && inputRunning && previousPollMs >= 0)
            maxPollGapMs = std::max(maxPollGapMs, double(now - previousPollMs));
        previousPollMs = now;
        kind = frame.input.kind;
        listen->setEnabled(enabled->isChecked() && kind == spectrum::InputKind::File);
        if (kind != spectrum::InputKind::File && listen->currentIndex() != 0)
            listen->setCurrentIndex(0);
        if (!enabled->isChecked()) {
            consumedUpdateSequence = bridge.sequence();
            return;
        }
        const bool running =
            frame.input.state == spectrum::InputState::Running && frame.input.formatReady;
        if (inputClock.streamId != frame.clock.streamId || inputRunning != running) {
            acceptAfter = inputClock.streamId != frame.clock.streamId ? 0 : frame.clock.timeSeconds;
            resetVisual();
            monitor.stop();
        }
        inputClock = frame.clock;
        inputRunning = running;
        refreshAudioReaders();
        const auto workerState = worker.status();
        ready = workerState.ready;
        consumedUpdateSequence = workerState.updateSequence;
        if (workerGeneration != workerState.generation) {
            workerGeneration = workerState.generation;
            resetVisual();
            monitor.stop();
        }
        const auto name = [](spectrum::StemState value) -> QString {
            switch (value) {
            case spectrum::StemState::Stopped:
                return "disabled";
            case spectrum::StemState::Idle:
                return "idle";
            case spectrum::StemState::Loading:
                return "loading";
            case spectrum::StemState::Warming:
                return "warming";
            case spectrum::StemState::WaitingForInput:
                return "ready";
            case spectrum::StemState::Running:
                return "running";
            case spectrum::StemState::Silent:
                return "silent";
            case spectrum::StemState::Failed:
                return "error";
            case spectrum::StemState::Closed:
                return "closed";
            }
            return "error";
        };
        if (message.isEmpty() || workerState.state != spectrum::StemState::Stopped)
            state = name(workerState.state);
        workerDropped = workerState.droppedFrames;
        outputDropped = workerState.droppedOutputFrames;
        inferenceCount = workerState.inferenceCount;
        outputCount = workerState.outputCount;
        inference = workerState.inferenceMs;
        queue = workerState.queueMs;
        const bool inputFailure =
            workerState.failure && workerState.failure->code == spectrum::ErrorCode::InputFailure;
        if (workerState.state == spectrum::StemState::Failed && !inputFailure &&
            message != QString::fromStdString(workerState.error))
            fail(QString::fromStdString(workerState.error));
        pumpAudio();
        VisualFrame visual;
        visual.requested = view->requested;
        double newest = -1;
        bool anyReady = false;
        for (int i = 0; i < 4; ++i)
            if (analysisReaders[i]) {
                const auto &value = analysisReaders[i]->read();
                if (value.clock.streamId != inputClock.streamId ||
                    value.input.state != spectrum::InputState::Running ||
                    value.clock.timeSeconds <= acceptAfter)
                    continue;
                if (value.discontinuity) {
                    visualQueue.clear();
                    visualOriginSource = -1;
                }
                visual.available[i] = value.features.ready;
                anyReady = anyReady || spectrum::any(value.features.ready);
                auto &spectrum = visual.spectrum[i];
                spectrum.heights = value.spectrum.heights;
                spectrum.frequencies = value.spectrum.frequenciesHz;
                spectrum.samples = value.spectrum.ready ? value.clock.positionSamples : 0;
                spectrum.audioTime = value.clock.timeSeconds;
                spectrum.rmsDb = value.level.rmsDbfs;
                spectrum.autoGainDb = value.spectrum.autoGainDb;
                spectrum.sampleRate = Rate;
                spectrum.channels = 2;
                spectrum.shortestWindowMs = value.spectrum.shortestWindowMs;
                spectrum.longestWindowMs = value.spectrum.longestWindowMs;
                auto &rhythm = visual.rhythm[i];
                rhythm.samples = value.clock.positionSamples;
                rhythm.audioTime = value.clock.timeSeconds;
                rhythm.featureTime = value.rhythm.featureTime;
                rhythm.rmsDb = value.level.rmsDbfs;
                rhythm.onsetCount = value.rhythm.onset.count;
                rhythm.accentCount = value.rhythm.accent.count;
                rhythm.onsetStrength = value.rhythm.onset.strength;
                rhythm.accentStrength = value.rhythm.accent.strength;
                rhythm.lastOnsetTime =
                    value.rhythm.onset.latest ? value.rhythm.onset.latest->clock.timeSeconds : -1;
                rhythm.lastBeatTime =
                    value.rhythm.beat.latest ? value.rhythm.beat.latest->clock.timeSeconds : -1;
                rhythm.beatCount = value.rhythm.beat.count;
                rhythm.confidence = value.rhythm.beat.confidence;
                if (value.rhythm.beat.estimate) {
                    rhythm.tempoBpm = value.rhythm.beat.estimate->bpm;
                    rhythm.beatPhase = value.rhythm.beat.estimate->phase;
                }
                newest = std::max(newest, value.clock.timeSeconds);
                epoch = std::max(epoch, quint64(value.processingEpoch));
            }
        if (newest > lastEnd) {
            lastEnd = newest;
            lastResult.restart();
            lag = std::max(0., (inputClock.timeSeconds - newest) * 1000);
            if (anyReady) {
                visual.sourceTime = newest - workerState.outputFrames / double(Rate);
                visual.sourceEndTime = newest;
                if (std::abs(newest - workerState.lastSourceEndTime) < 1. / Rate) {
                    visual.nativeReadyAt = workerState.nativeReadyAt;
                    visual.analysisPublishedAt = workerState.analysisPublishedAt;
                    visual.outputCount = workerState.outputCount;
                    visual.outputWaitMs = workerState.outputWaitMs;
                }
                if (visualOriginSource < 0) {
                    visualOriginSource = visual.sourceTime;
                    visualOriginWall = double(lifetime.elapsed());
                }
                visual.dueMilliseconds =
                    monitorOriginSource >= 0
                        ? monitorOriginWall + (visual.sourceTime - monitorOriginSource) * 1000
                        : visualOriginWall + (visual.sourceTime - visualOriginSource) * 1000;
                if (visualQueue.size() >= 24 || visual.dueMilliseconds < lifetime.elapsed() - 100) {
                    visualQueue.clear();
                    visualOriginSource = visual.sourceTime;
                    visualOriginWall = double(lifetime.elapsed());
                    visual.dueMilliseconds = visualOriginWall;
                }
                visualQueue.push_back(std::move(visual));
            }
        }
        if (immediateVisual() && !visualQueue.empty()) {
            auto value = std::move(visualQueue.back());
            visualQueue.clear();
            publishVisual(std::move(value));
        } else
            while (!visualQueue.empty() &&
                   visualQueue.front().dueMilliseconds <= lifetime.elapsed()) {
                auto value = std::move(visualQueue.front());
                visualQueue.pop_front();
                publishVisual(std::move(value));
            }
        visualLag = visualEnd >= 0 ? std::max(0., (inputClock.timeSeconds - visualEnd) * 1000) : 0;
        if (view->ready && (!running || !lastResult.isValid() || lastResult.elapsed() > 700)) {
            resetVisual();
            monitor.stop();
        }
        if (ready)
            status->setText(!running            ? "原生分轨已准备 · 等待输入或恢复播放"
                            : state == "silent" ? "静音 · 已暂停模型计算"
                            : view->ready       ? QString::fromStdString(workerState.modelFamily) +
                                                " · 按订阅生成频谱与节奏"
                                          : "原生分轨已准备 · 正在积累音频");
        if (loadMonitor.update(
                {double(now),
                 inference,
                 workerState.hops * Frames * 1000. / Rate,
                 queue,
                 workerState.generation,
                 inferenceCount,
                 workerDropped + outputDropped + workerState.transportDroppedFrames,
                 ready && running && workerState.state == spectrum::StemState::Running}))
            status->setText("当前性能挡位持续负载偏高 · 可调整性能挡位或计算后端");
        else if (state == "warming")
            status->setText("正在预热原生推理，无需 Python 与编译器…");
        else if (state == "loading")
            status->setText("正在加载原生四轨模型…");
        else if (inputFailure)
            status->setText("音频输入暂不可用 · 等待恢复");
        if (ready)
            metrics->setText(QString("%1 · 历史 %2 s · 单次处理 %3 ms · 画面落后 %4 ms · 队列 %5 "
                                     "ms · 丢弃 %6 frames · 录制 %7 s%8")
                                 .arg(QString::fromStdString(workerState.provider))
                                 .arg(workerState.contextFrames / double(Rate), 0, 'f', 2)
                                 .arg(inference, 0, 'f', 1)
                                 .arg(visualLag, 0, 'f', 1)
                                 .arg(queue, 0, 'f', 1)
                                 .arg(qulonglong(workerDropped + outputDropped +
                                                 workerState.transportDroppedFrames))
                                 .arg(recording.totalFrames / double(Rate), 0, 'f', 1)
                                 .arg(recording.error.isEmpty() ? "" : " · " + recording.error));
    }

    QJsonObject snapshot() const
    {
        QJsonArray tracks;
        const auto workerState = worker.status();
        for (int i = 0; i < 4; ++i) {
            QJsonArray bars;
            for (const auto value : view->spectrum[i].heights)
                bars.append(value);
            tracks.append(
                QJsonObject{{"source", TrackNames[i]},
                            {"rmsDbfs", view->rhythm[i].rmsDb},
                            {"onsetCount", double(view->rhythm[i].onsetCount)},
                            {"accentCount", double(view->rhythm[i].accentCount)},
                            {"heights", bars},
                            {"requestedFeatures", int(view->requested[i])},
                            {"readyFeatures", int(view->available[i])},
                            {"analysisReaders", double(workerState.tracks[i].analysisReaders)},
                            {"audioReaders", double(workerState.tracks[i].audioReaders)},
                            {"analysisFrames", double(workerState.tracks[i].work.frames)},
                            {"spectrumTicks", double(workerState.tracks[i].work.spectrumTicks)},
                            {"levelTicks", double(workerState.tracks[i].work.levelTicks)},
                            {"rhythmFftTicks", double(workerState.tracks[i].work.rhythmFftTicks)},
                            {"tempoTicks", double(workerState.tracks[i].work.tempoTicks)}});
        }
        return {{"enabled", enabled->isChecked()},
                {"ready", ready},
                {"outputReady", view->ready},
                {"state", state},
                {"error", message.isEmpty() ? QString::fromStdString(workerState.error) : message},
                {"paintOutputCount", double(view->paintOutputCount)},
                {"timedSourceEndTime", view->timedSourceEnd},
                {"guiNotificationsPosted", double(bridge.posted())},
                {"guiNotificationsDelivered", double(bridge.delivered())},
                {"guiNotificationsCoalesced", double(bridge.coalesced())},
                {"guiNotificationsMaxPending", double(bridge.maximumPending())},
                {"visualOutputCount", double(view->outputCount)},
                {"nativeToSdkMs", view->outputWaitMs},
                {"sdkToGuiMs", view->sdkToGuiMs},
                {"nativeToGuiMs", view->nativeToGuiMs},
                {"sdkToPaintMs", view->sdkToPaintMs},
                {"nativeToPaintMs", view->nativeToPaintMs},
                {"backend", "native-onnx"},
                {"provider", QString::fromStdString(workerState.provider)},
                {"model", QString::fromStdWString(workerState.modelPath.wstring())},
                {"modelBundle", modelBundle},
                {"modelFamily", QString::fromStdString(workerState.modelFamily)},
                {"gpuDevice", gpuDevice},
                {"cpuThreads", workerState.cpuThreads},
                {"selectedStem", trackFilter->currentData().toInt()},
                {"selectedFeatures", featurePreset->currentData().toInt()},
                {"performance",
                 performanceName(spectrum::StemPerformance(performance->currentData().toInt()))},
                {"appliedPerformance", performanceName(workerState.performance)},
                {"performanceIndex", performance->currentData().toInt()},
                {"targetRevision", double(workerState.targetRevision)},
                {"appliedRevision", double(workerState.appliedRevision)},
                {"inputQueueLimitMs", workerState.inputQueueLimitMs},
                {"outputBlockFrames", workerState.outputFrames},
                {"contextFrames", double(workerState.contextFrames)},
                {"contextSeconds", workerState.contextFrames / double(Rate)},
                {"streamId", QString::number(inputClock.streamId)},
                {"epoch", double(epoch)},
                {"outputCount", double(outputCount)},
                {"sourceEndTime", lastEnd},
                {"inputTime", inputClock.timeSeconds},
                {"lagMs", lag},
                {"inferenceMs", inference},
                {"queueMs", queue},
                {"loadWarning", loadMonitor.overloaded()},
                {"averageProcessingMs", loadMonitor.averageMs()},
                {"statusText", status->text()},
                {"visualSourceEndTime", visualEnd},
                {"visualLagMs", visualLag},
                {"visualQueueFrames", double(visualQueue.size() * workerState.outputFrames)},
                {"lowLatencyVisual", immediateVisual()},
                {"batchDurationMs", workerState.hops * Frames * 1000. / Rate},
                {"additionalContextMs", 0},
                {"stftMs", workerState.stftMs},
                {"coreMs", workerState.coreMs},
                {"istftMs", workerState.istftMs},
                {"maxInferenceMs", workerState.maxInferenceMs},
                {"maxInputQueueMs", workerState.maxInputQueueMs},
                {"maxPollGapMs", maxPollGapMs},
                {"maxPcmDrainFrames", double(workerState.maxPcmDrainFrames)},
                {"maxAnalyzerInitMs", maxAnalyzerInitMs},
                {"transportDroppedFrames", double(workerState.transportDroppedFrames)},
                {"workerDroppedFrames", double(workerDropped)},
                {"outputDroppedFrames", double(outputDropped)},
                {"staleResults", double(staleCount)},
                {"inferenceCount", double(inferenceCount)},
                {"skippedInferenceCount", double(workerState.skippedInferenceCount)},
                {"resetInputFrames", double(workerState.resetInputFrames)},
                {"resetOutputFrames", double(workerState.resetOutputFrames)},
                {"hops", workerState.hops},
                {"algorithmicLatencyMs", workerState.hops * Frames * 1000. / Rate},
                {"monitor", listen->currentData().toInt()},
                {"recording", recording.active()},
                {"recordingDirectory", recording.directory},
                {"recordedFrames", double(recording.totalFrames)},
                {"tracks", tracks}};
    }
};

StemPanel::StemPanel(spectrum::AudioSession &session,
                     std::function<void(bool)> changed,
                     std::function<void()> refresh,
                     QWidget *parent)
    : QWidget(parent),
      impl(std::make_unique<Impl>(this, session, std::move(changed), std::move(refresh)))
{
    setObjectName("stemPanel");
    if (impl->updateRequested)
        impl->startUpdateWatcher();
}
StemPanel::~StemPanel() = default;
void StemPanel::enableSeparation(bool enabled)
{
    impl->enabled->setChecked(enabled);
}
void StemPanel::setPerformance(spectrum::StemPerformance value)
{
    const auto index = impl->performance->findData(int(value));
    if (index >= 0)
        impl->performance->setCurrentIndex(index);
}
void StemPanel::setProvider(const QString &name)
{
    impl->setProvider(name);
}
void StemPanel::setModelBundle(const QString &path)
{
    impl->setModelBundle(path);
}
void StemPanel::setRuntimeDirectory(const QString &path)
{
    impl->runtimeDirectory = QFileInfo(path).absoluteFilePath();
    impl->refreshProviders();
}
void StemPanel::setGpuDevice(int index)
{
    if (index < 0 || impl->gpuDevice == index)
        return;
    const bool active = impl->enabled->isChecked();
    if (active)
        impl->enabled->setChecked(false);
    impl->gpuDevice = index;
    if (active)
        impl->enabled->setChecked(true);
}
void StemPanel::setAnalysisConfig(const spectrum::AnalysisConfig &config)
{
    impl->setAnalysisConfig(config);
}
void StemPanel::poll(const spectrum::AnalysisFrame &frame)
{
    impl->poll(frame);
}
void StemPanel::recordTo(const QString &directory)
{
    impl->startRecording(directory);
}
QJsonObject StemPanel::snapshot() const
{
    return impl->snapshot();
}
