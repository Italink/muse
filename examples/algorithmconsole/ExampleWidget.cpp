#include "ExampleWidget.h"
#include "DemoDefaults.h"
#include "nowplaying/NowPlayingPanel.h"
#include "stems/StemPanel.h"
#include <spectrum/Session.h>
#include <QtWidgets>
#include <algorithm>
#include <cmath>

namespace {
double dotOpacity(double intensity)
{
    // Monotone cubic (PCHIP) through (0, 0), (0.3, 0.5), (0.7, 0.9), (1, 1).
    static constexpr double x[] = {0.0, 0.3, 0.7, 1.0};
    static constexpr double y[] = {0.0, 0.5, 0.9, 1.0};
    static constexpr double m[] = {1.9524, 1.2651, 0.4884, 0.0476};
    const double v = std::clamp(intensity, 0.0, 1.0);
    int k = 0;
    while (k < 2 && v > x[k + 1])
        ++k;
    const double h = x[k + 1] - x[k];
    const double t = (v - x[k]) / h;
    const double t2 = t * t, t3 = t2 * t;
    const double value = (2 * t3 - 3 * t2 + 1) * y[k] + (t3 - 2 * t2 + t) * h * m[k] +
                         (-2 * t3 + 3 * t2) * y[k + 1] + (t3 - t2) * h * m[k + 1];
    return std::clamp(value, 0.0, 1.0);
}

class SpectrumView : public QWidget {
public:
    spectrum::SpectrumResult frame;
    explicit SpectrumView(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setMinimumHeight(360);
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#14212b"));
        painter.setPen(QColor("#a8bcca"));
        painter.drawText(20, 28, "变窗 · 重叠覆盖");
        const double dotRow = std::max(18.0, (width() - 40.0) / std::max<size_t>(1, frame.heights.size()) * .7 + 10);
        const QRectF area(20, 48, width() - 40, height() - 90 - dotRow);
        painter.setPen(QColor("#263b47"));
        for (int i = 0; i <= 4; ++i)
            painter.drawLine(QPointF(area.left(), area.bottom() - area.height() * i / 4),
                             QPointF(area.right(), area.bottom() - area.height() * i / 4));
        const int count = int(frame.heights.size());
        if (!count || !frame.ready)
            return;
        const double step = area.width() / count;
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#70dcc4"));
        for (int i = 0; i < count; ++i) {
            const double value = std::clamp(frame.heights[i], 0.0, 1.0);
            painter.drawRect(QRectF(area.left() + step * (i + .15),
                                    area.bottom() - value * area.height(),
                                    step * .7,
                                    value * area.height()));
        }
        const double dotY = area.bottom() + dotRow / 2 + 2;
        const double radius = step * .35;
        for (int i = 0; i < count; ++i) {
            QColor color("#70dcc4");
            color.setAlphaF(dotOpacity(frame.heights[i]));
            painter.setBrush(color);
            painter.drawEllipse(QPointF(area.left() + step * (i + .5), dotY), radius, radius);
        }
        painter.setPen(QColor("#8ea7b8"));
        for (int i = 0; i < count; i += std::max(1, count / 8)) {
            const double hz = frame.frequenciesHz[i];
            const QString text =
                hz >= 1000 ? QString::number(hz / 1000, 'g', 2) + "k" : QString::number(hz, 'f', 0);
            painter.drawText(QRectF(area.left() + i * step - 10, area.bottom() + dotRow + 10, 60, 20), text);
        }
    }
};

class RhythmView : public QWidget {
public:
    spectrum::RhythmResult frame;
    spectrum::AudioClock clock;
    explicit RhythmView(QWidget *parent = nullptr)
        : QWidget(parent)
    {
        setObjectName("rhythmView");
        setFixedHeight(118);
        setToolTip(
            "分频能量与音头来自原始音频。BPM/"
            "相位为因果节拍估计，需积累数秒；置信度不是正确概率。拍事件可在短暂缺拍时预测继续。");
    }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.fillRect(rect(), QColor("#14212b"));
        const double column = (width() - 40) / 3.0;
        const char *names[] = {"低频", "中频", "高频"};
        const QColor colors[] = {QColor("#70dcc4"), QColor("#e8bd7a"), QColor("#aeb9f0")};
        const double power[] = {
            frame.energy.bassPower, frame.energy.midPower, frame.energy.treblePower};
        for (int i = 0; i < 3; ++i) {
            const double db = 10 * std::log10(std::max(1e-12, power[i]));
            const double level = std::clamp((db + 72) / 72, 0.0, 1.0);
            const double y = 18 + i * 32;
            painter.setPen(QColor("#a8bcca"));
            painter.drawText(QRectF(16, y, 50, 22), QString::fromUtf8(names[i]));
            painter.fillRect(QRectF(66, y + 6, column - 150, 8), QColor("#263b47"));
            painter.fillRect(QRectF(66, y + 6, (column - 150) * level, 8), colors[i]);
            painter.drawText(QRectF(column - 78, y, 78, 22), QString::number(db, 'f', 1) + " dB");
        }
        const double times[] = {frame.onset.latest ? frame.onset.latest->clock.timeSeconds : -1,
                                frame.accent.latest ? frame.accent.latest->clock.timeSeconds : -1,
                                frame.beat.latest ? frame.beat.latest->clock.timeSeconds : -1};
        const std::uint64_t counts[] = {frame.onset.count, frame.accent.count, frame.beat.count};
        const char *events[] = {"音头", "重音", "拍"};
        for (int i = 0; i < 3; ++i) {
            const double age = (i == 2 ? clock.timeSeconds : frame.featureTime) - times[i];
            const double flash = times[i] < 0 ? 0 : std::exp(-std::max(0.0, age) / .14);
            painter.setPen(Qt::NoPen);
            painter.setBrush(
                QColor::fromRgbF(.2 + .24 * flash, .3 + .56 * flash, .35 + .42 * flash));
            painter.drawEllipse(QPointF(column + 28, 28 + i * 32), 7, 7);
            painter.setPen(QColor("#becfda"));
            painter.drawText(QRectF(column + 46, 17 + i * 32, column - 60, 24),
                             QString::fromUtf8(events[i]) + "  " +
                                 QString::number(qulonglong(counts[i])));
        }
        const double x = 2 * column + 20, available = width() - x - 16;
        painter.setPen(QColor("#e4edf4"));
        QString beatState;
        switch (frame.beat.state) {
        case spectrum::BeatState::WaitingForInput:
            beatState = "等待音频";
            break;
        case spectrum::BeatState::Acquiring:
            beatState = "正在积累节拍";
            break;
        case spectrum::BeatState::Tracking:
            beatState = "正在跟踪节拍";
            break;
        case spectrum::BeatState::InsufficientEvidence:
            beatState = "节拍证据不足";
            break;
        case spectrum::BeatState::Silent:
            beatState = "静音";
            break;
        }
        painter.drawText(
            QRectF(x, 14, available, 24),
            frame.beat.estimate
                ? QString("%1 BPM · 置信度 %2%")
                      .arg(frame.beat.estimate->bpm, 0, 'f', 1)
                      .arg(frame.beat.confidence * 100, 0, 'f', 0)
                : beatState + QString(" · 置信度 %1%").arg(frame.beat.confidence * 100, 0, 'f', 0));
        painter.fillRect(QRectF(x, 49, available, 8), QColor("#263b47"));
        painter.fillRect(QRectF(x, 49, available * frame.beat.confidence, 8), QColor("#70dcc4"));
        painter.setPen(QColor("#8ea7b8"));
        painter.drawText(QRectF(x, 72, 75, 22), "拍内相位");
        painter.fillRect(QRectF(x + 78, 79, available - 78, 4), QColor("#263b47"));
        if (frame.beat.estimate) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(QColor("#e8bd7a"));
            painter.drawEllipse(
                QPointF(x + 78 + (available - 78) * frame.beat.estimate->phase, 81), 5, 5);
        }
    }
};
} // namespace

