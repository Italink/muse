#include "ExampleWidget.h"
#include <QtWidgets>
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
        const int generation = value["generation"].toInt();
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
        auto* low = window.findChild<QDoubleSpinBox*>("effectLowFrequency");
        auto* high = window.findChild<QDoubleSpinBox*>("effectHighFrequency");
        require(low && high, "Frequency controls are missing");
        low->setValue(20000); high->setValue(10000); apply->click();
        value = state();
        require(!value["error"].toString().isEmpty() && value["parameters"].toObject()["lowFrequency"].toDouble() == 40,
            "Invalid effect settings replaced the active effect");
        std::cout << "Effect tuning, live playback, defaults and validation: OK\n";
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
