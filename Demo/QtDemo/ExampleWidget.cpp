#include "ExampleWidget.h"
#include <Spectrum/Session.h>
#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace {
class SpectrumView : public QWidget {
public:
    spectrum::SpectrumFrame frame;
    explicit SpectrumView(QWidget* parent = nullptr) : QWidget(parent) { setMinimumHeight(360); }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#14212b"));
        painter.setPen(QColor("#a8bcca")); painter.drawText(20, 28, "变窗 · 重叠覆盖");
        const QRectF area(20, 48, width() - 40, height() - 90);
        painter.setPen(QColor("#263b47"));
        for (int i = 0; i <= 4; ++i) painter.drawLine(QPointF(area.left(), area.bottom() - area.height() * i / 4), QPointF(area.right(), area.bottom() - area.height() * i / 4));
        const int count = int(frame.heights.size());
        if (!count) return;
        const double step = area.width() / count;
        painter.setPen(Qt::NoPen); painter.setBrush(QColor("#70dcc4"));
        for (int i = 0; i < count; ++i) {
            const double value = std::clamp(frame.heights[i], 0.0, 1.0);
            painter.drawRect(QRectF(area.left() + step * (i + .15), area.bottom() - value * area.height(), step * .7, value * area.height()));
        }
        painter.setPen(QColor("#8ea7b8"));
        for (int i = 0; i < count; i += std::max(1, count / 8)) {
            const double hz = frame.frequencies[i];
            const QString text = hz >= 1000 ? QString::number(hz / 1000, 'g', 2) + "k" : QString::number(hz, 'f', 0);
            painter.drawText(QRectF(area.left() + i * step - 10, area.bottom() + 10, 60, 20), text);
        }
    }
};

class RhythmView : public QWidget {
public:
    spectrum::RhythmFrame frame;
    explicit RhythmView(QWidget* parent = nullptr) : QWidget(parent)
    {
        setObjectName("rhythmView"); setFixedHeight(118);
        setToolTip("分频能量与音头来自原始音频。BPM/相位为因果节拍估计，需积累数秒；置信度不是正确概率。拍事件可在短暂缺拍时预测继续。");
    }
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this); painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#14212b"));
        const double column = (width() - 40) / 3.0;
        const char* names[] = {"低频", "中频", "高频"};
        const QColor colors[] = {QColor("#70dcc4"), QColor("#e8bd7a"), QColor("#aeb9f0")};
        for (int i = 0; i < 3; ++i) {
            const double db = 10 * std::log10(std::max(1e-12, frame.bandPower[i]));
            const double level = std::clamp((db + 72) / 72, 0.0, 1.0);
            const double y = 18 + i * 32;
            painter.setPen(QColor("#a8bcca")); painter.drawText(QRectF(16, y, 50, 22), QString::fromUtf8(names[i]));
            painter.fillRect(QRectF(66, y + 6, column - 150, 8), QColor("#263b47"));
            painter.fillRect(QRectF(66, y + 6, (column - 150) * level, 8), colors[i]);
            painter.drawText(QRectF(column - 78, y, 78, 22), QString::number(db, 'f', 1) + " dB");
        }
        const double times[] = {frame.lastOnsetTime, frame.lastAccentTime, frame.lastBeatTime};
        const std::uint64_t counts[] = {frame.onsetCount, frame.accentCount, frame.beatCount};
        const char* events[] = {"音头", "重音", "拍"};
        for (int i = 0; i < 3; ++i) {
            const double age = (i == 2 ? frame.audioTime : frame.featureTime) - times[i];
            const double flash = times[i] < 0 ? 0 : std::exp(-std::max(0.0, age) / .14);
            painter.setPen(Qt::NoPen); painter.setBrush(QColor::fromRgbF(.2 + .24 * flash, .3 + .56 * flash, .35 + .42 * flash));
            painter.drawEllipse(QPointF(column + 28, 28 + i * 32), 7, 7);
            painter.setPen(QColor("#becfda"));
            painter.drawText(QRectF(column + 46, 17 + i * 32, column - 60, 24),
                QString::fromUtf8(events[i]) + "  " + QString::number(qulonglong(counts[i])));
        }
        const double x = 2 * column + 20, available = width() - x - 16;
        painter.setPen(QColor("#e4edf4"));
        painter.drawText(QRectF(x, 14, available, 24), frame.tempoBpm > 0 ?
            QString("%1 BPM · 置信度 %2%").arg(frame.tempoBpm, 0, 'f', 1).arg(frame.confidence * 100, 0, 'f', 0) :
            QString("节拍未锁定 · 置信度 %1%").arg(frame.confidence * 100, 0, 'f', 0));
        painter.fillRect(QRectF(x, 49, available, 8), QColor("#263b47"));
        painter.fillRect(QRectF(x, 49, available * frame.confidence, 8), QColor("#70dcc4"));
        painter.setPen(QColor("#8ea7b8")); painter.drawText(QRectF(x, 72, 75, 22), "拍内相位");
        painter.fillRect(QRectF(x + 78, 79, available - 78, 4), QColor("#263b47"));
        if (frame.tempoBpm > 0) {
            painter.setPen(Qt::NoPen); painter.setBrush(QColor("#e8bd7a"));
            painter.drawEllipse(QPointF(x + 78 + (available - 78) * frame.beatPhase, 81), 5, 5);
        }
    }
};
}