struct ExampleWidget::Impl {
    ExampleWidget *window;
    spectrum::AudioSession session;
    spectrum::AnalysisReader reader = session.reader();
    const spectrum::AnalysisFrame *latest = nullptr;
    spectrum::ConfigurationStatus configuration;
    unsigned sourceGeneration = 0;
    QComboBox *source, *device, *microphone;
    QPushButton *play;
    QCheckBox *audible, *loop, *adapt;
    QDoubleSpinBox *begin, *end, *gain;
    QSpinBox *bandCount;
    QDoubleSpinBox *low, *high, *response, *peakWidth, *contrast, *floor, *bodyMix;
    QLabel *status, *metrics, *configurationLabel;
    SpectrumView *view;
    nowplaying::NowPlayingPanel *nowPlaying;
    RhythmView *rhythmView;
    StemPanel *stems;
    QTabWidget *visualTabs;
    bool monitorMutedOriginal = false, shuttingDown = false;
    QWidget *deviceControls, *inputControls, *fileControls;
    QTimer timer, devicesTimer;
    QString filePath, uiError;
    bool updating = false, effectsPending = false;

    explicit Impl(ExampleWidget *owner)
        : window(owner)
    {
        window->setWindowTitle("muse · 算法控制台");
        window->resize(1200, 1040);
        window->setMinimumSize(900, 800);
        auto *layout = new QVBoxLayout(window);
        layout->setContentsMargins(20, 16, 20, 16);
        layout->setSpacing(12);
        auto *title = new QLabel("实时音乐频谱");
        title->setStyleSheet("font-size:24px;font-weight:600;");
        layout->addWidget(title);
        auto *inputs = new QHBoxLayout;
        source = new QComboBox;
        source->setObjectName("source");
        source->addItem("实时捕获输出设备", int(spectrum::AudioSource::Output));
        source->addItem("麦克风", int(spectrum::AudioSource::Microphone));
        source->addItem("混合采集（输出 + 输入）", int(spectrum::AudioSource::Mixed));
        source->addItem("音乐文件", int(spectrum::AudioSource::File));
        source->addItem("停止", int(spectrum::AudioSource::Stopped));
        inputs->addWidget(new QLabel("音源"));
        inputs->addWidget(source, 1);
        auto *open = new QPushButton("打开音乐…");
        inputs->addWidget(open);
        play = new QPushButton("暂停");
        play->setObjectName("playbackToggle");
        inputs->addWidget(play);
        auto *replay = new QPushButton("重播 / 重连");
        inputs->addWidget(replay);
        auto *stop = new QPushButton("停止");
        inputs->addWidget(stop);
        layout->addLayout(inputs);
        deviceControls = new QWidget;
        auto *outputs = new QHBoxLayout(deviceControls);
        outputs->setContentsMargins(0, 0, 0, 0);
        device = new QComboBox;
        device->setObjectName("outputDevice");
        device->addItem("跟随系统默认", QString());
        device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        device->setMinimumContentsLength(24);
        outputs->addWidget(new QLabel("输出设备"));
        outputs->addWidget(device, 1);
        auto *refresh = new QPushButton("刷新设备");
        outputs->addWidget(refresh);
        layout->addWidget(deviceControls);
        inputControls = new QWidget;
        auto *microphones = new QHBoxLayout(inputControls);
        microphones->setContentsMargins(0, 0, 0, 0);
        microphone = new QComboBox;
        microphone->setObjectName("inputDevice");
        microphone->addItem("跟随系统默认输入", QString());
        microphone->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        microphone->setMinimumContentsLength(24);
        microphones->addWidget(new QLabel("输入设备"));
        microphones->addWidget(microphone, 1);
        auto *refreshInputs = new QPushButton("刷新设备");
        microphones->addWidget(refreshInputs);
        layout->addWidget(inputControls);
        fileControls = new QWidget;
        auto *clips = new QHBoxLayout(fileControls);
        clips->setContentsMargins(0, 0, 0, 0);
        begin = new QDoubleSpinBox;
        end = new QDoubleSpinBox;
        for (auto *spin : {begin, end}) {
            spin->setRange(0, 600);
            spin->setDecimals(2);
            spin->setSuffix(" s");
        }
        end->setSpecialValueText("末尾");
        clips->addWidget(new QLabel("片段"));
        clips->addWidget(begin);
        clips->addWidget(new QLabel("至"));
        clips->addWidget(end);
        audible = new QCheckBox("播放声音");
        audible->setChecked(true);
        loop = new QCheckBox("循环");
        loop->setChecked(true);
        clips->addWidget(audible);
        clips->addWidget(loop);
        clips->addStretch();
        layout->addWidget(fileControls);
        auto *effects = new QGroupBox("效果参数");
        auto *effectLayout = new QGridLayout(effects);
        bandCount = new QSpinBox;
        bandCount->setRange(spectrum::AnalysisConfig::MinBandCount,
                            spectrum::AnalysisConfig::MaxBandCount);
        bandCount->setSingleStep(16);
        const auto number = [](double minimum, double maximum, double step, int decimals) {
            auto *value = new QDoubleSpinBox;
            value->setRange(minimum, maximum);
            value->setSingleStep(step);
            value->setDecimals(decimals);
            return value;
        };
        low = number(1, 96000, 10, 1);
        high = number(1, 96000, 100, 1);
        response = number(0, 8, .25, 2);
        peakWidth = number(.25, 12, .25, 2);
        contrast = number(.5, 3, .1, 2);
        floor = number(0, 30, 1, 1);
        floor->setSuffix("%");
        bodyMix = number(0, 100, 5, 0);
        bodyMix->setSuffix("%");
        bandCount->setObjectName("effectBandCount");
        low->setObjectName("effectLowFrequency");
        high->setObjectName("effectHighFrequency");
        peakWidth->setObjectName("effectPeakWidth");
        response->setObjectName("effectResponse");
        contrast->setObjectName("effectContrast");
        floor->setObjectName("effectFloor");
        bodyMix->setObjectName("effectBodyMix");
        const auto field = [&](int row, int column, const QString &label, QWidget *editor) {
            effectLayout->addWidget(new QLabel(label), row, column * 2);
            effectLayout->addWidget(editor, row, column * 2 + 1);
        };
        field(0, 0, "柱数", bandCount);
        field(0, 1, "起始 Hz", low);
        field(0, 2, "截止 Hz", high);
        field(0, 3, "变窗响应", response);
        field(1, 0, "峰宽 / 柱", peakWidth);
        field(1, 1, "幅度曲线", contrast);
        field(1, 2, "谷底阈值", floor);
        field(1, 3, "原生谱体", bodyMix);
        response->setToolTip(
            QString("值越大，观察窗越短、响应越快，低频峰也会明显展宽；默认 %1，保留原谱形。")
                .arg(demo::DefaultSpectrumResponse));
        peakWidth->setToolTip(
            "控制相邻柱的额外扩展；值大时峰更宽。观察窗造成的低频展宽需调低变窗响应。");
        contrast->setToolTip("大于 1 时压低肩部、突出强峰；小于 1 时抬起细小变化。");
        floor->setToolTip("压低较弱的谱体，突出峰谷差异。");
        bodyMix->setToolTip("原生变窗谱体的占比，其余为基础谱体；默认 85%。");
        auto *defaults = new QPushButton("恢复默认效果");
        defaults->setObjectName("resetEffects");
        effectLayout->addWidget(defaults, 2, 6, 1, 2);
        auto *effectHint = new QLabel(
            "修改参数自动生效，保留播放进度；改变柱数、频段或变窗响应时，频谱需短暂重新积累。");
        effectHint->setWordWrap(true);
        effectHint->setStyleSheet("color:#8ea7b8;");
        effectLayout->addWidget(effectHint, 2, 0, 1, 6);
        configurationLabel = new QLabel;
        configurationLabel->setObjectName("configurationState");
        configurationLabel->setStyleSheet("color:#8ea7b8;");
        effectLayout->addWidget(configurationLabel, 3, 0, 1, 8);
        layout->addWidget(effects);
        auto *settings = new QHBoxLayout;
        gain = new QDoubleSpinBox;
        gain->setObjectName("effectGain");
        gain->setRange(-24, 24);
        gain->setSingleStep(3);
        gain->setSuffix(" dB");
        gain->setToolTip("即时调节显示幅度，保留音乐播放位置。");
        adapt = new QCheckBox("电平适应");
        adapt->setObjectName("effectAdapt");
        adapt->setChecked(true);
        settings->addWidget(new QLabel("显示增益"));
        settings->addWidget(gain);
        settings->addWidget(adapt);
        settings->addStretch();
        layout->addLayout(settings);
        status = new QLabel;
        status->setTextFormat(Qt::PlainText);
        status->setWordWrap(true);
        layout->addWidget(status);
        metrics = new QLabel;
        metrics->setStyleSheet("color:#8ea7b8;");
        layout->addWidget(metrics);
        rhythmView = new RhythmView;
        layout->addWidget(rhythmView);
        view = new SpectrumView;
        visualTabs = new QTabWidget;
        visualTabs->setObjectName("visualTabs");
        auto *mixtureTab = new QWidget;
        auto *visualizations = new QHBoxLayout(mixtureTab);
        visualizations->setContentsMargins(0, 4, 0, 0);
        visualizations->addWidget(view, 1);
        nowPlaying = new nowplaying::NowPlayingPanel(window);
        visualizations->addWidget(nowPlaying);
        visualTabs->addTab(mixtureTab, "混音频谱");
        stems = new StemPanel(
            session,
            [this](bool monitoring) {
                if (shuttingDown)
                    return;
                if (monitoring && audible->isChecked()) {
                    monitorMutedOriginal = true;
                    audible->setChecked(false);
                } else if (!monitoring && monitorMutedOriginal) {
                    monitorMutedOriginal = false;
                    const bool previous = updating;
                    if (spectrum::AudioSource(source->currentData().toInt()) !=
                        spectrum::AudioSource::File)
                        updating = true;
                    audible->setChecked(true);
                    updating = previous;
                }
            },
            [this] {
                if (!shuttingDown)
                    stems->poll(reader.read());
            },
            window);
        visualTabs->addTab(stems, "实时四轨分离");
        QObject::connect(visualTabs, &QTabWidget::currentChanged, window, [this](int index) {
            rhythmView->setVisible(index == 0);
        });
        layout->addWidget(visualTabs, 1);
        auto *hint = new QLabel("可实时分析输出设备、输入设备或两路混音，也可打开 Ogg、WAV、MP3 等音乐文件。");
        hint->setWordWrap(true);
        hint->setStyleSheet("color:#8ea7b8;");
        layout->addWidget(hint);
        QObject::connect(
            source, &QComboBox::currentIndexChanged, window, [this] { applySource(); });
        QObject::connect(
            device, &QComboBox::currentIndexChanged, window, [this] { applySource(); });
        QObject::connect(
            microphone, &QComboBox::currentIndexChanged, window, [this] { applySource(); });
        QObject::connect(refresh, &QPushButton::clicked, window, [this] { refreshDevices(); });
        QObject::connect(
            refreshInputs, &QPushButton::clicked, window, [this] { refreshDevices(); });
        QObject::connect(open, &QPushButton::clicked, window, [this] {
            const auto path = QFileDialog::getOpenFileName(
                window,
                "打开音乐",
                QStandardPaths::writableLocation(QStandardPaths::MusicLocation),
                "音频 (*.ogg *.oga *.wav *.mp3 *.flac *.m4a *.aac *.wma);;所有文件 (*)");
            if (!path.isEmpty())
                window->openFile(path);
        });
        QObject::connect(play, &QPushButton::clicked, window, [this] {
            if (!latest || !latest->playback)
                return;
            if (latest->playback->ended) {
                session.restart();
                ++sourceGeneration;
            } else
                session.setPaused(!latest->playback->paused);
        });
        QObject::connect(replay, &QPushButton::clicked, window, [this] { applySource(); });
        QObject::connect(stop, &QPushButton::clicked, window, [this] {
            source->setCurrentIndex(source->findData(int(spectrum::AudioSource::Stopped)));
        });
        for (auto *box : {audible, loop})
            QObject::connect(box, &QCheckBox::toggled, window, [this] { applySource(); });
        for (auto *spin : {begin, end})
            QObject::connect(
                spin, &QDoubleSpinBox::editingFinished, window, [this] { applySource(); });
        const auto configure = [this] {
            if (!updating)
                effectsPending = true;
        };
        QObject::connect(bandCount, &QSpinBox::valueChanged, window, configure);
        for (auto *spin : {low, high, response, peakWidth, contrast, floor, bodyMix, gain})
            QObject::connect(spin, &QDoubleSpinBox::valueChanged, window, configure);
        QObject::connect(adapt, &QCheckBox::toggled, window, configure);
        QObject::connect(defaults, &QPushButton::clicked, window, [this] {
            window->setAnalysisConfig(demo::defaultAnalysisConfig());
        });
        QObject::connect(&timer, &QTimer::timeout, window, [this] { update(); });
        timer.setTimerType(Qt::PreciseTimer);
        const auto screenRate = window->screen() ? window->screen()->refreshRate() : 60.;
        const auto refreshRate = screenRate > 60. ? std::min(screenRate, 120.) : 60.;
        timer.start(std::clamp(int(1000. / refreshRate), 8, 16));
        QObject::connect(&devicesTimer, &QTimer::timeout, window, [this] {
            const auto selected = spectrum::AudioSource(source->currentData().toInt());
            if (!device->view()->isVisible() && !microphone->view()->isVisible() &&
                (selected == spectrum::AudioSource::Output ||
                 selected == spectrum::AudioSource::Microphone ||
                 selected == spectrum::AudioSource::Mixed))
                refreshDevices();
        });
        loadEffects(demo::defaultAnalysisConfig());
        refreshDevices();
        devicesTimer.start(2000);
        applySource();
    }
    ~Impl()
    {
        shuttingDown = true;
        delete stems;
    }

