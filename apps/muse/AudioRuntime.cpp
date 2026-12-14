#include "AudioRuntime.h"
#include <QString>
#include <algorithm>
#include <cmath>

using Json = nlohmann::json;

namespace {
std::wstring toWide(const std::string& utf8)
{
    return QString::fromStdString(utf8).toStdWString();
}

std::string fromWide(const std::wstring& wide)
{
    return QString::fromStdWString(wide).toStdString();
}

std::string normalizePreset(const std::string& value, const std::string& fallback)
{
    if (value == "low" || value == "latency") return "low";
    if (value == "balanced") return "balanced";
    if (value == "quality") return "quality";
    return fallback;
}

std::string normalizeBackend(const std::string& value)
{
    if (value == "cuda" || value == "cpu" || value == "directml") return value;
    return "directml";
}

spectrum::ConfigPatch buildAnalysisPatch(const spectrum::AnalysisConfig& config)
{
    spectrum::ConfigPatch patch;
    auto& target = patch.spectrum;
    target.bandCount = config.bandCount;
    target.lowFrequency = config.lowFrequency;
    target.highFrequency = config.highFrequency;
    target.adapt = config.adapt;
    target.gainDb = config.gainDb;
    target.bandwidthOffset = config.bandwidthOffset;
    target.peakWidth = config.peakWidth;
    target.contrast = config.contrast;
    target.valleyFloor = config.valleyFloor;
    target.toneWeight = config.toneWeight;
    return patch;
}

double powerToDb(double power)
{
    return 10.0 * std::log10(std::max(1e-12, power));
}

double roundTo(double value, double scale)
{
    if (!std::isfinite(value)) return 0.0;
    return std::round(value * scale) / scale;
}

Json downsampleHeights(const std::vector<double>& heights, size_t maxBins)
{
    Json out = Json::array();
    if (heights.empty()) return out;
    if (heights.size() <= maxBins) {
        for (double v : heights) out.push_back(roundTo(std::clamp(v, 0.0, 1.0), 1000.0));
        return out;
    }
    for (size_t i = 0; i < maxBins; ++i) {
        const size_t begin = i * heights.size() / maxBins;
        const size_t end = std::max(begin + 1, (i + 1) * heights.size() / maxBins);
        double peak = 0.0;
        for (size_t k = begin; k < end && k < heights.size(); ++k) peak = std::max(peak, heights[k]);
        out.push_back(roundTo(std::clamp(peak, 0.0, 1.0), 1000.0));
    }
    return out;
}

Json downsampleFrequencies(const std::vector<double>& freqs, size_t maxBins)
{
    Json out = Json::array();
    if (freqs.empty()) return out;
    if (freqs.size() <= maxBins) {
        for (double f : freqs) out.push_back(roundTo(f, 10.0));
        return out;
    }
    for (size_t i = 0; i < maxBins; ++i) {
        const size_t index = std::min(freqs.size() - 1, i * freqs.size() / maxBins);
        out.push_back(roundTo(freqs[index], 10.0));
    }
    return out;
}

const char* inputStateName(spectrum::InputState state)
{
    switch (state) {
    case spectrum::InputState::WaitingForInput: return "waiting";
    case spectrum::InputState::Running: return "running";
    case spectrum::InputState::Paused: return "paused";
    case spectrum::InputState::Stopped: return "stopped";
    case spectrum::InputState::Failed: return "failed";
    case spectrum::InputState::Closed: return "closed";
    }
    return "waiting";
}

const char* inputKindName(spectrum::InputKind kind)
{
    switch (kind) {
    case spectrum::InputKind::SystemOutput: return "output";
    case spectrum::InputKind::Microphone: return "microphone";
    case spectrum::InputKind::Mixed: return "mixed";
    case spectrum::InputKind::File: return "file";
    case spectrum::InputKind::Pcm: return "pcm";
    case spectrum::InputKind::None: return "stopped";
    }
    return "stopped";
}

const char* beatStateName(spectrum::BeatState state)
{
    switch (state) {
    case spectrum::BeatState::WaitingForInput: return "waiting";
    case spectrum::BeatState::Acquiring: return "acquiring";
    case spectrum::BeatState::Tracking: return "tracking";
    case spectrum::BeatState::InsufficientEvidence: return "insufficient";
    case spectrum::BeatState::Silent: return "silent";
    }
    return "waiting";
}

const char* configStateName(spectrum::ConfigurationState state)
{
    switch (state) {
    case spectrum::ConfigurationState::Preparing: return "preparing";
    case spectrum::ConfigurationState::ReadyForTick: return "ready";
    case spectrum::ConfigurationState::WaitingForInput: return "waiting";
    case spectrum::ConfigurationState::Applied: return "applied";
    case spectrum::ConfigurationState::Failed: return "failed";
    }
    return "waiting";
}

#ifdef MUSE_HAS_STEMS
const char* stemStateName(spectrum::StemState state)
{
    switch (state) {
    case spectrum::StemState::Stopped: return "stopped";
    case spectrum::StemState::Idle: return "idle";
    case spectrum::StemState::Loading: return "loading";
    case spectrum::StemState::Warming: return "warming";
    case spectrum::StemState::WaitingForInput: return "waiting";
    case spectrum::StemState::Running: return "running";
    case spectrum::StemState::Silent: return "silent";
    case spectrum::StemState::Failed: return "failed";
    case spectrum::StemState::Closed: return "closed";
    }
    return "stopped";
}
#endif
}

