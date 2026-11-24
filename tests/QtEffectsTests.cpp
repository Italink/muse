#include "ExampleWidget.h"
#include "DemoDefaults.h"
#include <spectrum/Session.h>
#include <QtWidgets>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <array>
#include <algorithm>

void require(bool valid, const char *message)
{
    if (!valid)
        throw std::runtime_error(message);
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    try {
        require(argc > 1, "Missing music fixture");
        const auto peakBands = [](spectrum::AnalysisConfig config, int bands, double frequency) {
            config.bandCount = bands;
            config.adapt = false;
            spectrum::SpectrumAnalyzer analyzer(48000, 1, config);
            for (int position = 0; position < 48000; position += 256) {
                std::array<float, 256> block{};
                for (int i = 0; i < 256; ++i)
                    block[i] = float(
                        .2 * std::sin(6.283185307179586 * frequency * (position + i) / 48000));
                analyzer.push(block.data(), block.size());
            }
            const auto frame = analyzer.snapshot();
            const auto maximum = *std::max_element(frame.heights.begin(), frame.heights.end());
            return std::count_if(frame.heights.begin(), frame.heights.end(), [&](double height) {
                return height >= .5 * maximum;
            });
        };
        for (const int bands : {160, 1024})
            for (const auto frequency : {80., 220., 1000.})
                require(peakBands(demo::defaultAnalysisConfig(), bands, frequency) <=
                            peakBands({}, bands, frequency) + 2,
                        "Demo defaults broadened the confirmed spectrum peaks");
        QTemporaryDir temporary;
        require(temporary.isValid(), "Cannot create snapshot directory");
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, temporary.path());
        ExampleWidget window;
        window.setSilent(true);
        window.openFile(QString::fromLocal8Bit(argv[1]));
        window.show();
        const auto state = [&] {
            const auto path = temporary.path() + "/effects.png";
            require(window.saveSnapshot(path), "Cannot save UI snapshot");
            QFile json(path + ".json");
            require(json.open(QIODevice::ReadOnly), "Cannot read UI snapshot");
            return QJsonDocument::fromJson(json.readAll()).object();
        };
        const auto waitFor = [&](const auto &accept) {
            QElapsedTimer elapsed;
            elapsed.start();
            while (elapsed.elapsed() < 5000) {
                app.processEvents();
                const auto value = state();
                if (accept(value))
                    return value;
                QEventLoop loop;
                QTimer::singleShot(10, &loop, &QEventLoop::quit);
                loop.exec();
            }
            throw std::runtime_error("Effect controls did not reach the expected state");
        };
        auto value = waitFor(
            [](const auto &v) { return v["ready"].toBool() && v["position"].toDouble() > .15; });
        require(value["parameters"].toObject()["bandwidthOffset"].toDouble() == 1,
                "Startup changed the confirmed spectrum response");
        require(!value["nowPlaying"].toObject()["active"].toBool(),
                "External media information remained active for a file source");
        const auto rhythm = value["rhythm"].toObject();
        require(rhythm["samples"].toDouble() > 0 && rhythm["bandPower"].toArray().size() == 3,
                "Qt did not expose independent rhythm data");
        require(window.findChild<QWidget *>("rhythmView"), "Qt rhythm display is missing");
        const int generation = value["generation"].toInt();
        require(value["frameConfigRevision"] == value["appliedConfigRevision"],
                "Qt frame/configuration revisions disagree");
        require(window.findChild<QLabel *>("configurationState"),
                "Qt configuration feedback is missing");
        auto *width = window.findChild<QDoubleSpinBox *>("effectPeakWidth");
        auto *count = window.findChild<QSpinBox *>("effectBandCount");
        auto *response = window.findChild<QDoubleSpinBox *>("effectResponse");
        auto *reset = window.findChild<QPushButton *>("resetEffects");
        require(width && count && response && reset, "Effect controls are missing");
        require(!window.findChild<QPushButton *>("applyEffects"),
                "Effect tuning still requires an apply button");
        require(count->minimum() == 16 && count->maximum() == 2048,
                "Qt band count range is incorrect");
        require(count->value() == 256, "Default Qt spectrum count is not 256");
        width->setValue(2.5);
        value = waitFor([](const auto &v) {
            return v["parameters"].toObject()["peakWidth"].toDouble() == 2.5;
        });
        require(value["generation"].toInt() == generation,
                "Peak shaping restarted the audio source");
        count->setValue(32);
        response->setValue(2);
        value = waitFor([](const auto &v) {
            return v["heights"].toArray().size() == 32 && v["audioTime"].toDouble() > 0;
        });
        require(value["generation"].toInt() == generation,
                "Layout tuning restarted the audio source");
        count->setValue(2048);
        value = waitFor([](const auto &v) {
            return v["ready"].toBool() && v["heights"].toArray().size() == 2048;
        });
        require(value["generation"].toInt() == generation,
                "Maximum band count restarted the audio source");
        count->setValue(2047);
        value = waitFor([](const auto &v) {
            return v["ready"].toBool() && v["heights"].toArray().size() == 2047;
        });
        require(value["error"].toString().isEmpty(), "Non-power-of-two band count failed");
        reset->click();
        value = waitFor([](const auto &v) {
            return v["heights"].toArray().size() == 256 &&
                   v["parameters"].toObject()["peakWidth"].toDouble() == 1.5 &&
                   v["parameters"].toObject()["bandwidthOffset"].toDouble() == 1;
        });
        require(value["error"].toString().isEmpty(), "Restoring the default effect left an error");
        auto *play = window.findChild<QPushButton *>("playbackToggle");
        auto *gain = window.findChild<QDoubleSpinBox *>("effectGain");
        require(play && gain, "Playback or gain controls are missing");
        play->click();
        value = waitFor([](const auto &v) { return v["paused"].toBool(); });
        const auto pausedRevision = value["frameConfigRevision"].toInteger();
        const auto pausedTime = value["audioTime"].toDouble();
        width->setValue(3);
        value = waitFor(
            [&](const auto &v) { return v["targetConfigRevision"].toInteger() > pausedRevision; });
        const auto pendingRevision = value["targetConfigRevision"].toInteger();
        auto *contrast = window.findChild<QDoubleSpinBox *>("effectContrast");
        auto *floor = window.findChild<QDoubleSpinBox *>("effectFloor");
        auto *bodyMix = window.findChild<QDoubleSpinBox *>("effectBodyMix");
        auto *adapt = window.findChild<QCheckBox *>("effectAdapt");
        require(contrast && floor && bodyMix && adapt, "Automatic effect controls are missing");
        width->setValue(4);
        gain->setValue(3);
        contrast->setValue(1.4);
        floor->setValue(5);
        bodyMix->setValue(70);
        adapt->setChecked(false);
        value = waitFor(
            [&](const auto &v) { return v["targetConfigRevision"].toInteger() > pendingRevision; });
        require(value["frameConfigRevision"].toInteger() == pausedRevision &&
                    value["audioTime"].toDouble() == pausedTime,
                "Qt recomputed a paused frame with a pending effect");
        require(value["targetConfigRevision"].toInteger() == pendingRevision + 1,
                "Changes in one UI refresh were not coalesced");
        play->click();
        value = waitFor([](const auto &v) {
            return v["frameConfigRevision"] == v["targetConfigRevision"] &&
                   v["parameters"].toObject()["gainDb"].toDouble() == 3;
        });
        const auto parameters = value["parameters"].toObject();
        require(parameters["peakWidth"].toDouble() == 4 &&
                    parameters["contrast"].toDouble() == 1.4 &&
                    parameters["valleyFloor"].toDouble() == .05 &&
                    parameters["toneWeight"].toDouble() == .7 && !parameters["adapt"].toBool(),
                "Automatic tuning lost pending effect fields");
        require(value["generation"].toInt() == generation, "Pending effect restarted the source");
        reset->click();
        value = waitFor([](const auto &v) {
            return v["parameters"].toObject()["gainDb"].toDouble() == 0 &&
                   v["frameConfigRevision"] == v["targetConfigRevision"];
        });
        auto *low = window.findChild<QDoubleSpinBox *>("effectLowFrequency");
        auto *high = window.findChild<QDoubleSpinBox *>("effectHighFrequency");
        require(low && high, "Frequency controls are missing");
        low->setValue(20000);
        high->setValue(10000);
        value = state();
        require(!value["error"].toString().isEmpty() &&
                    value["parameters"].toObject()["lowFrequency"].toDouble() == 40,
                "Invalid effect settings replaced the active effect");
        high->setValue(24000);
        waitFor([](const auto &v) {
            return v["error"].toString().isEmpty() &&
                   v["parameters"].toObject()["lowFrequency"].toDouble() == 20000;
        });
        reset->click();
        const auto clickPath = temporary.path() + "/rhythm.wav";
        window.selectMicrophone("muse-invalid-microphone");
        value = waitFor([](const auto &v) {
            return v["source"].toInt() == int(spectrum::AudioSource::Microphone) &&
                   !v["error"].toString().isEmpty();
        });
        require(value["inputControlsEnabled"].toBool() &&
                    !value["deviceControlsEnabled"].toBool() &&
                    value["deviceId"].toString() == "muse-invalid-microphone" &&
                    value["inputDeviceSelection"].toString() == "muse-invalid-microphone",
                "Qt microphone source did not retain its selection or disable output controls");
        require(window.findChild<QComboBox *>("inputDevice"), "Qt microphone selector is missing");
        require(!value["nowPlaying"].toObject()["active"].toBool(),
                "External media information remained active for a microphone");
        window.selectMixed("muse-invalid-mixed-output", "muse-invalid-mixed-input");
        value = waitFor([](const auto &v) {
            return v["source"].toInt() == int(spectrum::AudioSource::Mixed) &&
                   !v["error"].toString().isEmpty();
        });
        require(value["deviceControlsEnabled"].toBool() && value["inputControlsEnabled"].toBool() &&
                    value["deviceSelection"].toString() == "muse-invalid-mixed-output" &&
                    value["inputDeviceSelection"].toString() == "muse-invalid-mixed-input",
                "Qt mixed capture did not expose independent endpoint controls");
        QFile click(clickPath);
        require(click.open(QIODevice::WriteOnly), "Cannot create rhythm audio fixture");
        QDataStream wave(&click);
        wave.setByteOrder(QDataStream::LittleEndian);
        wave.writeRawData("RIFF", 4);
        wave << quint32(36 + 48000 * 8 * 2);
        wave.writeRawData("WAVEfmt ", 8);
        wave << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000)
             << quint16(2) << quint16(16);
        wave.writeRawData("data", 4);
        wave << quint32(48000 * 8 * 2);
        for (int i = 0; i < 48000 * 8; ++i) {
            const double t = double(i % 24000) / 48000;
            wave << qint16(t < .015 ? 16000 * std::exp(-t / .004) *
                                          std::sin(6.283185307179586 * 3000 * t)
                                    : 0);
        }
        require(wave.status() == QDataStream::Ok, "Cannot write rhythm audio fixture");
        click.close();
        window.openFile(clickPath);
        value = waitFor([](const auto &v) {
            const auto r = v["rhythm"].toObject();
            return r["tempoBpm"].toDouble() > 115 && r["beatCount"].toDouble() > 0;
        });
        const auto locked = value["rhythm"].toObject();
        require(locked["tempoBpm"].toDouble() < 125 && locked["confidence"].toDouble() >= .35,
                "Qt did not publish the known audio tempo");
        count->setValue(17);
        value = waitFor([](const auto &v) { return v["heights"].toArray().size() == 17; });
        require(value["rhythm"].toObject()["samples"].toDouble() >= locked["samples"].toDouble() &&
                    value["rhythm"].toObject()["tempoBpm"].toDouble() > 115,
                "Qt layout tuning interrupted acquired rhythm tracking");
        reset->click();
        waitFor([](const auto &v) {
            return v["heights"].toArray().size() == 256 &&
                   v["rhythm"].toObject()["tempoBpm"].toDouble() > 115;
        });
        if (argc > 2)
            require(window.saveSnapshot(QString::fromLocal8Bit(argv[2])),
                    "Cannot save requested Qt rhythm preview");
        std::cout << "Effect tuning, live playback, defaults and validation: OK\n";
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
