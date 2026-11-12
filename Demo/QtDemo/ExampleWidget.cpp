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
}

struct ExampleWidget::Impl {
    ExampleWidget* window;
    spectrum::AudioSession session;
    spectrum::SessionSnapshot latest;
    QComboBox *source, *device;
    QPushButton *play;
    QCheckBox *audible, *loop, *adapt;
    QDoubleSpinBox *begin, *end, *gain;
    QLabel *status, *metrics;
    SpectrumView* view;
    QWidget *deviceControls, *fileControls;
    QTimer timer, devicesTimer;
    QString filePath, uiError;
    bool updating = false;

    explicit Impl(ExampleWidget* owner) : window(owner)
    {
        window->setWindowTitle("SpectrumEngine · 实时音乐频谱"); window->resize(1200, 900); window->setMinimumSize(900, 650);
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
        auto* settings = new QHBoxLayout;
        gain = new QDoubleSpinBox; gain->setRange(-24, 24); gain->setSingleStep(3); gain->setSuffix(" dB");
        gain->setToolTip("调节显示幅度；变更后清空分析历史并从片段起点重播。");
        adapt = new QCheckBox("电平适应"); adapt->setChecked(true);
        settings->addWidget(new QLabel("显示增益")); settings->addWidget(gain); settings->addWidget(adapt); settings->addStretch(); layout->addLayout(settings);
        status = new QLabel; status->setTextFormat(Qt::PlainText); status->setWordWrap(true); layout->addWidget(status);
        metrics = new QLabel; metrics->setStyleSheet("color:#8ea7b8;"); layout->addWidget(metrics);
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
            spectrum::AnalysisConfig config; config.gainDb = gain->value(); config.adapt = adapt->isChecked(); session.setAnalysisConfig(config);
        };
        QObject::connect(gain, &QDoubleSpinBox::valueChanged, window, configure);
        QObject::connect(adapt, &QCheckBox::toggled, window, configure);
        QObject::connect(&timer, &QTimer::timeout, window, [this] { update(); }); timer.start(16);
        QObject::connect(&devicesTimer, &QTimer::timeout, window, [this] {
            if (!device->view()->isVisible() && source->currentData().toInt() == int(spectrum::AudioSource::Output)) refreshDevices();
        });
        refreshDevices();
        devicesTimer.start(2000); applySource();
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
        latest = session.snapshot(); view->frame = latest.spectrum; view->update();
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
        metrics->setText(frame.sampleRate ? QString("%1 Hz · %2 声道 · %3 柱 · 输入 %4 dBFS · 电平适应 %5 dB")
            .arg(frame.sampleRate).arg(frame.channels).arg(frame.heights.size()).arg(frame.rmsDb, 0, 'f', 1).arg(frame.autoGainDb, 0, 'f', 1) : QString());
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
bool ExampleWidget::saveSnapshot(const QString& path)
{
    impl->update();
    if (!grab().save(path)) return false;
    const auto& latest = impl->latest; const auto& frame = latest.spectrum;
    QJsonObject state; state["ready"] = latest.ready;
    state["error"] = impl->uiError.isEmpty() ? QString::fromStdString(latest.error) : impl->uiError;
    state["source"] = int(latest.source); state["name"] = QString::fromStdString(latest.name);
    state["deviceId"] = QString::fromStdWString(latest.outputDeviceId); state["deviceSelection"] = impl->device->currentData().toString();
    state["position"] = latest.position; state["duration"] = latest.duration; state["audioTime"] = frame.audioTime;
    state["sampleRate"] = frame.sampleRate; state["channels"] = frame.channels; state["rmsDb"] = frame.rmsDb;
    state["audible"] = impl->audible->isChecked(); state["deviceControlsEnabled"] = impl->deviceControls->isEnabled();
    QJsonArray heights; for (double value : frame.heights) heights.append(value); state["heights"] = heights;
    QJsonArray devices;
    for (int i = 0; i < impl->device->count(); ++i) { QJsonObject device; device["id"] = impl->device->itemData(i).toString(); device["name"] = impl->device->itemText(i); devices.append(device); }
    state["devices"] = devices;
    QFile file(path + ".json"); if (!file.open(QIODevice::WriteOnly)) return false;
    return file.write(QJsonDocument(state).toJson()) >= 0;
}