AudioRuntime::AudioRuntime(std::filesystem::path directory)
    : directory(std::move(directory)), reader(session.reader())
{
}

AudioRuntime::~AudioRuntime()
{
    stopStems();
    session.stop();
}

std::filesystem::path AudioRuntime::stemsBundleDirectory() const
{
    return directory / "stems";
}

void AudioRuntime::stopStems()
{
#ifdef MUSE_HAS_STEMS
    stemReader.reset();
    for (auto& item : consoleStemReaders) item.reset();
    if (stems) stems->stop();
    stems.reset();
    activeStemBackend.clear();
#endif
}

bool AudioRuntime::start(bool useMixed)
{
    AudioInputConfig next = currentInput;
    next.mode = useMixed ? "mixed" : "output";
    return applyInput(next);
}

bool AudioRuntime::startFile(const std::filesystem::path& file)
{
    AudioInputConfig next = currentInput;
    next.mode = "file";
    next.filePath = fromWide(file.wstring());
    next.fileBegin = 0.0;
    next.fileEnd = 0.0;
    next.fileAudible = false;
    next.fileLoop = true;
    return applyInput(next);
}

bool AudioRuntime::applyInput(const AudioInputConfig& config)
{
    AudioInputConfig next = config;
    if (next.mode != "output" && next.mode != "microphone" && next.mode != "mixed"
        && next.mode != "file" && next.mode != "stopped") {
        next.mode = "output";
    }
    next.fileBegin = std::clamp(std::isfinite(next.fileBegin) ? next.fileBegin : 0.0, 0.0, 86400.0);
    next.fileEnd = std::clamp(std::isfinite(next.fileEnd) ? next.fileEnd : 0.0, 0.0, 86400.0);
    if (next.fileEnd > 0.0 && next.fileEnd <= next.fileBegin) next.fileEnd = 0.0;

    currentInput = next;
    mixed = (next.mode == "mixed");
    sent = false;

    if (next.mode == "stopped") {
        session.stop();
        captureError.clear();
        started = false;
        return true;
    }

    if (next.mode == "file") {
        if (next.filePath.empty()) {
            session.stop();
            captureError = "请先选择本地音频文件";
            started = false;
            return false;
        }
        spectrum::PlaybackOptions playback;
        playback.begin = next.fileBegin;
        playback.end = next.fileEnd;
        playback.audible = next.fileAudible;
        playback.loop = next.fileLoop;
        const auto result = session.start(spectrum::Source::file(toWide(next.filePath), playback));
        captureError = result ? std::string() : result.error().message;
        started = static_cast<bool>(result);
        return started;
    }

    if (next.mode == "microphone") {
        const auto result = session.start(spectrum::Source::microphone(toWide(next.inputDeviceId)));
        captureError = result ? std::string() : result.error().message;
        started = static_cast<bool>(result);
        return started;
    }

    if (next.mode == "mixed") {
        const auto result = session.start(spectrum::Source::mixed(toWide(next.outputDeviceId), toWide(next.inputDeviceId)));
        captureError = result ? std::string() : result.error().message;
        started = static_cast<bool>(result);
        return started;
    }

    const auto src = next.outputDeviceId.empty()
        ? spectrum::Source::systemOutput()
        : spectrum::Source::output(toWide(next.outputDeviceId));
    const auto result = session.start(src);
    captureError = result ? std::string() : result.error().message;
    started = static_cast<bool>(result);
    return started;
}

