#include "NativeStemControllerPrivate.h"
#include <QCoreApplication>
#include <QCommandLineParser>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QDataStream>
#include <QSaveFile>
#include <windows.h>
#include <psapi.h>
#include <mmsystem.h>
#include <dxgi1_4.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
using Controller = spectrum::stems::NativeStemController;
using Clock = std::chrono::steady_clock;
double seconds(Clock::duration value)
{
    return std::chrono::duration<double>(value).count();
}
double cpuSeconds()
{
    FILETIME creation, exit, kernel, user;
    if (!GetProcessTimes(GetCurrentProcess(), &creation, &exit, &kernel, &user))
        return 0;
    ULARGE_INTEGER k{}, u{};
    k.LowPart = kernel.dwLowDateTime;
    k.HighPart = kernel.dwHighDateTime;
    u.LowPart = user.dwLowDateTime;
    u.HighPart = user.dwHighDateTime;
    return (k.QuadPart + u.QuadPart) / 1e7;
}
QJsonObject memory(int selectedAdapter)
{
    PROCESS_MEMORY_COUNTERS_EX value{};
    value.cb = sizeof(value);
    GetProcessMemoryInfo(
        GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&value), sizeof(value));
    QJsonObject result{{"workingSetMiB", value.WorkingSetSize / 1048576.},
                       {"privateMiB", value.PrivateUsage / 1048576.},
                       {"peakWorkingSetMiB", value.PeakWorkingSetSize / 1048576.}};
    using Microsoft::WRL::ComPtr;
    struct Adapter {
        ComPtr<IDXGIAdapter3> device;
        QString name;
        UINT index;
        bool software;
    };
    static const auto adapters = [] {
        std::vector<Adapter> found;
        ComPtr<IDXGIFactory1> factory;
        if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))))
            return found;
        for (UINT index = 0;; ++index) {
            ComPtr<IDXGIAdapter1> adapter;
            if (factory->EnumAdapters1(index, adapter.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
                break;
            ComPtr<IDXGIAdapter3> extended;
            DXGI_ADAPTER_DESC1 description{};
            if (adapter && SUCCEEDED(adapter->GetDesc1(&description)) &&
                SUCCEEDED(adapter.As(&extended)))
                found.push_back({std::move(extended),
                                 QString::fromWCharArray(description.Description),
                                 index,
                                 bool(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)});
        }
        return found;
    }();
    std::uint64_t local = 0, nonlocal = 0;
    bool available = false;
    QJsonArray adapterRows;
    for (const auto &adapter : adapters) {
        DXGI_QUERY_VIDEO_MEMORY_INFO video{};
        std::uint64_t adapterLocal = 0, adapterNonlocal = 0;
        const bool valid = SUCCEEDED(
            adapter.device->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &video));
        if (valid)
            adapterLocal = video.CurrentUsage;
        if (SUCCEEDED(adapter.device->QueryVideoMemoryInfo(
                0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &video)))
            adapterNonlocal = video.CurrentUsage;
        adapterRows.append(QJsonObject{{"index", int(adapter.index)},
                                       {"name", adapter.name},
                                       {"software", adapter.software},
                                       {"localMiB", adapterLocal / 1048576.},
                                       {"nonlocalMiB", adapterNonlocal / 1048576.},
                                       {"available", valid}});
        if (!adapter.software && (selectedAdapter < 0 || int(adapter.index) == selectedAdapter) &&
            valid) {
            local += adapterLocal;
            nonlocal += adapterNonlocal;
            available = true;
        }
    }
    if (available) {
        result["gpuLocalMiB"] = local / 1048576.;
        result["gpuNonlocalMiB"] = nonlocal / 1048576.;
    }
    result["gpuAdapters"] = adapterRows;
    return result;
}
void require(bool valid, const char *text)
{
    if (!valid)
        throw std::runtime_error(text);
}
void writeJson(QFile &file, const QJsonObject &value)
{
    const auto bytes = QJsonDocument(value).toJson(QJsonDocument::Compact) + '\n';
    require(file.write(bytes) == bytes.size(), "Cannot write measurement log");
    file.flush();
}
QJsonObject percentiles(std::vector<double> values)
{
    if (values.empty())
        return {};
    std::sort(values.begin(), values.end());
    const auto at = [&](double q) {
        return values[std::min(values.size() - 1, std::size_t(q * (values.size() - 1)))];
    };
    return {{"count", double(values.size())},
            {"p50", at(.5)},
            {"p95", at(.95)},
            {"p99", at(.99)},
            {"max", values.back()}};
}
} // namespace

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOption({"model", "Split ONNX model", "path"});
    parser.addOption({"runtime", "Native ORT DLL directory", "path"});
    parser.addOption({"input", "Interleaved float32 stereo raw PCM to loop", "path"});
    parser.addOption({"output", "Measurement directory", "path"});
    parser.addOption({"provider", "cpu, directml or cuda", "provider", "directml"});
    parser.addOption({"gpu-device", "DirectML adapter or CUDA device index", "index", "0"});
    parser.addOption({"list-gpus", "List Windows DXGI adapters and exit"});
    parser.addOption({"hops", "Contiguous output hops", "count", "4"});
    parser.addOption({"margin", "Extra right margin in hops", "count", "0"});
    parser.addOption({"rate", "Raw input sample rate", "rate", "44100"});
    parser.addOption({"mono", "Downmix input to mono before submission"});
    parser.addOption({"seconds", "Paced measurement duration", "seconds", "60"});
    parser.addOption({"reset-every", "Create a new stream periodically", "seconds", "0"});
    parser.addOption({"profile-every", "Cycle 1/2/4/8 hops periodically", "seconds", "0"});
    parser.addOption({"pause-every", "Pause and reset periodically", "seconds", "0"});
    parser.addOption({"pause-for", "Pause duration", "seconds", "0.5"});
    parser.addOption({"require-continuous", "Fail on drops or unexpected discontinuities"});
    parser.addOption(
        {"record-seconds", "Write the first separated seconds as five FLOAT WAVs", "seconds", "0"});
    parser.addOption(
        {"require-idle-skip", "Require exact silence output without recurring network inference"});
    parser.addOption(
        {"require-idle-wake", "Require both silent bypass and active music inference"});
    parser.addOption(
        {"disable-fft-cache", "Disable overlapping input FFT reuse for a measured comparison"});
    parser.process(app);
    try {
        if (parser.isSet("list-gpus")) {
            Microsoft::WRL::ComPtr<IDXGIFactory1> factory;
            require(SUCCEEDED(CreateDXGIFactory1(IID_PPV_ARGS(factory.GetAddressOf()))),
                    "Cannot list DXGI adapters");
            QJsonArray adapters;
            for (UINT index = 0;; ++index) {
                Microsoft::WRL::ComPtr<IDXGIAdapter1> adapter;
                if (factory->EnumAdapters1(index, adapter.GetAddressOf()) == DXGI_ERROR_NOT_FOUND)
                    break;
                DXGI_ADAPTER_DESC1 description{};
                if (!adapter || FAILED(adapter->GetDesc1(&description)))
                    continue;
                adapters.append(QJsonObject{
                    {"index", int(index)},
                    {"name", QString::fromWCharArray(description.Description)},
                    {"dedicatedMiB", description.DedicatedVideoMemory / 1048576.},
                    {"sharedMiB", description.SharedSystemMemory / 1048576.},
                    {"software", bool(description.Flags & DXGI_ADAPTER_FLAG_SOFTWARE)}});
            }
            std::cout << QJsonDocument(adapters).toJson().constData();
            return 0;
        }
        const int rate = parser.value("rate").toInt(), channels = parser.isSet("mono") ? 1 : 2;
        const double duration = parser.value("seconds").toDouble(),
                     resetEvery = parser.value("reset-every").toDouble();
        const double profileEvery = parser.value("profile-every").toDouble(),
                     pauseEvery = parser.value("pause-every").toDouble();
        const double pauseFor = parser.value("pause-for").toDouble();
        require(rate >= 8000 && rate <= 192000 && duration > 0,
                "Invalid measurement format or duration");
        QFile pcm(parser.value("input"));
        require(pcm.open(QIODevice::ReadOnly), "Cannot read PCM fixture");
        const auto bytes = pcm.readAll();
        require(bytes.size() >= 8 && bytes.size() % 8 == 0, "Expected stereo float32 raw PCM");
        std::vector<float> input(bytes.size() / sizeof(float));
        std::memcpy(input.data(), bytes.data(), bytes.size());
        const auto inputFrames = input.size() / 2;
        const auto folder = parser.value("output");
        require(QDir().mkpath(folder), "Cannot create output directory");
        QFile log(QDir(folder).filePath("status.jsonl"));
        require(log.open(QIODevice::WriteOnly | QIODevice::NewOnly), "Measurement already exists");
        spectrum::stems::NativeSeparator::Options options;
        options.modelPath = parser.value("model").toStdWString();
        options.runtimeDirectory = parser.value("runtime").toStdWString();
        options.gpuDevice = parser.value("gpu-device").toInt();
        options.reuseInputTransforms = !parser.isSet("disable-fft-cache");
        const auto provider = parser.value("provider");
        require(provider == "cpu" || provider == "directml" || provider == "cuda",
                "Invalid provider");
        options.provider = provider == "cuda" ? spectrum::stems::NativeSeparator::Provider::Cuda
                           : provider == "directml"
                               ? spectrum::stems::NativeSeparator::Provider::DirectML
                               : spectrum::stems::NativeSeparator::Provider::Cpu;
        Controller controller;
        Controller::Scheduling scheduling{parser.value("hops").toInt(),
                                          parser.value("margin").toInt()};
        controller.configure(scheduling);
        const auto loadBegin = Clock::now();
        controller.start(options);
        while (!controller.status().ready) {
            const auto state = controller.status();
            require(state.state != "error", state.error.c_str());
            require(seconds(Clock::now() - loadBegin) < 120, "Native loading timed out");
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }
        const auto loadSeconds = seconds(Clock::now() - loadBegin);
        timeBeginPeriod(1);
        struct Timer {
            ~Timer()
            {
                timeEndPeriod(1);
            }
        } timer;
        const double cpuBegin = cpuSeconds();
        const auto begin = Clock::now();
        auto nextInput = begin, lastReport = begin;
        std::uint64_t position = 0, stream = 1, outputFrames = 0, outputCount = 0, inputCount = 0,
                      unexpectedGaps = 0, epochChanges = 0;
        std::uint64_t lastEpoch = 0, resets = 0, profileChanges = 0, pauses = 0, recordedFrames = 0;
        const auto recordLimit = std::uint64_t(
            std::max(0., parser.value("record-seconds").toDouble()) * Controller::Rate);
        std::array<std::unique_ptr<QFile>, 5> audioFiles;
        if (recordLimit) {
            const char *names[] = {"drums", "bass", "other", "vocals", "mixture"};
            for (int index = 0; index < 5; ++index) {
                auto file = std::make_unique<QFile>(
                    QDir(folder).filePath(QString::fromUtf8(names[index]) + ".wav"));
                require(file->open(QIODevice::WriteOnly | QIODevice::NewOnly),
                        "Cannot create audio evidence");
                QDataStream out(file.get());
                out.setByteOrder(QDataStream::LittleEndian);
                out.writeRawData("RIFF", 4);
                out << quint32(36);
                out.writeRawData("WAVEfmt ", 8);
                out << quint32(16) << quint16(3) << quint16(2) << quint32(Controller::Rate)
                    << quint32(Controller::Rate * 8) << quint16(8) << quint16(32);
                out.writeRawData("data", 4);
                out << quint32(0);
                audioFiles[index] = std::move(file);
            }
        }
        double firstSourceTime = -1;
        double lastEnd = -1, lastOutputWall = -1, maxMixtureError = 0, maxAbs = 0, maxSilence = 0;
        double nextReset = resetEvery, nextProfile = profileEvery, nextPause = pauseEvery;
        std::vector<double> inference, lag, queue, outputIntervals, stft, core, istft;
        const int factors[] = {1, 2, 4, 8};
        int factorIndex = 0;
        const auto observe = [&] {
            Controller::Output value;
            while (controller.take(value)) {
                if (value.generation != controller.status().generation || value.streamId != stream)
                    continue;
                const double now = seconds(Clock::now() - begin);
                if (firstSourceTime < 0)
                    firstSourceTime = value.sourceTime;
                if (lastOutputWall >= 0) {
                    const auto interval = (now - lastOutputWall) * 1000;
                    outputIntervals.push_back(interval);
                    maxSilence = std::max(maxSilence, interval);
                }
                lastOutputWall = now;
                if (lastEpoch != value.epoch) {
                    ++epochChanges;
                    lastEpoch = value.epoch;
                    lastEnd = -1;
                }
                if (lastEnd >= 0 && std::abs(lastEnd - value.sourceTime) > 1. / Controller::Rate)
                    ++unexpectedGaps;
                lastEnd = value.sourceTime + value.frames / double(Controller::Rate);
                const double inputTime = double(position) / rate;
                lag.push_back(std::max(0., (inputTime - lastEnd) * 1000));
                queue.push_back(value.queueMs);
                inference.push_back(value.inferenceMs);
                stft.push_back(value.stftMs);
                core.push_back(value.coreMs);
                istft.push_back(value.istftMs);
                for (auto sample : value.audio) {
                    require(std::isfinite(sample), "Non-finite stem output");
                    maxAbs = std::max(maxAbs, std::abs(double(sample)));
                }
                require(maxAbs < 16, "Native model output amplitude is invalid");
                if (rate == Controller::Rate) {
                    const auto first = std::uint64_t(std::llround(value.sourceTime * rate));
                    for (int frame = 0; frame < value.frames; ++frame)
                        for (int ch = 0; ch < 2; ++ch) {
                            const auto index = std::size_t((first + frame) % inputFrames) * 2;
                            const double expected = channels == 1
                                                        ? .5 * (input[index] + input[index + 1])
                                                        : input[index + ch];
                            maxMixtureError = std::max(
                                maxMixtureError,
                                std::abs(expected -
                                         value.audio[4 * 2 * Controller::Frames + frame * 2 + ch]));
                        }
                }
                outputFrames += value.frames;
                ++outputCount;
                if (recordedFrames < recordLimit) {
                    const auto frames =
                        std::min(std::uint64_t(value.frames), recordLimit - recordedFrames);
                    for (int index = 0; index < 5; ++index)
                        require(audioFiles[index]->write(
                                    reinterpret_cast<const char *>(value.audio.data() +
                                                                   index * 2 * Controller::Frames),
                                    frames * 8) == qint64(frames * 8),
                                "Cannot write audio evidence");
                    recordedFrames += frames;
                }
            }
        };
        while (seconds(Clock::now() - begin) < duration) {
            const auto now = Clock::now();
            const double elapsed = seconds(now - begin);
            if (resetEvery > 0 && elapsed >= nextReset) {
                controller.reset();
                position = 0;
                ++stream;
                ++resets;
                lastEnd = -1;
                lastEpoch = 0;
                nextReset += resetEvery;
                nextInput = now;
            }
            if (profileEvery > 0 && elapsed >= nextProfile) {
                scheduling.hops = factors[factorIndex++ % 4];
                controller.configure(scheduling);
                ++profileChanges;
                lastEnd = -1;
                lastEpoch = 0;
                nextProfile += profileEvery;
            }
            if (pauseEvery > 0 && elapsed >= nextPause) {
                controller.reset();
                ++pauses;
                lastEnd = -1;
                lastEpoch = 0;
                std::this_thread::sleep_for(std::chrono::duration<double>(pauseFor));
                nextInput = Clock::now();
                nextPause += pauseEvery;
            }
            if (now >= nextInput) {
                spectrum::PcmBlock block;
                block.frames = spectrum::PcmBlock::CapacityFrames;
                block.format = {rate, channels};
                block.clock = {stream, position, rate, double(position) / rate};
                for (std::size_t frame = 0; frame < block.frames; ++frame) {
                    const auto index = std::size_t((position + frame) % inputFrames) * 2;
                    if (channels == 1)
                        block.samples[frame] = .5f * (input[index] + input[index + 1]);
                    else {
                        block.samples[frame * 2] = input[index];
                        block.samples[frame * 2 + 1] = input[index + 1];
                    }
                }
                controller.submit(block);
                position += block.frames;
                ++inputCount;
                nextInput += std::chrono::duration_cast<Clock::duration>(
                    std::chrono::duration<double>(double(block.frames) / rate));
            }
            observe();
            const auto state = controller.status();
            require(state.state != "error", state.error.c_str());
            if (seconds(now - lastReport) >= 1) {
                auto row = memory(options.gpuDevice);
                row["utc"] = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
                row["elapsedSeconds"] = elapsed;
                row["state"] = QString::fromStdString(state.state);
                row["provider"] = QString::fromStdString(state.provider);
                row["outputFrames"] = double(outputFrames);
                row["inputFrames"] = double(inputCount * spectrum::PcmBlock::CapacityFrames);
                row["sourceStream"] = double(stream);
                row["hops"] = scheduling.hops;
                row["inferenceCount"] = double(state.inferenceCount);
                row["skippedInferenceCount"] = double(state.skippedInferenceCount);
                row["resetInputFrames"] = double(state.resetInputFrames);
                row["resetOutputFrames"] = double(state.resetOutputFrames);
                row["inferenceMs"] = state.inferenceMs;
                row["queueMs"] = state.queueMs;
                row["stftMs"] = state.stftMs;
                row["coreMs"] = state.coreMs;
                row["istftMs"] = state.istftMs;
                row["droppedInputFrames"] = double(state.droppedFrames);
                row["droppedOutputFrames"] = double(state.droppedOutputFrames);
                row["maxAbsSample"] = maxAbs;
                row["cpuCorePercent"] = (cpuSeconds() - cpuBegin) / elapsed * 100;
                row["unexpectedGaps"] = double(unexpectedGaps);
                row["epochChanges"] = double(epochChanges);
                writeJson(log, row);
                lastReport = now;
            }
            if (Clock::now() < nextInput)
                std::this_thread::sleep_until(
                    std::min(nextInput, Clock::now() + std::chrono::milliseconds(2)));
        }
        const auto end = Clock::now();
        observe();
        const auto state = controller.status();
        const double wall = seconds(end - begin), cpu = cpuSeconds() - cpuBegin;
        auto report = memory(options.gpuDevice);
        report["provider"] = QString::fromStdString(state.provider);
        report["model"] = parser.value("model");
        report["loadAndWarmSeconds"] = loadSeconds;
        report["wallSeconds"] = wall;
        report["cpuSeconds"] = cpu;
        report["modelFamily"] = QString::fromStdString(state.modelFamily);
        report["gpuDevice"] = options.gpuDevice;
        report["reuseInputTransforms"] = options.reuseInputTransforms;
        report["cpuCorePercent"] = cpu / wall * 100;
        report["cpuMachinePercent"] =
            cpu / wall / GetActiveProcessorCount(ALL_PROCESSOR_GROUPS) * 100;
        report["inputFrames"] = double(inputCount * spectrum::PcmBlock::CapacityFrames);
        report["outputFrames"] = double(outputFrames);
        report["sampleRate"] = rate;
        report["channels"] = channels;
        report["hops"] = scheduling.hops;
        report["marginHops"] = scheduling.marginHops;
        report["inferenceCount"] = double(state.inferenceCount);
        report["outputPackets"] = double(outputCount);
        report["skippedInferenceCount"] = double(state.skippedInferenceCount);
        report["processId"] = double(GetCurrentProcessId());
        report["resetInputFrames"] = double(state.resetInputFrames);
        report["resetOutputFrames"] = double(state.resetOutputFrames);
        report["droppedInputFrames"] = double(state.droppedFrames);
        report["droppedOutputFrames"] = double(state.droppedOutputFrames);
        report["unexpectedGaps"] = double(unexpectedGaps);
        report["epochChanges"] = double(epochChanges);
        report["resets"] = double(resets);
        report["profileChanges"] = double(profileChanges);
        report["pauses"] = double(pauses);
        report["maxMixtureAlignmentError"] = maxMixtureError;
        report["maxAbsSample"] = maxAbs;
        report["maxOutputIntervalMs"] = maxSilence;
        report["firstSourceTime"] = firstSourceTime;
        report["recordedFrames"] = double(recordedFrames);
        report["inferenceMsPerOutputPacket"] = percentiles(inference);
        report["lagMs"] = percentiles(lag);
        report["queueMs"] = percentiles(queue);
        report["stftMsPerOutputPacket"] = percentiles(stft);
        report["coreMsPerOutputPacket"] = percentiles(core);
        report["istftMsPerOutputPacket"] = percentiles(istft);
        report["outputIntervalMs"] = percentiles(outputIntervals);
        report["note"] = "Paced in-process native controller; repeated source PCM; model loading "
                         "and warmup excluded from resource measurement.";
        controller.stop();
        for (auto &file : audioFiles)
            if (file) {
                QDataStream out(file.get());
                out.setByteOrder(QDataStream::LittleEndian);
                file->seek(4);
                out << quint32(36 + recordedFrames * 8);
                file->seek(40);
                out << quint32(recordedFrames * 8);
                file->close();
            }
        const auto summaryPath = QDir(folder).filePath("summary.json");
        require(!QFileInfo::exists(summaryPath), "Summary already exists");
        QSaveFile summary(summaryPath);
        require(summary.open(QIODevice::WriteOnly), "Cannot write summary");
        summary.write(QJsonDocument(report).toJson(QJsonDocument::Indented));
        require(summary.commit(), "Cannot commit summary");
        require(outputCount > 0, "No separated audio was produced");
        require(maxMixtureError < 1e-6, "Mixture does not match source timestamps");
        if (parser.isSet("require-idle-skip"))
            require(state.inferenceCount == 0 && maxAbs == 0,
                    "Digital silence still invokes the neural network");
        if (parser.isSet("require-idle-wake"))
            require(state.inferenceCount > 0 && state.skippedInferenceCount > 0 && maxAbs > 0,
                    "Silence bypass did not wake for music");
        if (!resetEvery && !profileEvery && !pauseEvery)
            require(firstSourceTime == 0, "Startup skipped valid source audio");
        if (parser.isSet("require-continuous"))
            require(!state.droppedFrames && !state.droppedOutputFrames && !unexpectedGaps &&
                        epochChanges <= 1 + resets + profileChanges + pauses,
                    "Native controller lost continuous audio");
        std::cout << QJsonDocument(report).toJson(QJsonDocument::Compact).constData() << '\n';
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