struct ExampleWidget::Impl {
    ExampleWidget* window;
    spectrum::AudioSession session;
    spectrum::SessionSnapshot latest;
    QComboBox *source, *device;
    QPushButton *play;
    QCheckBox *audible, *loop, *adapt;
    QDoubleSpinBox *begin, *end, *gain;
    QSpinBox* bandCount;
    QDoubleSpinBox *low, *high, *response, *peakWidth, *contrast, *floor, *bodyMix;
    spectrum::AnalysisConfig appliedConfig;
    QLabel *status, *metrics;
    SpectrumView* view;
    RhythmView* rhythmView;
    QWidget *deviceControls, *fileControls;
    QTimer timer, devicesTimer;
    QString filePath, uiError;
    bool updating = false;

    explicit Impl(ExampleWidget* owner) : window(owner)
    {
        window->setWindowTitle("SpectrumEngine · 实时音乐频谱"); window->resize(1200, 1040); window->setMinimumSize(900, 800);
        auto* layout = new QVBoxLayout(window); layout->setContentsMargins(20, 16, 20, 16); layout->setSpacing(12);
        auto* title = new QLabel("实时音乐频谱"); title->setStyleSheet("font-size:24px;font-weight:600;"); layout->addWidget(title);
        auto* inputs = new QHBoxLayout;
        source = new QComboBox; source->setObjectName("source");
        source->addItem("实时捕获输出设备", int(spectrum::AudioSource::Output));
        source->addItem("音乐文件", int(spectrum::AudioSource::File));
        source->addItem("停止", int(spectrum::AudioSource::Stopped));
        inputs->addWidget(new QLabel("音源")); inputs->addWidget(source, 1);
        auto* open = new QPushButton("打开音乐…"); inputs->addWidget(open);
        play = new QPushButton("暂停"); inputs->addWidget(play);
        auto* replay = new QPushButton("重播 / 重连"); inputs->addWidget(replay);
        auto* stop = new QPushButton("停止"); inputs->addWidget(stop); layout->addLayout(inputs);
        deviceControls = new QWidget; auto* outputs = new QHBoxLayout(deviceControls); outputs->setContentsMargins(0, 0, 0, 0);
        device = new QComboBox; device->setObjectName("outputDevice"); device->addItem("跟随系统默认", QString());
        device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); device->setMinimumContentsLength(24);
        outputs->addWidget(new QLabel("捕获设备")); outputs->addWidget(device, 1);
        auto* refresh = new QPushButton("刷新设备"); outputs->addWidget(refresh); layout->addWidget(deviceControls);
        fileControls = new QWidget; auto* clips = new QHBoxLayout(fileControls); clips->setContentsMargins(0, 0, 0, 0);
        begin = new QDoubleSpinBox; end = new QDoubleSpinBox;
        for (auto* spin : {begin, end}) { spin->setRange(0, 600); spin->setDecimals(2); spin->setSuffix(" s"); }
        end->setSpecialValueText("末尾");
        clips->addWidget(new QLabel("片段")); clips->addWidget(begin); clips->addWidget(new QLabel("至")); clips->addWidget(end);
        audible = new QCheckBox("播放声音"); audible->setChecked(true); loop = new QCheckBox("循环"); loop->setChecked(true);
        clips->addWidget(audible); clips->addWidget(loop); clips->addStretch(); layout->addWidget(fileControls);
        auto* effects = new QGroupBox("效果参数"); auto* effectLayout = new QGridLayout(effects);
        bandCount = new QSpinBox; bandCount->setRange(16, 160); bandCount->setSingleStep(16);
        const auto number = [](double minimum, double maximum, double step, int decimals) {
            auto* value = new QDoubleSpinBox; value->setRange(minimum, maximum); value->setSingleStep(step); value->setDecimals(decimals); return value;
        };
        low = number(1, 96000, 10, 1); high = number(1, 96000, 100, 1);
        response = number(0, 8, .25, 2); peakWidth = number(.25, 12, .25, 2);
        contrast = number(.5, 3, .1, 2); floor = number(0, 30, 1, 1); floor->setSuffix("%");
        bodyMix = number(0, 100, 5, 0); bodyMix->setSuffix("%");
        bandCount->setObjectName("effectBandCount"); low->setObjectName("effectLowFrequency"); high->setObjectName("effectHighFrequency");
        peakWidth->setObjectName("effectPeakWidth"); response->setObjectName("effectResponse");
        const auto field = [&](int row, int column, const QString& label, QWidget* editor) {
            effectLayout->addWidget(new QLabel(label), row, column * 2); effectLayout->addWidget(editor, row, column * 2 + 1);
        };
        field(0, 0, "柱数", bandCount); field(0, 1, "起始 Hz", low); field(0, 2, "截止 Hz", high); field(0, 3, "变窗响应", response);
        field(1, 0, "峰宽 / 柱", peakWidth); field(1, 1, "幅度曲线", contrast); field(1, 2, "谷底阈值", floor); field(1, 3, "原生谱体", bodyMix);
        response->setToolTip("值越大，观察窗越短、响应越快，低频分辨率会下降；默认 1。");
        peakWidth->setToolTip("相邻柱形成峰簇的宽度；值大时峰更宽、邻柱联动更明显。");
        contrast->setToolTip("大于 1 时压低肩部、突出强峰；小于 1 时抬起细小变化。");
        floor->setToolTip("压低较弱的谱体，突出峰谷差异。");
        bodyMix->setToolTip("原生变窗谱体的占比，其余为基础谱体；默认 85%。");
        auto* apply = new QPushButton("应用效果参数"); auto* defaults = new QPushButton("恢复默认效果");
        apply->setObjectName("applyEffects"); defaults->setObjectName("resetEffects");
        effectLayout->addWidget(apply, 2, 4, 1, 2); effectLayout->addWidget(defaults, 2, 6, 1, 2);
        auto* effectHint = new QLabel("调参保留播放进度；改变柱数、频段或变窗响应时，频谱需短暂重新积累。");
        effectHint->setWordWrap(true); effectHint->setStyleSheet("color:#8ea7b8;");
        effectLayout->addWidget(effectHint, 3, 0, 1, 8);
        layout->addWidget(effects);
        auto* settings = new QHBoxLayout;
        gain = new QDoubleSpinBox; gain->setRange(-24, 24); gain->setSingleStep(3); gain->setSuffix(" dB");
        gain->setToolTip("即时调节显示幅度，保留音乐播放位置。");
        adapt = new QCheckBox("电平适应"); adapt->setChecked(true);
        settings->addWidget(new QLabel("显示增益")); settings->addWidget(gain); settings->addWidget(adapt); settings->addStretch(); layout->addLayout(settings);
        status = new QLabel; status->setTextFormat(Qt::PlainText); status->setWordWrap(true); layout->addWidget(status);
        metrics = new QLabel; metrics->setStyleSheet("color:#8ea7b8;"); layout->addWidget(metrics);
        rhythmView = new RhythmView; layout->addWidget(rhythmView);
        view = new SpectrumView; layout->addWidget(view, 1);
        auto* hint = new QLabel("在所选输出设备上播放音乐，即可实时查看频谱。也可打开 Ogg、WAV、MP3 等音乐文件。");
        hint->setWordWrap(true); hint->setStyleSheet("color:#8ea7b8;"); layout->addWidget(hint);
        QObject::connect(source, &QComboBox::currentIndexChanged, window, [this] { applySource(); });
        QObject::connect(device, &QComboBox::currentIndexChanged, window, [this] { applySource(); });
        QObject::connect(refresh, &QPushButton::clicked, window, [this] { refreshDevices(); });
        QObject::connect(open, &QPushButton::clicked, window, [this] {
            const auto path = QFileDialog::getOpenFileName(window, "打开音乐", QStandardPaths::writableLocation(QStandardPaths::MusicLocation), "音频 (*.ogg *.oga *.wav *.mp3 *.flac *.m4a *.aac *.wma);;所有文件 (*)");
            if (!path.isEmpty()) window->openFile(path);
        });
        QObject::connect(play, &QPushButton::clicked, window, [this] { if (latest.ended) session.restart(); else session.setPaused(!latest.paused); });
        QObject::connect(replay, &QPushButton::clicked, window, [this] { applySource(); });
        QObject::connect(stop, &QPushButton::clicked, window, [this] { source->setCurrentIndex(source->findData(int(spectrum::AudioSource::Stopped))); });
        for (auto* box : {audible, loop}) QObject::connect(box, &QCheckBox::toggled, window, [this] { applySource(); });
        for (auto* spin : {begin, end}) QObject::connect(spin, &QDoubleSpinBox::editingFinished, window, [this] { applySource(); });
        const auto configure = [this] {
            if (updating) return;
            appliedConfig.gainDb = gain->value(); appliedConfig.adapt = adapt->isChecked(); session.setAnalysisConfig(appliedConfig);
        };
        QObject::connect(gain, &QDoubleSpinBox::valueChanged, window, configure);
        QObject::connect(adapt, &QCheckBox::toggled, window, configure);
        QObject::connect(apply, &QPushButton::clicked, window, [this] { applyEffects(); });
        QObject::connect(defaults, &QPushButton::clicked, window, [this] { window->setAnalysisConfig({}); });
        QObject::connect(&timer, &QTimer::timeout, window, [this] { update(); }); timer.start(16);
        QObject::connect(&devicesTimer, &QTimer::timeout, window, [this] {
            if (!device->view()->isVisible() && source->currentData().toInt() == int(spectrum::AudioSource::Output)) refreshDevices();
        });
        loadEffects({});
        refreshDevices();
        devicesTimer.start(2000); applySource();
    }

    void loadEffects(const spectrum::AnalysisConfig& config)
    {
        spectrum::validateAnalysisConfig(config);
        updating = true;
        bandCount->setValue(config.bandCount); low->setValue(config.lowFrequency); high->setValue(config.highFrequency);
        response->setValue(config.bandwidthOffset); peakWidth->setValue(config.peakWidth); contrast->setValue(config.contrast);
        floor->setValue(config.valleyFloor * 100); bodyMix->setValue(config.toneWeight * 100);
        gain->setValue(config.gainDb); adapt->setChecked(config.adapt); updating = false;
        session.setAnalysisConfig(config); appliedConfig = config; uiError.clear();
    }
    void applyEffects()
    {
        spectrum::AnalysisConfig config;
        config.bandCount = bandCount->value(); config.lowFrequency = low->value(); config.highFrequency = high->value();
        config.bandwidthOffset = response->value(); config.peakWidth = peakWidth->value(); config.contrast = contrast->value();
        config.valleyFloor = floor->value() / 100; config.toneWeight = bodyMix->value() / 100;
        config.gainDb = gain->value(); config.adapt = adapt->isChecked();
        try { session.setAnalysisConfig(config); appliedConfig = config; uiError.clear(); }
        catch (const std::exception& error) { uiError = "效果参数未应用 · " + QString::fromUtf8(error.what()); }
    }

    void applySource()
    {
        if (updating) return;
        spectrum::SourceConfig request; request.source = spectrum::AudioSource(source->currentData().toInt());
        request.path = filePath.toStdWString(); request.outputDeviceId = device->currentData().toString().toStdWString();
        request.begin = begin->value(); request.end = end->value(); request.audible = audible->isChecked(); request.loop = loop->isChecked();
        const bool file = request.source == spectrum::AudioSource::File;
        fileControls->setEnabled(file); play->setEnabled(file); deviceControls->setEnabled(request.source == spectrum::AudioSource::Output);
        uiError.clear();
        if (file && filePath.isEmpty()) {
            session.stop(); uiError = "请选择音乐文件"; return;
        }
        try {
            if (request.source == spectrum::AudioSource::Stopped) session.stop(); else session.setSource(request);
        } catch (const std::exception& error) { session.stop(); uiError = QString::fromUtf8(error.what()); }
    }

    void refreshDevices()
    {
        const auto selected = device->currentData().toString(); const auto previousName = device->currentText();
        try {
            const auto devices = spectrum::audioOutputDevices(); const QSignalBlocker blocker(device);
            device->clear(); device->addItem("跟随系统默认", QString());
            for (const auto& output : devices) device->addItem(QString::fromStdString(output.name) + (output.isDefault ? " · 默认" : ""), QString::fromStdWString(output.id));
            int index = device->findData(selected);
            if (index < 0) {
                device->addItem(previousName.endsWith("（当前不可用）") ? previousName : previousName + "（当前不可用）", selected); index = device->count() - 1;
            }
            device->setCurrentIndex(index); device->setToolTip(device->currentText());
        } catch (const std::exception& error) { device->setToolTip(QString::fromUtf8(error.what())); }
    }

    void update()
    {
        session.snapshot(latest);
        if (rhythmView->frame.samples != latest.rhythm.samples || rhythmView->frame.sampleRate != latest.rhythm.sampleRate ||
            rhythmView->frame.bandPower != latest.rhythm.bandPower || rhythmView->frame.beatCount != latest.rhythm.beatCount) {
            rhythmView->frame = latest.rhythm; rhythmView->update();
        }
        const bool redraw = view->frame.heights != latest.spectrum.heights || view->frame.frequencies != latest.spectrum.frequencies;
        view->frame = latest.spectrum;
        if (redraw) view->update();
        const auto error = uiError.isEmpty() ? QString::fromStdString(latest.error) : uiError;
        const auto name = latest.source == spectrum::AudioSource::File ? QFileInfo(QString::fromStdString(latest.name)).fileName() : QString::fromStdString(latest.name);
        if (!error.isEmpty()) status->setText((latest.source == spectrum::AudioSource::Output ? "捕获暂不可用，正在重连 · " : "音频状态 · ") + error);
        else if (latest.source == spectrum::AudioSource::Stopped) status->setText("已停止");
        else if (!latest.ready) status->setText("正在准备音频…");
        else if (latest.source == spectrum::AudioSource::Output) status->setText("正在捕获 · " + name + (latest.spectrum.rmsDb < -75 ? " · 等待该设备播放声音" : ""));
        else status->setText(name + QString(" · %1 / %2 s").arg(latest.position, 0, 'f', 2).arg(latest.duration, 0, 'f', 2));
        status->setStyleSheet(error.isEmpty() ? "color:#becfda;" : "color:#f49b91;"); status->setToolTip(QString::fromStdString(latest.name));
        play->setText(latest.paused || latest.ended ? "播放" : "暂停");
        const auto& frame = latest.spectrum;
        metrics->setText(frame.sampleRate ? QString("%1 Hz · %2 声道 · %3 柱 · 输入 %4 dBFS · 电平适应 %5 dB · 分析 %6 ms")
            .arg(frame.sampleRate).arg(frame.channels).arg(frame.heights.size()).arg(frame.rmsDb, 0, 'f', 1).arg(frame.autoGainDb, 0, 'f', 1)
            .arg(frame.processingMilliseconds, 0, 'f', 3) : QString());
        metrics->setToolTip(QString("当前观察窗 %1–%2 ms；单次分析耗时不含音频缓冲和界面绘制。").arg(frame.shortestWindowMs, 0, 'f', 1).arg(frame.longestWindowMs, 0, 'f', 1));
    }
};