    void loadEffects(const spectrum::AnalysisConfig &config)
    {
        spectrum::validateAnalysisConfig(config);
        updating = true;
        bandCount->setValue(config.bandCount);
        low->setValue(config.lowFrequency);
        high->setValue(config.highFrequency);
        response->setValue(config.bandwidthOffset);
        peakWidth->setValue(config.peakWidth);
        contrast->setValue(config.contrast);
        floor->setValue(config.valleyFloor * 100);
        bodyMix->setValue(config.toneWeight * 100);
        gain->setValue(config.gainDb);
        adapt->setChecked(config.adapt);
        updating = false;
        applyEffects();
    }
    void applyEffects()
    {
        effectsPending = false;
        spectrum::AnalysisConfig config;
        config.bandCount = bandCount->value();
        config.lowFrequency = low->value();
        config.highFrequency = high->value();
        config.bandwidthOffset = response->value();
        config.peakWidth = peakWidth->value();
        config.contrast = contrast->value();
        config.valleyFloor = floor->value() / 100;
        config.toneWeight = bodyMix->value() / 100;
        config.gainDb = gain->value();
        config.adapt = adapt->isChecked();
        spectrum::ConfigPatch patch;
        auto &effect = patch.spectrum;
        effect.bandCount = config.bandCount;
        effect.lowFrequency = config.lowFrequency;
        effect.highFrequency = config.highFrequency;
        effect.bandwidthOffset = config.bandwidthOffset;
        effect.peakWidth = config.peakWidth;
        effect.contrast = config.contrast;
        effect.valleyFloor = config.valleyFloor;
        effect.toneWeight = config.toneWeight;
        effect.gainDb = config.gainDb;
        effect.adapt = config.adapt;
        submit(patch);
    }
    void submit(const spectrum::ConfigPatch &patch)
    {
        const auto accepted = session.configure(patch);
        uiError = accepted ? QString()
                           : "效果参数未接受 · " + QString::fromStdString(accepted.error().message);
        if (accepted)
            stems->setAnalysisConfig(session.configuration().target);
    }

