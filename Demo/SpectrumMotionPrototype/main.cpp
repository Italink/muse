#include "AudioSession.h"
#include <QtWidgets>
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace {
const QColor Background("#0d1219"), Panel("#131c27"), Grid("#253242");
const QColor Ink("#e6edf6"), Muted("#8b9caf"), Accent("#71ddc6"), Warm("#e7b56f");
const std::array<QString, MotionVariantCount> Names{
    "修正频谱", "独立 attack / release", "恒速下落", "加速回落 + 记忆", "相邻峰传播", "共享重音 · 顺滑", "共享重音 · 轻微反弹"
};
const std::array<QString, MotionVariantCount> Notes{
    "共同基线 · 直接显示", "各频带独立起落", "借鉴 GLava · 下降限速", "借鉴 CAVA · 稳态增益已匹配", "在第 2 行上加入局部联动", "重音包络调制谱形", "与第 6 行使用同一目标值"
};

struct Trace {
    double time;
    std::array<double, MotionVariantCount> means;
    double accent;
};

class SpectrumView : public QWidget {
public:
    MotionFrame frame;
    std::deque<Trace> history;
    std::vector<int> rows{0, 1, 2, 3, 4, 5, 6};
    int focus = 5;
    bool lines = false;

    explicit SpectrumView(QWidget* parent = nullptr) : QWidget(parent)
    { setMinimumHeight(640); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }

    void accept(const MotionFrame& value)
    {
        if (value.audioTime < frame.audioTime) history.clear();
        if (value.samples != frame.samples || history.empty()) {
            history.push_back({value.audioTime, value.means, value.accent});
            while (history.size() > 1 && value.audioTime - history.front().time > 6) history.pop_front();
        }
        frame = value;
        update();
    }

    void setGroup(int group)
    {
        rows = group == 1 ? std::vector<int>{0, 1, 2, 3} : group == 2 ? std::vector<int>{1, 4, 5} :
            group == 3 ? std::vector<int>{5, 6} : std::vector<int>{0, 1, 2, 3, 4, 5, 6};
        if (std::find(rows.begin(), rows.end(), focus) == rows.end()) focus = rows.back();
        update();
    }

protected:
    double rowHeight() const { return (height() - 132.0) / rows.size(); }
    void mousePressEvent(QMouseEvent* event) override
    {
        const int row = int(event->position().y() / rowHeight());
        if (row >= 0 && row < int(rows.size())) { focus = rows[row]; update(); }
    }

    void paintEvent(QPaintEvent*) override
    {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), Background);
        const double label = 244, right = width() - 24.0, plotWidth = right - label;
        const double rh = rowHeight();
        for (int r = 0; r < int(rows.size()); ++r) {
            const int variant = rows[r];
            const double top = r * rh;
            const double bottom = top + rh - 12;
            const double maxHeight = rh - 24;
            p.fillRect(QRectF(0, top + 2, width(), rh - 4), variant == focus ? QColor("#172630") : Panel);
            if (variant == focus) p.fillRect(QRectF(0, top + 2, 3, rh - 4), Accent);
            p.setFont(QFont("Microsoft YaHei UI", 10, QFont::DemiBold));
            p.setPen(Ink);
            p.drawText(QRectF(16, top + 10, label - 24, 23), Qt::AlignVCenter, QString::number(variant + 1).rightJustified(2, '0') + "  " + Names[variant]);
            p.setFont(QFont("Microsoft YaHei UI", 8));
            p.setPen(Muted);
            p.drawText(QRectF(16, top + 35, label - 24, 20), Qt::AlignVCenter, Notes[variant]);
            p.drawText(QRectF(16, top + 55, label - 24, 17), Qt::AlignVCenter, QString("平均高度 %1").arg(frame.means[variant], 0, 'f', 3));
            for (double level : {0.0, 0.5, 1.0}) {
                p.setPen(QPen(Grid, 1, level == 0 ? Qt::SolidLine : Qt::DotLine));
                p.drawLine(QPointF(label, bottom - level * maxHeight), QPointF(right, bottom - level * maxHeight));
            }
            const double slot = plotWidth / MotionBandCount;
            if (lines) {
                QPainterPath path;
                for (int i = 0; i < MotionBandCount; ++i) {
                    const QPointF point(label + (i + 0.5) * slot, bottom - frame.bars[variant][i] * maxHeight);
                    if (i == 0) path.moveTo(point); else path.lineTo(point);
                }
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(Accent, 2));
                p.drawPath(path);
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(Accent);
                for (int i = 0; i < MotionBandCount; ++i) {
                    const double h = frame.bars[variant][i] * maxHeight;
                    if (h > 0.3) p.drawRoundedRect(QRectF(label + i * slot + 1, bottom - h, std::max(1.0, slot - 3), h), 1.5, 1.5);
                }
            }
        }
        const double axisTop = rh * rows.size();
        p.setFont(QFont("Microsoft YaHei UI", 8));
        p.setPen(Muted);
        p.drawText(QRectF(16, axisTop, label - 24, 20), Qt::AlignVCenter, "点击一行查看运动曲线");
        for (int freq : {40, 125, 500, 2000, 8000, 16000}) {
            const double x = label + std::log(double(freq) / 40) / std::log(400.0) * plotWidth;
            const QString text = freq < 1000 ? QString::number(freq) : QString::number(freq / 1000.0, 'g', 2) + "k";
            p.drawText(QRectF(x - 24, axisTop, 48, 20), Qt::AlignCenter, text);
        }
        const QRectF trace(label, axisTop + 30, plotWidth, 80);
        p.fillRect(trace, Panel);
        p.setPen(Muted);
        p.drawText(QRectF(16, trace.top(), label - 24, 23), Qt::AlignVCenter, Names[focus]);
        p.setPen(Accent);
        p.drawText(QRectF(16, trace.top() + 24, label - 24, 20), Qt::AlignVCenter, "平均柱高");
        p.setPen(Warm);
        p.drawText(QRectF(16, trace.top() + 45, label - 24, 20), Qt::AlignVCenter, "共同重音包络 · 最近 6 秒");
        if (history.size() > 1) {
            const double now = history.back().time;
            for (int kind = 0; kind < 2; ++kind) {
                QPainterPath path;
                bool first = true;
                for (const auto& point : history) {
                    const double x = trace.right() - (now - point.time) / 6 * trace.width();
                    const double value = kind == 0 ? point.means[focus] : point.accent;
                    const QPointF position(x, trace.bottom() - value * (trace.height() - 5));
                    if (first) path.moveTo(position); else path.lineTo(position);
                    first = false;
                }
                p.setPen(QPen(kind == 0 ? Accent : Warm, kind == 0 ? 2 : 1.3));
                p.setBrush(Qt::NoBrush);
                p.drawPath(path);
            }
        }
    }
};

