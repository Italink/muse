#include "ExampleWidget.h"
#include "ApplicationStyle.h"
#include <spectrum/Session.h>
#include <QtWidgets>
#include <windows.h>
#include <algorithm>
#include <cmath>
#include <iostream>
#include <stdexcept>
#include <vector>

namespace {
void require(bool value, const char *message)
{
    if (!value)
        throw std::runtime_error(message);
}
double cpuSeconds()
{
    FILETIME created{}, exited{}, kernel{}, user{};
    require(GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user),
            "Cannot read process time");
    const auto ticks = [](FILETIME value) {
        return (std::uint64_t(value.dwHighDateTime) << 32) | value.dwLowDateTime;
    };
    return (ticks(kernel) + ticks(user)) / 10000000.;
}
QJsonObject statistics(std::vector<double> values)
{
    if (values.empty())
        return {};
    std::sort(values.begin(), values.end());
    const auto at = [&](double fraction) {
        return values[std::min(values.size() - 1, std::size_t(fraction * (values.size() - 1)))];
    };
    return {
        {"count", int(values.size())}, {"p50", at(.5)}, {"p95", at(.95)}, {"max", values.back()}};
}
} // namespace
int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    configureDemoApplication(app);
    QTemporaryDir settings;
    require(settings.isValid(), "Cannot isolate settings");
    QSettings::setDefaultFormat(QSettings::IniFormat);
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, settings.path());
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"models", "Model bundle", "path"});
    parser.addOption({"runtime", "Native runtime", "path"});
    parser.addOption({"input", "Input file", "path"});
    parser.addOption({"output", "Evidence directory", "path"});
    parser.addOption({"seconds", "Measurement duration", "seconds", "4"});
    parser.addOption({"stall-ms", "One GUI stall", "ms", "0"});
    parser.addOption({"performance", "Performance preset", "preset", "latency"});
    parser.process(app);
    try {
        const auto folder = parser.value("output");
        require(QDir().mkpath(folder), "Cannot create evidence directory");
        QFile log(QDir(folder).filePath("frames.jsonl"));
        require(log.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Evidence already exists");
        ExampleWidget window;
        window.setSilent(true);
        window.setStemModelBundle(parser.value("models"));
        auto *source = window.findChild<QComboBox *>("source");
        require(source, "Missing source selection");
        source->setCurrentIndex(source->findData(int(spectrum::AudioSource::Stopped)));
        const auto preset = parser.value("performance");
        require(preset == "latency" || preset == "balanced" || preset == "quality",
                "Invalid preset");
        window.setStemRuntimeDirectory(parser.value("runtime"));
        window.setStemPerformance(preset == "latency"   ? spectrum::StemPerformance::LowLatency
                                  : preset == "quality" ? spectrum::StemPerformance::Quality
                                                        : spectrum::StemPerformance::Balanced);
        window.enableStems(true);
        window.show();
        QElapsedTimer preparation;
        preparation.start();
        while (!window.stemState()["ready"].toBool()) {
            app.processEvents();
            require(window.stemState()["error"].toString().isEmpty(), "Model preparation failed");
            require(preparation.elapsed() < 15000, "Model preparation timed out");
            QThread::msleep(1);
        }
        const auto previousStream = window.stemState()["streamId"].toString();
        window.openFile(parser.value("input"));
        auto *view = window.findChild<QWidget *>("stemView");
        require(view, "Missing stem view");
        while (window.stemState()["streamId"].toString() == previousStream ||
               window.stemState()["sourceEndTime"].toDouble() < .5) {
            app.processEvents();
            require(window.stemState()["error"].toString().isEmpty(), "Inference failed");
            require(preparation.elapsed() < 20000, "Audio did not start");
            QThread::msleep(1);
        }
        const auto initial = window.stemState();
        const auto initialCalls = initial["inferenceCount"].toDouble();
        const auto cpuStart = cpuSeconds();
        QElapsedTimer measure;
        measure.start();
        const QString names[] = {
            "nativeToSdkMs", "sdkToGuiMs", "nativeToGuiMs", "sdkToPaintMs", "nativeToPaintMs"};
        std::array<std::vector<double>, 5> observations;
        quint64 previous = 0;
        bool stalled = false;
        double maximumPending = 0;
        while (measure.elapsed() < parser.value("seconds").toDouble() * 1000) {
            app.processEvents();
            if (!stalled && measure.elapsed() >= 1000 && parser.value("stall-ms").toInt() > 0) {
                stalled = true;
                QThread::msleep(parser.value("stall-ms").toInt());
            }
            const auto count = view->property("paintOutputCount").toULongLong();
            if (count && count != previous) {
                const auto state = window.stemState();
                previous = count;
                maximumPending =
                    std::max(maximumPending, state["guiNotificationsMaxPending"].toDouble());
                require(state["error"].toString().isEmpty(), "Measured inference failed");
                if (state["visualOutputCount"].toDouble() == double(count)) {
                    for (int i = 0; i < 5; ++i)
                        observations[i].push_back(state[names[i]].toDouble());
                    log.write(QJsonDocument(state).toJson(QJsonDocument::Compact) + '\n');
                }
            }
            QThread::msleep(1);
        }
        const auto seconds = measure.elapsed() / 1000.;
        const auto cpu = cpuSeconds() - cpuStart;
        const auto final = window.stemState();
        QJsonObject summary{{"seconds", seconds},
                            {"cpuCorePercent", cpu / seconds * 100},
                            {"inferenceCalls", final["inferenceCount"].toDouble() - initialCalls},
                            {"performance", preset},
                            {"maxInferenceMs", final["maxInferenceMs"]},
                            {"maxPendingGuiNotifications", maximumPending},
                            {"guiNotificationsCoalesced", final["guiNotificationsCoalesced"]},
                            {"paintedFrames", int(observations[0].size())},
                            {"inputDrop", final["workerDroppedFrames"]},
                            {"outputDrop", final["outputDroppedFrames"]},
                            {"transportDrop", final["transportDroppedFrames"]}};
        for (int i = 0; i < 5; ++i)
            summary[names[i]] = statistics(observations[i]);
        require(observations[0].size() >= 50, "Insufficient timed frames");
        const auto context = preset == "latency" ? 21499 : preset == "quality" ? 85995 : 42998;
        require(final["contextFrames"].toInt() == context &&
                    final["hops"].toInt() == (preset == "latency" ? 1 : 2) &&
                    final["tracks"].toArray()[0].toObject()["heights"].toArray().size() == 256,
                "Probe changed the requested configuration");
        QFile result(QDir(folder).filePath("summary.json"));
        require(result.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Cannot write summary");
        result.write(QJsonDocument(summary).toJson());
        require(window.saveSnapshot(QDir(folder).filePath("client.png")), "Cannot write snapshot");
        require(final["workerDroppedFrames"].toInt() == 0 &&
                    final["outputDroppedFrames"].toInt() == 0 &&
                    final["transportDroppedFrames"].toInt() == 0,
                "Probe dropped audio");
        require(maximumPending <= 1, "GUI update notifications accumulated");
        if (stalled)
            require(final["guiNotificationsCoalesced"].toDouble() > 0,
                    "GUI stall did not exercise update coalescing");
        window.enableStems(false);
        std::cout << QJsonDocument(summary).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
