#include "ExampleWidget.h"
#include <Spectrum/Session.h>
#include <QtWidgets>
#include <cmath>
#include <iostream>
#include <stdexcept>

void require(bool valid, const char* message) { if (!valid) throw std::runtime_error(message); }

int main(int argc, char** argv)
{
    QApplication app(argc, argv);
    try {
        require(argc > 1, "Missing music fixture");
        QTemporaryDir temporary; require(temporary.isValid(), "Cannot create snapshot directory");
        ExampleWidget window; window.setSilent(true); window.openFile(QString::fromLocal8Bit(argv[1])); window.show();
        const auto state = [&] {
            const auto path = temporary.path() + "/effects.png";
            require(window.saveSnapshot(path), "Cannot save UI snapshot");
            QFile json(path + ".json"); require(json.open(QIODevice::ReadOnly), "Cannot read UI snapshot");
            return QJsonDocument::fromJson(json.readAll()).object();
        };
        const auto waitFor = [&](const auto& accept) {
            QElapsedTimer elapsed; elapsed.start();
            while (elapsed.elapsed() < 5000) {
                app.processEvents(); const auto value = state(); if (accept(value)) return value;
                QEventLoop loop; QTimer::singleShot(10, &loop, &QEventLoop::quit); loop.exec();
            }
            throw std::runtime_error("Effect controls did not reach the expected state");
        };
        auto value = waitFor([](const auto& v) { return v["ready"].toBool() && v["position"].toDouble() > .15; });
        const auto rhythm = value["rhythm"].toObject();
        require(rhythm["samples"].toDouble() > 0 && rhythm["bandPower"].toArray().size() == 3,
            "Qt did not expose independent rhythm data");
        require(window.findChild<QWidget*>("rhythmView"), "Qt rhythm display is missing");
        const int generation = value["generation"].toInt();
        require(value["frameConfigRevision"] == value["appliedConfigRevision"], "Qt frame/configuration revisions disagree");
        require(window.findChild<QLabel*>("configurationState"), "Qt configuration feedback is missing");
        auto* width = window.findChild<QDoubleSpinBox*>("effectPeakWidth");
        auto* count = window.findChild<QSpinBox*>("effectBandCount");
        auto* response = window.findChild<QDoubleSpinBox*>("effectResponse");
        auto* apply = window.findChild<QPushButton*>("applyEffects");
        auto* reset = window.findChild<QPushButton*>("resetEffects");
        require(width && count && response && apply && reset, "Effect controls are missing");
        width->setValue(2.5); apply->click();
        value = waitFor([](const auto& v) { return v["parameters"].toObject()["peakWidth"].toDouble() == 2.5; });
        require(value["generation"].toInt() == generation, "Peak shaping restarted the audio source");
        count->setValue(32); response->setValue(2); apply->click();
        value = waitFor([](const auto& v) { return v["heights"].toArray().size() == 32 && v["audioTime"].toDouble() > 0; });
        require(value["generation"].toInt() == generation, "Layout tuning restarted the audio source");
        reset->click();
        value = waitFor([](const auto& v) { return v["heights"].toArray().size() == 64 && v["parameters"].toObject()["peakWidth"].toDouble() == 1.5; });
        require(value["error"].toString().isEmpty(), "Restoring the default effect left an error");
        auto* play = window.findChild<QPushButton*>("playbackToggle");
        auto* gain = window.findChild<QDoubleSpinBox*>("effectGain");
        require(play && gain, "Playback or gain controls are missing");
        play->click(); value = waitFor([](const auto& v) { return v["paused"].toBool(); });
        const auto pausedRevision = value["frameConfigRevision"], pausedTime = value["audioTime"];
        width->setValue(3); apply->click();
        value = waitFor([&](const auto& v) { return v["targetConfigRevision"].toInteger() > pausedRevision.toInteger(); });
        const auto pendingRevision = value["targetConfigRevision"];
        width->setValue(4); gain->setValue(3);
        value = waitFor([&](const auto& v) { return v["targetConfigRevision"].toInteger() > pendingRevision.toInteger(); });
        require(value["frameConfigRevision"] == pausedRevision && value["audioTime"] == pausedTime,
            "Qt recomputed a paused frame with a pending effect");
        play->click();
        value = waitFor([](const auto& v) { return v["frameConfigRevision"] == v["targetConfigRevision"] && v["parameters"].toObject()["gainDb"].toDouble() == 3; });
        require(value["parameters"].toObject()["peakWidth"].toDouble() == 3,
            "Immediate gain submission overwrote pending effect fields or committed a UI draft");
        require(value["generation"].toInt() == generation, "Pending effect restarted the source");
        reset->click();
        value = waitFor([](const auto& v) { return v["parameters"].toObject()["gainDb"].toDouble() == 0 && v["frameConfigRevision"] == v["targetConfigRevision"]; });
        auto* low = window.findChild<QDoubleSpinBox*>("effectLowFrequency");
        auto* high = window.findChild<QDoubleSpinBox*>("effectHighFrequency");
        require(low && high, "Frequency controls are missing");
        low->setValue(20000); high->setValue(10000); apply->click();
        value = state();
        require(!value["error"].toString().isEmpty() && value["parameters"].toObject()["lowFrequency"].toDouble() == 40,
            "Invalid effect settings replaced the active effect");
        reset->click();
        const auto clickPath = temporary.path() + "/rhythm.wav";
        window.selectMicrophone("SpectrumEngine-invalid-microphone");
        value = waitFor([](const auto& v) { return v["source"].toInt() == int(spectrum::AudioSource::Microphone) && !v["error"].toString().isEmpty(); });
        require(value["inputControlsEnabled"].toBool() && !value["deviceControlsEnabled"].toBool() &&
            value["deviceId"].toString() == "SpectrumEngine-invalid-microphone" &&
            value["inputDeviceSelection"].toString() == "SpectrumEngine-invalid-microphone",
            "Qt microphone source did not retain its selection or disable output controls");
        require(window.findChild<QComboBox*>("inputDevice"), "Qt microphone selector is missing");
        QFile click(clickPath); require(click.open(QIODevice::WriteOnly), "Cannot create rhythm audio fixture");
        QDataStream wave(&click); wave.setByteOrder(QDataStream::LittleEndian);
        wave.writeRawData("RIFF", 4); wave << quint32(36 + 48000 * 8 * 2); wave.writeRawData("WAVEfmt ", 8);
        wave << quint32(16) << quint16(1) << quint16(1) << quint32(48000) << quint32(96000) << quint16(2) << quint16(16);
        wave.writeRawData("data", 4); wave << quint32(48000 * 8 * 2);
        for (int i = 0; i < 48000 * 8; ++i) {
            const double t = double(i % 24000) / 48000;
            wave << qint16(t < .015 ? 16000 * std::exp(-t / .004) * std::sin(6.283185307179586 * 3000 * t) : 0);
        }
        require(wave.status() == QDataStream::Ok, "Cannot write rhythm audio fixture"); click.close();
        window.openFile(clickPath);
        value = waitFor([](const auto& v) { const auto r = v["rhythm"].toObject(); return r["tempoBpm"].toDouble() > 115 && r["beatCount"].toDouble() > 0; });
        const auto locked = value["rhythm"].toObject();
        require(locked["tempoBpm"].toDouble() < 125 && locked["confidence"].toDouble() >= .35,
            "Qt did not publish the known audio tempo");
        count->setValue(17); apply->click();
        value = waitFor([](const auto& v) { return v["heights"].toArray().size() == 17; });
        require(value["rhythm"].toObject()["samples"].toDouble() >= locked["samples"].toDouble() &&
            value["rhythm"].toObject()["tempoBpm"].toDouble() > 115,
            "Qt layout tuning interrupted acquired rhythm tracking");
        reset->click();
        waitFor([](const auto& v) { return v["heights"].toArray().size() == 64 && v["rhythm"].toObject()["tempoBpm"].toDouble() > 115; });
        if (argc > 2) require(window.saveSnapshot(QString::fromLocal8Bit(argv[2])), "Cannot save requested Qt rhythm preview");
        std::cout << "Effect tuning, live playback, defaults and validation: OK\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
