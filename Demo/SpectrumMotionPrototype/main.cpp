#include "AudioSession.h"
#include <QtWidgets>
#include <QStandardPaths>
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
const std::array<QString, MotionVariantCount> ShapeNames{
    "修正频谱 · dB", "频谱 · 线性幅度", "频谱 · 线性功率", "幅度 + 邻频平均", "幅度 + 保峰包络", "宽峰 + 峰谷整形", "宽峰 + 重音增益"
};
const std::array<QString, MotionVariantCount> ShapeNotes{
    "同一满高参考 · 弱成分更显眼", "幅值直接映射 · 强弱差别", "同一满高参考 · 更强调强峰", "第 2 行的 Gaussian 加权平均", "第 2 行的 Gaussian 最大包络", "第 5 行加阈值与幂映射", "第 6 行乘共同重音尺度 · 候选"
};
const std::array<QString, MotionVariantCount> RhythmNames{
    "频谱跟随", "局部重音 · 短促冲击", "上一版 · 局部弹性", "共同重音 · 弹性跟随", "共同重音 · 冲击弹性", "快起跳 · 慢谱形对照", "连续重音 · 保留幅度", "快起跳 · 快谱形",
    "长窗 · 功率谱形", "双时标 · 瞬态接管", "双时标 · 窄空间核", "双时标 · 带内峰值", "谱变化 · 同一谱形", "共同动作 · 原幅度",
    "局部活动 · 原回落", "局部活动 · 短回落", "局部谱体 · 连续对照",
    "音调谱 · 固定窗", "音调谱 · 频带变窗", "变窗 · 原生响应", "变窗 · 重叠覆盖", "连续滤波器 · 原生响应"
};
const std::array<QString, MotionVariantCount> RhythmNotes{
    "持续能量直接驱动 · 共同谱形基线", "独立频段触发 · 密集事件更快收落", "局部谱幅构造目标 · 保留作对照", "相对谱形 × 共同动作尺度", "同一共同事件 · 直接激励速度", "同一谱形 · 起跳与回落分开", "取消逐帧归一化 · 连续响度调制", "谱形 attack 从 35 ms 改为 6 ms",
    "8192 Hann · 同一频带功率积分", "长窗细节 · 短窗接管上升", "只缩小空间传播核宽", "同一窄核 · 带内峰值聚合", "补充等响度换音的谱变化驱动", "第六轮全局 novelty · 弹性动作",
    "逐频带背景差 · 保留 160 ms 回落", "相同局部活动 · 回落改为 103 ms", "同一原幅度谱形 · 不乘共同动作",
    "Goertzel · 统一观察窗 · 原平滑", "同一音调谱 · 按带宽选择窗长", "保留原生变窗快照作参考",
    "已确认主方案 · 最短观察窗为两个 hop", "两级复数谐振器 · 对齐覆盖窗中心时标"
};
const auto& rowNames(const MotionFrame& f) { return f.rhythmStudy ? RhythmNames : f.shapeStudy ? ShapeNames : Names; }
const auto& rowNotes(const MotionFrame& f) { return f.rhythmStudy ? RhythmNotes : f.shapeStudy ? ShapeNotes : Notes; }

struct Trace {
    double time;
    std::array<double, MotionVariantCount> means;
    double accent;
    double commonAccent;
    double continuousLevel;
    double unifiedMotion;
    double localActivityRatio;
};

class SpectrumView : public QWidget {
public:
    MotionFrame frame;
    std::deque<Trace> history;
    std::vector<int> rows{0, 1, 2, 3, 4, 5, 6};
    int focus = 1;
    bool lines = false;