    void selectCapture(spectrum::AudioSource mode, const QString &outputId, const QString &inputId)
    {
        const auto select = [](QComboBox *combo, const QString &id, const QString &unavailable) {
            int index = combo->findData(id);
            if (index < 0) {
                combo->addItem(unavailable, id);
                index = combo->count() - 1;
            }
            combo->setCurrentIndex(index);
        };
        updating = true;
        if (mode != spectrum::AudioSource::Microphone)
            select(device, outputId, "指定输出设备（当前不可用）");
        if (mode != spectrum::AudioSource::Output)
            select(microphone, inputId, "指定输入设备（当前不可用）");
        source->setCurrentIndex(source->findData(int(mode)));
        updating = false;
        applySource();
    }

    void applySource()
    {
        if (updating)
            return;
        const auto selected = spectrum::AudioSource(source->currentData().toInt());
        const bool file = selected == spectrum::AudioSource::File;
        const bool mic = selected == spectrum::AudioSource::Microphone;
        const bool mixed = selected == spectrum::AudioSource::Mixed;
        const bool output = selected == spectrum::AudioSource::Output || mixed;
        nowPlaying->setCaptureActive(output);
        fileControls->setEnabled(file);
        fileControls->setVisible(file);
        play->setEnabled(file);
        deviceControls->setEnabled(output);
        deviceControls->setVisible(output);
        inputControls->setVisible(mic || mixed);
        inputControls->setEnabled(mic || mixed);
        uiError.clear();
        if (file && filePath.isEmpty()) {
            session.stop();
            uiError = "请选择音乐文件";
            return;
        }
        try {
            if (selected == spectrum::AudioSource::Stopped) {
                session.stop();
                ++sourceGeneration;
            } else {
                spectrum::PlaybackOptions options;
                options.begin = begin->value();
                options.end = end->value();
                options.audible = audible->isChecked();
                options.loop = loop->isChecked();
                const auto outputId = device->currentData().toString().toStdWString();
                const auto inputId = microphone->currentData().toString().toStdWString();
                const auto request = file    ? spectrum::Source::file(filePath.toStdWString(), options)
                                     : mixed ? spectrum::Source::mixed(outputId, inputId)
                                     : mic   ? spectrum::Source::microphone(inputId)
                                             : spectrum::Source::output(outputId);
                const auto accepted = session.start(request);
                if (accepted)
                    ++sourceGeneration;
                else
                    uiError = QString::fromStdString(accepted.error().message);
            }
        } catch (const std::exception &error) {
            session.stop();
            uiError = QString::fromUtf8(error.what());
        }
    }

