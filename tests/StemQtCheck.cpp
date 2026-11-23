#include "ExampleWidget.h"
#include "ApplicationStyle.h"
#include <QtWidgets>
#include <QCommandLineParser>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool valid, const char *message)
{
    if (!valid)
        throw std::runtime_error(message);
}
} // namespace
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    configureDemoApplication(app);
    QTemporaryDir settingsDirectory;
    require(settingsDirectory.isValid(), "Cannot isolate test settings");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settingsDirectory.path());
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"models", "Native model bundle", "path"});
    parser.addOption({"runtime", "Native DLL directory", "path"});
    parser.addOption({"input", "Audio fixture", "path"});
    parser.addOption({"output", "Evidence directory", "path"});
    parser.addOption({"provider", "Native provider", "name", "directml"});
    parser.addOption(
        {"soak-seconds", "Continue the real Qt client for a timed soak", "seconds", "0"});
    parser.addOption({"require-continuous", "Fail if the soak drops input or output audio"});
    parser.addOption(
        {"stall-ms", "Inject one UI stall after one second of soak", "milliseconds", "0"});
    parser.addOption({"policy-only", "Only validate model scheduling policies"});
    parser.addOption(
        {"require-latest-visual", "Require the display to consume the freshest stem frame"});
    parser.addOption({"performance", "Final performance preset", "preset", "balanced"});
    parser.process(app);
    try {
        const auto output = parser.isSet("output") ? parser.value("output")
                                                   : settingsDirectory.path() + "/evidence";
        require(QDir().mkpath(output), "Cannot create evidence directory");
        const auto pump = [&](int milliseconds) {
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < milliseconds) {
                app.processEvents();
                QThread::msleep(5);
            }
        };
        for (const auto &migration : {std::pair<const char *, int>{"scnet-0.4875-fp16.onnx", 0},
                                      {"scnet-0.975-fp16.onnx", 1},
                                      {"scnet-3.9-fp16.onnx", 2}}) {
            QSettings settings("SpectrumEngine", "QtDemo");
            settings.clear();
            settings.setValue("stems/nativeModel", migration.first);
            ExampleWidget preset;
            auto *selection = preset.findChild<QComboBox *>("stemPerformance");
            require(selection && selection->count() == 3 &&
                        selection->currentData().toInt() == migration.second,
                    "Legacy model did not migrate to one of three performance presets");
            for (const auto *legacy : {"stemProfile",
                                       "stemContext",
                                       "stemLatency",
                                       "stemComputeMode",
                                       "stemCpuThreads",
                                       "stemLowLatencyVisual"})
                require(!preset.findChild<QWidget *>(legacy),
                        "Legacy performance control remains exposed");
            selection->setCurrentIndex(0);
        }
        if (parser.isSet("policy-only")) {
            std::cout << "Three preset controls and settings migration passed\n";
            return 0;
        }
        {
            ExampleWidget missing;
            missing.setSilent(true);
            missing.setStemModelBundle(output + "/missing-models");
            missing.enableStems(true);
            pump(150);
            QFile missingState(QDir(output).filePath("missing-model.json"));
            if (missingState.open(QIODevice::WriteOnly))
                missingState.write(QJsonDocument(missing.stemState()).toJson());
            require(missing.stemState()["state"].toString() == "error" &&
                        !missing.stemState()["error"].toString().isEmpty(),
                    "Missing model error did not remain observable");
            missing.enableStems(false);
        }
        ExampleWidget window;
        window.setSilent(true);
        window.setStemModelBundle(parser.value("models"));
        window.setStemRuntimeDirectory(parser.value("runtime"));
        window.setStemProvider(parser.value("provider"));
        window.setStemPerformance(spectrum::StemPerformance::Balanced);
        spectrum::AnalysisConfig config;
        config.bandCount = 160;
        window.setAnalysisConfig(config);
        window.enableStems(true);
        window.show();
        const auto waitFor = [&](const auto &accept, int timeout = 15000) {
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < timeout) {
                app.processEvents();
                const auto value = window.stemState();
                const auto error = value["error"].toString();
                require(error.isEmpty(), error.toUtf8().constData());
                if (accept(value))
                    return value;
                QThread::msleep(5);
            }
            throw std::runtime_error("Native Qt state transition timed out");
        };
        waitFor([](const auto &value) { return value["ready"].toBool(); });
        window.openFile(parser.value("input"));
        auto state = waitFor([](const auto &value) {
            return value["outputReady"].toBool() && value["outputCount"].toInt() > 32;
        });
        if (parser.isSet("require-latest-visual"))
            require(std::abs(state["visualSourceEndTime"].toDouble() -
                             state["sourceEndTime"].toDouble()) < 1. / 44100,
                    "Display replays old stem frames instead of the freshest result");
        require(state["backend"].toString() == "native-onnx", "Qt used a non-native backend");
        const auto tracksHave = [](const QJsonObject &value, int count) {
            for (const auto &item : value["tracks"].toArray())
                if (item.toObject()["heights"].toArray().size() != count)
                    return false;
            return value["tracks"].toArray().size() == 4;
        };
        require(tracksHave(state, 160), "Initial stem spectrum count is incorrect");
        auto *view = window.findChild<QWidget *>("stemView");
        require(view, "Missing stem spectrum display");
        if (view->visibleRegion().boundingRect().height() < view->height()) {
            window.saveSnapshot(QDir(output).filePath("clipped-view.png"));
            std::cerr << "View height=" << view->height()
                      << " visible=" << view->visibleRegion().boundingRect().height()
                      << " window=" << window.width() << 'x' << window.height()
                      << " panel=" << view->parentWidget()->height() << '\n';
        }
        require(view->visibleRegion().boundingRect().height() >= view->height(),
                "Stem spectrum rows are clipped");
        require(window.saveSnapshot(QDir(output).filePath("native-160.png")),
                "Cannot save initial spectrum evidence");
        auto *count = window.findChild<QSpinBox *>("effectBandCount");
        require(count, "Missing shared spectrum settings");
        count->setValue(48);
        waitFor([&](const auto &value) {
            return value["outputReady"].toBool() && tracksHave(value, 48);
        });
        count->setValue(160);
        waitFor([&](const auto &value) {
            return value["outputReady"].toBool() && tracksHave(value, 160);
        });
        auto *trackFilter = window.findChild<QComboBox *>("stemTrackFilter");
        auto *features = window.findChild<QComboBox *>("stemFeatures");
        require(trackFilter && features, "Missing demand subscription controls");
        trackFilter->setCurrentIndex(trackFilter->findData(3));
        features->setCurrentIndex(features->findData(1));
        waitFor([](const auto &value) {
            const auto tracks = value["tracks"].toArray();
            return tracks.size() == 4 && tracks[3].toObject()["readyFeatures"].toInt() == 1;
        });
        pump(100);
        const auto levelOnly = window.stemState();
        pump(250);
        const auto laterLevel = window.stemState();
        for (int i = 0; i < 4; ++i) {
            const auto before = levelOnly["tracks"].toArray()[i].toObject();
            const auto after = laterLevel["tracks"].toArray()[i].toObject();
            require(after["requestedFeatures"].toInt() == (i == 3 ? 1 : 0),
                    "Qt demand did not reach the native analyzer");
            require(after["heights"].toArray().isEmpty(),
                    "Level-only subscription returned spectrum bars");
            require(after["spectrumTicks"] == before["spectrumTicks"] &&
                        after["tempoTicks"] == before["tempoTicks"],
                    "Unrequested spectrum or tempo calculation kept running");
            if (i != 3)
                require(after["analysisFrames"] == before["analysisFrames"],
                        "Unsubscribed stem kept analyzing audio");
            else
                require(after["levelTicks"].toDouble() > before["levelTicks"].toDouble(),
                        "Vocal level subscription stopped updating");
        }
        QFile demandState(QDir(output).filePath("vocal-level-only.json"));
        if (demandState.open(QIODevice::WriteOnly))
            demandState.write(QJsonDocument(laterLevel).toJson());
        trackFilter->setCurrentIndex(trackFilter->findData(-1));
        features->setCurrentIndex(features->findData(2));
        waitFor([&](const auto &value) {
            return value["outputReady"].toBool() && tracksHave(value, 160);
        });
        auto *performance = window.findChild<QComboBox *>("stemPerformance");
        require(performance, "Missing performance selection");
        for (const auto index : {0, 2, 1}) {
            const auto revision = window.stemState()["targetRevision"].toInt();
            performance->setCurrentIndex(performance->findData(index));
            const auto expectedContext = index == 0 ? 21499 : index == 2 ? 85995 : 42998;
            const auto applied = waitFor([&](const auto &value) {
                return value["ready"].toBool() && value["outputReady"].toBool() &&
                       value["contextFrames"].toInt() == expectedContext &&
                       value["appliedRevision"] == value["targetRevision"];
            });
            require(applied["targetRevision"].toInt() == revision + 1,
                    "Preset switch did not apply as one revision");
            require(applied["hops"].toInt() == (index == 0 ? 1 : 2) &&
                        applied["inputQueueLimitMs"].toInt() == (index == 0 ? 60 : 120),
                    "Preset scheduling did not reach the native worker");
            require(tracksHave(applied, 160), "Preset switch lost spectrum settings");
            for (const auto &track : applied["tracks"].toArray())
                require(track.toObject()["analysisReaders"].toInt() == 1,
                        "Preset switch replaced or duplicated analysis subscriptions");
        }
        auto *play = window.findChild<QPushButton *>("playbackToggle");
        require(play, "Missing playback controls");
        play->click();
        waitFor([](const auto &value) { return !value["outputReady"].toBool(); });
        const auto pausedCount = window.stemState()["outputCount"].toInt();
        pump(300);
        require(window.stemState()["outputCount"].toInt() == pausedCount,
                "Paused input published old native audio");
        play->click();
        waitFor([](const auto &value) { return value["outputReady"].toBool(); });
        window.recordStems(output);
        waitFor([](const auto &value) { return value["recordedFrames"].toDouble() >= 44100; });
        QFile recordingState(QDir(output).filePath("recording-state.json"));
        if (recordingState.open(QIODevice::WriteOnly))
            recordingState.write(QJsonDocument(window.stemState()).toJson());
        auto *record = window.findChild<QPushButton *>("recordStems");
        require(record, "Missing stem recording controls");
        record->click();
        const auto folders = QDir(output).entryList({"stems-*"}, QDir::Dirs | QDir::NoDotAndDotDot);
        require(!folders.empty(), "No native recording was created");
        QDir recording(QDir(output).filePath(folders.back()));
        const auto waves = recording.entryList({"*.wav"}, QDir::Files);
        require(waves.size() >= 5 && waves.size() % 5 == 0,
                "Native recording did not contain all stems and mixture");
        for (const auto &name : waves)
            require(QFileInfo(recording.filePath(name)).size() > 44, "Empty native stem recording");
        window.enableStems(false);
        pump(100);
        require(!window.stemState()["ready"].toBool() &&
                    !window.stemState()["outputReady"].toBool(),
                "Disabled native worker remained visible");
        window.enableStems(true);
        state = waitFor([](const auto &value) {
            return value["ready"].toBool() && value["outputReady"].toBool();
        });
        require(tracksHave(state, 160), "Restart lost the shared spectrum configuration");
        require(window.saveSnapshot(QDir(output).filePath("native-restart.png")),
                "Cannot save restarted spectrum evidence");
        QFile summary(QDir(output).filePath("summary.json"));
        require(summary.open(QIODevice::WriteOnly | QIODevice::NewOnly),
                "Cannot create Qt summary");
        summary.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
        summary.close();
        const double soakSeconds = parser.value("soak-seconds").toDouble();
        if (soakSeconds > 0) {
            const auto preset = parser.value("performance");
            require(preset == "latency" || preset == "balanced" || preset == "quality",
                    "Invalid final preset");
            window.setStemPerformance(preset == "latency"   ? spectrum::StemPerformance::LowLatency
                                      : preset == "quality" ? spectrum::StemPerformance::Quality
                                                            : spectrum::StemPerformance::Balanced);
            waitFor([&](const auto &value) {
                return value["ready"].toBool() && value["outputReady"].toBool() &&
                       value["appliedPerformance"].toString() == preset;
            });
            QFile journal(QDir(output).filePath("soak-state.jsonl"));
            require(journal.open(QIODevice::WriteOnly | QIODevice::NewOnly),
                    "Soak evidence already exists");
            QElapsedTimer soak;
            soak.start();
            double nextReport = 0, lastProgress = 0;
            int changes = 0;
            bool stalled = false;
            double previousOutput = -1;
            QString previousModel;
            while (soak.elapsed() / 1000. < soakSeconds) {
                app.processEvents();
                state = window.stemState();
                const double elapsed = soak.elapsed() / 1000.;
                if (!stalled && elapsed > 1 && parser.value("stall-ms").toInt() > 0) {
                    stalled = true;
                    QThread::msleep(parser.value("stall-ms").toInt());
                }
                if (!state["error"].toString().isEmpty()) {
                    window.saveSnapshot(QDir(output).filePath("soak-error.png"));
                    throw std::runtime_error(state["error"].toString().toUtf8().constData());
                }
                if (parser.isSet("require-latest-visual") && state["outputReady"].toBool())
                    require(std::abs(state["visualSourceEndTime"].toDouble() -
                                     state["sourceEndTime"].toDouble()) < 1. / 44100,
                            "Display stopped consuming the freshest stem frame");
                const auto model = state["model"].toString();
                const auto countNow = state["outputCount"].toDouble();
                if (countNow != previousOutput || model != previousModel) {
                    lastProgress = elapsed;
                    previousOutput = countNow;
                    previousModel = model;
                }
                require(elapsed - lastProgress < 20,
                        "Qt native output stopped progressing during soak");
                if (elapsed >= nextReport) {
                    state["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                    state["soakElapsedSeconds"] = elapsed;
                    state["modelChanges"] = changes;
                    const auto row = QJsonDocument(state).toJson(QJsonDocument::Compact) + '\n';
                    require(journal.write(row) == row.size(), "Cannot write soak journal");
                    journal.flush();
                    nextReport = elapsed + 1;
                }
                if (parser.isSet("require-continuous") &&
                    (state["workerDroppedFrames"].toDouble() != 0 ||
                     state["outputDroppedFrames"].toDouble() != 0 ||
                     state["transportDroppedFrames"].toDouble() != 0)) {
                    QFile failure(QDir(output).filePath("continuity-failure.json"));
                    if (failure.open(QIODevice::WriteOnly))
                        failure.write(QJsonDocument(state).toJson());
                    throw std::runtime_error("Native Qt dropped audio during the soak");
                }
                if (QFileInfo::exists(QDir(output).filePath("stop")))
                    break;
                QThread::msleep(5);
            }
            journal.close();
            state = window.stemState();
            state["soakElapsedSeconds"] = soak.elapsed() / 1000.;
            state["modelChanges"] = changes;
            QFile finalState(QDir(output).filePath("soak-summary.json"));
            require(finalState.open(QIODevice::WriteOnly | QIODevice::NewOnly),
                    "Cannot write soak summary");
            finalState.write(QJsonDocument(state).toJson(QJsonDocument::Indented));
            finalState.close();
            require(window.saveSnapshot(QDir(output).filePath("soak-final.png")),
                    "Cannot save final soak evidence");
            std::cout << "Native Qt soak completed: " << soak.elapsed() / 1000. << " seconds, "
                      << changes << " model switches\n";
        }
        window.enableStems(false);
        std::cout << "Native Qt: three performance presets, startup, model errors, shared "
                     "controls, pause, recording and restart passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
