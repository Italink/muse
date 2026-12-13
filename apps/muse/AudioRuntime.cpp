#include "AudioRuntime.h"
#include <algorithm>
#include <cmath>

using Json = nlohmann::json;

AudioRuntime::AudioRuntime(std::filesystem::path directory) : directory(std::move(directory)), reader(session.reader()) {}
AudioRuntime::~AudioRuntime() { stopStems(); session.stop(); }
void AudioRuntime::stopStems()
{
#ifdef MUSE_HAS_STEMS
    stemReader.reset();
    if (stems) stems->stop();
    stems.reset();
#endif
}
bool AudioRuntime::start(bool useMixed)
{
    const auto result = session.start(useMixed ? spectrum::Source::mixed() : spectrum::Source::systemOutput());
    captureError = result ? std::string() : result.error().message;
    started = static_cast<bool>(result);
    if (started) { mixed = useMixed; sent = false; }
    return started;
}
bool AudioRuntime::startFile(const std::filesystem::path& file)
{
    spectrum::PlaybackOptions playback;
    playback.audible = false;
    const auto result = session.start(spectrum::Source::file(file.wstring(), playback));
    captureError = result ? std::string() : result.error().message;
    started = static_cast<bool>(result);
    sent = false;
    return started;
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
    spectrum::ConfigPatch patch;
    auto& target = patch.spectrum;
    target.adapt = resolved.adapt;
    target.gainDb = resolved.gainDb;
    target.bandwidthOffset = resolved.bandwidthOffset;
    target.peakWidth = resolved.peakWidth;
    target.contrast = resolved.contrast;
    target.valleyFloor = resolved.valleyFloor;
    target.toneWeight = resolved.toneWeight;
    const Json signature = {*target.adapt, *target.gainDb, *target.bandwidthOffset, *target.peakWidth,
                            *target.contrast, *target.valleyFloor, *target.toneWeight};
    if (signature != shapeSignature) {
        if (!session.configure(patch)) { statusText = "无法应用频谱分析参数"; return; }
#ifdef MUSE_HAS_STEMS
        if (stems && !stems->configureAnalysis(patch)) { statusText = "无法应用分轨频谱参数"; return; }
#endif
        shape = patch;
        shapeSignature = signature;
    }
    auto requested = values.value("audioSource", std::string("mix"));
    if (requested != "vocals" && requested != "drums" && requested != "bass" && requested != "other"
        && requested != "accompaniment") requested = "mix";
    const auto preset = values.value("stemPerformance", std::string("low"));
    if (source == requested && (requested == "mix" || performance == preset)) return;
    source = requested;
    performance = preset;
    sent = false;
    statusText.clear();
    if (source == "mix") { stopStems(); return; }
#ifdef MUSE_HAS_STEMS
    const auto bundle = directory / "stems";
    if (std::filesystem::is_regular_file(bundle / "manifest.json") &&
        std::filesystem::is_regular_file(bundle / "runtime" / "onnxruntime.dll")) {
        const auto track = source == "vocals" ? spectrum::Stem::Vocals : source == "drums" ? spectrum::Stem::Drums :
            source == "bass" ? spectrum::Stem::Bass : source == "other" ? spectrum::Stem::Other : spectrum::Stem::Accompaniment;
        const auto selected = preset == "quality" ? spectrum::StemPerformance::Quality :
            preset == "balanced" ? spectrum::StemPerformance::Balanced : spectrum::StemPerformance::LowLatency;
        const auto model = selected == spectrum::StemPerformance::Quality ? "scnet-1.95-fp16.onnx" :
            selected == spectrum::StemPerformance::Balanced ? "scnet-0.975-fp16.onnx" : "scnet-0.4875-fp16.onnx";
        for (const auto* asset : {model, "scnet-fp16.weights.bin"}) {
            if (!std::filesystem::is_regular_file(bundle / asset)) {
                stopStems();
                statusText = std::string("缺少分轨模型文件：") + asset + "，请安装完整分轨包";
                return;
            }
        }
        if (stems) {
            spectrum::StemPatch update;
            update.performance = selected;
            const auto updated = stems->configureSeparation(update);
            if (!updated) { stopStems(); statusText = "无法更新分轨性能档：" + updated.error().message; return; }
        } else {
            stems = std::make_unique<spectrum::StemAnalyzer>();
            spectrum::StemOptions options;
            options.modelBundle = bundle;
            options.runtimeDirectory = bundle / "runtime";
            options.performance = selected;
            const auto startResult = stems->start(session.pcmReader(), options);
            if (!startResult) { stopStems(); statusText = "无法启动分轨：" + startResult.error().message; return; }
            const auto configured = stems->configureAnalysis(shape);
            if (!configured) { stopStems(); statusText = "无法应用分轨参数：" + configured.error().message; return; }
        }
        constexpr auto features = spectrum::Feature::Spectrum | spectrum::Feature::Onset | spectrum::Feature::Beat;
        stemReader.emplace(stems->reader(track, features));
        statusText = "正在准备声部分离…";
        return;
    }
#endif
    statusText = "当前构建缺少分轨组件或模型";
}

std::optional<Json> AudioRuntime::frame()
{
    const auto& capture = reader.read();
    const auto kind = mixed ? spectrum::InputKind::Mixed : spectrum::InputKind::SystemOutput;
    if (started && capture.input.kind == kind) {
        if (capture.input.error) captureError = capture.input.error->message;
        else if (capture.input.state == spectrum::InputState::Running) captureError.clear();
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
Json AudioRuntime::captureState() const
{
    return {{"type", "captureMode"}, {"mode", mixed ? "mixed" : "output"}, {"error", captureError}};
}
Json AudioRuntime::diagnostics() const
{
    Json result{{"source", source}, {"peakWidth", session.configuration().target.peakWidth},
                {"started", started}, {"streamId", lastStream}, {"sample", lastSample}};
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
