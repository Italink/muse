#pragma once
#include <json.hpp>
#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <spectrum/Session.h>
#ifdef MUSE_HAS_STEMS
#include <spectrum/Stems.h>
#endif

struct AudioInputConfig {
    std::string mode = "output";
    std::string outputDeviceId;
    std::string inputDeviceId;
    std::string filePath;
    double fileBegin = 0.0;
    double fileEnd = 0.0;
    bool fileAudible = true;
    bool fileLoop = true;
};

class AudioRuntime {
public:
    explicit AudioRuntime(std::filesystem::path directory);
    ~AudioRuntime();
    bool start(bool mixed);
    bool startFile(const std::filesystem::path& file);
    bool applyInput(const AudioInputConfig& config);
    void toggleFilePause();
    void restartInput();
    void stopInput();
    const AudioInputConfig& inputConfig() const { return currentInput; }

    void configure(const nlohmann::json& values);
    void configureWallpaperStems(const std::string& requestedSource, const std::string& requestedPreset);
    bool applyAnalysis(const spectrum::AnalysisConfig& config);
    bool applyAnalysisJson(const nlohmann::json& values);
    spectrum::AnalysisConfig analysisConfig() const { return currentAnalysis; }
    void configureConsoleStems(bool enabled, const std::string& preset, const std::string& backend);
    void setConsoleActive(bool visible, bool stemsSubTab);
    bool consoleStemsEnabled() const { return consoleStemsActive; }
    bool consoleStemsRunning() const;
    const std::string& consoleStemPerformance() const { return consolePreset; }
    const std::string& consoleStemBackend() const { return consoleBackend; }

    std::optional<nlohmann::json> frame();
    nlohmann::json consoleState() const;
    nlohmann::json consoleFrame(bool includeStems);
    nlohmann::json captureState() const;
    nlohmann::json diagnostics() const;
    const std::string& status() const { return statusText; }
    void invalidate() { sent = false; }

    static nlohmann::json deviceList();
    static nlohmann::json analysisConfigToJson(const spectrum::AnalysisConfig& config);
    static spectrum::AnalysisConfig analysisConfigFromSettings(const nlohmann::json& values);
    static spectrum::AnalysisConfig analysisConfigFromJson(const nlohmann::json& values,
                                                           const spectrum::AnalysisConfig& base);
    static nlohmann::json audioFrameMessage(const spectrum::AnalysisFrame& frame, const std::string& source);
private:
    void stopStems();
    void syncStems(bool forceRestart = false);
    std::filesystem::path stemsBundleDirectory() const;
    std::filesystem::path directory;
    spectrum::AudioSession session;
    spectrum::AnalysisReader reader;
    spectrum::AnalysisConfig currentAnalysis;
    spectrum::ConfigPatch shape;
    nlohmann::json shapeSignature;
    AudioInputConfig currentInput;
    std::string source = "mix", performance = "low", statusText, captureError;
    bool consoleVisible = false, consoleStemsTab = false;
    bool consoleStemsActive = false;
    std::string consolePreset = "balanced", consoleBackend = "directml", activeStemBackend;
    bool mixed = false, started = false, sent = false, lastReady = false;
    std::uint64_t lastStream = 0, lastSample = 0;
#ifdef MUSE_HAS_STEMS
    std::unique_ptr<spectrum::StemAnalyzer> stems;
    std::optional<spectrum::AnalysisReader> stemReader;
    std::array<std::optional<spectrum::AnalysisReader>, 4> consoleStemReaders;
#endif
};