ExampleWidget::ExampleWidget(QWidget* parent) : QWidget(parent), impl(std::make_unique<Impl>(this)) {}
ExampleWidget::~ExampleWidget() = default;
void ExampleWidget::openFile(const QString& path)
{
    impl->updating = true; impl->filePath = path; impl->begin->setValue(0); impl->end->setValue(0);
    impl->source->setCurrentIndex(impl->source->findData(int(spectrum::AudioSource::File))); impl->updating = false; impl->applySource();
}
void ExampleWidget::selectOutput(const QString& id)
{
    impl->updating = true;
    int index = impl->device->findData(id);
    if (index < 0) { impl->device->addItem("指定输出设备（当前不可用）", id); index = impl->device->count() - 1; }
    impl->device->setCurrentIndex(index); impl->source->setCurrentIndex(impl->source->findData(int(spectrum::AudioSource::Output)));
    impl->updating = false; impl->applySource();
}
void ExampleWidget::setSilent(bool silent) { impl->audible->setChecked(!silent); }
void ExampleWidget::setAnalysisConfig(const spectrum::AnalysisConfig& config) { impl->loadEffects(config); }

bool ExampleWidget::saveSnapshot(const QString& path)
{
    impl->update();
    if (!grab().save(path)) return false;
    const auto& latest = impl->latest; const auto& frame = latest.spectrum;
    QJsonObject state; state["ready"] = latest.ready;
    state["error"] = impl->uiError.isEmpty() ? QString::fromStdString(latest.error) : impl->uiError;
    state["source"] = int(latest.source); state["name"] = QString::fromStdString(latest.name);
    state["generation"] = int(latest.generation);
    state["deviceId"] = QString::fromStdWString(latest.outputDeviceId); state["deviceSelection"] = impl->device->currentData().toString();
    state["position"] = latest.position; state["duration"] = latest.duration; state["audioTime"] = frame.audioTime;
    state["sampleRate"] = frame.sampleRate; state["channels"] = frame.channels; state["rmsDb"] = frame.rmsDb;
    state["audible"] = impl->audible->isChecked(); state["deviceControlsEnabled"] = impl->deviceControls->isEnabled();
    const auto& config = impl->appliedConfig;
    QJsonObject parameters;
    parameters["bandCount"] = config.bandCount; parameters["lowFrequency"] = config.lowFrequency; parameters["highFrequency"] = config.highFrequency;
    parameters["bandwidthOffset"] = config.bandwidthOffset; parameters["peakWidth"] = config.peakWidth; parameters["contrast"] = config.contrast;
    parameters["valleyFloor"] = config.valleyFloor; parameters["toneWeight"] = config.toneWeight; parameters["gainDb"] = config.gainDb; parameters["adapt"] = config.adapt;
    state["parameters"] = parameters; state["processingMilliseconds"] = frame.processingMilliseconds;
    const auto& rhythm = latest.rhythm;
    QJsonObject rhythmState;
    rhythmState["samples"] = qint64(rhythm.samples); rhythmState["audioTime"] = rhythm.audioTime;
    rhythmState["featureTime"] = rhythm.featureTime; rhythmState["sampleRate"] = rhythm.sampleRate; rhythmState["rmsDb"] = rhythm.rmsDb;
    rhythmState["onsetStrength"] = rhythm.onsetStrength; rhythmState["accentStrength"] = rhythm.accentStrength;
    rhythmState["onsetCount"] = qint64(rhythm.onsetCount); rhythmState["accentCount"] = qint64(rhythm.accentCount); rhythmState["beatCount"] = qint64(rhythm.beatCount);
    rhythmState["lastOnsetTime"] = rhythm.lastOnsetTime; rhythmState["lastAccentTime"] = rhythm.lastAccentTime; rhythmState["lastBeatTime"] = rhythm.lastBeatTime;
    rhythmState["tempoBpm"] = rhythm.tempoBpm; rhythmState["beatPhase"] = rhythm.beatPhase; rhythmState["confidence"] = rhythm.confidence;
    QJsonArray energy; for (double value : rhythm.bandPower) energy.append(value); rhythmState["bandPower"] = energy;
    state["rhythm"] = rhythmState;
    QJsonArray heights; for (double value : frame.heights) heights.append(value); state["heights"] = heights;
    QJsonArray devices;
    for (int i = 0; i < impl->device->count(); ++i) { QJsonObject device; device["id"] = impl->device->itemData(i).toString(); device["name"] = impl->device->itemText(i); devices.append(device); }
    state["devices"] = devices;
    QFile file(path + ".json"); if (!file.open(QIODevice::WriteOnly)) return false;
    return file.write(QJsonDocument(state).toJson()) >= 0;
}