    void refreshDevices()
    {
        const auto refresh = [](QComboBox *combo, const auto &devices, const QString &defaultName) {
            const auto selected = combo->currentData().toString();
            const auto previousName = combo->currentText();
            const QSignalBlocker blocker(combo);
            combo->clear();
            combo->addItem(defaultName, QString());
            for (const auto &entry : devices)
                combo->addItem(QString::fromStdString(entry.name) +
                                   (entry.isDefault ? " · 默认" : ""),
                               QString::fromStdWString(entry.id));
            int index = combo->findData(selected);
            if (index < 0) {
                combo->addItem(previousName.endsWith("（当前不可用）")
                                   ? previousName
                                   : previousName + "（当前不可用）",
                               selected);
                index = combo->count() - 1;
            }
            combo->setCurrentIndex(index);
            combo->setToolTip(combo->currentText());
        };
        try {
            refresh(device, spectrum::audioOutputDevices(), "跟随系统默认");
        } catch (const std::exception &error) {
            device->setToolTip(QString::fromUtf8(error.what()));
        }
        try {
            refresh(microphone, spectrum::audioInputDevices(), "跟随系统默认输入");
        } catch (const std::exception &error) {
            microphone->setToolTip(QString::fromUtf8(error.what()));
        }
    }

    void update()
    {
        if (effectsPending)
            applyEffects();
        latest = &reader.read();
        const auto &current = *latest;
        stems->poll(current);
        configuration = session.configuration();
        rhythmView->frame = current.rhythm;
        rhythmView->clock = current.clock;
        rhythmView->update();
        const bool redraw = view->frame.heights != current.spectrum.heights ||
                            view->frame.frequenciesHz != current.spectrum.frequenciesHz ||
                            view->frame.ready != current.spectrum.ready;
        view->frame = current.spectrum;
        if (redraw)
            view->update();
        const auto error =
            uiError.isEmpty()
                ? (current.input.error ? QString::fromStdString(current.input.error->message)
                                       : QString())
                : uiError;
        const bool output = current.input.kind == spectrum::InputKind::SystemOutput;
        const bool mic = current.input.kind == spectrum::InputKind::Microphone;
        const bool mixed = current.input.kind == spectrum::InputKind::Mixed;
        const auto name = current.input.kind == spectrum::InputKind::File
                              ? QFileInfo(QString::fromStdString(current.input.name)).fileName()
                              : QString::fromStdString(current.input.name);
        if (!error.isEmpty())
            status->setText((output || mic || mixed ? "采集暂不可用，正在重连 · " : "音频状态 · ") + error);
        else if (current.input.state == spectrum::InputState::Stopped)
            status->setText("已停止");
        else if (!current.input.formatReady)
            status->setText("正在准备音频…");
        else if (output)
            status->setText("正在捕获 · " + name +
                            (current.level.rmsDbfs < -75 ? " · 等待该设备播放声音" : ""));
        else if (mic)
            status->setText("正在采集麦克风 · " + name +
                            (current.level.rmsDbfs < -75 ? " · 等待声音输入" : ""));
        else if (mixed)
            status->setText("正在混合采集 · " + name);
        else if (current.playback)
            status->setText(name + QString(" · %1 / %2 s")
                                       .arg(current.playback->positionSeconds, 0, 'f', 2)
                                       .arg(current.playback->durationSeconds, 0, 'f', 2));
        status->setStyleSheet(error.isEmpty() ? "color:#becfda;" : "color:#f49b91;");
        status->setToolTip(QString::fromStdString(current.input.name));
        play->setText(current.playback && (current.playback->paused || current.playback->ended)
                          ? "播放"
                          : "暂停");
        switch (configuration.state) {
        case spectrum::ConfigurationState::Preparing:
            configurationLabel->setText("效果参数 · 正在准备");
            break;
        case spectrum::ConfigurationState::ReadyForTick:
            configurationLabel->setText("效果参数 · 等待音频分析周期");
            break;
        case spectrum::ConfigurationState::WaitingForInput:
            configurationLabel->setText("效果参数 · 等待音频输入 / 恢复播放");
            break;
        case spectrum::ConfigurationState::Applied:
            configurationLabel->setText(current.spectrum.ready ? "效果参数 · 已应用"
                                                               : "效果参数 · 已应用，频谱积累中");
            break;
        case spectrum::ConfigurationState::Failed:
            configurationLabel->setText("效果参数 · 准备失败，保留原效果");
            break;
        }
        configurationLabel->setToolTip(
            QString("目标版本 %1 · 当前帧版本 %2%3")
                .arg(configuration.targetRevision)
                .arg(current.config.revision)
                .arg(configuration.error
                         ? " · " + QString::fromStdString(configuration.error->error.message)
                         : QString()));
        const auto &frame = current.spectrum;
        metrics->setText(current.input.formatReady
                             ? QString("%1 Hz · %2 声道 · %3 柱 · 输入 %4 dBFS · 电平适应 %5 dB · "
                                       "计算 %6 ms · 观察窗 %7–%8 ms")
                                   .arg(current.input.format.sampleRate)
                                   .arg(current.input.format.channels)
                                   .arg(frame.heights.size())
                                   .arg(current.level.rmsDbfs, 0, 'f', 1)
                                   .arg(frame.autoGainDb, 0, 'f', 1)
                                   .arg(frame.processingMilliseconds, 0, 'f', 3)
                                   .arg(frame.shortestWindowMs, 0, 'f', 1)
                                   .arg(frame.longestWindowMs, 0, 'f', 1)
                             : QString());
        metrics->setToolTip(QString("当前观察窗 %1–%2 ms；单次分析耗时不含音频缓冲和界面绘制。")
                                .arg(frame.shortestWindowMs, 0, 'f', 1)
                                .arg(frame.longestWindowMs, 0, 'f', 1));
    }
};

