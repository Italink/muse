#include "ExampleWidget.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QTimer>
#include <algorithm>

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("SpectrumEngine");
    const auto fonts = qEnvironmentVariable("WINDIR", "C:/Windows") + "/Fonts/";
    QFontDatabase::addApplicationFont(fonts + "msyh.ttc"); app.setFont(QFont("Microsoft YaHei UI", 10));
    app.setStyleSheet("QWidget{background:#0d151e;color:#e4edf4;} QLabel{background:transparent;}"
        "QPushButton,QComboBox,QDoubleSpinBox{background:#1c2c39;border:1px solid #354c5d;border-radius:4px;padding:6px;}"
        "QPushButton:hover{border-color:#70dcc4;} QPushButton:disabled{color:#5b6e7b;}"
        "QCheckBox::indicator{width:14px;height:14px;border:1px solid #5d7787;border-radius:3px;}"
        "QCheckBox::indicator:checked{background:#70dcc4;}");
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"file", "Open an audio file", "path"});
    parser.addOption({"output-device", "Capture a render endpoint; omitted follows the default", "id"});
    parser.addOption({"microphone", "Capture the default microphone"});
    parser.addOption({"input-device", "Capture a specific microphone endpoint", "id"});
    parser.addOption({"silent", "Analyse files without sound playback"});
    parser.addOption({"snapshot", "Save a live screenshot and JSON after three seconds", "path"});
    parser.addOption({"quit-after", "Exit after a number of milliseconds", "ms"});
    parser.addOption({"bands", QString("Spectrum bar count (%1-%2)")
        .arg(spectrum::AnalysisConfig::MinBandCount).arg(spectrum::AnalysisConfig::MaxBandCount), "count", "64"});
    parser.addOption({"range", "Frequency range, low:high Hz", "hz", "40:12000"});
    parser.addOption({"response", "Variable-window response, 0-8", "value", "1"});
    parser.addOption({"width", "Peak width in display bands", "bands", "1.5"});
    parser.addOption({"contrast", "Amplitude curve exponent", "value", "1.2"});
    parser.addOption({"floor", "Valley floor, 0-0.3", "value", "0.02"});
    parser.addOption({"body-mix", "Native spectrum body weight, 0-1", "value", "0.85"});
    parser.addOption({"gain", "Display gain in dB", "dB", "0"});
    parser.addOption({"no-adapt", "Disable input level adaptation"});
    parser.process(app);
    spectrum::AnalysisConfig config;
    bool valid = true;
    const auto number = [&](const QString& option) {
        bool ok = false; const double value = parser.value(option).toDouble(&ok); valid = valid && ok; return value;
    };
    bool integer = false; config.bandCount = parser.value("bands").toInt(&integer); valid = integer;
    const auto range = parser.value("range").split(':');
    if (range.size() != 2) return 2;
    bool ok = false; config.lowFrequency = range[0].toDouble(&ok); valid = valid && ok;
    config.highFrequency = range[1].toDouble(&ok); valid = valid && ok;
    config.bandwidthOffset = number("response"); config.peakWidth = number("width"); config.contrast = number("contrast");
    config.valleyFloor = number("floor"); config.toneWeight = number("body-mix"); config.gainDb = number("gain");
    config.adapt = !parser.isSet("no-adapt");
    if (!valid) return 2;
    try { spectrum::validateAnalysisConfig(config); } catch (const std::exception&) { return 2; }
    ExampleWidget window;
    window.setAnalysisConfig(config);
    if (parser.isSet("output-device")) window.selectOutput(parser.value("output-device"));
    if (parser.isSet("microphone") || parser.isSet("input-device")) window.selectMicrophone(parser.value("input-device"));
    if (parser.isSet("silent")) window.setSilent(true);
    if (parser.isSet("file")) window.openFile(parser.value("file"));
    window.show();
    bool saved = true;
    if (parser.isSet("snapshot")) QTimer::singleShot(3000, &window, [&] { saved = window.saveSnapshot(parser.value("snapshot")); });
    if (parser.isSet("quit-after")) QTimer::singleShot(std::max(100, parser.value("quit-after").toInt()), &app, &QApplication::quit);
    const int result = app.exec();
    return saved ? result : 2;
}