void AudioRuntime::toggleFilePause()
{
    if (currentInput.mode != "file" || !started) return;
    const auto& latest = reader.read();
    if (!latest.playback) return;
    if (latest.playback->ended) {
        session.restart();
    } else {
        session.setPaused(!latest.playback->paused);
    }
    sent = false;
}

void AudioRuntime::restartInput()
{
    if (currentInput.mode == "file" && started) {
        session.restart();
        sent = false;
        return;
    }
    if (currentInput.mode == "stopped") {
        AudioInputConfig next = currentInput;
        next.mode = "output";
        applyInput(next);
        return;
    }
    applyInput(currentInput);
}

void AudioRuntime::stopInput()
{
    AudioInputConfig next = currentInput;
    next.mode = "stopped";
    applyInput(next);
}

Json AudioRuntime::deviceList()
{
    Json outputs = Json::array();
    for (const auto& dev : spectrum::audioOutputDevices()) {
        outputs.push_back({{"id", fromWide(dev.id)}, {"name", dev.name}, {"isDefault", dev.isDefault}});
    }
    Json inputs = Json::array();
    for (const auto& dev : spectrum::audioInputDevices()) {
        inputs.push_back({{"id", fromWide(dev.id)}, {"name", dev.name}, {"isDefault", dev.isDefault}});
    }
    return {{"outputs", std::move(outputs)}, {"inputs", std::move(inputs)}};
}

Json AudioRuntime::analysisConfigToJson(const spectrum::AnalysisConfig& config)
{
    return {
        {"bandCount", config.bandCount},
        {"lowFrequency", config.lowFrequency},
        {"highFrequency", config.highFrequency},
        {"gainDb", config.gainDb},
        {"adapt", config.adapt},
        {"bandwidthOffset", config.bandwidthOffset},
        {"peakWidth", config.peakWidth},
        {"contrast", config.contrast},
        {"valleyFloor", config.valleyFloor},
        {"toneWeight", config.toneWeight},
    };
}

spectrum::AnalysisConfig AudioRuntime::analysisConfigFromSettings(const Json& values)
{
    const auto number = [&](const char* key, double fallback, double lo, double hi) {
        const auto item = values.find(key);
        return item != values.end() && item->is_number() ? std::clamp(item->get<double>(), lo, hi) : fallback;
    };
    spectrum::AnalysisConfig config;
    const auto adapt = values.find("analysisAdapt");
    config.adapt = adapt != values.end() && adapt->is_boolean() ? adapt->get<bool>() : config.adapt;
    config.gainDb = number("analysisGainDb", config.gainDb, -24, 24);
    config.bandwidthOffset = number("analysisResponse", config.bandwidthOffset, 0, 8);
    config.peakWidth = number("analysisPeakWidth", config.peakWidth, 0.25, 12);
    config.contrast = number("analysisContrast", config.contrast, 0.5, 3);
    config.valleyFloor = number("analysisValleyFloor", config.valleyFloor, 0, 0.3);
    config.toneWeight = number("analysisToneWeight", config.toneWeight, 0, 1);
    return config;
}

spectrum::AnalysisConfig AudioRuntime::analysisConfigFromJson(const Json& values,
                                                              const spectrum::AnalysisConfig& base)
{
    spectrum::AnalysisConfig config = base;
    if (!values.is_object()) return config;
    const auto number = [&](const char* key, double fallback, double lo, double hi) {
        const auto item = values.find(key);
        if (item == values.end() || !item->is_number()) return fallback;
        const double v = item->get<double>();
        return std::isfinite(v) ? std::clamp(v, lo, hi) : fallback;
    };
    if (values.contains("bandCount") && values["bandCount"].is_number()) {
        const int b = static_cast<int>(std::llround(values["bandCount"].get<double>()));
        config.bandCount = std::clamp(b, spectrum::AnalysisConfig::MinBandCount, spectrum::AnalysisConfig::MaxBandCount);
    }
    config.lowFrequency = number("lowFrequency", config.lowFrequency, 1.0, 95000.0);
    config.highFrequency = number("highFrequency", config.highFrequency, 2.0, 96000.0);
    if (config.highFrequency <= config.lowFrequency + 1.0) {
        config.highFrequency = std::min(96000.0, config.lowFrequency + 10.0);
        if (config.highFrequency <= config.lowFrequency) config.lowFrequency = std::max(1.0, config.highFrequency - 10.0);
    }
    config.gainDb = number("gainDb", config.gainDb, -24.0, 24.0);
    if (values.contains("adapt") && values["adapt"].is_boolean()) config.adapt = values["adapt"].get<bool>();
    config.bandwidthOffset = number("bandwidthOffset", config.bandwidthOffset, 0.0, 8.0);
    config.peakWidth = number("peakWidth", config.peakWidth, 0.25, 12.0);
    config.contrast = number("contrast", config.contrast, 0.5, 3.0);
    config.valleyFloor = number("valleyFloor", config.valleyFloor, 0.0, 0.3);
    config.toneWeight = number("toneWeight", config.toneWeight, 0.0, 1.0);
    return config;
}