struct Dial {
    QSlider* slider = nullptr;
    QLabel* value = nullptr;
};

class PrototypeWindow : public QWidget {
public:
    AudioSession session;
    SpectrumView* view;
    QComboBox *source, *fft, *accentMode, *group, *drawing;
    QCheckBox *audible, *loop, *adapt, *freeze;
    QDoubleSpinBox *begin, *end, *gain;
    QLabel *statusLabel, *metricsLabel;
    QPushButton* play;
    Dial attack, release, coupling, rebound, sensitivity;
    QTimer timer;
    QString filePath;
    bool updating = false;
    bool offline = false;
    MotionStatus latest;

    PrototypeWindow()
    {
        setWindowTitle("Spectrum Motion · Qt Prototype");
        resize(1360, 1040);
        setMinimumSize(1040, 680);
        if (QGuiApplication::platformName() != "offscreen") {
            const auto available = QGuiApplication::primaryScreen()->availableGeometry();
            resize(std::min(1360, available.width() - 40), std::min(1040, available.height() - 70));
        }
        auto* layout = new QVBoxLayout(this);
        layout->setContentsMargins(20, 14, 20, 12);
        layout->setSpacing(8);
        auto* title = new QLabel("音乐频谱 · 运动实验  <span style='font-size:11px;color:#8b9caf'>PROTOTYPE</span>");
        title->setStyleSheet("font-size:22px;font-weight:600;");
        layout->addWidget(title);
        auto* intro = new QLabel("同一音源，逐项比较柱体起落、频带联动与轻微反弹。合成信号用于诊断；真实音乐请打开文件或选择系统声音。");
        intro->setStyleSheet("color:#8b9caf;");
        layout->addWidget(intro);

        auto* input = new QHBoxLayout;
        source = new QComboBox;
        source->addItem("合成 · 密集鼓点", int(MotionSource::Demo));
        source->addItem("合成 · 鼓与弦音", int(MotionSource::Rock));
        source->addItem("合成 · 稀疏旋律", int(MotionSource::Sparse));
        source->addItem("诊断 · 单次鼓击", int(MotionSource::Hit));
        source->addItem("诊断 · 持续 440 Hz", int(MotionSource::Tone));
        source->addItem("诊断 · 静音", int(MotionSource::Silence));
        source->addItem("系统声音 · 默认输出设备", int(MotionSource::System));
        input->addWidget(new QLabel("音源")); input->addWidget(source, 1);
        auto* open = new QPushButton("打开音乐…"); input->addWidget(open);
        play = new QPushButton("暂停"); input->addWidget(play);
        auto* replay = new QPushButton("重播 / 重连"); input->addWidget(replay);
        freeze = new QCheckBox("冻结画面"); input->addWidget(freeze);
        audible = new QCheckBox("播放声音"); input->addWidget(audible);
        loop = new QCheckBox("循环片段"); loop->setChecked(true); input->addWidget(loop);
        layout->addLayout(input);

        auto* options = new QHBoxLayout;
        begin = new QDoubleSpinBox; begin->setRange(0, 600); begin->setDecimals(2); begin->setSuffix(" s");
        end = new QDoubleSpinBox; end->setRange(0, 600); end->setDecimals(2); end->setSuffix(" s"); end->setSpecialValueText("末尾");
        options->addWidget(new QLabel("片段")); options->addWidget(begin); options->addWidget(new QLabel("至")); options->addWidget(end);
        gain = new QDoubleSpinBox; gain->setRange(-24, 24); gain->setSingleStep(3); gain->setSuffix(" dB");
        options->addWidget(new QLabel("显示增益")); options->addWidget(gain);
        adapt = new QCheckBox("电平适应"); adapt->setChecked(true); options->addWidget(adapt);
        fft = new QComboBox; for (int n : {1024, 2048, 4096}) fft->addItem(QString::number(n), n); fft->setCurrentIndex(1);
        options->addWidget(new QLabel("FFT")); options->addWidget(fft);
        drawing = new QComboBox; drawing->addItems({"柱体", "谱线"}); options->addWidget(drawing);
        group = new QComboBox; group->addItems({"全部 7 种", "时间响应", "柱间联动", "顺滑 / 反弹"}); options->addWidget(group);
        options->addStretch();
        layout->addLayout(options);

        auto* dials = new QHBoxLayout;
        addDial(dials, "起跳", 1, 40, 8, attack);
        addDial(dials, "回落基准", 50, 600, 180, release);
        addDial(dials, "联动", 0, 100, 65, coupling);
        addDial(dials, "反弹", 0, 24, 12, rebound);
        layout->addLayout(dials);

        auto* extras = new QHBoxLayout;
        accentMode = new QComboBox; accentMode->addItems({"相对能量 / 上升", "正向谱变化", "综合重音"}); accentMode->setCurrentIndex(2);
        extras->addWidget(new QLabel("重音控制")); extras->addWidget(accentMode);
        addDial(extras, "灵敏度", 40, 220, 100, sensitivity);
        auto* reset = new QPushButton("恢复参数"); extras->addWidget(reset);
        auto* save = new QPushButton("保存截图…"); extras->addWidget(save);
        layout->addLayout(extras);
        statusLabel = new QLabel("准备音频…"); statusLabel->setTextFormat(Qt::PlainText); statusLabel->setStyleSheet("color:#b7c8da;");
        layout->addWidget(statusLabel);
        metricsLabel = new QLabel; metricsLabel->setStyleSheet("color:#8b9caf;font-size:11px;"); layout->addWidget(metricsLabel);
        view = new SpectrumView;
        auto* scroll = new QScrollArea;
        scroll->setWidget(view);
        scroll->setWidgetResizable(true);
        scroll->setMinimumHeight(260);
        scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        scroll->setFrameShape(QFrame::NoFrame);
        layout->addWidget(scroll, 1);
        auto* footer = new QLabel("第 2 / 5 行比较局部联动；第 6 / 7 行比较同一目标的回落。各回落基准含义不同，候选机制均为独立实验实现。");
        footer->setStyleSheet("color:#8b9caf;font-size:11px;"); layout->addWidget(footer);

        release.slider->setToolTip("指数回落的时间常数；恒速下落的全高时间；加速回落的峰值落地时间。相同数值不等于相同曲线。");
        freeze->setToolTip("只冻结显示，音频与分析继续运行。");
        gain->setToolTip("共同显示标度；不改变播放音量或重音检测输入。");
        audible->setToolTip("播放文件或合成音频；系统声音模式只采集已有声音。");
        metricsLabel->setToolTip("窗跨度是采样覆盖时间，不是端到端延迟。");
        connect(source, &QComboBox::currentIndexChanged, this, [this] {
            if (updating) return;
            begin->setValue(0); end->setValue(0);
            selectPlayback();
        });
        connect(open, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(this, "打开音乐片段", {}, "音频 (*.wav *.mp3 *.flac *.m4a *.aac *.wma);;所有文件 (*)");
            if (!path.isEmpty()) openFile(path);
        });
        connect(play, &QPushButton::clicked, this, [this] {
            if (latest.ended) session.restart(); else session.setPaused(!latest.paused);
        });
        connect(replay, &QPushButton::clicked, this, [this] { freeze->setChecked(false); session.restart(); });
        for (auto* box : {audible, loop}) connect(box, &QCheckBox::toggled, this, [this] { selectPlayback(); });
        for (auto* spin : {begin, end}) connect(spin, &QDoubleSpinBox::editingFinished, this, [this] { selectPlayback(); });
        for (auto* dial : {&attack, &release, &coupling, &rebound, &sensitivity})
            connect(dial->slider, &QSlider::valueChanged, this, [this] { applyControls(); });
        connect(gain, &QDoubleSpinBox::valueChanged, this, [this] { applyControls(); });
        connect(adapt, &QCheckBox::toggled, this, [this] { applyControls(); });
        for (auto* combo : {fft, accentMode}) connect(combo, &QComboBox::currentIndexChanged, this, [this] { applyControls(); });
        connect(group, &QComboBox::currentIndexChanged, view, [this](int i) { view->setGroup(i); });
        connect(drawing, &QComboBox::currentIndexChanged, view, [this](int i) { view->lines = i == 1; view->update(); });
        connect(reset, &QPushButton::clicked, this, [this] {
            updating = true;
            attack.slider->setValue(8); release.slider->setValue(180); coupling.slider->setValue(65);
            rebound.slider->setValue(12); sensitivity.slider->setValue(100); gain->setValue(0);
            adapt->setChecked(true); fft->setCurrentIndex(1); accentMode->setCurrentIndex(2);
            updating = false;
            applyControls();
            session.restart();
        });
        connect(save, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getSaveFileName(this, "保存对比截图", "spectrum-motion.png", "PNG (*.png)");
            if (!path.isEmpty()) { grab().save(path); writeState(path + ".json"); }
        });
        connect(&timer, &QTimer::timeout, this, [this] { refresh(); });
        timer.start(16);
        applyControls();
    }

    static void addDial(QHBoxLayout* layout, const QString& text, int low, int high, int initial, Dial& dial)
    {
        layout->addWidget(new QLabel(text));
        dial.slider = new QSlider(Qt::Horizontal); dial.slider->setRange(low, high); dial.slider->setValue(initial);
        dial.slider->setMinimumWidth(80); layout->addWidget(dial.slider, 1);
        dial.value = new QLabel; dial.value->setMinimumWidth(44); layout->addWidget(dial.value);
    }

    MotionControls values() const
    {
        MotionControls c;
        c.attackMs = attack.slider->value(); c.releaseMs = release.slider->value();
        c.coupling = coupling.slider->value() / 100.0; c.rebound = rebound.slider->value() / 100.0;
        c.sensitivity = sensitivity.slider->value() / 100.0; c.gainDb = gain->value();
        c.adapt = adapt->isChecked(); c.fftSize = fft->currentData().toInt(); c.accentMode = accentMode->currentIndex();
        return c;
    }

    void applyControls()
    {
        if (updating) return;
        attack.value->setText(QString::number(attack.slider->value()) + " ms");
        release.value->setText(QString::number(release.slider->value()) + " ms");
        coupling.value->setText(QString::number(coupling.slider->value()) + "%");
        rebound.value->setText(QString::number(rebound.slider->value()) + "%");
        sensitivity.value->setText(QString::number(sensitivity.slider->value()) + "%");
        session.setControls(values());
    }

    void selectPlayback()
    {
        if (updating) return;
        MotionPlayback p;
        p.source = MotionSource(source->currentData().toInt()); p.path = filePath.toStdWString();
        p.begin = begin->value(); p.end = end->value(); p.audible = audible->isChecked(); p.loop = loop->isChecked();
        const bool system = p.source == MotionSource::System;
        play->setEnabled(!system); audible->setEnabled(!system); loop->setEnabled(!system);
        begin->setEnabled(!system); end->setEnabled(!system);
        freeze->setChecked(false);
        session.setPlayback(p);
    }

    void openFile(const QString& path)
    {
        updating = true;
        filePath = path;
        int item = source->findData(int(MotionSource::File));
        if (item < 0) { source->addItem("文件 · " + QFileInfo(path).fileName(), int(MotionSource::File)); item = source->count() - 1; }
        else source->setItemText(item, "文件 · " + QFileInfo(path).fileName());
        source->setCurrentIndex(item); audible->setChecked(true); begin->setValue(0); end->setValue(0);
        updating = false;
        selectPlayback();
    }

    void refresh()
    {
        if (offline) return;
        const auto value = session.snapshot();
        if (value.generation != latest.generation || value.frame.audioTime < latest.frame.audioTime) view->history.clear();
        latest = value;
        if (!freeze->isChecked()) view->accept(latest.frame);
        const QString name = QString::fromStdString(latest.name);
        statusLabel->setToolTip(name);
        statusLabel->setText(latest.error.empty() ?
            QString("%1  ·  %2%3  ·  %4 s%5").arg(source->currentText(),
                latest.source == MotionSource::File ? QFileInfo(name).fileName() : name,
                latest.ready ? "" : "  加载中…").arg(latest.position, 0, 'f', 2)
                .arg(latest.duration > 0 ? QString(" / %1 s").arg(latest.duration, 0, 'f', 2) : "") :
            "音频状态：" + QString::fromStdString(latest.error));
        statusLabel->setStyleSheet(latest.error.empty() ? "color:#b7c8da;" : "color:#f49b91;");
        play->setText(latest.paused || latest.ended ? "播放" : "暂停");
        updateMetrics(view->frame);
    }

    void updateMetrics(const MotionFrame& f)
    {
        metricsLabel->setText(QString("%1 Hz  ·  %2 点 / 窗跨度 %3 ms  ·  hop %4 ms  ·  48 个 log 频带  ·  输入 %5 dBFS  ·  适应增益 %6 dB  ·  重音 %7 次")
            .arg(f.sampleRate).arg(f.fftSize).arg(f.fftSize * 1000.0 / f.sampleRate, 0, 'f', 1)
            .arg(MotionHop * 1000.0 / f.sampleRate, 0, 'f', 1).arg(f.rmsDb, 0, 'f', 1)
            .arg(f.autoGainDb, 0, 'f', 1).arg(f.accents));
    }

    void writeState(const QString& path) const
    {
        const auto& f = view->frame;
        QJsonObject root;
        root["source"] = source->currentText(); root["error"] = QString::fromStdString(latest.error);
        root["audioTime"] = f.audioTime; root["sampleRate"] = f.sampleRate; root["fftSize"] = f.fftSize;
        root["rmsDb"] = f.rmsDb; root["autoGainDb"] = f.autoGainDb; root["accent"] = f.accent;
        root["accentCount"] = double(f.accents); root["position"] = latest.position; root["duration"] = latest.duration;
        QJsonObject c;
        const auto settings = values();
        c["attackMs"] = settings.attackMs; c["releaseMs"] = settings.releaseMs; c["coupling"] = settings.coupling;
        c["rebound"] = settings.rebound; c["gainDb"] = settings.gainDb; c["adapt"] = settings.adapt; c["accentMode"] = settings.accentMode;
        root["controls"] = c;
        root["frozen"] = freeze->isChecked();
        QJsonArray rows;
        for (int row = 0; row < MotionVariantCount; ++row) {
            QJsonObject item; item["name"] = Names[row]; item["mean"] = f.means[row];
            QJsonArray bars; for (double x : f.bars[row]) bars.append(x); item["bars"] = bars; rows.append(item);
        }
        root["rows"] = rows;
        QJsonArray traces;
        for (const auto& point : view->history) {
            QJsonObject item; item["time"] = point.time; item["accent"] = point.accent;
            QJsonArray means; for (double x : point.means) means.append(x); item["means"] = means; traces.append(item);
        }
        root["history"] = traces;
        QFile output(path);
        if (output.open(QIODevice::WriteOnly)) output.write(QJsonDocument(root).toJson());
    }
};

