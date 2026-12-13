#pragma once
#include <json.hpp>
#include <filesystem>
#include <memory>
#include <optional>
#include <spectrum/Session.h>
#ifdef MUSE_HAS_STEMS
#include <spectrum/Stems.h>
#endif

class AudioRuntime {
public:
    explicit AudioRuntime(std::filesystem::path directory);
    ~AudioRuntime();
    bool start(bool mixed);
    bool startFile(const std::filesystem::path& file);
    void configure(const nlohmann::json& values);
    std::optional<nlohmann::json> frame();
    nlohmann::json captureState() const;
    nlohmann::json diagnostics() const;
    const std::string& status() const { return statusText; }
    void invalidate() { sent = false; }
    static spectrum::AnalysisConfig analysisConfigFromSettings(const nlohmann::json& values);
    static nlohmann::json audioFrameMessage(const spectrum::AnalysisFrame& frame, const std::string& source);
private:
    void stopStems();
    std::filesystem::path directory;
    spectrum::AudioSession session;
    spectrum::AnalysisReader reader;
    spectrum::ConfigPatch shape;
    nlohmann::json shapeSignature;
    std::string source = "mix", performance, statusText, captureError;
    bool mixed = false, started = false, sent = false, lastReady = false;
    std::uint64_t lastStream = 0, lastSample = 0;
#ifdef MUSE_HAS_STEMS
    std::unique_ptr<spectrum::StemAnalyzer> stems;
    std::optional<spectrum::AnalysisReader> stemReader;
#endif
};