bool AudioRuntime::applyAnalysis(const spectrum::AnalysisConfig& config)
{
    spectrum::AnalysisConfig clamped = config;
    clamped.bandCount = std::clamp(clamped.bandCount, spectrum::AnalysisConfig::MinBandCount, spectrum::AnalysisConfig::MaxBandCount);
    clamped.lowFrequency = std::clamp(clamped.lowFrequency, 1.0, 95000.0);
    clamped.highFrequency = std::clamp(clamped.highFrequency, clamped.lowFrequency + 1.0, 96000.0);
    clamped.gainDb = std::clamp(clamped.gainDb, -24.0, 24.0);
    clamped.bandwidthOffset = std::clamp(clamped.bandwidthOffset, 0.0, 8.0);
    clamped.peakWidth = std::clamp(clamped.peakWidth, 0.25, 12.0);
    clamped.contrast = std::clamp(clamped.contrast, 0.5, 3.0);
    clamped.valleyFloor = std::clamp(clamped.valleyFloor, 0.0, 0.3);
    clamped.toneWeight = std::clamp(clamped.toneWeight, 0.0, 1.0);

    const spectrum::ConfigPatch patch = buildAnalysisPatch(clamped);

    const Json signature = {
        clamped.bandCount, clamped.lowFrequency, clamped.highFrequency,
        clamped.adapt, clamped.gainDb, clamped.bandwidthOffset,
        clamped.peakWidth, clamped.contrast, clamped.valleyFloor, clamped.toneWeight
    };
    if (signature == shapeSignature) return true;
    if (!session.configure(patch)) {
        statusText = "无法应用频谱分析参数";
        return false;
    }
#ifdef MUSE_HAS_STEMS
    if (stems && !stems->configureAnalysis(patch)) {
        statusText = "无法应用分轨频谱参数";
        return false;
    }
#endif
    currentAnalysis = clamped;
    shape = patch;
    shapeSignature = signature;
    sent = false;
    if (statusText == "无法应用频谱分析参数" || statusText == "无法应用分轨频谱参数") statusText.clear();
    return true;
}

bool AudioRuntime::applyAnalysisJson(const Json& values)
{
    return applyAnalysis(analysisConfigFromJson(values, currentAnalysis));
}

Json AudioRuntime::audioFrameMessage(const spectrum::AnalysisFrame& frame, const std::string& source)
{
    const auto& clock = frame.clock;
    const bool ready = frame.input.state != spectrum::InputState::Failed && frame.spectrum.ready;
    const auto& beat = frame.rhythm.beat;
    const auto& onset = frame.rhythm.onset.latest;
    const auto age = onset ? clock.timeSeconds - onset->clock.timeSeconds : 0;
    const double beatPulse = beat.estimate && beat.state == spectrum::BeatState::Tracking
        ? std::clamp(1.0 - beat.estimate->phase * 5, 0.0, 1.0) : 0;
    const double onsetPulse = onset && onset->clock.streamId == clock.streamId && age >= 0 && age < 0.12
        ? std::clamp(onset->strength, 0.0, 1.0) * std::exp(-age / 0.045) : 0;
    return Json{{"type", "audio"}, {"version", 1}, {"source", source},
                {"streamId", source + ":" + std::to_string(clock.streamId)}, {"timeSeconds", clock.timeSeconds},
                {"beatPulse", beatPulse}, {"onsetPulse", onsetPulse}, {"bands", ready ? Json(frame.spectrum.heights) : Json::array()}};
}

