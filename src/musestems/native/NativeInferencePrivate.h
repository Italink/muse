#pragma once

#include <filesystem>
#include <cstddef>
#include <cstdint>

namespace spectrum::stems {

enum class NativeProvider { Cpu, DirectML, Cuda };

struct NativeInferenceOptions {
    std::filesystem::path modelPath;
    std::filesystem::path runtimeDirectory;
    NativeProvider provider = NativeProvider::Cpu;
    int cpuThreads = 4;
    int gpuDevice = 0;
    bool graphOptimizations = true;
    bool directMLGraphFusion = false;
    bool reuseInputTransforms = true;
    std::filesystem::path profilePrefix;
};

struct NativeInferenceTimings {
    double stftMs = 0;
    double inferenceMs = 0;
    double istftMs = 0;
    std::size_t stftFramesComputed = 0, stftFramesReused = 0;
};

} // namespace spectrum::stems