ExampleWidget::ExampleWidget(QWidget *parent)
    : QWidget(parent),
      impl(std::make_unique<Impl>(this))
{
}
ExampleWidget::~ExampleWidget() = default;
void ExampleWidget::openFile(const QString &path)
{
    impl->updating = true;
    impl->filePath = path;
    impl->begin->setValue(0);
    impl->end->setValue(0);
    impl->source->setCurrentIndex(impl->source->findData(int(spectrum::AudioSource::File)));
    impl->updating = false;
    impl->applySource();
}
void ExampleWidget::selectOutput(const QString &id)
{
    impl->selectCapture(spectrum::AudioSource::Output, id, {});
}
void ExampleWidget::setSilent(bool silent)
{
    impl->audible->setChecked(!silent);
}
void ExampleWidget::selectMicrophone(const QString &id)
{
    impl->selectCapture(spectrum::AudioSource::Microphone, {}, id);
}
void ExampleWidget::selectMixed(const QString &outputId, const QString &inputId)
{
    impl->selectCapture(spectrum::AudioSource::Mixed, outputId, inputId);
}
void ExampleWidget::setAnalysisConfig(const spectrum::AnalysisConfig &config)
{
    impl->loadEffects(config);
}
void ExampleWidget::enableStems(bool enabled)
{
    impl->stems->enableSeparation(enabled);
    if (enabled)
        impl->visualTabs->setCurrentIndex(1);
}
void ExampleWidget::setStemPerformance(spectrum::StemPerformance value)
{
    impl->stems->setPerformance(value);
}
void ExampleWidget::setStemProvider(const QString &name)
{
    impl->stems->setProvider(name);
}
void ExampleWidget::setStemModelBundle(const QString &path)
{
    impl->stems->setModelBundle(path);
}
void ExampleWidget::setStemRuntimeDirectory(const QString &path)
{
    impl->stems->setRuntimeDirectory(path);
}
void ExampleWidget::setStemGpuDevice(int index)
{
    impl->stems->setGpuDevice(index);
}
void ExampleWidget::recordStems(const QString &directory)
{
    impl->stems->recordTo(directory);
}
QJsonObject ExampleWidget::stemState() const
{
    return impl->stems->snapshot();
}