void AudioRuntime::configure(const Json& values)
{
    const auto resolved = analysisConfigFromSettings(values);
    spectrum::AnalysisConfig merged = currentAnalysis;
    if (values.contains("analysisAdapt")) merged.adapt = resolved.adapt;
    if (values.contains("analysisGainDb")) merged.gainDb = resolved.gainDb;
    if (values.contains("analysisResponse")) merged.bandwidthOffset = resolved.bandwidthOffset;
    if (values.contains("analysisPeakWidth")) merged.peakWidth = resolved.peakWidth;
    if (values.contains("analysisContrast")) merged.contrast = resolved.contrast;
    if (values.contains("analysisValleyFloor")) merged.valleyFloor = resolved.valleyFloor;
    if (values.contains("analysisToneWeight")) merged.toneWeight = resolved.toneWeight;
    if (!applyAnalysis(merged)) return;

    auto requested = values.value("audioSource", std::string("mix"));
    const auto preset = values.value("stemPerformance", std::string("low"));
    configureWallpaperStems(requested, preset);
}

void AudioRuntime::configureWallpaperStems(const std::string& requestedSource, const std::string& requestedPreset)
{
    auto requested = requestedSource;
    if (requested != "vocals" && requested != "drums" && requested != "bass" && requested != "other"
        && requested != "accompaniment") requested = "mix";
    const auto preset = normalizePreset(requestedPreset, "low");
    if (source == requested && (requested == "mix" || performance == preset)) return;
    source = requested;
    performance = preset;
    sent = false;
    syncStems(false);
}

void AudioRuntime::configureConsoleStems(const std::string& preset, const std::string& backend)
{
    const auto nextPreset = normalizePreset(preset, consolePreset);
    const auto nextBackend = normalizeBackend(backend);
    const bool backendChanged = nextBackend != activeStemBackend;
    if (consolePreset == nextPreset && consoleBackend == nextBackend) return;
    consolePreset = nextPreset;
    consoleBackend = nextBackend;
    syncStems(consoleVisible && consoleStemsTab && backendChanged);
}

void AudioRuntime::setConsoleActive(bool visible, bool stemsSubTab)
{
    const bool nextStemsTab = visible && stemsSubTab;
    if (consoleVisible == visible && consoleStemsTab == nextStemsTab) return;
    consoleVisible = visible;
    consoleStemsTab = nextStemsTab;
    syncStems(false);
}

bool AudioRuntime::consoleStemsRunning() const
{
#ifdef MUSE_HAS_STEMS
    return stems != nullptr && consoleVisible && consoleStemsTab;
#else
    return false;
#endif
}

