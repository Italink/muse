#include "ExampleWidget.h"
#include "ApplicationStyle.h"
#include "DemoDefaults.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QFontDatabase>
#include <QTimer>
#include <QDateTime>
#include <QFile>
#include <QJsonDocument>
#include <QSettings>
#include <QDir>
#include <algorithm>

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    configureDemoApplication(app);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"file", "Open an audio file", "path"});
    parser.addOption(
        {"output-device", "Capture a render endpoint; omitted follows the default", "id"});
    parser.addOption({"microphone", "Capture the default microphone"});
    parser.addOption({"input-device", "Capture a specific microphone endpoint", "id"});
    parser.addOption({"mixed", "Mix live capture from an audio output and input"});
    parser.addOption({"silent", "Analyse files without sound playback"});
    parser.addOption({"snapshot", "Save a live screenshot and JSON after three seconds", "path"});
    parser.addOption({"snapshot-after", "Snapshot delay in milliseconds", "ms", "3000"});
    parser.addOption({"stems", "Enable native real-time stem separation"});
    parser.addOption({"stem-performance",
                      "Stem performance: latency (0.5 s), balanced (1 s), quality (2 s)",
                      "preset",
                      "balanced"});
    parser.addOption({"stem-provider",
                      "Native inference provider: directml, cuda or cpu",
                      "provider",
                      "directml"});
    parser.addOption({"stem-models", "Directory containing the three preset ONNX models", "path"});
    parser.addOption({"stem-runtime", "Override the native inference DLL directory", "path"});
    parser.addOption({"stem-device", "DirectML adapter or CUDA device index", "index", "0"});
    parser.addOption({"record-stems", "Record stems into a new directory under this path", "path"});
    parser.addOption({"stem-log", "Write stem status once per second as JSONL", "path"});
    parser.addOption({"quit-after", "Exit after a number of milliseconds", "ms"});
    parser.addOption({"settings-dir", "Use isolated INI settings for diagnostics", "path"});
    parser.addOption({"bands",
                      QString("Spectrum bar count (%1-%2)")
                          .arg(spectrum::AnalysisConfig::MinBandCount)
                          .arg(spectrum::AnalysisConfig::MaxBandCount),
                      "count",
                      QString::number(demo::DefaultSpectrumBandCount)});
    parser.addOption({"range", "Frequency range, low:high Hz", "hz", "40:12000"});
    parser.addOption({"response",
                      "Variable-window response, 0-8",
                      "value",
                      QString::number(demo::DefaultSpectrumResponse)});
    parser.addOption({"width", "Peak width in display bands", "bands", "1.5"});
    parser.addOption({"contrast", "Amplitude curve exponent", "value", "1.2"});
    parser.addOption({"floor", "Valley floor, 0-0.3", "value", "0.02"});
    parser.addOption({"body-mix", "Native spectrum body weight, 0-1", "value", "0.85"});
    parser.addOption({"gain", "Display gain in dB", "dB", "0"});
    parser.addOption({"no-adapt", "Disable input level adaptation"});
    parser.process(app);
    if (parser.isSet("settings-dir")) {
        const auto directory = parser.value("settings-dir");
        if (directory.isEmpty() || !QDir().mkpath(directory))
            return 2;
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, directory);
    }
    auto config = demo::defaultAnalysisConfig();
    bool valid = true;
    const auto number = [&](const QString &option) {
        bool ok = false;
        const double value = parser.value(option).toDouble(&ok);
        valid = valid && ok;
        return value;
    };
    bool integer = false;
    config.bandCount = parser.value("bands").toInt(&integer);
    valid = integer;
    const auto range = parser.value("range").split(':');
    if (range.size() != 2)
        return 2;
    bool ok = false;
    config.lowFrequency = range[0].toDouble(&ok);
    valid = valid && ok;
    config.highFrequency = range[1].toDouble(&ok);
    valid = valid && ok;
    config.bandwidthOffset = number("response");
    config.peakWidth = number("width");
    config.contrast = number("contrast");
    config.valleyFloor = number("floor");
    config.toneWeight = number("body-mix");
    config.gainDb = number("gain");
    config.adapt = !parser.isSet("no-adapt");
    if (!valid)
        return 2;
    try {
        spectrum::validateAnalysisConfig(config);
    } catch (const std::exception &) {
        return 2;
    }
    const auto preset = parser.value("stem-performance").toLower();
    if (preset != "latency" && preset != "balanced" && preset != "quality")
        return 2;
    ExampleWidget window;
    window.setAnalysisConfig(config);
    if (parser.isSet("mixed")) {
        window.selectMixed(parser.value("output-device"), parser.value("input-device"));
    } else {
        if (parser.isSet("output-device"))
            window.selectOutput(parser.value("output-device"));
        if (parser.isSet("microphone") || parser.isSet("input-device"))
            window.selectMicrophone(parser.value("input-device"));
    }
    if (parser.isSet("silent"))
        window.setSilent(true);
    if (parser.isSet("file"))
        window.openFile(parser.value("file"));
    const auto stemProvider = parser.value("stem-provider").toLower();
    if (stemProvider != "directml" && stemProvider != "cuda" && stemProvider != "cpu")
        return 2;
    window.setStemProvider(stemProvider);
    if (parser.isSet("stem-models"))
        window.setStemModelBundle(parser.value("stem-models"));
    if (parser.isSet("stem-performance"))
        window.setStemPerformance(preset == "latency"   ? spectrum::StemPerformance::LowLatency
                                  : preset == "quality" ? spectrum::StemPerformance::Quality
                                                        : spectrum::StemPerformance::Balanced);
    if (parser.isSet("stem-runtime"))
        window.setStemRuntimeDirectory(parser.value("stem-runtime"));
    bool deviceOk = false;
    const auto stemDevice = parser.value("stem-device").toInt(&deviceOk);
    if (!deviceOk || stemDevice < 0)
        return 2;
    window.setStemGpuDevice(stemDevice);
    if (parser.isSet("stems"))
        window.enableStems(true);
    if (parser.isSet("record-stems")) {
        window.enableStems(true);
        window.recordStems(parser.value("record-stems"));
    }
    window.show();
    QFile stemLog;
    QTimer stemLogTimer;
    if (parser.isSet("stem-log")) {
        stemLog.setFileName(parser.value("stem-log"));
        if (!stemLog.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return 2;
        QObject::connect(&stemLogTimer, &QTimer::timeout, &window, [&] {
            auto state = window.stemState();
            state["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
            stemLog.write(QJsonDocument(state).toJson(QJsonDocument::Compact) + '\n');
            stemLog.flush();
        });
        stemLogTimer.start(1000);
    }
    bool saved = true;
    if (parser.isSet("snapshot"))
        QTimer::singleShot(std::max(100, parser.value("snapshot-after").toInt()), &window, [&] {
            saved = window.saveSnapshot(parser.value("snapshot"));
        });
    if (parser.isSet("quit-after"))
        QTimer::singleShot(
            std::max(100, parser.value("quit-after").toInt()), &app, &QApplication::quit);
    const int result = app.exec();
    return saved ? result : 2;
}
