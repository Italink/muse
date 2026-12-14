#include "AudioRuntime.h"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <array>
#include <chrono>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <thread>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}
constexpr std::array<const char*, 3> presets{"low", "balanced", "quality"};
constexpr std::array<const char*, 3> models{
    "scnet-0.4875-fp16.onnx", "scnet-0.975-fp16.onnx", "scnet-1.95-fp16.onnx"};

void missingAssets()
{
    QTemporaryDir temporary;
    require(temporary.isValid(), "Cannot create asset fixture");
    const std::filesystem::path directory(temporary.path().toStdWString());
    std::filesystem::create_directories(directory / "stems/runtime");
    std::ofstream(directory / "stems/manifest.json") << "{}";
    std::ofstream(directory / "stems/runtime/onnxruntime.dll") << "unused";
    for (std::size_t i = 0; i < presets.size(); ++i) {
        AudioRuntime runtime(directory);
        runtime.configure({{"audioSource", "vocals"}, {"stemPerformance", presets[i]}});
        runtime.frame();
        require(runtime.status().find(models[i]) != std::string::npos,
                std::string("Missing preset asset is not identified: ") + presets[i] + ": " + runtime.status());
        require(!runtime.diagnostics().contains("stems"), "Missing assets started a separator");
    }
    std::ofstream(directory / "stems" / models[0]) << "unused";
    AudioRuntime runtime(directory);
    runtime.configure({{"audioSource", "vocals"}, {"stemPerformance", "low"}});
    require(runtime.status().find("scnet-fp16.weights.bin") != std::string::npos,
            "Missing shared weights are not identified");
    require(!runtime.diagnostics().contains("stems"), "Missing weights started a separator");
    std::cout << "Missing preset models and shared weights are reported before startup\n";
}

void consoleStemsLifecycle()
{
    QTemporaryDir temporary;
    require(temporary.isValid(), "Cannot create lifecycle fixture");
    const std::filesystem::path directory(temporary.path().toStdWString());
    std::filesystem::create_directories(directory / "stems/runtime");
    std::ofstream(directory / "stems/manifest.json") << "{}";
    std::ofstream(directory / "stems/runtime/onnxruntime.dll") << "unused";

    AudioRuntime runtime(directory);
    runtime.configureConsoleStems(true, "low", "cpu");
    require(!runtime.consoleStemsRunning(), "Console stems must stay idle while Audio tab is inactive");
    require(!runtime.diagnostics().contains("stems"), "Inactive Audio tab must not allocate stem analyzer");
    require(runtime.status().empty(), "Inactive Audio tab must not attempt stem startup");

    runtime.setConsoleActive(true, false);
    require(!runtime.consoleStemsRunning(), "Console stems must stay idle on mix spectrum sub-tab");
    require(!runtime.diagnostics().contains("stems"), "Mix spectrum sub-tab must not allocate stem analyzer");
    require(runtime.status().empty(), "Mix spectrum sub-tab must not attempt stem startup");

    runtime.setConsoleActive(true, true);
    require(runtime.status().find(models[0]) != std::string::npos,
            "Activating Audio tab + stems sub-tab should trigger stem startup check");

    runtime.setConsoleActive(false, false);
    require(!runtime.consoleStemsRunning(), "Leaving Audio tab must stop console stems");
    require(!runtime.diagnostics().contains("stems"), "Leaving Audio tab must release stem analyzer");
    require(runtime.status().empty(), "Leaving Audio tab must clear console stem status");
    std::cout << "Console stems lifecycle stays strictly on-demand and releases immediately\n";
}

void realPresets(const std::filesystem::path& directory, const std::filesystem::path& file)
{
    AudioRuntime runtime(directory);
    require(runtime.startFile(file), "Cannot open silent audio fixture");
    for (const auto* preset : {"low", "balanced", "quality", "low"}) {
        runtime.configure({{"audioSource", "vocals"}, {"stemPerformance", preset}});
        const std::size_t expectedContext = std::string(preset) == "quality" ? 85995 :
            std::string(preset) == "balanced" ? 42998 : 21499;
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(8);
        bool ready = false;
        while (std::chrono::steady_clock::now() < deadline) {
            const auto frame = runtime.frame();
            const auto diagnostics = runtime.diagnostics();
            require(diagnostics.contains("stems"), "Stem startup failed: " + runtime.status());
            const auto& stems = diagnostics.at("stems");
            require(stems.at("error").get<std::string>().empty(), stems.at("error").get<std::string>());
            if (frame && frame->at("bands").size() == 256 && stems.at("ready").get<bool>() &&
                stems.at("outputCount").get<std::uint64_t>() > 0 && runtime.status().empty() &&
                stems.at("contextFrames").get<std::size_t>() == expectedContext &&
                stems.at("targetRevision") == stems.at("appliedRevision")) {
                std::cout << nlohmann::json{{"preset", preset}, {"bands", frame->at("bands").size()},
                    {"diagnostics", diagnostics}}.dump() << '\n';
                ready = true;
                break;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        require(ready, std::string("Preset never produced a spectrum: ") + preset + ": " + runtime.status());
    }
    runtime.configure({{"audioSource", "mix"}});
    require(!runtime.diagnostics().contains("stems"), "Switching wallpaper back to mix must release stems");
    runtime.configureConsoleStems(true, "low", "cpu");
    require(!runtime.consoleStemsRunning() && !runtime.diagnostics().contains("stems"),
            "Enabling console stems while off Audio tab must not start separator");
    runtime.setConsoleActive(true, true);
    require(runtime.consoleStemsRunning() && runtime.diagnostics().contains("stems"),
            "Entering Audio tab + stems sub-tab must start separator");
    runtime.setConsoleActive(true, false);
    require(!runtime.consoleStemsRunning() && !runtime.diagnostics().contains("stems"),
            "Leaving stems sub-tab must immediately release separator");
    runtime.setConsoleActive(true, true);
    require(runtime.consoleStemsRunning() && runtime.diagnostics().contains("stems"),
            "Re-entering stems sub-tab must restart separator");
    runtime.setConsoleActive(false, false);
    require(!runtime.consoleStemsRunning() && !runtime.diagnostics().contains("stems"),
            "Leaving Audio tab must immediately release separator");
}
}

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    try {
        missingAssets();
        consoleStemsLifecycle();
        if (argc >= 3)
            realPresets(std::filesystem::path(QString::fromLocal8Bit(argv[1]).toStdWString()),
                        std::filesystem::path(QString::fromLocal8Bit(argv[2]).toStdWString()));
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