void AudioRuntime::syncStems(bool forceRestart)
{
    (void)forceRestart;
    const bool needWallpaperStem = (source != "mix");
    const bool needConsoleStems = consoleVisible && consoleStemsTab;
    const bool needAnyStem = needWallpaperStem || needConsoleStems;
    statusText.clear();
    if (!needAnyStem) {
        stopStems();
        return;
    }
#ifdef MUSE_HAS_STEMS
    const auto bundle = stemsBundleDirectory();
    if (std::filesystem::is_regular_file(bundle / "manifest.json") &&
        std::filesystem::is_regular_file(bundle / "runtime" / "onnxruntime.dll")) {
        const std::string effectivePreset = needConsoleStems ? consolePreset : performance;
        const auto selected = effectivePreset == "quality" ? spectrum::StemPerformance::Quality :
            effectivePreset == "balanced" ? spectrum::StemPerformance::Balanced : spectrum::StemPerformance::LowLatency;
        const auto model = selected == spectrum::StemPerformance::Quality ? "scnet-1.95-fp16.onnx" :
            selected == spectrum::StemPerformance::Balanced ? "scnet-0.975-fp16.onnx" : "scnet-0.4875-fp16.onnx";
        for (const auto* asset : {model, "scnet-fp16.weights.bin"}) {
            if (!std::filesystem::is_regular_file(bundle / asset)) {
                stopStems();
                statusText = std::string("缺少分轨模型文件：") + asset + "，请安装完整分轨包";
                return;
            }
        }
        const auto backendEnum = consoleBackend == "cuda" ? spectrum::StemBackend::Cuda :
            consoleBackend == "cpu" ? spectrum::StemBackend::Cpu : spectrum::StemBackend::DirectML;
        if (forceRestart && stems) stopStems();
        if (stems) {
            spectrum::StemPatch update;
            update.performance = selected;
            const auto updated = stems->configureSeparation(update);
            if (!updated) {
                stopStems();
                statusText = "无法更新分轨性能档：" + updated.error().message;
                return;
            }
        } else {
            stems = std::make_unique<spectrum::StemAnalyzer>();
            const auto analysisConfigured = stems->configureAnalysis(buildAnalysisPatch(currentAnalysis));
            if (!analysisConfigured) {
                stopStems();
                statusText = "无法应用分轨参数：" + analysisConfigured.error().message;
                return;
            }
            spectrum::StemOptions options;
            options.modelBundle = bundle;
            options.runtimeDirectory = bundle / "runtime";
            options.performance = selected;
            options.backend = backendEnum;
            const auto startResult = stems->start(session.pcmReader(), options);
            if (!startResult) {
                stopStems();
                statusText = "无法启动分轨：" + startResult.error().message;
                return;
            }
            activeStemBackend = consoleBackend;
        }
        constexpr auto wallFeatures = spectrum::Feature::Spectrum | spectrum::Feature::Onset | spectrum::Feature::Beat;
        if (needWallpaperStem) {
            const auto track = source == "vocals" ? spectrum::Stem::Vocals : source == "drums" ? spectrum::Stem::Drums :
                source == "bass" ? spectrum::Stem::Bass : source == "other" ? spectrum::Stem::Other : spectrum::Stem::Accompaniment;
            stemReader.emplace(stems->reader(track, wallFeatures));
        } else {
            stemReader.reset();
        }
        if (needConsoleStems) {
            constexpr std::array<spectrum::Stem, 4> order{
                spectrum::Stem::Drums, spectrum::Stem::Bass, spectrum::Stem::Other, spectrum::Stem::Vocals
            };
            constexpr auto consoleFeatures = spectrum::Feature::Spectrum | spectrum::Feature::Level | spectrum::Feature::Onset | spectrum::Feature::Accent;
            for (size_t i = 0; i < order.size(); ++i) {
                if (!consoleStemReaders[i]) consoleStemReaders[i].emplace(stems->reader(order[i], consoleFeatures));
            }
        } else {
            for (auto& item : consoleStemReaders) item.reset();
        }
        if (!stems->status().ready) statusText = "正在准备声部分离…";
        return;
    }
#endif
    stopStems();
    statusText = "当前构建缺少分轨组件或模型";
}

std::optional<Json> AudioRuntime::frame()
{
    const auto& capture = reader.read();
    const auto expectedKind = currentInput.mode == "mixed" ? spectrum::InputKind::Mixed :
        currentInput.mode == "microphone" ? spectrum::InputKind::Microphone :
        currentInput.mode == "file" ? spectrum::InputKind::File :
        currentInput.mode == "stopped" ? spectrum::InputKind::None : spectrum::InputKind::SystemOutput;
    if (started && capture.input.kind == expectedKind) {
        if (capture.input.error) captureError = capture.input.error->message;
        else if (capture.input.state == spectrum::InputState::Running || capture.input.state == spectrum::InputState::Paused) captureError.clear();
    }
    const spectrum::AnalysisFrame* selected = &capture;
    if (source != "mix") {
        static const spectrum::AnalysisFrame empty;
        selected = &empty;
#ifdef MUSE_HAS_STEMS
        if (stemReader) {
            selected = &stemReader->read();
            const auto state = stems->status();
            if (state.state == spectrum::StemState::Failed) statusText = "声部分离启动失败：" + state.error;
            else if (state.ready) statusText.clear();
        }
#endif
    } else {
#ifdef MUSE_HAS_STEMS
        if (stems) {
            const auto state = stems->status();
            if (state.state == spectrum::StemState::Failed) statusText = "声部分离启动失败：" + state.error;
            else if (state.ready) statusText.clear();
        }
#endif
    }
    const auto& frame = *selected;
    const auto& clock = frame.clock;
    const bool ready = frame.input.state != spectrum::InputState::Failed && frame.spectrum.ready;
    if (sent && lastStream == clock.streamId && lastSample == clock.positionSamples && lastReady == ready) return {};
    sent = true;
    lastStream = clock.streamId;
    lastSample = clock.positionSamples;
    lastReady = ready;
    return audioFrameMessage(frame, source);
}

