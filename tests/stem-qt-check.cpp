#include "ExampleWidget.h"
#include "ApplicationStyle.h"
#include <QtWidgets>
#include <QCommandLineParser>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool valid, const char* message) { if (!valid) throw std::runtime_error(message); }
}
int main(int argc, char** argv)
{
    QApplication app(argc, argv); configureDemoApplication(app);
    QCommandLineParser parser; parser.addHelpOption();
    parser.addOption({"model", "Native model", "path"}); parser.addOption({"runtime", "Native DLL directory", "path"});
    parser.addOption({"input", "Audio fixture", "path"}); parser.addOption({"output", "Evidence directory", "path"});
    parser.addOption({"provider", "Native provider", "name", "directml"});
    parser.addOption({"soak-seconds", "Continue the real Qt client for a timed soak", "seconds", "0"});
    parser.addOption({"alternate-model", "Alternate this model during the soak", "path"});
    parser.addOption({"cycle-seconds", "Interval between model switches", "seconds", "180"});
    parser.addOption({"soak-hops", "Resource profile during the soak", "hops", "8"});
    parser.addOption({"cpu-experimental-model", "Include this CPU model in soak cycles", "path"});
    parser.addOption({"require-continuous", "Fail if the soak drops input or output audio"});
    parser.addOption({"stall-ms", "Inject one UI stall after one second of soak", "milliseconds", "0"});
    parser.addOption({"cpu-preset-model", "CPU-only preset to validate", "path"});
    parser.addOption({"policy-only", "Only validate model scheduling policies"});
    parser.addOption({"cpu-live-seconds", "Brief CPU preset audio check for each thread setting", "seconds", "0"});
    parser.addOption({"require-latest-visual", "Require the display to consume the freshest stem frame"});
    parser.addOption({"paced-visual", "Use the original timestamp-paced visual output"});
    parser.process(app);
    try {
        const auto output = parser.value("output"); require(QDir().mkpath(output), "Cannot create evidence directory");
        const auto pump = [&](int milliseconds) {
            QElapsedTimer timer; timer.start();
            while (timer.elapsed() < milliseconds) { app.processEvents(); QThread::msleep(5); }
        };
        if (parser.isSet("cpu-preset-model")) {
            ExampleWidget preset;
            preset.setStemRuntimeDirectory(parser.value("runtime"));
            preset.setStemModelPath(parser.value("model")); preset.setStemProvider("directml"); preset.setStemProfile(4);
            preset.setStemModelPath(parser.value("cpu-preset-model"));
            auto* backend = preset.findChild<QComboBox*>("stemProvider");
            auto* cadence = preset.findChild<QComboBox*>("stemProfile");
            require(backend && cadence, "Missing preset controls");
            require(backend->currentData().toString() == "cpu", "CPU-only model did not select CPU");
            require(cadence->currentData().toInt() == 8, "CPU preset did not select energy-saving cadence");
            preset.setStemProvider("directml");
            require(backend->currentData().toString() == "cpu", "CPU-only model accepted a GPU backend");
            preset.setStemModelPath(parser.value("model"));
            require(backend->currentData().toString() == "directml" && cadence->currentData().toInt() == 4,
                "Leaving the CPU preset did not restore the original settings");
            preset.setStemModelPath(parser.value("cpu-preset-model"));
            preset.setStemProvider("cpu"); preset.setStemModelPath(parser.value("model"));
            require(backend->currentData().toString() == "cpu", "Leaving the preset overrode an explicit CPU request");
            const auto liveSeconds = parser.value("cpu-live-seconds").toDouble();
            if (liveSeconds > 0) {
                preset.setStemModelPath(parser.value("cpu-preset-model"));
                auto* threads = preset.findChild<QComboBox*>("stemCpuThreads");
                require(threads, "Missing CPU thread control");
                preset.setSilent(true); preset.openFile(parser.value("input")); preset.show();
                QFile log(QDir(output).filePath("cpu-preset.jsonl")); require(log.open(QIODevice::WriteOnly), "Cannot write CPU preset evidence");
                for (const auto threadCount : {2, 4}) {
                    threads->setCurrentIndex(threads->findData(threadCount)); preset.enableStems(true);
                    QElapsedTimer timer; timer.start(); bool active = false; double nextReport = 0;
                    while (timer.elapsed() < liveSeconds * 1000 + 10000) {
                        app.processEvents(); auto value = preset.stemState();
                        require(value["error"].toString().isEmpty(), "CPU preset inference failed");
                        if (!active && value["outputReady"].toBool()) { active = true; timer.restart(); }
                        if (active) {
                            require(value["provider"].toString() == "CPU" && value["cpuThreads"].toInt() == threadCount,
                                "CPU thread setting did not reach the native session");
                            if (parser.isSet("require-continuous") && (value["workerDroppedFrames"].toDouble() != 0 ||
                                value["outputDroppedFrames"].toDouble() != 0 || value["transportDroppedFrames"].toDouble() != 0)) {
                                QFile failure(QDir(output).filePath("cpu-preset-failure.json"));
                                if (failure.open(QIODevice::WriteOnly)) failure.write(QJsonDocument(value).toJson());
                                throw std::runtime_error("CPU preset dropped audio in the short check");
                            }
                            if (timer.elapsed() >= nextReport) {
                                value["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                                log.write(QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n'); log.flush(); nextReport += 1000;
                            }
                            if (timer.elapsed() >= liveSeconds * 1000) break;
                        }
                        QThread::msleep(5);
                    }
                    require(active, "CPU preset did not produce output"); preset.enableStems(false);
                }
                std::cout << "CPU preset: live INT8 output and 2/4 native threads passed\n";
            }
            std::cout << "CPU model policy: backend, cadence and restoration passed\n";
            if (parser.isSet("policy-only")) return 0;
        }
        {
            ExampleWidget missing; missing.setSilent(true); missing.setStemModelPath(output + "/missing.onnx");
            missing.enableStems(true); pump(150);
            QFile missingState(QDir(output).filePath("missing-model.json"));
            if (missingState.open(QIODevice::WriteOnly)) missingState.write(QJsonDocument(missing.stemState()).toJson());
            require(missing.stemState()["state"].toString() == "error" && !missing.stemState()["error"].toString().isEmpty(),
                "Missing model error did not remain observable");
            missing.enableStems(false);
        }
        ExampleWidget window; window.setSilent(true); window.setStemModelPath(parser.value("model"));
        if (parser.isSet("paced-visual")) {
            auto* mode = window.findChild<QCheckBox*>("stemLowLatencyVisual"); require(mode, "Missing visual latency control");
            mode->setChecked(false);
        }
        window.setStemRuntimeDirectory(parser.value("runtime")); window.setStemProvider(parser.value("provider"));
        window.setStemProfile(8); window.setStemLatency(23);
        spectrum::AnalysisConfig config; config.bandCount = 160; window.setAnalysisConfig(config);
        window.enableStems(true); window.show();
        const auto waitFor = [&](const auto& accept, int timeout = 15000) {
            QElapsedTimer timer; timer.start();
            while (timer.elapsed() < timeout) {
                app.processEvents(); const auto value = window.stemState();
                const auto error = value["error"].toString(); require(error.isEmpty(), error.toUtf8().constData());
                if (accept(value)) return value; QThread::msleep(5);
            }
            throw std::runtime_error("Native Qt state transition timed out");
        };
        waitFor([](const auto& value) { return value["ready"].toBool(); });
        window.openFile(parser.value("input"));
        auto state = waitFor([](const auto& value) { return value["outputReady"].toBool() && value["outputCount"].toInt() > 32; });
        if (parser.isSet("require-latest-visual")) require(
            std::abs(state["visualSourceEndTime"].toDouble() - state["sourceEndTime"].toDouble()) < 1. / 44100,
            "Display replays old stem frames instead of the freshest result");
        require(state["backend"].toString() == "native-onnx", "Qt used a non-native backend");
        const auto tracksHave = [](const QJsonObject& value, int count) {
            for (const auto& item : value["tracks"].toArray()) if (item.toObject()["heights"].toArray().size() != count) return false;
            return value["tracks"].toArray().size() == 4;
        };
        require(tracksHave(state, 160), "Initial stem spectrum count is incorrect");
        auto* view = window.findChild<QWidget*>("stemView"); require(view, "Missing stem spectrum display");
        require(view->visibleRegion().boundingRect().height() >= view->height(), "Stem spectrum rows are clipped");
        require(window.saveSnapshot(QDir(output).filePath("native-160.png")), "Cannot save initial spectrum evidence");
        auto* count = window.findChild<QSpinBox*>("effectBandCount"); require(count, "Missing shared spectrum settings");
        count->setValue(48);
        waitFor([&](const auto& value) { return value["outputReady"].toBool() && tracksHave(value, 48); });
        count->setValue(160);
        waitFor([&](const auto& value) { return value["outputReady"].toBool() && tracksHave(value, 160); });
        auto* trackFilter = window.findChild<QComboBox*>("stemTrackFilter");
        auto* features = window.findChild<QComboBox*>("stemFeatures");
        require(trackFilter && features, "Missing demand subscription controls");
        trackFilter->setCurrentIndex(trackFilter->findData(3)); features->setCurrentIndex(features->findData(1));
        waitFor([](const auto& value) {
            const auto tracks = value["tracks"].toArray();
            return tracks.size() == 4 && tracks[3].toObject()["readyFeatures"].toInt() == 1;
        });
        pump(100); const auto levelOnly = window.stemState(); pump(250); const auto laterLevel = window.stemState();
        for (int i = 0; i < 4; ++i) {
            const auto before = levelOnly["tracks"].toArray()[i].toObject();
            const auto after = laterLevel["tracks"].toArray()[i].toObject();
            require(after["requestedFeatures"].toInt() == (i == 3 ? 1 : 0), "Qt demand did not reach the native analyzer");
            require(after["heights"].toArray().isEmpty(), "Level-only subscription returned spectrum bars");
            require(after["spectrumTicks"] == before["spectrumTicks"] && after["tempoTicks"] == before["tempoTicks"],
                "Unrequested spectrum or tempo calculation kept running");
            if (i != 3) require(after["analysisFrames"] == before["analysisFrames"], "Unsubscribed stem kept analyzing audio");
            else require(after["levelTicks"].toDouble() > before["levelTicks"].toDouble(), "Vocal level subscription stopped updating");
        }
        QFile demandState(QDir(output).filePath("vocal-level-only.json"));
        if (demandState.open(QIODevice::WriteOnly)) demandState.write(QJsonDocument(laterLevel).toJson());
        trackFilter->setCurrentIndex(trackFilter->findData(-1)); features->setCurrentIndex(features->findData(2));
        waitFor([&](const auto& value) { return value["outputReady"].toBool() && tracksHave(value, 160); });
        auto* profile = window.findChild<QComboBox*>("stemProfile"); require(profile, "Missing native scheduling profile");
        const auto previous = window.stemState()["outputCount"].toInt(); profile->setCurrentIndex(profile->findData(4));
        waitFor([&](const auto& value) { return value["hops"].toInt() == 4 && value["outputCount"].toInt() > previous + 16 && value["outputReady"].toBool(); });
        auto* play = window.findChild<QPushButton*>("playbackToggle"); require(play, "Missing playback controls");
        play->click(); waitFor([](const auto& value) { return !value["outputReady"].toBool(); });
        const auto pausedCount = window.stemState()["outputCount"].toInt(); pump(300);
        require(window.stemState()["outputCount"].toInt() == pausedCount, "Paused input published old native audio");
        play->click(); waitFor([](const auto& value) { return value["outputReady"].toBool(); });
        window.recordStems(output); pump(1300);
        auto* record = window.findChild<QPushButton*>("recordStems"); require(record, "Missing stem recording controls"); record->click();
        const auto folders = QDir(output).entryList({"stems-*"}, QDir::Dirs | QDir::NoDotAndDotDot);
        require(!folders.empty(), "No native recording was created");
        QDir recording(QDir(output).filePath(folders.back()));
        const auto waves = recording.entryList({"*.wav"}, QDir::Files);
        require(waves.size() >= 5 && waves.size() % 5 == 0, "Native recording did not contain all stems and mixture");
        for (const auto& name : waves) require(QFileInfo(recording.filePath(name)).size() > 44, "Empty native stem recording");
        window.enableStems(false); pump(100);
        require(!window.stemState()["ready"].toBool() && !window.stemState()["outputReady"].toBool(), "Disabled native worker remained visible");
        window.enableStems(true);
        state = waitFor([](const auto& value) { return value["ready"].toBool() && value["outputReady"].toBool(); });
        require(tracksHave(state, 160), "Restart lost the shared spectrum configuration");
        require(window.saveSnapshot(QDir(output).filePath("native-restart.png")), "Cannot save restarted spectrum evidence");
        QFile summary(QDir(output).filePath("summary.json")); require(summary.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot create Qt summary");
        summary.write(QJsonDocument(state).toJson(QJsonDocument::Indented)); summary.close();
        const double soakSeconds = parser.value("soak-seconds").toDouble();
        if (soakSeconds > 0) {
            window.setStemProfile(parser.value("soak-hops").toInt());
            const auto firstModel = QFileInfo(parser.value("model")).absoluteFilePath();
            const auto alternateModel = parser.value("alternate-model");
            const auto cpuModel = parser.value("cpu-experimental-model");
            if (!alternateModel.isEmpty()) require(QFileInfo(alternateModel).isFile(), "Missing alternate soak model");
            if (!cpuModel.isEmpty()) require(QFileInfo(cpuModel).isFile(), "Missing CPU experimental soak model");
            const double cycleSeconds = parser.value("cycle-seconds").toDouble();
            require(alternateModel.isEmpty() || cycleSeconds > 0, "Invalid model cycle interval");
            QFile journal(QDir(output).filePath("soak-state.jsonl"));
            require(journal.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Soak evidence already exists");
            QElapsedTimer soak; soak.start();
            double nextReport = 0, nextCycle = cycleSeconds, lastProgress = 0;
            int changes = 0; bool alternate = false, stalled = false; double previousOutput = -1; QString previousModel;
            while (soak.elapsed() / 1000. < soakSeconds) {
                app.processEvents(); state = window.stemState();
                const double elapsed = soak.elapsed() / 1000.;
                if (!stalled && elapsed > 1 && parser.value("stall-ms").toInt() > 0) {
                    stalled = true; QThread::msleep(parser.value("stall-ms").toInt());
                }
                if (!state["error"].toString().isEmpty()) {
                    window.saveSnapshot(QDir(output).filePath("soak-error.png"));
                    throw std::runtime_error(state["error"].toString().toUtf8().constData());
                }
                if (parser.isSet("require-latest-visual") && state["outputReady"].toBool()) require(
                    std::abs(state["visualSourceEndTime"].toDouble() - state["sourceEndTime"].toDouble()) < 1. / 44100,
                    "Display stopped consuming the freshest stem frame");
                const auto model = state["model"].toString(); const auto countNow = state["outputCount"].toDouble();
                if (countNow != previousOutput || model != previousModel) { lastProgress = elapsed; previousOutput = countNow; previousModel = model; }
                require(elapsed - lastProgress < 20, "Qt native output stopped progressing during soak");
                if (!alternateModel.isEmpty() && elapsed >= nextCycle) {
                    alternate = !alternate; ++changes; nextCycle += cycleSeconds;
                    if (cpuModel.isEmpty()) window.setStemModelPath(alternate ? alternateModel : firstModel);
                    else {
                        const auto phase = changes % 3;
                        window.enableStems(false);
                        window.setStemProvider(phase == 2 ? "cpu" : parser.value("provider"));
                        window.setStemModelPath(phase == 2 ? cpuModel : phase == 1 ? alternateModel : firstModel);
                        window.enableStems(true);
                    }
                    lastProgress = elapsed;
                }
                if (elapsed >= nextReport) {
                    state["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                    state["soakElapsedSeconds"] = elapsed; state["modelChanges"] = changes;
                    const auto row = QJsonDocument(state).toJson(QJsonDocument::Compact) + '\n';
                    require(journal.write(row) == row.size(), "Cannot write soak journal"); journal.flush(); nextReport = elapsed + 1;
                }
                if (parser.isSet("require-continuous") && (state["workerDroppedFrames"].toDouble() != 0 ||
                    state["outputDroppedFrames"].toDouble() != 0 || state["transportDroppedFrames"].toDouble() != 0)) {
                    QFile failure(QDir(output).filePath("continuity-failure.json"));
                    if (failure.open(QIODevice::WriteOnly)) failure.write(QJsonDocument(state).toJson());
                    throw std::runtime_error("Native Qt dropped audio during the soak");
                }
                if (QFileInfo::exists(QDir(output).filePath("stop"))) break;
                QThread::msleep(5);
            }
            journal.close(); state = window.stemState(); state["soakElapsedSeconds"] = soak.elapsed() / 1000.; state["modelChanges"] = changes;
            QFile finalState(QDir(output).filePath("soak-summary.json"));
            require(finalState.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot write soak summary");
            finalState.write(QJsonDocument(state).toJson(QJsonDocument::Indented)); finalState.close();
            require(window.saveSnapshot(QDir(output).filePath("soak-final.png")), "Cannot save final soak evidence");
            std::cout << "Native Qt soak completed: " << soak.elapsed() / 1000. << " seconds, " << changes << " model switches\n";
        }
        window.enableStems(false);
        std::cout << "Native Qt: startup, model errors, unclipped spectrum, shared controls, profiles, pause, recording and restart passed\n";
        return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