    explicit SpectrumView(QWidget* parent = nullptr) : QWidget(parent)
    { setMinimumHeight(640); setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding); }

    void accept(const MotionFrame& value)
    {
        if (value.audioTime < frame.audioTime) history.clear();
        if (value.samples != frame.samples || history.empty()) {
            history.push_back({value.audioTime, value.means, value.accent, value.commonAccent, value.continuousLevel, value.unifiedMotion, value.localActivityRatio});
            while (history.size() > 1 && value.audioTime - history.front().time > 6) history.pop_front();
        }
        frame = value;
        update();
    }

    void setGroup(int group, bool shape, bool rhythm)
    {
        if (rhythm) rows = group == 1 ? std::vector<int>{20, 19, 21} : group == 2 ? std::vector<int>{13, 15, 19} :
            group == 3 ? std::vector<int>{13, 14, 15} : group == 4 ? std::vector<int>{17, 18, 19} :
            group == 5 ? std::vector<int>{16, 17, 18} : group == 6 ? std::vector<int>{16, 14, 15} :
            group == 7 ? std::vector<int>{7, 12, 13} : group == 8 ? std::vector<int>{6, 8, 9} :
            group == 9 ? std::vector<int>{9, 10, 11} : group == 10 ? std::vector<int>{4, 7, 6} :
            group == 11 ? std::vector<int>{4, 5, 7} : std::vector<int>{20};
        else if (shape) rows = group == 1 ? std::vector<int>{0, 1, 2} : group == 2 ? std::vector<int>{1, 3, 4} :
            group == 3 ? std::vector<int>{4, 5} : group == 4 ? std::vector<int>{5, 6} : std::vector<int>{0, 1, 2, 3, 4, 5, 6};
        else rows = group == 1 ? std::vector<int>{0, 1, 2, 3} : group == 2 ? std::vector<int>{1, 4, 5} :
            group == 3 ? std::vector<int>{5, 6} : std::vector<int>{0, 1, 2, 3, 4, 5, 6};
        if (std::find(rows.begin(), rows.end(), focus) == rows.end()) focus = rhythm && group == 0 ? rows.front() : rows.back();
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
            p.drawText(QRectF(16, top + 10, label - 24, 23), Qt::AlignVCenter, QString::number(variant + 1).rightJustified(2, '0') + "  " + rowNames(frame)[variant]);
            p.setFont(QFont("Microsoft YaHei UI", 8));
            p.setPen(Muted);
            p.drawText(QRectF(16, top + 35, label - 24, 20), Qt::AlignVCenter, rowNotes(frame)[variant]);
            p.drawText(QRectF(16, top + 55, label - 24, 17), Qt::AlignVCenter, frame.shapeStudy ?
                QString("峰高 %1 · 截顶 %2%").arg(frame.maxima[variant], 0, 'f', 2).arg(frame.clipped[variant] * 100, 0, 'f', 1) :
                QString("平均高度 %1").arg(frame.means[variant], 0, 'f', 3));
            for (double level : {0.0, 0.5, 1.0}) {
                p.setPen(QPen(Grid, 1, level == 0 ? Qt::SolidLine : Qt::DotLine));
                p.drawLine(QPointF(label, bottom - level * maxHeight), QPointF(right, bottom - level * maxHeight));
            }
            const double slot = plotWidth / frame.bandCount;
            if (lines) {
                QPainterPath path;
                for (int i = 0; i < frame.bandCount; ++i) {
                    const QPointF point(label + (i + 0.5) * slot, bottom - frame.bars[variant][i] * maxHeight);
                    if (i == 0) path.moveTo(point); else path.lineTo(point);
                }
                p.setBrush(Qt::NoBrush);
                p.setPen(QPen(Accent, 2));
                p.drawPath(path);
            } else {
                p.setPen(Qt::NoPen);
                p.setBrush(Accent);
                for (int i = 0; i < frame.bandCount; ++i) {
                    const double h = frame.bars[variant][i] * maxHeight;
                    if (h > 0.3) p.drawRoundedRect(QRectF(label + (i + 0.22) * slot, bottom - h, std::max(1.0, slot * 0.56), h), 0.7, 0.7);
                }
            }
        }
        const double axisTop = rh * rows.size();
        p.setFont(QFont("Microsoft YaHei UI", 8));
        p.setPen(Muted);
        p.drawText(QRectF(16, axisTop, label - 24, 20), Qt::AlignVCenter, "点击一行查看运动曲线");
        double lastLabel = -1000;
        for (int freq : {20, 40, 125, 250, 500, 1000, 1500, 1900, 4000, 8000, 16000}) {
            if (freq < frame.lowFrequency || freq > frame.highFrequency) continue;
            if (!frame.logFrequency && frame.highFrequency > 4000 && freq < 1000 && freq != int(frame.lowFrequency)) continue;
            if (frame.logFrequency && (freq == 1500 || freq == 1900 || freq == 1000)) continue;
            const double position = frame.logFrequency ? std::log(freq / frame.lowFrequency) / std::log(frame.highFrequency / frame.lowFrequency) :
                (freq - frame.lowFrequency) / (frame.highFrequency - frame.lowFrequency);
            const double x = label + position * plotWidth;
            if (x - lastLabel < 65) continue;
            lastLabel = x;
            const QString text = freq < 1000 ? QString::number(freq) : QString::number(freq / 1000.0, 'g', 2) + "k";
            p.drawText(QRectF(x - 24, axisTop, 48, 20), Qt::AlignCenter, text);
        }
        const QRectF trace(label, axisTop + 30, plotWidth, 80);
        p.fillRect(trace, Panel);
        p.setPen(Muted);
        p.drawText(QRectF(16, trace.top(), label - 24, 23), Qt::AlignVCenter, rowNames(frame)[focus]);
        p.setPen(Accent);
        p.drawText(QRectF(16, trace.top() + 24, label - 24, 20), Qt::AlignVCenter, "平均柱高");
        p.setPen(Warm);
        p.drawText(QRectF(16, trace.top() + 45, label - 24, 20), Qt::AlignVCenter,
            frame.rhythmStudy ? focus >= 14 ? focus >= 16 ? "局部活动比 · 仅参考" : "局部活动比 · 最近 6 秒" : focus >= 12 ? "谱变化动作 · 最近 6 秒" : (focus == 6 || (focus >= 8 && focus <= 11)) ? "连续响度包络 · 最近 6 秒" : focus >= 3 ? "共同重音包络 · 最近 6 秒" : "最强局部重音 · 最近 6 秒" : frame.shapeStudy ? "重音包络 · 仅第 7 行驱动" : "共同重音包络 · 最近 6 秒");
        if (history.size() > 1) {
            const double now = history.back().time;
            for (int kind = 0; kind < 2; ++kind) {
                QPainterPath path;
                bool first = true;
                for (const auto& point : history) {
                    const double x = trace.right() - (now - point.time) / 6 * trace.width();
                    const double value = kind == 0 ? point.means[focus] : frame.rhythmStudy && focus >= 14 ? point.localActivityRatio : frame.rhythmStudy && focus >= 12 ? std::max(0.0, point.unifiedMotion) : frame.rhythmStudy && (focus == 6 || (focus >= 8 && focus <= 11)) ? point.continuousLevel : frame.rhythmStudy && focus >= 3 ? point.commonAccent : point.accent;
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
    QWidget* container = nullptr;
    QLabel* title = nullptr;
    QSlider* slider = nullptr;
    QLabel* value = nullptr;
};

class PrototypeWindow : public QWidget {
public:
    AudioSession session;
    SpectrumView* view;
    QComboBox *source, *fft, *accentMode, *group, *drawing, *study, *spacing, *bands, *outputDevice;
    QCheckBox *audible, *loop, *adapt, *freeze;
    QDoubleSpinBox *begin, *end, *gain, *lowFrequency, *highFrequency, *peakWidth, *contrast, *valleyFloor;
    QLabel *statusLabel, *metricsLabel, *footer, *accentLabel, *captureHint;
    QWidget *shapeControls, *referencePanel, *captureControls;
    QPushButton* play;
    Dial attack, release, coupling, rebound, sensitivity;
    QTimer timer;
    QTimer deviceTimer;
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
        auto* intro = new QLabel("比较真实音乐的节奏动作：持续谱形、局部重音冲击与弹性回落。播放系统音乐或打开音频，观察重音起跳与间隙收落。");
        intro->setStyleSheet("color:#8b9caf;");
        layout->addWidget(intro);

        auto* input = new QHBoxLayout;
        source = new QComboBox;
        source->addItem("实时捕获 · 输出设备", int(MotionSource::System));
        source->addItem("诊断 · 多峰同击", int(MotionSource::Clusters));
        source->addItem("合成 · 密集鼓点", int(MotionSource::Demo));
        source->addItem("合成 · 鼓与弦音", int(MotionSource::Rock));
        source->addItem("合成 · 稀疏旋律", int(MotionSource::Sparse));
        source->addItem("诊断 · 单次鼓击", int(MotionSource::Hit));
        source->addItem("诊断 · 持续 440 Hz", int(MotionSource::Tone));
        source->addItem("诊断 · 静音", int(MotionSource::Silence));
        input->addWidget(new QLabel("音源")); input->addWidget(source, 1);
        auto* open = new QPushButton("打开音乐…"); input->addWidget(open);
        play = new QPushButton("暂停"); input->addWidget(play);
        auto* replay = new QPushButton("重播 / 重连"); input->addWidget(replay);
        freeze = new QCheckBox("冻结画面"); input->addWidget(freeze);
        audible = new QCheckBox("播放声音"); input->addWidget(audible);
        loop = new QCheckBox("循环片段"); loop->setChecked(true); input->addWidget(loop);
        layout->addLayout(input);

        captureControls = new QWidget;
        auto* captureLayout = new QHBoxLayout(captureControls); captureLayout->setContentsMargins(0, 0, 0, 0);
        outputDevice = new QComboBox;
        outputDevice->setObjectName("outputDevice");
        outputDevice->addItem("跟随系统默认", QString());
        outputDevice->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        outputDevice->setMinimumContentsLength(28);
        outputDevice->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        captureLayout->addWidget(new QLabel("捕获设备")); captureLayout->addWidget(outputDevice, 1);
        auto* refreshDevices = new QPushButton("刷新设备"); captureLayout->addWidget(refreshDevices);
        captureHint = new QLabel("读取所选设备正在播放的声音"); captureHint->setTextFormat(Qt::PlainText);
        captureHint->setStyleSheet("color:#8b9caf;"); captureLayout->addWidget(captureHint);
        layout->addWidget(captureControls);
        outputDevice->setToolTip("选择扬声器、耳机等输出设备；跟随系统默认会在默认输出切换后自动重连。");

        auto* options = new QHBoxLayout;
        study = new QComboBox; study->addItems({"节奏动作 · 当前迭代", "参数实验 · 幅度与峰形", "参数实验 · 时间与联动"});
        options->addWidget(new QLabel("实验")); options->addWidget(study);
        begin = new QDoubleSpinBox; begin->setRange(0, 600); begin->setDecimals(2); begin->setSuffix(" s");
        end = new QDoubleSpinBox; end->setRange(0, 600); end->setDecimals(2); end->setSuffix(" s"); end->setSpecialValueText("末尾");
        options->addWidget(new QLabel("片段")); options->addWidget(begin); options->addWidget(new QLabel("至")); options->addWidget(end);
        gain = new QDoubleSpinBox; gain->setRange(-24, 24); gain->setSingleStep(3); gain->setSuffix(" dB");
        options->addWidget(new QLabel("显示增益")); options->addWidget(gain);
        adapt = new QCheckBox("电平适应"); adapt->setChecked(true); options->addWidget(adapt);
        fft = new QComboBox; for (int n : {1024, 2048, 4096, 8192}) fft->addItem(QString::number(n), n); fft->setCurrentIndex(2);
        options->addWidget(new QLabel("FFT")); options->addWidget(fft);
        drawing = new QComboBox; drawing->addItems({"柱体", "谱线"}); options->addWidget(drawing);
        group = new QComboBox; options->addWidget(group);
        options->addStretch();
        layout->addLayout(options);

        shapeControls = new QWidget;
        auto* shaping = new QHBoxLayout(shapeControls); shaping->setContentsMargins(0, 0, 0, 0);
        lowFrequency = new QDoubleSpinBox; lowFrequency->setRange(1, 1000); lowFrequency->setValue(20); lowFrequency->setDecimals(0);
        highFrequency = new QDoubleSpinBox; highFrequency->setRange(100, 20000); highFrequency->setValue(1900); highFrequency->setDecimals(0);
        shaping->addWidget(new QLabel("频率 Hz")); shaping->addWidget(lowFrequency); shaping->addWidget(new QLabel("至")); shaping->addWidget(highFrequency);
        spacing = new QComboBox; spacing->addItems({"线性坐标", "log 坐标"}); shaping->addWidget(spacing);
        bands = new QComboBox; for (int n : {48, 64, 116, 160}) bands->addItem(QString::number(n), n); bands->setCurrentIndex(2);
        shaping->addWidget(new QLabel("柱数")); shaping->addWidget(bands);
        peakWidth = new QDoubleSpinBox; peakWidth->setRange(0.3, 12); peakWidth->setSingleStep(0.2); peakWidth->setValue(3.2);
        shaping->addWidget(new QLabel("峰宽 / 柱")); shaping->addWidget(peakWidth);
        contrast = new QDoubleSpinBox; contrast->setRange(0.5, 3); contrast->setSingleStep(0.1); contrast->setValue(1.3);
        shaping->addWidget(new QLabel("对比幂")); shaping->addWidget(contrast);
        valleyFloor = new QDoubleSpinBox; valleyFloor->setRange(0, 30); valleyFloor->setValue(2); valleyFloor->setSuffix("%");
        shaping->addWidget(new QLabel("谷底阈值")); shaping->addWidget(valleyFloor);
        auto* narrow = new QPushButton("窄频"); auto* wide = new QPushButton("宽频");
        shaping->addWidget(narrow); shaping->addWidget(wide); shaping->addStretch();
        layout->addWidget(shapeControls);

        auto* dials = new QHBoxLayout;
        addDial(dials, "起跳", 1, 40, 6, attack);
        addDial(dials, "回落基准", 50, 600, 110, release);
        addDial(dials, "联动", 0, 100, 65, coupling);
        addDial(dials, "反弹", 0, 24, 12, rebound);
        layout->addLayout(dials);

        auto* extras = new QHBoxLayout;
        accentMode = new QComboBox; accentMode->addItems({"相对能量 / 上升", "正向谱变化", "综合重音"}); accentMode->setCurrentIndex(2);
        accentLabel = new QLabel("重音控制"); extras->addWidget(accentLabel); extras->addWidget(accentMode);
        addDial(extras, "灵敏度", 40, 220, 100, sensitivity);
        auto* reset = new QPushButton("恢复参数"); extras->addWidget(reset);
        auto* save = new QPushButton("保存截图…"); extras->addWidget(save);
        layout->addLayout(extras);
        referencePanel = new QWidget;
        auto* referenceLayout = new QHBoxLayout(referencePanel); referenceLayout->setContentsMargins(0, 0, 0, 0);
        auto* referenceLabel = new QLabel("左上目标 · 静态参照\n原片 3 秒处，非同曲对照"); referenceLabel->setMinimumWidth(225);
        referenceLabel->setStyleSheet("color:#8b9caf;"); referenceLayout->addWidget(referenceLabel);
        const QImage reference(":/reference/ae-3s.png");
        auto* referenceImage = new QLabel;
        referenceImage->setPixmap(QPixmap::fromImage(reference.copy(65, 150, 500, 90)).scaledToHeight(66, Qt::SmoothTransformation));
        referenceLayout->addWidget(referenceImage);
        auto* referenceText = new QLabel("<a style='color:#71ddc6' href='https://www.bilibili.com/video/BV1nuUnBmEXx/'>原视频：归根兮羽落</a><br>关注局部峰顶、肩部与谷底。<br>本轮候选未宣称复现 AE 内部算法。");
        referenceText->setOpenExternalLinks(true); referenceLayout->addWidget(referenceText, 1);
        auto* hideReference = new QPushButton("收起参照"); referenceLayout->addWidget(hideReference);
        connect(hideReference, &QPushButton::clicked, referencePanel, &QWidget::hide);
        layout->addWidget(referencePanel);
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
        footer = new QLabel;
        footer->setStyleSheet("color:#8b9caf;font-size:11px;"); layout->addWidget(footer);

        release.slider->setToolTip("指数回落的时间常数；恒速下落的全高时间；加速回落的峰值落地时间。相同数值不等于相同曲线。");
        freeze->setToolTip("只冻结显示，音频与分析继续运行；修改分析参数后恢复实时画面。");
        gain->setToolTip("共同显示标度；不改变播放音量或重音检测输入。");
        audible->setToolTip("播放文件或合成音频；系统声音模式只采集已有声音。");
        metricsLabel->setToolTip("窗跨度是采样覆盖时间，不是端到端延迟。");
        peakWidth->setToolTip("Gaussian 核的标准差，单位为显示柱。第 4 行做归一加权平均，第 5 行做保峰最大包络。");
        contrast->setToolTip("第 6/7 行的幂映射；大于 1 会压低肩部与谷底，突出峰顶。");
        connect(study, &QComboBox::currentIndexChanged, this, [this] { setStudy(); });
        connect(narrow, &QPushButton::clicked, this, [this] { setRange(20, 1900); });
        connect(wide, &QPushButton::clicked, this, [this] { setRange(20, 16000); });
        connect(source, &QComboBox::currentIndexChanged, this, [this] {
            if (updating) return;
            begin->setValue(0); end->setValue(0);
            selectPlayback();
        });
        connect(open, &QPushButton::clicked, this, [this] {
            const QString path = QFileDialog::getOpenFileName(this, "打开音乐片段", QStandardPaths::writableLocation(QStandardPaths::MusicLocation), "音频 (*.ogg *.oga *.wav *.mp3 *.flac *.m4a *.aac *.wma);;所有文件 (*)");
            if (!path.isEmpty()) openFile(path);
        });
        connect(outputDevice, &QComboBox::currentIndexChanged, this, [this] {
            outputDevice->setToolTip(outputDevice->currentText());
            selectPlayback();
        });
        connect(refreshDevices, &QPushButton::clicked, this, [this] { refreshOutputDevices(); });
        connect(&deviceTimer, &QTimer::timeout, this, [this] {
            if (!offline && source->currentData().toInt() == int(MotionSource::System) && !outputDevice->view()->isVisible())
                refreshOutputDevices();
        });
        refreshOutputDevices();
        deviceTimer.start(2000);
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
        for (auto* combo : {spacing, bands}) connect(combo, &QComboBox::currentIndexChanged, this, [this] { applyControls(); });
        connect(lowFrequency, &QDoubleSpinBox::valueChanged, this, [this] {
            highFrequency->setMinimum(lowFrequency->value() + 1);
            applyControls();
        });
        for (auto* spin : {highFrequency, peakWidth, contrast, valleyFloor})
            connect(spin, &QDoubleSpinBox::valueChanged, this, [this] { applyControls(); });
        connect(group, &QComboBox::currentIndexChanged, view, [this](int i) { view->setGroup(i, study->currentIndex() != 2, study->currentIndex() == 0); });
        connect(drawing, &QComboBox::currentIndexChanged, view, [this](int i) { view->lines = i == 1; view->update(); });
        connect(reset, &QPushButton::clicked, this, [this] {
            updating = true;
            const bool rhythm = study->currentIndex() == 0;
            const bool shape = study->currentIndex() != 2;
            attack.slider->setValue(shape ? 6 : 8); release.slider->setValue(rhythm ? 180 : shape ? 110 : 180); coupling.slider->setValue(rhythm ? 85 : 65);
            rebound.slider->setValue(12); sensitivity.slider->setValue(100); gain->setValue(0);
            adapt->setChecked(true); fft->setCurrentIndex(rhythm ? 1 : shape ? 2 : 1); accentMode->setCurrentIndex(2);
            lowFrequency->setValue(rhythm ? 40 : 20); highFrequency->setValue(rhythm ? 12000 : 1900);
            bands->setCurrentIndex(rhythm ? 1 : 2); spacing->setCurrentIndex(rhythm ? 1 : 0);
            peakWidth->setValue(rhythm ? 1.5 : 3.2); contrast->setValue(rhythm ? 1.2 : 1.3); valleyFloor->setValue(2);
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
        setStudy();
        selectPlayback();
    }

    static void addDial(QHBoxLayout* layout, const QString& text, int low, int high, int initial, Dial& dial)
    {
        dial.container = new QWidget;
        auto* content = new QHBoxLayout(dial.container); content->setContentsMargins(0, 0, 0, 0);
        dial.title = new QLabel(text); content->addWidget(dial.title);
        dial.slider = new QSlider(Qt::Horizontal); dial.slider->setRange(low, high); dial.slider->setValue(initial);
        dial.slider->setMinimumWidth(80); content->addWidget(dial.slider, 1);
        dial.value = new QLabel; dial.value->setMinimumWidth(44); content->addWidget(dial.value);
        layout->addWidget(dial.container, 1);
    }

    MotionControls values() const
    {
        MotionControls c;
        c.attackMs = attack.slider->value(); c.releaseMs = release.slider->value();
        c.coupling = coupling.slider->value() / 100.0; c.rebound = rebound.slider->value() / 100.0;
        c.sensitivity = sensitivity.slider->value() / 100.0; c.gainDb = gain->value();
        c.adapt = adapt->isChecked(); c.fftSize = fft->currentData().toInt(); c.accentMode = accentMode->currentIndex();
        c.shapeStudy = study->currentIndex() != 2; c.rhythmStudy = study->currentIndex() == 0;
        c.bandCount = bands->currentData().toInt();
        c.lowFrequency = lowFrequency->value(); c.highFrequency = std::max(c.lowFrequency + 1, highFrequency->value());
        c.logFrequency = spacing->currentIndex() == 1; c.peakWidth = peakWidth->value();
        c.contrast = contrast->value(); c.valleyFloor = valleyFloor->value() / 100;
        return c;
    }

    void setRange(double low, double high)
    {
        updating = true; lowFrequency->setValue(low); highFrequency->setValue(high); updating = false;
        applyControls();
    }

    void setStudy()
    {
        const bool rhythm = study->currentIndex() == 0;
        const bool shape = study->currentIndex() != 2;
        updating = true;
        group->clear();
        group->addItems(rhythm ? QStringList{"已确认 · 变窗重叠覆盖", "原生响应对照", "上一轮路线", "共同与局部活动", "频带观察时标", "分析器对照", "连续谱体与局部活动", "谱变化与通用驱动", "窗口与双时标", "空间核与聚合", "动作与力度", "起跳与谱形消融"} : shape ?
            QStringList{"全部 7 组参数", "幅度标度", "频率峰形", "峰谷对比", "整体力度"} :
            QStringList{"全部 7 组参数", "时间响应", "柱间联动", "顺滑 / 反弹"});
        fft->setCurrentIndex(rhythm ? 1 : shape ? 2 : 1);
        attack.slider->setValue(shape ? 6 : 8); release.slider->setValue(rhythm ? 180 : shape ? 110 : 180);
        coupling.slider->setValue(rhythm ? 85 : 65);
        lowFrequency->setValue(rhythm ? 40 : 20); highFrequency->setValue(rhythm ? 12000 : 1900);
        spacing->setCurrentIndex(rhythm ? 1 : 0); bands->setCurrentIndex(rhythm ? 1 : 2);
        peakWidth->setValue(rhythm ? 1.5 : 3.2); contrast->setValue(rhythm ? 1.2 : 1.3);
        shapeControls->setVisible(shape); referencePanel->setVisible(shape && !rhythm);
        rebound.container->setVisible(rhythm || !shape);
        accentMode->setVisible(true); accentLabel->setVisible(true);
        coupling.title->setText(rhythm ? "重音力度" : shape ? "第7行力度" : "联动");
        sensitivity.title->setText(shape && !rhythm ? "第7行灵敏度" : "灵敏度");
        accentLabel->setText(rhythm ? "共同重音控制" : shape ? "第7行重音控制" : "重音控制");
        footer->setText(rhythm ? "当前主方案：变窗 · 重叠覆盖。逐频带原生响应，最短观察窗为两个 hop；历史对照保留在分组中。" : shape ?
            "第 1/2/3 行只改变幅度标度；第 2/4/5 行比较空间核；第 5/6 行比较峰谷对比。前 6 行共用起落响应，第 7 行才增加共同重音。" :
            "首轮机制：第 2/5 行比较邻柱联动；第 6/7 行比较同一目标的顺滑与反弹。");
        updating = false;
        view->setGroup(group->currentIndex(), shape, rhythm);
        freeze->setChecked(false);
        applyControls();
    }

    void applyControls()
    {
        if (updating) return;
        freeze->setChecked(false);
        view->history.clear();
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
        p.outputDeviceId = outputDevice->currentData().toString().toStdWString();
        p.begin = begin->value(); p.end = end->value(); p.audible = audible->isChecked(); p.loop = loop->isChecked();
        const bool system = p.source == MotionSource::System;
        play->setEnabled(!system); audible->setEnabled(!system); loop->setEnabled(!system);
        begin->setEnabled(!system); end->setEnabled(!system);
        captureControls->setEnabled(system);
        freeze->setChecked(false);
        session.setPlayback(p);
    }

    void refreshOutputDevices()
    {
        const QString selectedId = outputDevice->currentData().toString();
        const QString selectedName = outputDevice->currentText();
        try {
            const auto devices = audioOutputDevices();
            const QSignalBlocker blocker(outputDevice);
            outputDevice->clear();
            outputDevice->addItem("跟随系统默认", QString());
            for (const auto& device : devices) {
                const QString name = QString::fromStdString(device.name) + (device.isDefault ? " · 默认" : "");
                outputDevice->addItem(name, QString::fromStdWString(device.id));
            }
            int index = outputDevice->findData(selectedId);
            if (index < 0) {
                const QString label = selectedName.endsWith("（当前不可用）") ? selectedName : selectedName + "（当前不可用）";
                outputDevice->addItem(label, selectedId);
                index = outputDevice->count() - 1;
            }
            outputDevice->setCurrentIndex(index);
            outputDevice->setToolTip(outputDevice->currentText());
            captureHint->setText(devices.empty() ? "未发现可用输出设备，等待连接…" : "读取所选设备正在播放的声音");
        } catch (const std::exception& error) {
            captureHint->setText("设备列表读取失败");
            captureHint->setToolTip(QString::fromUtf8(error.what()));
        }
    }

    void selectOutputDevice(const QString& id)
    {
        int index = outputDevice->findData(id);
        if (index < 0) { outputDevice->addItem("指定输出设备（当前不可用）", id); index = outputDevice->count() - 1; }
        outputDevice->setCurrentIndex(index);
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
        const QString detail = latest.source == MotionSource::File ? QFileInfo(name).fileName() :
            latest.source == MotionSource::System ? name : audible->isChecked() ? "播放声音" : "无声预览";
        statusLabel->setToolTip(name);
        statusLabel->setText(latest.error.empty() ?
            QString("%1  ·  %2%3  ·  %4 s%5").arg(source->currentText(), detail,
                latest.ready ? "" : "  加载中…").arg(latest.position, 0, 'f', 2)
                .arg(latest.duration > 0 ? QString(" / %1 s").arg(latest.duration, 0, 'f', 2) : "") :
            (latest.source == MotionSource::System ? "捕获设备暂不可用，正在重连 · " : "音频状态：") + QString::fromStdString(latest.error));
        statusLabel->setStyleSheet(latest.error.empty() ? "color:#b7c8da;" : "color:#f49b91;");
        if (latest.error.empty() && latest.ready && latest.source == MotionSource::System && latest.frame.rmsDb < -75)
            statusLabel->setText("正在捕获 · " + name + " · 等待该设备播放声音");
        play->setText(latest.paused || latest.ended ? "播放" : "暂停");
        updateMetrics(view->frame);
    }

    void updateMetrics(const MotionFrame& f)
    {
        metricsLabel->setText(QString("%1 Hz  ·  %2 点 / 窗跨度 %3 ms  ·  hop %4 ms  ·  %5 柱 / %6–%7 Hz / %8  ·  输入 %9 dBFS  ·  适应 %10 dB  ·  %11")
            .arg(f.sampleRate).arg(f.fftSize).arg(f.fftSize * 1000.0 / f.sampleRate, 0, 'f', 1)
            .arg(MotionHop * 1000.0 / f.sampleRate, 0, 'f', 1).arg(f.bandCount).arg(f.lowFrequency, 0, 'f', 0)
            .arg(f.highFrequency, 0, 'f', 0).arg(f.logFrequency ? "log" : "linear").arg(f.rmsDb, 0, 'f', 1)
            .arg(f.autoGainDb, 0, 'f', 1).arg(f.rhythmStudy ? QString("局部响应 %1 次").arg(f.accents) : QString("重音 %1 次").arg(f.accents)));
    }

    void writeState(const QString& path) const
    {
        const auto& f = view->frame;
        QJsonObject root;
        root["source"] = source->currentText(); root["error"] = QString::fromStdString(latest.error);
        root["ready"] = latest.ready;
        root["captureDeviceSelection"] = outputDevice->currentData().toString();
        root["captureDeviceId"] = QString::fromStdWString(latest.outputDeviceId);
        root["captureDeviceName"] = QString::fromStdString(latest.name);
        root["captureChannels"] = latest.channels;
        QJsonArray outputs;
        for (int i = 0; i < outputDevice->count(); ++i) {
            QJsonObject item; item["id"] = outputDevice->itemData(i).toString(); item["name"] = outputDevice->itemText(i);
            outputs.append(item);
        }
        root["outputDevices"] = outputs;
        root["audioTime"] = f.audioTime; root["sampleRate"] = f.sampleRate; root["fftSize"] = f.fftSize;
        root["shapeStudy"] = f.shapeStudy; root["bandCount"] = f.bandCount;
        root["rhythmStudy"] = f.rhythmStudy;
        QJsonArray displayed; for (int row : view->rows) displayed.append(row);
        root["displayedRows"] = displayed; root["focusedRow"] = view->focus;
        root["audible"] = audible->isChecked();
        root["commonAccent"] = f.commonAccent; root["commonImpulse"] = f.commonImpulse;
        root["commonFollow"] = f.commonFollow; root["commonKick"] = f.commonKick;
        root["commonSnap"] = f.commonSnap;
        root["continuousLevel"] = f.continuousLevel;
        root["detailRms"] = f.detailRms; root["detailTrust"] = f.detailTrust;
        root["detailEnvelopeGain"] = f.detailEnvelopeGain;
        root["spectralNovelty"] = f.spectralNovelty; root["spectralStrength"] = f.spectralStrength;
        root["unifiedImpulse"] = f.unifiedImpulse; root["unifiedMotion"] = f.unifiedMotion;
        root["unifiedEvents"] = double(f.unifiedEvents);
        root["localActivityRatio"] = f.localActivityRatio;
        root["shortestToneWindowMs"] = f.shortestToneWindowMs; root["longestToneWindowMs"] = f.longestToneWindowMs;
        root["shortestCoveredWindowMs"] = f.shortestCoveredWindowMs;
        root["commonEvents"] = double(f.commonEvents);
        QJsonArray strengths, events, releases;
        for (int i = 0; i < MotionRegionCount; ++i) {
            strengths.append(f.regionStrength[i]); events.append(double(f.regionEvents[i])); releases.append(f.regionReleaseMs[i]);
        }
        root["regionStrength"] = strengths; root["regionEvents"] = events;
        root["regionReleaseMs"] = releases;
        root["lowFrequency"] = f.lowFrequency; root["highFrequency"] = f.highFrequency; root["logFrequency"] = f.logFrequency;
        root["rmsDb"] = f.rmsDb; root["autoGainDb"] = f.autoGainDb; root["accent"] = f.accent;
        root["accentCount"] = double(f.accents); root["position"] = latest.position; root["duration"] = latest.duration;
        QJsonObject c;
        const auto settings = values();
        c["attackMs"] = settings.attackMs; c["releaseMs"] = settings.releaseMs; c["coupling"] = settings.coupling;
        c["rebound"] = settings.rebound; c["gainDb"] = settings.gainDb; c["adapt"] = settings.adapt; c["accentMode"] = settings.accentMode;
        c["peakWidth"] = settings.peakWidth; c["contrast"] = settings.contrast; c["valleyFloor"] = settings.valleyFloor;
        root["controls"] = c;
        root["frozen"] = freeze->isChecked();
        QJsonArray rows;
        for (int row = 0; row < (f.rhythmStudy ? MotionRhythmVariantCount : MotionLegacyVariantCount); ++row) {
            QJsonObject item; item["name"] = rowNames(f)[row]; item["mean"] = f.means[row];
            item["maximum"] = f.maxima[row]; item["clippedFraction"] = f.clipped[row];
            QJsonArray bars; for (int i = 0; i < f.bandCount; ++i) bars.append(f.bars[row][i]); item["bars"] = bars; rows.append(item);
        }
        root["rows"] = rows;
        QJsonArray traces;
        for (const auto& point : view->history) {
            QJsonObject item; item["time"] = point.time; item["accent"] = point.accent; item["commonAccent"] = point.commonAccent; item["continuousLevel"] = point.continuousLevel; item["unifiedMotion"] = point.unifiedMotion; item["localActivityRatio"] = point.localActivityRatio;
            QJsonArray means; for (double x : point.means) means.append(x); item["means"] = means; traces.append(item);
        }
        root["history"] = traces;
        QFile output(path);
        if (output.open(QIODevice::WriteOnly)) output.write(QJsonDocument(root).toJson());
    }
};

MotionSource sourceFromName(const QString& name)
{
    if (name == "clusters") return MotionSource::Clusters;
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
    parser.addOption({"source", "clusters, demo, rock, sparse, hit, tone, silence, system", "source", "system"});
    parser.addOption({"file", "Audio file to open", "path"});
    parser.addOption({"output-device", "WASAPI render endpoint ID to capture; omitted follows the system default", "id"});
    parser.addOption({"silent", "Preview files without playback"});
    parser.addOption({"snapshot", "Save a live snapshot and state after 3 seconds", "path"});
    parser.addOption({"quit-after", "Close after a number of milliseconds", "ms"});
    parser.addOption({"offline-export", "Render synthetic audio without wall-clock waits", "path"});
    parser.addOption({"at", "Synthetic preview time in seconds", "seconds", "3"});
    parser.addOption({"study", "rhythm, peaks or motion", "mode", "rhythm"});
    parser.addOption({"fft", "FFT window size", "samples", "4096"});
    parser.addOption({"bands", "Display bands in peak study", "count", "116"});
    parser.addOption({"range", "Peak study frequency range, low:high", "hz", "20:1900"});
    parser.addOption({"spacing", "linear or log frequency layout", "layout", "linear"});
    parser.addOption({"width", "Gaussian width in display bands", "bands", "3.2"});
    parser.addOption({"contrast", "Power exponent after peak envelope", "exponent", "1.3"});
    parser.addOption({"floor", "Valley threshold, 0 to 0.30", "level", "0.02"});
    parser.addOption({"gain", "Display gain in dB", "dB", "0"});
    parser.addOption({"no-adapt", "Disable input level adaptation"});
    parser.addOption({"group", "all, scales, shape, contrast, accent (or time, coupling, rebound)", "group", "all"});
    parser.addOption({"drawing", "bars or line", "drawing", "bars"});
    parser.process(app);
    PrototypeWindow window;
    window.study->setCurrentIndex(parser.value("study") == "motion" ? 2 : parser.value("study") == "peaks" ? 1 : 0);
    window.updating = true;
    if (parser.isSet("fft")) {
        const int index = window.fft->findData(parser.value("fft").toInt());
        if (index < 0) return 2;
        window.fft->setCurrentIndex(index);
    }
    const int bandIndex = window.bands->findData(parser.isSet("bands") ? parser.value("bands").toInt() : window.bands->currentData().toInt());
    if (bandIndex < 0) return 2;
    window.bands->setCurrentIndex(bandIndex);
    const auto range = parser.value("range").split(':');
    if (range.size() != 2 || range[0].toDouble() >= range[1].toDouble()) return 2;
    if (parser.isSet("range")) { window.lowFrequency->setValue(range[0].toDouble()); window.highFrequency->setValue(range[1].toDouble()); }
    if (parser.isSet("spacing")) window.spacing->setCurrentIndex(parser.value("spacing") == "log" ? 1 : 0);
    if (parser.isSet("width")) window.peakWidth->setValue(parser.value("width").toDouble());
    if (parser.isSet("contrast")) window.contrast->setValue(parser.value("contrast").toDouble());
    window.valleyFloor->setValue(parser.value("floor").toDouble() * 100);
    window.gain->setValue(parser.value("gain").toDouble());
    window.adapt->setChecked(!parser.isSet("no-adapt"));
    window.updating = false;
    window.applyControls();
    const QString selectedGroup = parser.value("group");
    const int groupIndex = selectedGroup == "scales" || selectedGroup == "time" ? 1 :
        selectedGroup == "shape" || selectedGroup == "coupling" ? 2 : selectedGroup == "contrast" || selectedGroup == "rebound" ? 3 :
        selectedGroup == "accent" ? 4 : 0;
    window.group->setCurrentIndex(std::min(groupIndex, window.group->count() - 1));
    window.drawing->setCurrentIndex(parser.value("drawing") == "line" ? 1 : 0);
    const auto selected = sourceFromName(parser.value("source"));
    window.source->setCurrentIndex(window.source->findData(int(selected)));
    if (parser.isSet("output-device")) window.selectOutputDevice(parser.value("output-device"));
    if (parser.isSet("file")) window.openFile(parser.value("file"));
    if (parser.isSet("silent")) window.audible->setChecked(false);
    if (parser.isSet("offline-export")) {
        if (selected == MotionSource::System || parser.isSet("file")) return 2;
        window.offline = true;
        window.timer.stop();
        window.session.setPaused(true);
        MotionAnalyser analyser(48000, window.values().fftSize);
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