Json AudioRuntime::consoleState() const
{
#ifdef MUSE_HAS_STEMS
    constexpr bool compiled = true;
#else
    constexpr bool compiled = false;
#endif
    const auto bundle = stemsBundleDirectory();
    const bool hasRuntime = compiled && std::filesystem::is_regular_file(bundle / "manifest.json")
        && std::filesystem::is_regular_file(bundle / "runtime" / "onnxruntime.dll");
    const bool hasDirectML = hasRuntime && std::filesystem::is_regular_file(bundle / "runtime" / "DirectML.dll");
    const bool hasCuda = hasRuntime && std::filesystem::is_regular_file(bundle / "runtime" / "onnxruntime_providers_cuda.dll");
    const bool hasWeights = hasRuntime && std::filesystem::is_regular_file(bundle / "scnet-fp16.weights.bin");
    const bool hasAnyModel = hasWeights && (
        std::filesystem::is_regular_file(bundle / "scnet-0.4875-fp16.onnx") ||
        std::filesystem::is_regular_file(bundle / "scnet-0.975-fp16.onnx") ||
        std::filesystem::is_regular_file(bundle / "scnet-1.95-fp16.onnx"));

    return {
        {"type", "audioConsoleState"},
        {"input", {
            {"mode", currentInput.mode},
            {"outputDeviceId", currentInput.outputDeviceId},
            {"inputDeviceId", currentInput.inputDeviceId},
            {"filePath", currentInput.filePath},
            {"fileBegin", currentInput.fileBegin},
            {"fileEnd", currentInput.fileEnd},
            {"fileAudible", currentInput.fileAudible},
            {"fileLoop", currentInput.fileLoop},
            {"error", captureError},
        }},
        {"analysis", analysisConfigToJson(currentAnalysis)},
        {"stems", {
            {"compiled", compiled},
            {"available", hasAnyModel},
            {"running", consoleStemsRunning()},
            {"wallpaperSource", source},
            {"performance", consolePreset},
            {"backend", consoleBackend},
            {"backends", {
                {"directml", hasDirectML},
                {"cuda", hasCuda},
                {"cpu", hasRuntime},
            }},
            {"status", statusText},
        }},
    };
}