MotionSource sourceFromName(const QString& name)
{
    if (name == "rock") return MotionSource::Rock;
    if (name == "sparse") return MotionSource::Sparse;
    if (name == "hit") return MotionSource::Hit;
    if (name == "tone") return MotionSource::Tone;
    if (name == "silence") return MotionSource::Silence;
    if (name == "system") return MotionSource::System;
    return MotionSource::Demo;
}
}

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("SpectrumMotionPrototype");
    const QString fonts = qEnvironmentVariable("WINDIR", "C:/Windows") + "/Fonts/";
    QFontDatabase::addApplicationFont(fonts + "msyh.ttc");
    QFontDatabase::addApplicationFont(fonts + "msyhbd.ttc");
    QFontDatabase::addApplicationFont(fonts + "segoeui.ttf");
    app.setFont(QFont("Microsoft YaHei UI", 9));
    app.setStyleSheet("QWidget{background:#0d1219;color:#e6edf6;} QLabel{background:transparent;}"
        "QPushButton,QComboBox,QDoubleSpinBox{background:#1c2937;border:1px solid #334456;border-radius:4px;padding:5px;}"
        "QPushButton:hover{border-color:#71ddc6;} QPushButton:disabled{color:#596777;}"
        "QSlider::groove:horizontal{height:4px;background:#2b3d4e;border-radius:2px;}"
        "QSlider::handle:horizontal{width:12px;margin:-4px 0;background:#71ddc6;border-radius:6px;}"
        "QCheckBox::indicator{width:13px;height:13px;border:1px solid #52677d;border-radius:3px;}"
        "QCheckBox::indicator:checked{background:#71ddc6;border-color:#71ddc6;}");
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"source", "demo, rock, sparse, hit, tone, silence, system", "source", "demo"});
    parser.addOption({"file", "Audio file to open", "path"});
    parser.addOption({"silent", "Preview files without playback"});
    parser.addOption({"snapshot", "Save a live snapshot and state after 3 seconds", "path"});
    parser.addOption({"quit-after", "Close after a number of milliseconds", "ms"});
    parser.addOption({"offline-export", "Render synthetic audio without wall-clock waits", "path"});
    parser.addOption({"at", "Synthetic preview time in seconds", "seconds", "3"});
    parser.process(app);
    PrototypeWindow window;
    const auto selected = sourceFromName(parser.value("source"));
    window.source->setCurrentIndex(window.source->findData(int(selected)));
    if (parser.isSet("file")) window.openFile(parser.value("file"));
    if (parser.isSet("silent")) window.audible->setChecked(false);
    if (parser.isSet("offline-export")) {
        if (selected == MotionSource::System || parser.isSet("file")) return 2;
        window.offline = true;
        window.timer.stop();
        window.session.setPaused(true);
        MotionAnalyser analyser;
        analyser.setControls(window.values());
        const std::uint64_t count = std::uint64_t(std::clamp(parser.value("at").toDouble(), 0.1, 60.0) * 48000);
        std::array<float, MotionHop> block{};
        for (std::uint64_t i = 0; i < count;) {
            const auto length = std::min<std::uint64_t>(block.size(), count - i);
            for (std::uint64_t j = 0; j < length; ++j) block[j] = motionSample(selected, i + j, 48000);
            analyser.push(block.data(), std::size_t(length), 1);
            window.view->accept(analyser.frame());
            i += length;
        }
        window.latest.frame = analyser.frame();
        window.latest.position = analyser.frame().audioTime;
        window.statusLabel->setText(window.source->currentText() + "  ·  确定性合成预览");
        window.updateMetrics(analyser.frame());
        window.show();
        app.processEvents();
        const auto path = parser.value("offline-export");
        if (!window.grab().save(path)) return 3;
        window.writeState(path + ".json");
        return 0;
    }
    window.show();
    if (parser.isSet("snapshot")) {
        const QString path = parser.value("snapshot");
        QTimer::singleShot(3000, &window, [&window, path] { window.grab().save(path); window.writeState(path + ".json"); });
    }
    if (parser.isSet("quit-after")) QTimer::singleShot(std::max(100, parser.value("quit-after").toInt()), &app, &QApplication::quit);
    const int result = app.exec();
    return window.latest.error.empty() ? result : 2;
}