bool ExampleWidget::saveSnapshot(const QString &path)
{
    impl->update();
    if (!grab().save(path))
        return false;
    const auto &latest = *impl->latest;
    const auto &frame = latest.spectrum;
    QJsonObject state;
    state["ready"] = frame.ready;
    state["error"] =
        impl->uiError.isEmpty()
            ? (latest.input.error ? QString::fromStdString(latest.input.error->message) : QString())
            : impl->uiError;
    const auto source =
        latest.input.kind == spectrum::InputKind::File           ? spectrum::AudioSource::File
        : latest.input.kind == spectrum::InputKind::SystemOutput ? spectrum::AudioSource::Output
        : latest.input.kind == spectrum::InputKind::Microphone   ? spectrum::AudioSource::Microphone
        : latest.input.kind == spectrum::InputKind::Mixed        ? spectrum::AudioSource::Mixed
                                                                 : spectrum::AudioSource::Stopped;
    state["source"] = int(source);
    state["name"] = QString::fromStdString(latest.input.name);
    state["generation"] = int(impl->sourceGeneration);
    state["streamId"] = qint64(latest.clock.streamId);
    state["deviceId"] = QString::fromStdWString(latest.input.deviceId);
    state["deviceSelection"] = impl->device->currentData().toString();
    state["inputDeviceSelection"] = impl->microphone->currentData().toString();
    state["inputControlsEnabled"] = impl->inputControls->isEnabled();
    state["position"] =
        latest.playback ? latest.playback->positionSeconds : latest.clock.timeSeconds;
    state["duration"] = latest.playback ? latest.playback->durationSeconds : 0;
    state["audioTime"] = latest.clock.timeSeconds;
    state["sampleRate"] = latest.input.format.sampleRate;
    state["channels"] = latest.input.format.channels;
    state["rmsDb"] = latest.level.rmsDbfs;
    state["inputState"] = int(latest.input.state);
    state["formatReady"] = latest.input.formatReady;
    state["paused"] = latest.playback && latest.playback->paused;
    state["targetConfigRevision"] = qint64(impl->configuration.targetRevision);
    state["appliedConfigRevision"] = impl->configuration.applied
                                         ? QJsonValue(qint64(impl->configuration.applied->revision))
                                         : QJsonValue();
    state["frameConfigRevision"] = qint64(latest.config.revision);
    state["configurationState"] = int(impl->configuration.state);
    state["configurationText"] = impl->configurationLabel->text();
    state["audible"] = impl->audible->isChecked();
    state["deviceControlsEnabled"] = impl->deviceControls->isEnabled();
    const auto &config = impl->configuration.applied ? impl->configuration.applied->spectrum
                                                     : impl->configuration.target;
    QJsonObject parameters;
    parameters["bandCount"] = config.bandCount;
    parameters["lowFrequency"] = config.lowFrequency;
    parameters["highFrequency"] = config.highFrequency;
    parameters["bandwidthOffset"] = config.bandwidthOffset;
    parameters["peakWidth"] = config.peakWidth;
    parameters["contrast"] = config.contrast;
    parameters["valleyFloor"] = config.valleyFloor;
    parameters["toneWeight"] = config.toneWeight;
    parameters["gainDb"] = config.gainDb;
    parameters["adapt"] = config.adapt;
    state["parameters"] = parameters;
    state["processingMilliseconds"] = frame.processingMilliseconds;
    state["refreshIntervalMs"] = impl->timer.interval();
    const auto &rhythm = latest.rhythm;
    QJsonObject rhythmState;
    rhythmState["samples"] = qint64(latest.clock.positionSamples);
    rhythmState["audioTime"] = latest.clock.timeSeconds;
    rhythmState["featureTime"] = rhythm.featureTime;
    rhythmState["sampleRate"] = latest.clock.sampleRate;
    rhythmState["rmsDb"] = latest.level.rmsDbfs;
    rhythmState["onsetStrength"] = rhythm.onset.strength;
    rhythmState["accentStrength"] = rhythm.accent.strength;
    rhythmState["onsetCount"] = qint64(rhythm.onset.count);
    rhythmState["accentCount"] = qint64(rhythm.accent.count);
    rhythmState["beatCount"] = qint64(rhythm.beat.count);
    rhythmState["lastOnsetTime"] =
        rhythm.onset.latest ? rhythm.onset.latest->clock.timeSeconds : -1;
    rhythmState["lastAccentTime"] =
        rhythm.accent.latest ? rhythm.accent.latest->clock.timeSeconds : -1;
    rhythmState["lastBeatTime"] = rhythm.beat.latest ? rhythm.beat.latest->clock.timeSeconds : -1;
    rhythmState["tempoBpm"] = rhythm.beat.estimate ? rhythm.beat.estimate->bpm : 0;
    rhythmState["beatPhase"] = rhythm.beat.estimate ? rhythm.beat.estimate->phase : 0;
    rhythmState["confidence"] = rhythm.beat.confidence;
    rhythmState["beatState"] = int(rhythm.beat.state);
    QJsonArray energy;
    for (double value :
         {rhythm.energy.bassPower, rhythm.energy.midPower, rhythm.energy.treblePower})
        energy.append(value);
    rhythmState["bandPower"] = energy;
    state["rhythm"] = rhythmState;
    state["nowPlaying"] = impl->nowPlaying->snapshot();
    state["stems"] = impl->stems->snapshot();
    QJsonArray heights;
    for (double value : frame.heights)
        heights.append(value);
    state["heights"] = heights;
    QJsonArray devices;
    for (int i = 0; i < impl->device->count(); ++i) {
        QJsonObject device;
        device["id"] = impl->device->itemData(i).toString();
        device["name"] = impl->device->itemText(i);
        devices.append(device);
    }
    state["devices"] = devices;
    QJsonArray inputDevices;
    for (int i = 0; i < impl->microphone->count(); ++i) {
        QJsonObject device;
        device["id"] = impl->microphone->itemData(i).toString();
        device["name"] = impl->microphone->itemText(i);
        inputDevices.append(device);
    }
    state["inputDevices"] = inputDevices;
    QFile file(path + ".json");
    if (!file.open(QIODevice::WriteOnly))
        return false;
    return file.write(QJsonDocument(state).toJson()) >= 0;
}