Json AudioRuntime::consoleFrame(bool includeStems)
{
    const auto& latest = reader.read();
    const auto& clock = latest.clock;
    const auto& spec = latest.spectrum;
    const auto& rhythm = latest.rhythm;
    const auto cfg = session.configuration();

    const auto flashFor = [](double nowSeconds, const auto& latestEvent) -> double {
        if (!latestEvent) return 0.0;
        const double age = nowSeconds - latestEvent->clock.timeSeconds;
        if (age < 0.0 || age > 0.65) return 0.0;
        return roundTo(std::exp(-age / 0.14), 1000.0);
    };

    Json playbackJson = nullptr;
    if (latest.playback) {
        playbackJson = {
            {"position", roundTo(latest.playback->positionSeconds, 100.0)},
            {"duration", roundTo(latest.playback->durationSeconds, 100.0)},
            {"paused", latest.playback->paused},
            {"ended", latest.playback->ended},
        };
    }

    Json payload{
        {"type", "audioConsoleFrame"},
        {"input", {
            {"state", currentInput.mode == "stopped" ? "stopped" : inputStateName(latest.input.state)},
            {"kind", inputKindName(latest.input.kind)},
            {"name", latest.input.name},
            {"sampleRate", latest.input.formatReady ? latest.input.format.sampleRate : 0},
            {"channels", latest.input.formatReady ? latest.input.format.channels : 0},
            {"error", !captureError.empty() ? captureError : (latest.input.error ? latest.input.error->message : std::string())},
            {"playback", std::move(playbackJson)},
        }},
        {"spectrum", {
            {"ready", latest.input.state != spectrum::InputState::Failed && spec.ready},
            {"bandCount", static_cast<int>(spec.heights.size())},
            {"heights", spec.ready ? downsampleHeights(spec.heights, 512) : Json::array()},
            {"frequenciesHz", spec.ready ? downsampleFrequencies(spec.frequenciesHz, 512) : Json::array()},
            {"autoGainDb", roundTo(spec.autoGainDb, 10.0)},
            {"shortestWindowMs", roundTo(spec.shortestWindowMs, 10.0)},
            {"longestWindowMs", roundTo(spec.longestWindowMs, 10.0)},
            {"processingMs", roundTo(spec.processingMilliseconds, 100.0)},
        }},
        {"rhythm", {
            {"bassDb", roundTo(powerToDb(rhythm.energy.bassPower), 10.0)},
            {"midDb", roundTo(powerToDb(rhythm.energy.midPower), 10.0)},
            {"trebleDb", roundTo(powerToDb(rhythm.energy.treblePower), 10.0)},
            {"onsetCount", rhythm.onset.count},
            {"onsetFlash", flashFor(rhythm.featureTime, rhythm.onset.latest)},
            {"accentCount", rhythm.accent.count},
            {"accentFlash", flashFor(rhythm.featureTime, rhythm.accent.latest)},
            {"beatCount", rhythm.beat.count},
            {"beatFlash", flashFor(clock.timeSeconds, rhythm.beat.latest)},
            {"beatState", beatStateName(rhythm.beat.state)},
            {"bpm", rhythm.beat.estimate ? Json(roundTo(rhythm.beat.estimate->bpm, 10.0)) : Json(nullptr)},
            {"confidence", roundTo(rhythm.beat.confidence, 1000.0)},
            {"phase", rhythm.beat.estimate ? Json(roundTo(rhythm.beat.estimate->phase, 1000.0)) : Json(nullptr)},
        }},
        {"config", {
            {"state", configStateName(cfg.state)},
            {"targetRevision", cfg.targetRevision},
            {"appliedRevision", cfg.applied ? cfg.applied->revision : 0},
            {"error", cfg.error ? cfg.error->error.message : std::string()},
        }},
    };

    if (includeStems) {
        Json stemsJson{
            {"ready", false},
            {"state", "stopped"},
            {"provider", ""},
            {"error", statusText},
            {"inferenceMs", 0.0},
            {"queueMs", 0.0},
            {"outputCount", 0},
            {"tracks", Json::array()},
        };
#ifdef MUSE_HAS_STEMS
        if (stems) {
            const auto st = stems->status();
            stemsJson["ready"] = st.ready;
            stemsJson["state"] = stemStateName(st.state);
            stemsJson["provider"] = st.provider;
            stemsJson["error"] = !st.error.empty() ? st.error : statusText;
            stemsJson["inferenceMs"] = roundTo(st.inferenceMs, 10.0);
            stemsJson["queueMs"] = roundTo(st.queueMs, 10.0);
            stemsJson["outputCount"] = st.outputCount;
            constexpr std::array<const char*, 4> names{"drums", "bass", "other", "vocals"};
            Json tracks = Json::array();
            for (size_t i = 0; i < 4; ++i) {
                Json track{{"id", names[i]}, {"ready", false}, {"bandCount", 0}, {"rmsDb", -120.0}, {"onsetFlash", 0.0}, {"heights", Json::array()}};
                if (consoleStemReaders[i]) {
                    const auto& tf = consoleStemReaders[i]->read();
                    track["ready"] = tf.spectrum.ready;
                    track["bandCount"] = static_cast<int>(tf.spectrum.heights.size());
                    track["rmsDb"] = roundTo(tf.level.ready ? tf.level.rmsDbfs : -120.0, 10.0);
                    track["onsetFlash"] = flashFor(tf.rhythm.featureTime, tf.rhythm.onset.latest);
                    if (tf.spectrum.ready) track["heights"] = downsampleHeights(tf.spectrum.heights, 512);
                }
                tracks.push_back(std::move(track));
            }
            stemsJson["tracks"] = std::move(tracks);
        }
#endif
        payload["stems"] = std::move(stemsJson);
    }

    return payload;
}

Json AudioRuntime::captureState() const
{
    return {{"type", "captureMode"}, {"mode", currentInput.mode}, {"error", captureError}};
}

Json AudioRuntime::diagnostics() const
{
    Json result{{"source", source}, {"peakWidth", session.configuration().target.peakWidth},
                {"started", started}, {"streamId", lastStream}, {"sample", lastSample},
                {"inputMode", currentInput.mode}};
#ifdef MUSE_HAS_STEMS
    if (stems) {
        const auto state = stems->status();
        result["stems"] = {{"ready", state.ready}, {"provider", state.provider}, {"error", state.error},
                           {"inferenceCount", state.inferenceCount}, {"outputCount", state.outputCount},
                           {"contextFrames", state.contextFrames}, {"targetRevision", state.targetRevision},
                           {"appliedRevision", state.appliedRevision}};
    }
#endif
    return result;
}
